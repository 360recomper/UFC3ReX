// ufc3 - game speed holds when the frame rate dips (--ufc3_adaptive_step).
//
// The fight keeps the 60 fps values in the frame-rate block (cutscene_60.h), so a PC that renders
// 44 fps steps 1/60 s per frame and the game runs at 73% speed. Once per presented frame this
// writes the block's step values for the real frame time, between 60 and 30 fps. The rate field
// (+0x08) stays 60, so the present interval and the code that branches on the rate do not change.
// The block stays in the game's own form: fps * ticks and ms * fps stay constant, as in the
// game's 60/50/30 cases.
//
// Adapted from app/common/ufc_adaptive_rate.cpp in UFC3MONS
// (https://github.com/monscriser/UFC3MONS):
//
// MIT License
//
// Copyright (c) 2026 monscriser, UFC3MONS contributors
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "native/ufc_native.h"

REXCVAR_DEFINE_STRING(ufc3_adaptive_step, "auto", "ufc3",
                      "Keep game speed when the frame rate dips: auto (native renderer only), on, off");
REXCVAR_DEFINE_DOUBLE(ufc3_adaptive_step_min_fps, 30.0, "ufc3",
                      "Lowest frame rate the step follows, 30..60; below it the game slows down");
REXCVAR_DEFINE_BOOL(ufc3_adaptive_step_log, false, "ufc3",
                    "Log frame rate and game step every 2 seconds ([adaptive-step])");
REXCVAR_DEFINE_DOUBLE(ufc3_adaptive_step_test_fps, 0.0, "ufc3",
                      "Test only: cap the frame rate to imitate a slow PC, works with the step off too; 0 = no cap");
REXCVAR_DEFINE_DOUBLE(ufc3_adaptive_step_test_ticks, 0.0, "ufc3",
                      "Test only (NR-F1 half-step probe): write this many 60 Hz ticks per frame (e.g. 0.5) whenever "
                      "the game runs at rate 60, whatever the real frame time. A sim that honours the step then runs "
                      "at that fraction of normal speed; 0 = off");
REXCVAR_DEFINE_DOUBLE(ufc3_high_fps_hz, 0.0, "ufc3",
                      "NR-F1 above-60 test: the guest vblank rate this run uses (set it equal to "
                      "video_mode_refresh_rate and ufc3_fps_limit, e.g. 120). The game step then follows "
                      "it: 0.5 ticks per frame at 120 in the fight, 1.0 in 30 fps scenes; 0 = off");
REXCVAR_DEFINE_BOOL(ufc3_cutscene_full_rate, true, "ufc3",
                    "NR-F1: with ufc3_high_fps_hz, walkouts/intros/replays run at the full rate too: the "
                    "game's 30 fps request is skipped and its frame-rate field holds the real rate, so "
                    "its 60/rate steps come out right (false = those scenes hold a true 30)");
REXCVAR_DEFINE_BOOL(ufc3_cutscene_rate_field, false, "ufc3",
                    "NR-F1: during a full-rate cutscene the game's frame-rate field holds the real rate. Off by default "
                    "(run ufc-fps-ratefield-off: with it on the walkout played 80 s vs 73 at 30; off 75) "
                    "(false = it stays 60; the scene steps still use the cutscene scaling)");
REXCVAR_DEFINE_BOOL(ufc3_probe_jitter, false, "ufc3",
                    "Test (NR-F1): alternate the frame step +-20% per frame (same average) for the any-step anim probe");
REXCVAR_DEFINE_BOOL(ufc3_cutscene_rate30, true, "ufc3",
                    "NR-F1: during a full-rate cutscene the game's frame-rate field says 30, as on the console "
                    "(the game's own 30 fps request runs; we keep presenting at the full rate with real frame "
                    "times). Walkout shot lengths are seconds x that field (sub_822A6B08) and fade lengths use it "
                    "(sub_822AA0A0): at 60 two shots ran 5 s long (runs fps-sw/fps-cue, 75.3 s vs 73.0)");
