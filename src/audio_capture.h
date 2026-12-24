// ufc3 - record the game's own audio output to a WAV file (--ufc3_audio_capture=<path>), for self-tests.
//
// The guest audio driver (sub_830224B8) mixes one frame of 6 channels x 256 samples (big-endian float, channel after
// channel, 48 kHz) and hands it to XAudioSubmitRenderDriverFrame; right before that it calls sub_83022270(r3, r4 =
// that frame) to copy it into a ring. The frame is final at that point, so this hook copies it too: downmixed to
// stereo 16-bit (L + 0.707 C + 0.707 Ls, R + 0.707 C + 0.707 Rs). The SDK's audio_mute silences only the host
// output (SDLAudioDriver::SubmitFrame), so a muted run records the full mix. The WAV header is rewritten about once a
// second, so a killed run leaves a readable file. "[audio_capture] t=..." log lines tie the file time to the log.

#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_STRING(ufc3_audio_capture, "", "ufc3",
                      "Self-tests: record the game's audio mix (also when muted) to this WAV file (stereo 16-bit 48 kHz)");

REX_EXTERN(__imp__sub_83022270);  // audio driver: copy the finished frame (r4) into a ring

namespace ufc3_audio_capture {

constexpr uint32_t kChannels = 6, kSamples = 256, kRate = 48000;

struct State {
  std::mutex m;
  FILE* f = nullptr;
  bool failed = false;
  uint64_t frames = 0;   // sample frames written
  uint64_t next_log = 0;
};
inline State g;

inline void WriteHeader(FILE* f, uint64_t frames) {
  uint32_t data = uint32_t(frames * 4);
  uint32_t riff = 36 + data;
  uint8_t h[44];
  std::memcpy(h, "RIFF", 4);
  std::memcpy(h + 4, &riff, 4);
  std::memcpy(h + 8, "WAVEfmt ", 8);
  uint32_t fmt_size = 16, rate = kRate, bytes = kRate * 4;
  uint16_t pcm = 1, ch = 2, align = 4, bits = 16;
  std::memcpy(h + 16, &fmt_size, 4);
  std::memcpy(h + 20, &pcm, 2);
  std::memcpy(h + 22, &ch, 2);
  std::memcpy(h + 24, &rate, 4);
  std::memcpy(h + 28, &bytes, 4);
  std::memcpy(h + 32, &align, 2);
  std::memcpy(h + 34, &bits, 2);
  std::memcpy(h + 36, "data", 4);
  std::memcpy(h + 40, &data, 4);
  long pos = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  std::fwrite(h, 1, 44, f);
  std::fseek(f, pos, SEEK_SET);
  std::fflush(f);
}

inline float Sample(uint8_t* base, uint32_t frame, uint32_t c, uint32_t i) {
  uint32_t bits;
  std::memcpy(&bits, base + frame + 4 * (c * kSamples + i), 4);
  bits = _byteswap_ulong(bits);
  float v;
  std::memcpy(&v, &bits, 4);
  return std::isfinite(v) ? v : 0.0f;
}

inline int16_t Pcm(float v) {
  v = v > 1.0f ? 1.0f : (v < -1.0f ? -1.0f : v);
  return int16_t(std::lround(v * 32767.0f));
}

inline void Capture(uint8_t* base, uint32_t frame) {
  const std::string path = REXCVAR_GET(ufc3_audio_capture);
  if (path.empty() || !frame) return;
  std::lock_guard<std::mutex> lock(g.m);
  if (g.failed) return;
  if (!g.f) {
    g.f = std::fopen(path.c_str(), "wb");
    if (!g.f) {
      g.failed = true;
      REXLOG_WARN("[audio_capture] cannot open {}", path);
      return;
    }
    WriteHeader(g.f, 0);
    std::fseek(g.f, 44, SEEK_SET);
    REXLOG_INFO("[audio_capture] t=0.000 s: recording to {}", path);
  }
  int16_t out[kSamples * 2];
  for (uint32_t i = 0; i < kSamples; ++i) {
    float c = 0.7071f * Sample(base, frame, 2, i);
    out[2 * i] = Pcm(Sample(base, frame, 0, i) + c + 0.7071f * Sample(base, frame, 4, i));
    out[2 * i + 1] = Pcm(Sample(base, frame, 1, i) + c + 0.7071f * Sample(base, frame, 5, i));
  }
  std::fwrite(out, sizeof(out), 1, g.f);
  g.frames += kSamples;
  if (g.frames >= g.next_log) {
    WriteHeader(g.f, g.frames);
    if (g.next_log % (kRate * 10) == 0)
      REXLOG_INFO("[audio_capture] t={:.3f} s", double(g.frames) / kRate);
    g.next_log += kRate;
  }
}

}  // namespace ufc3_audio_capture

namespace ufc3_pride_crowd {  // pride_crowd.h: adds the PRIDE crowd layer into the frame
inline void Mix(uint8_t* base, uint32_t frame);
}  // namespace ufc3_pride_crowd
namespace ufc3_dc_crowd {  // dc_crowd.h: the UFC arenas layer
inline void Mix(uint8_t* base, uint32_t frame);
}  // namespace ufc3_dc_crowd

extern "C" REX_FUNC(sub_83022270) {
  ufc3_pride_crowd::Mix(base, ctx.r4.u32);
  ufc3_dc_crowd::Mix(base, ctx.r4.u32);
  ufc3_audio_capture::Capture(base, ctx.r4.u32);
  __imp__sub_83022270(ctx, base);
}