REXCVAR_DEFINE_INT32(ufc3_frame_rate, 60, "ufc3",
                     "Fight frame rate (launcher Settings / F4, read at start): 60 = the original game; 120 / 144 run "
                     "the live round's game logic at that rate (menus and scenes stay at the console rate); 240 is "
                     "experimental. Offline only: ufc3_online_mode forces 60");
REXCVAR_DEFINE_BOOL(ufc3_dev_allow_high_fps, false, "ufc3",
                    "Developer only: lets ufc3_frame_rate 120/144/240 apply (this release forces 60)");
REXCVAR_DEFINE_BOOL(ufc3_online_mode, false, "ufc3",
                    "Set for online matches (netplay): ufc3_frame_rate is ignored and the game runs the original 60");
REXCVAR_DEFINE_BOOL(ufc3_high_fps_fight_only, true, "ufc3",
                    "NR-F1 (11-14 scope): with ufc3_high_fps_hz, only the live round runs at the high rate (match "
                    "phase -1, clock not held, round clock moving). Menus, walkouts, tale of the tape, round-start "
                    "pan, corner, replays and results present at the console rate (60, their 30 fps scenes at 30)");
REXCVAR_DEFINE_BOOL(ufc3_fps_tick_carry, true, "ufc3",
                    "NR-F1: with ticks under 1.0, the 8 functions that use int(ticks) get a whole "
                    "value that carries the remainder (0,1,0,1 at 0.5) instead of 0");

#if defined(UFC3_NATIVE_HOOKS)
namespace bd::gpu {
void UfcFrameGrabRateSwitch();  // present.cpp, NR-F1 frame grab trigger
void UfcFrameGrabSceneSwitch();  // present.cpp: rate 60 (long) -> 30, e.g. the post-fight recap
}
#endif

namespace ufc3_adaptive {

constexpr uint32_t kBlock = 0x833C80B8;
constexpr uint32_t kRate = kBlock + 0x08, kLock = kBlock + 0x0C, kFps = kBlock + 0x1C,
                   kMs = kBlock + 0x20, kMsInt = kBlock + 0x24, kTicks = kBlock + 0x38,
                   kTicksInv = kBlock + 0x3C;
constexpr uint32_t kPresentFlag = 176;  // sub_8273BBE0 presents only when r3+176 is set
constexpr double kFullMs = 1000.0 / 60.0;
constexpr double kKeepUpMs = 17.5;  // an average under this gets the game's exact 60 values

using Clock = std::chrono::steady_clock;

struct State {
  Clock::time_point last{};
  double smooth_ms = kFullMs;
  bool adjusted = false;  // the block holds our values
  Clock::time_point log_start{};
  int log_frames = 0, log_adjusted = 0;
  double log_step_ms = 0, log_lost_ms = 0, log_min = 1e9, log_max = 0;
};
inline State g;
inline double g_carry_acc = 0;
inline std::atomic<float> g_whole_ticks{-1.0f};  // < 0: no swap (ticks >= 1, or carry off)
// A 30 fps request the game made is being kept at the full rate (ufc3_cutscene_full_rate).
inline std::atomic<bool> g_cutscene_full{false};
inline std::mutex g_block_mutex;  // the game's setters may run on another thread (not checked)

// NR-F1 fight-only gate: the live round (same test as photo mode's RoundGate, ufc_photo.cpp): the match exists, its
// phase is -1, the round clock is not held (+712) and its elapsed time (+15832) moved within the last 0.25 s.
constexpr uint32_t kMatchPtr = 0x83574A08, kMatchHeld = 712, kMatchPhase = 15632, kMatchClock = 15832;
inline std::atomic<bool> g_fight_live{false};
struct FightGate {
  uint32_t match = 0;
  float clock = 0;
  Clock::time_point moved{};
  int switches = 0;
};
inline FightGate g_gate;
inline bool FightOnly() { return REXCVAR_GET(ufc3_high_fps_hz) > 60 && REXCVAR_GET(ufc3_high_fps_fight_only); }

inline bool Enabled() {
  const std::string& mode = REXCVAR_GET(ufc3_adaptive_step);
  return mode == "on" || (mode == "auto" && g_ufc3_native);
}

// Held around the game's own block setters while the feature is on.
inline std::unique_lock<std::mutex> LockForSetter() {
  if (!Enabled()) return {};
  return std::unique_lock<std::mutex>(g_block_mutex);
}

inline uint32_t Load32(uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return _byteswap_ulong(v);
}

inline void Store32(uint8_t* base, uint32_t addr, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + addr, &v, 4);
}

inline float LoadF32(uint8_t* base, uint32_t addr) {
  const uint32_t bits = Load32(base, addr);
  float value;
  std::memcpy(&value, &bits, 4);
  return value;
}

inline void StoreF32(uint8_t* base, uint32_t addr, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, 4);
  Store32(base, addr, bits);
}

inline void WriteBlock(uint8_t* base, double ms) {
  if (ms <= kFullMs) {  // the game's own 60 values, exactly
    StoreF32(base, kFps, 60.0f);
    StoreF32(base, kMs, 16.666666f);
    Store32(base, kMsInt, 16);
    StoreF32(base, kTicks, 1.0f);
    StoreF32(base, kTicksInv, 1.0f);
    return;
  }
  StoreF32(base, kFps, float(1000.0 / ms));
  StoreF32(base, kMs, float(ms));
  Store32(base, kMsInt, uint32_t(ms));
  StoreF32(base, kTicks, float(ms / kFullMs));
  StoreF32(base, kTicksInv, float(kFullMs / ms));
}

// NR-F1 probe: the block for a step of `ticks` 60 Hz ticks, including steps under 1.0, which the
// game itself never writes (it only uses 1, 1.2, 2 and 2.4).
inline void WriteTicks(uint8_t* base, double ticks) {
  // Test (ufc3_probe_jitter): alternate the step +-20% per frame (same average), so the any-step probe can tell
  // values scaled by the frame step (their per-frame change alternates) from frame-tied ones (constant change).
  if (REXCVAR_GET(ufc3_probe_jitter)) {
    static bool odd = false;
    odd = !odd;
    ticks *= odd ? 0.8 : 1.2;
  }
  const double ms = kFullMs * ticks;
  StoreF32(base, kFps, float(1000.0 / ms));
  StoreF32(base, kMs, float(ms));
  Store32(base, kMsInt, uint32_t(ms));
  StoreF32(base, kTicks, float(ticks));
  StoreF32(base, kTicksInv, float(1.0 / ticks));
}

// Called at the top of sub_8273BBE0. scene_held: --ufc3_cutscene_60 kept a scene at 60 that the
// game wanted at 30; its timing is not understood yet, so it keeps the plain 60 values.
inline void Frame(uint8_t* base, uint32_t device, bool scene_held) {
  const bool on = Enabled();
  const double cap_fps = REXCVAR_GET(ufc3_adaptive_step_test_fps);
  const bool log = REXCVAR_GET(ufc3_adaptive_step_log);
  const double test_ticks = REXCVAR_GET(ufc3_adaptive_step_test_ticks);
  if (!on && cap_fps <= 0 && !log && test_ticks <= 0 && REXCVAR_GET(ufc3_high_fps_hz) <= 60) return;
  if (Load32(base, device + kPresentFlag) == 0) return;  // this call will not present: not a frame

  auto now = Clock::now();
  if (cap_fps > 0 && g.last != Clock::time_point{}) {
    const auto until = g.last + std::chrono::duration_cast<Clock::duration>(
                                    std::chrono::duration<double>(1.0 / cap_fps));
    while (now < until) {
      std::this_thread::yield();
      now = Clock::now();
    }
  }
  const double frame_ms = g.last == Clock::time_point{}
                              ? kFullMs
                              : std::chrono::duration<double, std::milli>(now - g.last).count();
  g.last = now;
  const double ceiling_ms = 1000.0 / std::clamp(REXCVAR_GET(ufc3_adaptive_step_min_fps), 30.0, 60.0);

  bool live = true;
  if (FightOnly()) {
    const uint32_t match = Load32(base, kMatchPtr);
    bool now_live = false;
    if (match >= 0x10000u && match < 0xF0000000u) {
      const float clock = LoadF32(base, match + kMatchClock);
      if (match != g_gate.match) {
        g_gate.match = match;
        g_gate.moved = {};
      } else if (std::isfinite(clock) && clock > g_gate.clock) {
        g_gate.moved = now;
      }
      g_gate.clock = clock;
      now_live = Load32(base, match + kMatchPhase) == 0xFFFFFFFFu && Load32(base, match + kMatchHeld) == 0 &&
                 g_gate.moved != Clock::time_point{} && now - g_gate.moved < std::chrono::milliseconds(250);
    } else {
      g_gate.match = 0;
    }
    if (now_live != g_fight_live.load(std::memory_order_relaxed)) {
      g_fight_live.store(now_live, std::memory_order_relaxed);
      if (++g_gate.switches <= 400)
        REXLOG_INFO("[fight-gate] {} (clock {:.2f})", now_live ? "live round: high rate" : "not live: console rate",
                    g_gate.clock);
    }
    live = now_live;
  }

  uint32_t rate;
  {
    std::unique_lock<std::mutex> lock;
    if (on) lock = std::unique_lock<std::mutex>(g_block_mutex);
    const double hz = REXCVAR_GET(ufc3_high_fps_hz);
    // NR-F1 full-rate cutscene: the scene asked for 30 and was kept at the full rate (cutscene_60.h);
    // its frame-rate field holds the real rate so code stepping 60/rate per frame steps right.
    const uint32_t full_rate = uint32_t(std::lround(hz));
    if (g_cutscene_full.load(std::memory_order_relaxed) && hz > 60 && REXCVAR_GET(ufc3_cutscene_rate_field) &&
        Load32(base, kRate) != full_rate &&
        (Load32(base, kRate) == 60 || Load32(base, kRate) == 50))
      Store32(base, kRate, full_rate);
    rate = Load32(base, kRate);
    // rate == 30/25: the game's own 30 fps request ran (ufc3_cutscene_rate30); the scene still presents at hz.
    const bool cutscene_full = hz > 60 && g_cutscene_full.load(std::memory_order_relaxed) &&
                               (rate == full_rate || rate == 30 || rate == 25);
    // 30/25 fps scenes: left on the game's own block values (run cs30-d: they hold a true 30 with
    // the interval scaled at the swap interrupt, and our average sometimes wrote 1.84 ticks there).
    if (hz > 60 && live && (rate == 60 || rate == 50 || cutscene_full) && Load32(base, kLock) == 0) {
      // NR-F1 real unlock: the guest vblank runs at `hz` and the fight/menus present every vblank,
      // so one frame is (60/hz)*(60/rate) ticks: 0.5 at 120 Hz. Slower real frames (dips) get the
      // real time, up to the 30 fps ceiling, so a dip costs no game speed.
      const double nominal_ms = kFullMs * (60.0 / hz) * (cutscene_full ? 1.0 : 60.0 / double(rate));
      if (!g.adjusted) g.smooth_ms = nominal_ms;  // coming out of a 30 fps scene or a menu
      // Unclamped average of the real frame times (run i: clamping short frames up to nominal made
      // the game run 2-6% fast); within 5% of nominal it snaps to the exact nominal step.
      g.smooth_ms += (std::min(frame_ms, ceiling_ms) - g.smooth_ms) * 0.25;
      const double ms = std::abs(g.smooth_ms - nominal_ms) < nominal_ms * 0.05
                            ? nominal_ms
                            : std::clamp(g.smooth_ms, nominal_ms * 0.5, ceiling_ms);
      WriteTicks(base, ms / kFullMs);
      g.adjusted = true;
    } else if (test_ticks > 0) {
      // Probe: fixed step at rate 60; the game's own 30/25 fps scenes keep their values.
      static bool announced = false;
      if (rate == 60 && Load32(base, kLock) == 0 && !scene_held) {
        WriteTicks(base, std::clamp(test_ticks, 0.1, 2.5));
        g.adjusted = true;
        if (!announced) {
          announced = true;
          REXLOG_INFO("[adaptive-step] NR-F1 probe: writing ticks={:.3f} at rate 60", test_ticks);
        }
      } else {
        g.adjusted = false;
      }
    } else if (on && rate == 60 && Load32(base, kLock) == 0 && !scene_held) {
      // Short average: follows a drop within a few frames, ignores single-frame jitter.
      // Fight-only pacing at a screen rate that is not a whole multiple of 60 (144: 2,2,3,2,3 vblanks,
      // cutscene_60.h): the frames alternate 13.9/20.8 ms around a true 16.7, so clamping the short
      // ones up to 16.7 read as a constant dip and ran menus 1.10x (run s42). Average them unclamped,
      // slowly enough that the 2/3 ripple stays under kKeepUpMs.
      const bool paced = hz > 60 && !live;
      g.smooth_ms += (std::clamp(frame_ms, paced ? 0.0 : kFullMs, ceiling_ms) - g.smooth_ms) * (paced ? 0.05 : 0.25);
      const double ms = g.smooth_ms < kKeepUpMs ? kFullMs : std::min(g.smooth_ms, ceiling_ms);
      if (ms > kFullMs || g.adjusted) {
        WriteBlock(base, ms);
        g.adjusted = ms > kFullMs;
      }
    } else {
      if (g.adjusted && rate == 60) WriteBlock(base, kFullMs);
      g.smooth_ms = kFullMs;
      g.adjusted = false;  // at 30/25 the game's own setter already rewrote the block
    }
  }

  // Whole ticks for the int(ticks) functions this frame (fps_timer_trace.h swaps it in around
  // their call). Only under 1.0: at 1.0 and above they keep the game's own int().
  {
    const double ticks = LoadF32(base, kTicks);
    if (REXCVAR_GET(ufc3_fps_tick_carry) && ticks > 0 && ticks < 1.0) {
      g_carry_acc += ticks;
      const double whole = std::floor(g_carry_acc);
      g_carry_acc -= whole;
      g_whole_ticks = float(whole);
    } else {
      g_carry_acc = 0;
      g_whole_ticks = -1.0f;
    }
  }

#if defined(UFC3_NATIVE_HOOKS)
  // Arm the grab once rate 60 has held for 30 frames after a 30 fps stretch: the intro has short
  // 60 blips between scenes (run g/h armed on one at the tale of the tape), the fight does not.
  static bool after_30 = false;
  static int run_60 = 0;
  if (rate == 30) {
    after_30 = true;
    run_60 = 0;
  } else if (rate == 60 && after_30 && ++run_60 == 30) {
    bd::gpu::UfcFrameGrabRateSwitch();
    after_30 = false;
  }
  // and the other way: a 30 fps scene after a long 60 run (fight end -> post-fight recap)
  static int long_60 = 0;
  if (rate == 60) {
    ++long_60;
  } else if (rate == 30) {
    if (long_60 >= 600) bd::gpu::UfcFrameGrabSceneSwitch();
    long_60 = 0;
  }
#endif

  if (!log) return;
  if (g.log_start == Clock::time_point{}) g.log_start = now;
  ++g.log_frames;
  g.log_adjusted += g.adjusted ? 1 : 0;
  g.log_step_ms += LoadF32(base, kMs);
  g.log_lost_ms += std::max(frame_ms - ceiling_ms, 0.0);
  g.log_min = std::min(g.log_min, frame_ms);
  g.log_max = std::max(g.log_max, frame_ms);
  const double real_ms = std::chrono::duration<double, std::milli>(now - g.log_start).count();
  if (real_ms < 2000) return;
  REXLOG_INFO(
      "[adaptive-step] fps={:.1f} on={} rate={} held={} ticks={:.3f} step_per_real={:.3f} "
      "frame_ms={:.1f}..{:.1f} over_ceiling_ms={:.0f} adjusted={}/{}",
      g.log_frames * 1000.0 / real_ms, on ? 1 : 0, rate, scene_held ? 1 : 0,
      LoadF32(base, kTicks), g.log_step_ms / real_ms, g.log_min, g.log_max, g.log_lost_ms,
      g.log_adjusted, g.log_frames);
  g.log_start = now;
  g.log_frames = g.log_adjusted = 0;
  g.log_step_ms = g.log_lost_ms = g.log_max = 0;
  g.log_min = 1e9;
}

}  // namespace ufc3_adaptive
