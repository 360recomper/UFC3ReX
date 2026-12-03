/**
 * @file    gpu/present.cpp
 * @brief   End of frame: the deferred clear, the swapchain
 * acquire/blit/present, and the pre-Runtime overlay-only present the installer
 * uses.
 *
 * @copyright Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *            All rights reserved.
 * @license   BSD 3-Clause License
 *            See LICENSE file in the project root for full license text.
 */
#if defined(SVR_NATIVE_RENDERER)
#include "ufc_command_stream.h"
#include "ufc_frame_diag.h"
#include "ufc_photo.h"
#endif
#include "gpu/frame.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <direct.h>

#include "gpu/device.h"

#include <plume_render_interface.h>

#include "gpu/gpu_profiling.h"

#include "core/logging.h"
#include "engine/engine.h"
#include "gpu/backend.h"
#include "gpu/constant_buffers.h"
#include "gpu/output.h"
#include "gpu/settings.h"

#include <rex/cvar.h>

#if defined(SVR_NATIVE_RENDERER)
REXCVAR_DEFINE_INT32(ufc3_fps_limit, 60, "ufc3",
                     "Native renderer: host frame cap (NR-F1 test; above 60 also needs "
                     "video_mode_refresh_rate and a matching ufc3_adaptive_step_test_ticks); 0 = none");
REXCVAR_DEFINE_BOOL(ufc3_async_present, true, "ufc3",
                    "NR-F1: with threaded recording on, the recording worker ends, submits and "
                    "presents the frame, so the game thread goes straight on to the next one");
REXCVAR_DEFINE_DOUBLE(ufc3_frame_grab_at, 0.0, "ufc3",
                      "Test (NR-F1): seconds after launch to start saving presented frames as BMP "
                      "(frame_grab beside the log file); 0 = off");
REXCVAR_DEFINE_DOUBLE(ufc3_frame_grab_secs, 4.0, "ufc3", "Test (NR-F1): how long to save frames");
REXCVAR_DEFINE_BOOL(ufc3_frame_grab_on_fight, false, "ufc3",
                    "Test (NR-F1): start the grab at the first switch from the game's 30 fps rate to 60 "
                    "after ufc3_frame_grab_at seconds (the round start after the intro), not at that time");
REXCVAR_DEFINE_BOOL(ufc3_frame_grab_on_scene, false, "ufc3",
                    "Test (NR-F1): start the frame grab when a 30 fps scene follows a long 60 run after "
                    "ufc3_frame_grab_at seconds (fight end -> post-fight recap)");
REXCVAR_DEFINE_INT32(ufc3_frame_grab_every, 2, "ufc3",
                     "Test (NR-F1): save every Nth presented frame while grabbing");
REXCVAR_DEFINE_STRING(ufc3_native_upscale, "bilinear", "ufc3",
                      "Native renderer (NR-13): how the picture is scaled to the window. auto = AMD "
                      "FSR 1 when the picture is smaller than the window area, bilinear otherwise; "
                      "fsr = FSR 1 also at the same size (sharpening only); bilinear = the old pass "
                      "always (the default, v1.1.0: FSR is opt-in). A picture bigger than the window is always scaled "
                      "down bilinear");
REXCVAR_DEFINE_DOUBLE(ufc3_native_sharpness, 1.0, "ufc3",
                      "Native renderer (NR-13): FSR 1 sharpening in stops, 0 = most, 2 = little. "
                      "1.0, not AMD's 0.2: 0.2 made skin visibly grainy at 1x (nr13-f1 vs -f1s1)");
#endif

namespace bd::gpu {

namespace {

void ApplyVsync(VideoState &s) {
  if (s.swap_chain) {
    s.swap_chain->setVsyncEnabled(Settings::Get().Vsync());
  }
}

// NR-F1 async present. The worker presents frame N while the game thread records N+1, so the game
// thread cannot ask DXGI for N+1's back buffer (it would still be N's). A flip-model chain hands out
// its buffers in order, one step per Present, so the index is predicted; the worker checks it
// against DXGI before presenting and turns async present off for good on a mismatch.
bool g_async_index_valid = false;
u32 g_async_next_index = 0;
std::atomic<bool> g_async_broken{false};

struct AsyncFinish {
  plume::RenderCommandList *list = nullptr;
  plume::RenderCommandFence *fence = nullptr;
  plume::RenderCommandSemaphore *wait = nullptr;
  plume::RenderCommandSemaphore *signal = nullptr;
  u32 texture_index = 0;
  bool vsync = false;
};
AsyncFinish g_async_finish[kNumFrames];

bool AsyncPresentOn() {
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  return REXCVAR_GET(ufc3_async_present) && SvrThreadedRecordingOn() &&
         !g_async_broken.load(std::memory_order_relaxed);
#else
  return false;
#endif
}

// Runs on the recording worker, in stream order after the frame's last command.
void AsyncFinishTask(void *arg) {
  const auto &f = *static_cast<const AsyncFinish *>(arg);
  auto &s = state();
  f.list->end();
  const plume::RenderCommandList *lists[] = {f.list};
  plume::RenderCommandSemaphore *waits[] = {f.wait};
  plume::RenderCommandSemaphore *signals[] = {f.signal};
  s.queue->executeCommandLists(lists, 1, waits, 1, signals, 1, f.fence);
  s.swap_chain->setVsyncEnabled(f.vsync);
  u32 actual = f.texture_index;
  s.swap_chain->acquireTexture(f.wait, &actual);
  if (actual != f.texture_index) {
    BD_ERROR("async present: back buffer {} predicted, DXGI has {}; async present off",
             f.texture_index, actual);
    g_async_broken.store(true, std::memory_order_relaxed);
  }
  if (!s.swap_chain->present(f.texture_index, signals, 1))
    s.resize_requested.store(true, std::memory_order_release);
}

constexpr i32 kIdleFPS = 30;

// NR-F1 frame grab: copies the present source of chosen frames into a per-slot readback buffer
// and writes it as a half-size 24-bit BMP once that slot's fence has passed (the next time the
// slot records, after AdvanceAndWaitReused). Frame-exact, unlike window screenshots.
struct FrameGrab {
  std::unique_ptr<plume::RenderBuffer> buffer;
  u64 bytes = 0;
  bool pending = false;
  u32 w = 0, h = 0, row_pitch = 0;
  plume::RenderFormat format = plume::RenderFormat::UNKNOWN;
  u64 present_no = 0;
  double secs = 0;
};
FrameGrab g_grab[kNumFrames];
const auto g_launch = std::chrono::steady_clock::now();
u64 g_present_no = 0;
u32 g_grab_saved = 0;
std::atomic<double> g_grab_armed_at{-1.0};  // ufc3_frame_grab_on_fight: when the 30 -> 60 switch came

float HalfToFloat(u16 h) {
  const u32 sign = u32(h >> 15) << 31, exp = (h >> 10) & 31, man = h & 1023;
  u32 bits;
  if (exp == 0) {
    if (man == 0) {
      bits = sign;
    } else {
      float f = float(man) / 1024.0f / 16384.0f;
      return sign ? -f : f;
    }
  } else if (exp == 31) {
    bits = sign | 0x7F800000u | (man << 13);
  } else {
    bits = sign | ((exp + 112) << 23) | (man << 13);
  }
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

std::string FrameGrabDir() {
  static const std::string dir = [] {
    std::string d = rex::cvar::GetFlagByName("log_file");
    const size_t slash = d.find_last_of("\\/");
    d = slash == std::string::npos ? std::string(".") : d.substr(0, slash);
    d += "\\frame_grab";
    _mkdir(d.c_str());
    return d;
  }();
  return dir;
}

void SaveGrab(FrameGrab &g) {
  g.pending = false;
  const u8 *src = static_cast<const u8 *>(g.buffer->map());
  if (!src)
    return;
  const u32 ow = g.w / 2, oh = g.h / 2, out_pitch = (ow * 3 + 3) & ~3u;
  std::vector<u8> out(size_t(out_pitch) * oh);
  bool known = true;
  for (u32 y = 0; y < oh; ++y) {
    const u8 *row = src + size_t(g.row_pitch) * (y * 2);
    u8 *dst = out.data() + size_t(out_pitch) * (oh - 1 - y);  // BMP rows go bottom-up
    for (u32 x = 0; x < ow; ++x) {
      float r = 0, gg = 0, b = 0;
      switch (g.format) {
      case plume::RenderFormat::R8G8B8A8_UNORM: {
        const u8 *p = row + x * 2 * 4;
        r = p[0] / 255.0f, gg = p[1] / 255.0f, b = p[2] / 255.0f;
        break;
      }
      case plume::RenderFormat::B8G8R8A8_UNORM: {
        const u8 *p = row + x * 2 * 4;
        b = p[0] / 255.0f, gg = p[1] / 255.0f, r = p[2] / 255.0f;
        break;
      }
      case plume::RenderFormat::R16G16B16A16_FLOAT: {
        const u16 *p = reinterpret_cast<const u16 *>(row + x * 2 * 8);
        r = HalfToFloat(p[0]), gg = HalfToFloat(p[1]), b = HalfToFloat(p[2]);
        break;
      }
      default:
        known = false;
        break;
      }
      dst[x * 3 + 0] = u8(std::clamp(b, 0.0f, 1.0f) * 255.0f + 0.5f);
      dst[x * 3 + 1] = u8(std::clamp(gg, 0.0f, 1.0f) * 255.0f + 0.5f);
      dst[x * 3 + 2] = u8(std::clamp(r, 0.0f, 1.0f) * 255.0f + 0.5f);
    }
  }
  g.buffer->unmap();
  if (!known) {
    BD_WARN("[frame-grab] format {} not handled, frame {} not saved", int(g.format), g.present_no);
    return;
  }
  const std::string path =
      fmt::format("{}\\f{:06}_{:08.3f}s.bmp", FrameGrabDir(), g.present_no, g.secs);
  if (FILE *f = std::fopen(path.c_str(), "wb")) {
    const u32 data_size = u32(out.size()), file_size = 54 + data_size;
    u8 hdr[54] = {'B', 'M'};
    auto put32 = [&](int at, u32 v) { std::memcpy(hdr + at, &v, 4); };
    put32(2, file_size);
    put32(10, 54);
    put32(14, 40);
    put32(18, ow);
    put32(22, oh);
    hdr[26] = 1;
    hdr[28] = 24;
    put32(34, data_size);
    std::fwrite(hdr, 1, 54, f);
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
    ++g_grab_saved;
  }
}

}  // namespace

// Called by the frame-rate step (adaptive_step.h) when the game's rate goes 30 -> 60.
void UfcFrameGrabRateSwitch() {
  if (!REXCVAR_GET(ufc3_frame_grab_on_fight) || g_grab_armed_at.load() >= 0)
    return;
  const double secs =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - g_launch).count();
  if (secs < REXCVAR_GET(ufc3_frame_grab_at))
    return;
  g_grab_armed_at.store(secs);
  BD_INFO("[frame-grab] armed at {:.2f}s (rate 30 -> 60)", secs);
}

// Called when a 30 fps scene follows a long 60 run (fight end -> post-fight recap): ufc3_frame_grab_on_scene.
void UfcFrameGrabSceneSwitch() {
  if (!REXCVAR_GET(ufc3_frame_grab_on_scene) || g_grab_armed_at.load() >= 0)
    return;
  const double secs =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - g_launch).count();
  if (secs < REXCVAR_GET(ufc3_frame_grab_at))
    return;
  g_grab_armed_at.store(secs);
  BD_INFO("[frame-grab] armed at {:.2f}s (rate 60 -> 30 after a long 60 run)", secs);
}

namespace {

// Before recording into `slot`: its previous frame's fence has passed, so a pending grab is done.
void FlushGrab(u32 slot) {
  if (g_grab[slot].pending)
    SaveGrab(g_grab[slot]);
}

void RecordGrab(VideoState &s, GuestTexture *rt, u32 slot) {
  ++g_present_no;
  const double at = REXCVAR_GET(ufc3_frame_grab_at);
  if (at <= 0)
    return;
  const double secs =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - g_launch).count();
  const i32 every = std::max(1, REXCVAR_GET(ufc3_frame_grab_every));
  double start = at;
  if (REXCVAR_GET(ufc3_frame_grab_on_fight) || REXCVAR_GET(ufc3_frame_grab_on_scene)) {
    start = g_grab_armed_at.load(std::memory_order_relaxed);
    if (start < 0)
      return;
  }
  if (secs < start || secs > start + REXCVAR_GET(ufc3_frame_grab_secs) || g_present_no % every != 0)
    return;
  FrameGrab &g = g_grab[slot];
  const u32 bpp = plume::RenderFormatSize(rt->format);
  if (bpp == 0 || rt->width == 0 || rt->height == 0)
    return;
  const u32 row_pitch = (rt->width * bpp + 255u) & ~255u;
  const u64 bytes = u64(row_pitch) * rt->height;
  if (!g.buffer || g.bytes < bytes) {
    g.buffer = CreateHostBuffer(s.device.get(), plume::RenderBufferDesc::ReadbackBuffer(bytes),
                                "frame-grab");
    g.bytes = g.buffer ? bytes : 0;
    if (!g.buffer)
      return;
  }
  const plume::RenderTextureLayout back_to = rt->layout;
  s.command_list->barriers(plume::RenderBarrierStage::COPY,
                           plume::RenderTextureBarrier(rt->texture,
                                                       plume::RenderTextureLayout::COPY_SOURCE));
  s.command_list->copyTextureRegion(
      plume::RenderTextureCopyLocation::PlacedFootprint(g.buffer.get(), rt->format, rt->width,
                                                        rt->height, 1, row_pitch / bpp, 0),
      plume::RenderTextureCopyLocation::Subresource(rt->texture, 0, 0), 0, 0, 0, nullptr);
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS,
                           plume::RenderTextureBarrier(rt->texture, back_to));
  g.pending = true;
  g.w = rt->width, g.h = rt->height, g.row_pitch = row_pitch, g.format = rt->format;
  g.present_no = g_present_no, g.secs = secs;
  static bool announced = false;
  if (!announced) {
    announced = true;
    BD_INFO("[frame-grab] grabbing {}x{} format {} from {:.2f}s to {}", rt->width, rt->height,
            int(rt->format), secs, FrameGrabDir());
  }
}

void PaceFrame(bool idle = false) {
  using Clock = std::chrono::steady_clock;
  static Clock::time_point next{};
  i32 fps = bd::engine::Settings::Get().FPSLimit();
  if (bd::engine::SofdecPlayer::Playing())
    fps = 30;
  if (idle && (fps <= 0 || fps > kIdleFPS))
    fps = kIdleFPS;
  if (fps <= 0) {
    next = {};
    return;
  }
  const auto period = std::chrono::duration_cast<Clock::duration>(
      std::chrono::duration<double, std::milli>(1000.0 / fps));
  const auto now = Clock::now();
  if (next.time_since_epoch().count() != 0 && now < next) {
    std::this_thread::sleep_until(next);
    next += period;
  } else {
    next = now + period;
  }
}

void AbandonFrame(VideoState &s, std::unique_lock<VideoMutex> &lock) {
  s.frame_present_committed = true;
  if (!s.command_list_open)
    return;
  SubmitOpenListLocked(s);
  AdvanceAndWaitReused(s);
  const u32 reclaimed = s.frame.load(std::memory_order_relaxed);
  lock.unlock();
  DrainSlot(s, reclaimed);
}

void RebuildSwapChain(VideoState &s) {
  SubmitOpenListLocked(s);
  SvrWaitAsyncSubmits();
  g_async_index_valid = false;
  for (u32 i = 0; i < kNumFrames; ++i) {
    if (s.command_list_submitted[i]) {
      s.queue->waitForCommandFence(s.fences[i].get());
      s.command_list_submitted[i] = false;
    }
  }
  s.framebuffers.clear();
  if (!s.swap_chain->resize() || !BuildFramebuffers(s) ||
      !BuildPresentSemaphores(s)) {
    if (s.swap_chain->getWidth() && s.swap_chain->getHeight())
      BD_ERROR("Swap chain resize failed");
    return;
  }
  if (static_cast<AspectMode>(Settings::Get().AspectRatio()) ==
      AspectMode::Auto)
    Output::Recompute();
}

GuestTexture *SelectPresentSource(VideoState &s, GuestTexture *frontBuffer) {
  GuestTexture *last_rt = s.last_drawn_rt;
  GuestTexture *rt = (s.back_buffer_surface && last_rt == s.back_buffer_surface)
                         ? s.back_buffer_surface
                     : (frontBuffer && frontBuffer->texture) ? frontBuffer
                     : last_rt                               ? last_rt
                     : s.last_resolved_dst ? s.last_resolved_dst
                                           : s.back_buffer_surface;
  if (rt && rt->sourceSurface && rt->sourceSurface != rt &&
      rt->sourceSurface->texture &&
      rt->sourceSurface->sampleCount == plume::RenderSampleCount::COUNT_1 &&
      rt->sourceSurface->descriptorIndex != kInvalidDescriptorIndex) {
    rt = rt->sourceSurface;
  }
  return rt;
}

#if defined(SVR_NATIVE_RENDERER)
// NR-13: FSR 1 when the cvar asks for it and the picture is scaled up (or kept the same size
// with "fsr"); a picture scaled down on both axes keeps the bilinear pass.
bool UseFsr(const VideoState &s, const GuestTexture *rt, u32 fit_w, u32 fit_h) {
  if (!s.fsr_easu_pipeline || !s.fsr_rcas_pipeline || fit_w > 0xFFFF || fit_h > 0xFFFF)
    return false;
  const std::string &mode = REXCVAR_GET(ufc3_native_upscale);
  const u32 src_w = rt->width; // host size (scaled)
  const u32 src_h = rt->height;
  bool fsr = false;
  if (mode == "fsr")
    fsr = fit_w >= src_w || fit_h >= src_h;
  else if (mode == "auto")
    fsr = fit_w > src_w || fit_h > src_h;
  // One line whenever the choice or a size changes.
  static u64 s_logged = ~0ull;
  const u64 key = (u64(fsr) << 63) ^ (u64(src_w) << 48) ^ (u64(src_h) << 32) ^
                  (u64(fit_w) << 16) ^ u64(fit_h);
  if (key != s_logged) {
    s_logged = key;
    BD_INFO("[nr13] present: {} {}x{} -> {}x{} (ufc3_native_upscale {}, sharpness {})",
            fsr ? "FSR 1" : "bilinear", src_w, src_h, fit_w, fit_h, mode,
            REXCVAR_GET(ufc3_native_sharpness));
  }
  return fsr;
}

// An FSR surface at w x h (made on first use); on a size change the old one goes to the fence
// graveyards.
bool EnsureFsrSurfaceLocked(VideoState &s, FsrSurface &f, u32 w, u32 h, const char *tag) {
  if (f.texture && f.w == w && f.h == h)
    return true;
  const auto retire = [&] {
    const u32 slot = Video::RetireSlot(tag);
    f.fb.reset();
    s.texture_view_graveyard[slot].push_back(std::move(f.view));
    s.texture_graveyard[slot].push_back(std::move(f.texture));
    if (f.slot != kInvalidDescriptorIndex)
      ParkDescriptorSlotLocked(s, f.slot, kNullTexture2DDescriptorIndex);
    f.slot = kInvalidDescriptorIndex;
    f.w = f.h = 0;
  };
  if (f.texture)
    retire();
  plume::RenderTextureDesc desc;
  desc.dimension = plume::RenderTextureDimension::TEXTURE_2D;
  desc.width = w;
  desc.height = h;
  desc.depth = 1;
  desc.mipLevels = 1;
  desc.arraySize = 1;
  desc.format = plume::RenderFormat::B8G8R8A8_UNORM;
  desc.flags = plume::RenderTextureFlag::RENDER_TARGET;
  desc.multisampling.sampleCount = plume::RenderSampleCount::COUNT_1;
  desc.committed = true; // not the target pool: freed on a size change
  f.texture = CreateHostTexture(s.device.get(), desc, tag);
  if (!f.texture)
    return false;
  plume::RenderTextureViewDesc view_desc;
  view_desc.format = desc.format;
  view_desc.dimension = plume::RenderTextureViewDimension::TEXTURE_2D;
  view_desc.mipLevels = 1;
  f.view = f.texture->createTextureView(view_desc);
  const plume::RenderTexture *color_attachments[1] = {f.texture.get()};
  f.fb = s.device->createFramebuffer(plume::RenderFramebufferDesc(color_attachments, 1));
  f.slot = AllocateSlot(s);
  if (!f.view || !f.fb || f.slot == kInvalidDescriptorIndex) {
    retire();
    BD_ERROR("[nr13] {} {}x{} failed: bilinear", tag, w, h);
    return false;
  }
  s.texture_descriptor_set->setTexture(f.slot, f.texture.get(),
                                       plume::RenderTextureLayout::SHADER_READ, f.view.get());
  f.w = w;
  f.h = h;
  return true;
}

// One full-surface pass into f; leaves f readable for the next pass.
void RecordFsrPassLocked(VideoState &s, FsrSurface &f, plume::RenderPipeline *pipeline,
                         u32 src_desc, u32 pair, float param0, float param1) {
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS,
                           plume::RenderTextureBarrier(f.texture.get(),
                                                       plume::RenderTextureLayout::COLOR_WRITE));
  s.command_list->setFramebuffer(f.fb.get());
  s.command_list->setViewports(plume::RenderViewport(0.0f, 0.0f, float(f.w), float(f.h)));
  s.command_list->setScissors(plume::RenderRect(0, 0, i32(f.w), i32(f.h)));
  s.command_list->setPipeline(pipeline);
  struct {
    u32 descriptor_index;
    u32 pair;
    float param0;
    float param1;
  } pc{src_desc, pair, param0, param1};
  s.command_list->setGraphicsPushConstants(kCopyPushConstantRangeIndex, &pc,
                                           kCopyPushConstantByteOffset, sizeof(pc));
  s.command_list->drawInstanced(3, 1, 0, 0);
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS,
                           plume::RenderTextureBarrier(f.texture.get(),
                                                       plume::RenderTextureLayout::SHADER_READ));
}
#endif

#if defined(SVR_NATIVE_RENDERER)
// Photo mode screenshot (src/native/ufc_photo.cpp): the presented picture at its own (internal) size, copied
// before the present pass, so neither the ImGui overlays nor the letterbox are in it. One request at a time:
// recorded into the present list, then that list's fence is waited for right after the present (one frame's
// stall, taken while the photo-mode match is frozen) and the rows go to the callback.
struct PhotoShot {
  std::mutex mutex;
  UfcShotCallback requested;  // waiting for the next present
  UfcShotCallback recorded;   // copy recorded into this frame's list
  std::unique_ptr<plume::RenderBuffer> buffer;
  u32 w = 0, h = 0, pitch = 0, bpp = 0;
  int format = -1;
};
PhotoShot &Shot() {
  static PhotoShot shot;
  return shot;
}

int ShotFormat(plume::RenderFormat f) {
  switch (f) {
  case plume::RenderFormat::B8G8R8A8_UNORM: return 0;
  case plume::RenderFormat::R8G8B8A8_UNORM: return 1;
  case plume::RenderFormat::R16G16B16A16_FLOAT: return 2;
  case plume::RenderFormat::R16G16B16A16_UNORM: return 3;
  default: return -1;
  }
}

void RecordShotCopyLocked(VideoState &s, GuestTexture *rt) {
  PhotoShot &shot = Shot();
  UfcShotCallback cb;
  {
    std::lock_guard lock(shot.mutex);
    if (!shot.requested || shot.recorded)
      return;
    cb = std::move(shot.requested);
    shot.requested = nullptr;
  }
  const int format = ShotFormat(rt->format);
  const u32 bpp = plume::RenderFormatSize(rt->format);
  if (format < 0 || !bpp || !rt->width || !rt->height) {
    BD_WARN("[photo] screenshot: picture format {} not supported", int(rt->format));
    cb(0, 0, -1, {});
    return;
  }
  const u32 pitch = (rt->width * bpp + 255u) & ~255u;
  auto buffer = CreateHostBuffer(s.device.get(), plume::RenderBufferDesc::ReadbackBuffer(u64(pitch) * rt->height),
                                 "photo-shot");
  if (!buffer) {
    BD_WARN("[photo] screenshot: no readback buffer ({}x{})", rt->width, rt->height);
    cb(0, 0, -1, {});
    return;
  }
  s.draw_framebuffer_bound = false;
  s.command_list->barriers(plume::RenderBarrierStage::COPY,
                           plume::RenderTextureBarrier(rt->texture, plume::RenderTextureLayout::COPY_SOURCE));
  s.command_list->copyTextureRegion(
      plume::RenderTextureCopyLocation::PlacedFootprint(buffer.get(), rt->format, rt->width, rt->height, 1,
                                                        pitch / bpp, 0),
      plume::RenderTextureCopyLocation::Subresource(rt->texture, 0, 0));
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS,
                           plume::RenderTextureBarrier(rt->texture, plume::RenderTextureLayout::SHADER_READ));
  rt->layout = plume::RenderTextureLayout::SHADER_READ;
  std::lock_guard lock(shot.mutex);
  shot.recorded = std::move(cb);
  shot.buffer = std::move(buffer);
  shot.w = rt->width;
  shot.h = rt->height;
  shot.pitch = pitch;
  shot.bpp = bpp;
  shot.format = format;
}

// After the present list went to the GPU: wait for it (the slot is then free, so the next reuse does not wait
// on the auto-reset fence event again) and hand the rows over.
void FinishShotLocked(VideoState &s, u32 slot) {
  PhotoShot &shot = Shot();
  UfcShotCallback cb;
  std::unique_ptr<plume::RenderBuffer> buffer;
  u32 w, h, pitch, bpp;
  int format;
  {
    std::lock_guard lock(shot.mutex);
    if (!shot.recorded)
      return;
    cb = std::move(shot.recorded);
    shot.recorded = nullptr;
    buffer = std::move(shot.buffer);
    w = shot.w, h = shot.h, pitch = shot.pitch, bpp = shot.bpp, format = shot.format;
  }
  if (s.command_list_submitted[slot]) {
    s.queue->waitForCommandFence(s.fences[slot].get());
    s.command_list_submitted[slot] = false;
  }
  std::vector<u8> rows;
  if (const auto *mapped = static_cast<const u8 *>(buffer->map())) {
    rows.resize(size_t(w) * bpp * h);
    for (u32 y = 0; y < h; ++y)
      std::memcpy(rows.data() + size_t(y) * w * bpp, mapped + size_t(y) * pitch, size_t(w) * bpp);
    buffer->unmap();
  }
  buffer.reset();
  if (rows.empty())
    cb(0, 0, -1, {});
  else
    cb(w, h, format, std::move(rows));
}
#endif

void RecordPresentPass(VideoState &s, GuestTexture *rt,
                       plume::RenderTexture *back,
                       plume::RenderFramebuffer *back_fb) {
  BD_GPU_ZONE("RecordPresentPass");
  if (rt->layout != plume::RenderTextureLayout::SHADER_READ) {
    const bool needs_discard =
        (rt->layout == plume::RenderTextureLayout::UNKNOWN);
    if (needs_discard) {
      s.command_list->barriers(
          plume::RenderBarrierStage::GRAPHICS,
          plume::RenderTextureBarrier(rt->texture,
                                      plume::RenderTextureLayout::COLOR_WRITE));
      s.command_list->discardTexture(rt->texture);
    }
    s.command_list->barriers(
        plume::RenderBarrierStage::GRAPHICS,
        plume::RenderTextureBarrier(rt->texture,
                                    plume::RenderTextureLayout::SHADER_READ));
    rt->layout = plume::RenderTextureLayout::SHADER_READ;
  }
#if defined(SVR_NATIVE_RENDERER)
  RecordShotCopyLocked(s, rt);
#endif

  const u32 swap_w = s.swap_chain->getWidth();
  const u32 swap_h = s.swap_chain->getHeight();
  const u32 gamma_src_desc = rt->descriptorIndex;

  const double present_aspect =
      (bd::engine::SofdecPlayer::Playing() && !Output::StretchToFill())
          ? kDesignCanvasAspect
          : Output::RenderAspect();
  u32 fit_w = swap_w, fit_h = swap_h;
  i32 off_x = 0, off_y = 0;
  Output::ComputeFit(swap_w, swap_h, present_aspect, fit_w, fit_h, off_x,
                          off_y);

#if defined(SVR_NATIVE_RENDERER)
  // NR-13: the same gamma 1 and display correction 1 as the bilinear pass below, applied to each
  // texel before EASU filters it.
  // First the bilinear pass's colour change at the picture's own size (in EASU's 12 gathers it
  // cost ~2.5 ms at 4K output, nr13-o15), then EASU to the fit size.
  const bool fsr = UseFsr(s, rt, fit_w, fit_h) && off_x >= 0 && off_y >= 0 &&
                   EnsureFsrSurfaceLocked(s, s.fsr_input, rt->width, rt->height, "fsr-input") &&
                   EnsureFsrSurfaceLocked(s, s.fsr_target, fit_w, fit_h, "fsr-target");
  if (fsr) {
    RecordFsrPassLocked(s, s.fsr_input, s.gamma_correction_pipeline.get(), gamma_src_desc, 0,
                        1.0f, 1.0f);
    RecordFsrPassLocked(s, s.fsr_target, s.fsr_easu_pipeline.get(), s.fsr_input.slot,
                        fit_w | (fit_h << 16), 0.0f, 0.0f);
  }
#endif

  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS,
                           plume::RenderTextureBarrier(
                               back, plume::RenderTextureLayout::COLOR_WRITE));
  s.command_list->setFramebuffer(back_fb);
  if (fit_w != swap_w || fit_h != swap_h) {
    s.command_list->clearColor(0, plume::RenderColor(0.0f, 0.0f, 0.0f, 1.0f));
  }
  s.command_list->setViewports(plume::RenderViewport(
      static_cast<float>(off_x), static_cast<float>(off_y),
      static_cast<float>(fit_w), static_cast<float>(fit_h)));
  s.command_list->setScissors(
      plume::RenderRect(off_x, off_y, off_x + static_cast<i32>(fit_w),
                        off_y + static_cast<i32>(fit_h)));
#if defined(SVR_NATIVE_RENDERER)
  // UFC's front buffer is already display-encoded (Blue Dragon's is linear and relies on the
  // pow(x, 0.5) scanout ramp its bdBuildGammaRampLUT hook captures), so no exponent here. The
  // emulated renderer's picture does have the TV correction on it: Rec709_encode(sRGB_decode(x))
  // of the native picture matches it on static screens (nr8b12: 50 -> 34, 83 -> 68, 131 -> 119).
  constexpr float kPresentGamma = 1.0f;
  constexpr float kPresentDisplayCorrection = 1.0f;
  s.guest_gamma = 1.0f;
#else
  constexpr float kPresentGamma = 1.0f;
  constexpr float kPresentDisplayCorrection = 1.0f;
#endif
  struct PresentPushConstants {
    u32 descriptor_index;
    u32 descriptor_index_2;
    float gamma;
    float display_correction;
  } pc{gamma_src_desc, 0, s.guest_gamma * kPresentGamma,
       kPresentDisplayCorrection};
#if defined(SVR_NATIVE_RENDERER)
  if (fsr) {
    pc = {s.fsr_target.slot, u32(off_x) | (u32(off_y) << 16),
          float(REXCVAR_GET(ufc3_native_sharpness)), 0.0f};
    s.command_list->setPipeline(s.fsr_rcas_pipeline.get());
  } else
#endif
  s.command_list->setPipeline(s.gamma_correction_pipeline.get());
  s.command_list->setGraphicsPushConstants(kCopyPushConstantRangeIndex, &pc,
                                           kCopyPushConstantByteOffset,
                                           sizeof(pc));
  s.command_list->drawInstanced(3, 1, 0, 0);

  s.command_list->setViewports(plume::RenderViewport(
      0.0f, 0.0f, static_cast<float>(swap_w), static_cast<float>(swap_h)));
  s.command_list->setScissors(plume::RenderRect(0, 0, static_cast<i32>(swap_w),
                                                static_cast<i32>(swap_h)));

  if (g_overlay_draw_hook) {
    g_overlay_draw_hook(s.command_list, back_fb, swap_w, swap_h);
  }

  s.command_list->setFramebuffer(nullptr);
  s.command_list->barriers(
      plume::RenderBarrierStage::GRAPHICS,
      plume::RenderTextureBarrier(back, plume::RenderTextureLayout::PRESENT));
}

} // namespace

void Video::Clear(u32 flags, u32 color_argb, float depth, u32 stencil,
                  const plume::RenderRect *rects, u32 rect_count) {
  SvrZone zone(SvrZoneId::kClear);
  auto &s = state();
  std::lock_guard lock(s.mutex);
  s.frame_present_committed = false;
  BeginCommandList(s);
  if (!s.command_list_open)
    return;
  GuestTexture *rt = nullptr;
  GuestTexture *ds = nullptr;
  ResolveEffectiveTargets(s, rt, ds);
  const bool clear_color = (flags & kClearTarget) != 0 && rt != nullptr;
  const bool clear_depth = (flags & kClearZBuffer) != 0 && ds != nullptr;
  const bool clear_stencil = (flags & kClearStencil) != 0 && ds != nullptr;
  if (!clear_color && !clear_depth && !clear_stencil)
    return;
  if (!BindDrawFramebufferLocked(clear_color))
    return;
  // Rect clears: each rect clamped to its target (D3D12 rejects empty or outside rects).
  plume::RenderRect clamped[8];
  const auto clamp_to = [&](const GuestTexture *target) -> u32 {
    u32 n = 0;
    for (u32 i = 0; rects && target && i < rect_count && i < 8; ++i) {
      plume::RenderRect r = rects[i];
      r.left = std::clamp<int32_t>(r.left, 0, int32_t(target->width));
      r.top = std::clamp<int32_t>(r.top, 0, int32_t(target->height));
      r.right = std::clamp<int32_t>(r.right, 0, int32_t(target->width));
      r.bottom = std::clamp<int32_t>(r.bottom, 0, int32_t(target->height));
      if (r.right > r.left && r.bottom > r.top)
        clamped[n++] = r;
    }
    return n;
  };
  const bool use_rects = rects != nullptr && rect_count != 0;
  if (clear_color) {
    const u32 n = use_rects ? clamp_to(rt) : 0;
    if (!use_rects)
      s.command_list->clearColor(0, ArgbToRenderColor(color_argb));
    else if (n)
      s.command_list->clearColor(0, ArgbToRenderColor(color_argb), clamped, n);
  }
  if (clear_depth || clear_stencil) {
    const u32 n = use_rects ? clamp_to(ds) : 0;
    if (!use_rects)
      s.command_list->clearDepthStencil(clear_depth, clear_stencil, depth, stencil);
    else if (n)
      s.command_list->clearDepthStencil(clear_depth, clear_stencil, depth, stencil, clamped, n);
  }
}

bool SvrAsyncPresentOn() { return AsyncPresentOn(); }

void Video::RequestResize() {
  state().resize_requested.store(true, std::memory_order_release);
}

void Video::Present(GuestTexture *frontBuffer) {
  SvrZone zone(SvrZoneId::kPresentRecord);
  auto &s = state();
  if (s.shutting_down.load(std::memory_order_acquire))
    return;
  std::unique_lock lock(s.mutex);
  if (!s.ready || s.shutting_down.load(std::memory_order_acquire)) {
    return;
  }
  if (s.frame_present_committed) {
    return;
  }

  const bool resize_requested =
      s.resize_requested.exchange(false, std::memory_order_acq_rel);
  if (s.swap_chain->needsResize() || resize_requested) {
    RebuildSwapChain(s);
  }

  if (s.framebuffers.empty()) {
    AbandonFrame(s, lock);
    if (lock.owns_lock())
      lock.unlock();
    PaceFrame(true);
    return;
  }

  u32 texture_index = 0;
  const bool async_present = AsyncPresentOn();
  if (!async_present && g_async_index_valid) {
    // Leaving async present: the worker's presents must land before DXGI is asked.
    SvrWaitAsyncSubmits();
    g_async_index_valid = false;
  }
  if (async_present && g_async_index_valid) {
    texture_index = g_async_next_index;
  } else {
    if (async_present)
      SvrWaitAsyncSubmits();
    BD_CPU_ZONE("AcquireTexture");
#if defined(SVR_NATIVE_RENDERER)
    SvrDiagTimer acquire(SvrDiag::kAcquire);
#endif
    if (!s.swap_chain->acquireTexture(
            s.acquire_semaphores[s.frame.load(std::memory_order_relaxed)].get(),
            &texture_index)) {
      RebuildSwapChain(s);
      if (s.framebuffers.empty() ||
          !s.swap_chain->acquireTexture(
              s.acquire_semaphores[s.frame.load(std::memory_order_relaxed)]
                  .get(),
              &texture_index)) {
        CheckDeviceRemoved("swapchain acquire");
        AbandonFrame(s, lock);
        return;
      }
    }
  }
  if (async_present && texture_index >= s.framebuffers.size()) {
    // Cannot happen with a sane chain; never index past it.
    g_async_broken.store(true, std::memory_order_relaxed);
    AbandonFrame(s, lock);
    return;
  }

  plume::RenderTexture *back = s.swap_chain->getTexture(texture_index);
  plume::RenderFramebuffer *back_fb = s.framebuffers[texture_index].get();

  GuestTexture *rt = SelectPresentSource(s, frontBuffer);

  const bool have_rt_blit =
      rt && rt->texture && rt->descriptorIndex != kInvalidDescriptorIndex &&
      rt->sampleCount == plume::RenderSampleCount::COUNT_1;
  if (!have_rt_blit) {
    static std::atomic<u32> s_log{0};
    const u32 n = s_log.fetch_add(1, std::memory_order_relaxed);
    if (n < 5) {
      BD_ERROR("Present #{} skipped: no drawable RT", n);
    }
    AbandonFrame(s, lock);
    return;
  }

  BeginCommandList(s);
  FlushGrab(s.frame.load(std::memory_order_relaxed));
  RecordPresentPass(s, rt, back, back_fb);
  RecordGrab(s, rt, s.frame.load(std::memory_order_relaxed));

  const u32 cur = s.frame.load(std::memory_order_relaxed);
  SvrGpuTimeEnd(cur);
#if defined(SVR_NATIVE_RENDERER)
  if (async_present) {
    s.command_list_open = false;
    auto &f = g_async_finish[cur];
    f.list = s.command_lists[cur].get();
    f.fence = s.fences[cur].get();
    f.wait = s.acquire_semaphores[cur].get();
    f.signal = s.render_semaphores[texture_index].get();
    f.texture_index = texture_index;
    f.vsync = Settings::Get().Vsync();
    {
      SvrZone zone_submit(SvrZoneId::kSubmit);
      SvrAsyncSubmitPos(cur) = SvrCommandStreamTask(&AsyncFinishTask, &f);
    }
    s.command_list_submitted[cur] = true;
    g_async_next_index = (texture_index + 1) % static_cast<u32>(s.framebuffers.size());
    g_async_index_valid = true;
  } else {
  SvrRecordingList(cur, s.command_lists[cur].get())->end();  // waits for threaded recording
#else
  s.command_lists[cur]->end();
#endif
  s.command_list_open = false;

  const plume::RenderCommandList *lists[] = {s.command_lists[cur].get()};
  plume::RenderCommandSemaphore *waits[] = {s.acquire_semaphores[cur].get()};
  plume::RenderCommandSemaphore *signals[] = {
      s.render_semaphores[texture_index].get()};
  {
    BD_CPU_ZONE("Submit");
    SvrZone zone_submit(SvrZoneId::kSubmit);
    s.queue->executeCommandLists(lists, 1, waits, 1, signals, 1,
                                 s.fences[cur].get());
  }
  s.command_list_submitted[cur] = true;
  ApplyVsync(s);
  {
    BD_CPU_ZONE("PresentSwap");
    SvrZone zone_present(SvrZoneId::kPresentCall);
    if (!s.swap_chain->present(texture_index, signals, 1)) {
      if (!CheckDeviceRemoved("swapchain present"))
        s.resize_requested.store(true, std::memory_order_release);
    }
  }
#if defined(SVR_NATIVE_RENDERER)
  }  // !async_present
  // photo-mode shot (main): with async present the list is submitted on the worker; wait for it first
  SvrWaitAsyncSubmit(cur);
  FinishShotLocked(s, cur);
#endif
  {
    BD_CPU_ZONE("WaitFence");
    AdvanceAndWaitReused(s);
  }
  const u32 reclaimed = s.frame.load(std::memory_order_relaxed);
  s.frame_present_committed = true;
  BD_FRAME_MARK();
  Video::SyncBackBufferSizeLocked();
  lock.unlock();
  {
    BD_CPU_ZONE("DrainSlot");
    SvrZone zone_drain(SvrZoneId::kDrainSlot);
    DrainSlot(s, reclaimed);
  }
  {
    BD_CPU_ZONE("PaceFrame");
    SvrZone zone_pace(SvrZoneId::kPaceFrame);
    PaceFrame();
  }
}

#if defined(SVR_NATIVE_RENDERER)
bool UfcRequestScreenshot(UfcShotCallback cb) {
  PhotoShot &shot = Shot();
  std::lock_guard lock(shot.mutex);
  if (shot.requested || shot.recorded)
    return false;
  shot.requested = std::move(cb);
  return true;
}
#endif

void Video::SkipPresent() {
  auto &s = state();
  if (s.shutting_down.load(std::memory_order_acquire))
    return;
  std::unique_lock lock(s.mutex);
  if (!s.ready || s.shutting_down.load(std::memory_order_acquire) ||
      s.frame_present_committed) {
    return;
  }
  AbandonFrame(s, lock);
}

void Video::PresentOverlayFrame() {
  auto &s = state();
  if (s.shutting_down.load(std::memory_order_acquire))
    return;
  std::unique_lock lock(s.mutex);
  if (!s.swap_chain || s.ready)
    return;

  const bool resize_requested =
      s.resize_requested.exchange(false, std::memory_order_acq_rel);
  if (s.swap_chain->needsResize() || resize_requested) {
    SvrWaitAsyncSubmits();
    g_async_index_valid = false;
    for (u32 i = 0; i < kNumFrames; ++i) {
      if (s.command_list_submitted[i]) {
        s.queue->waitForCommandFence(s.fences[i].get());
        s.command_list_submitted[i] = false;
      }
    }
    s.framebuffers.clear();
    if (!s.swap_chain->resize() || !BuildFramebuffers(s) ||
        !BuildPresentSemaphores(s)) {
      if (s.swap_chain->getWidth() && s.swap_chain->getHeight())
        BD_ERROR("Swap chain resize failed");
    }
  }
  if (s.framebuffers.empty())
    return;

  const u32 cur = s.frame.load(std::memory_order_relaxed);
  u32 texture_index = 0;
  if (!s.swap_chain->acquireTexture(s.acquire_semaphores[cur].get(),
                                    &texture_index)) {
    s.resize_requested.store(true, std::memory_order_release);
    return;
  }
  plume::RenderTexture *back = s.swap_chain->getTexture(texture_index);
  plume::RenderFramebuffer *back_fb = s.framebuffers[texture_index].get();
  const u32 swap_w = s.swap_chain->getWidth();
  const u32 swap_h = s.swap_chain->getHeight();

  BeginCommandList(s);
  if (!s.command_list_open)
    return;

  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS,
                           plume::RenderTextureBarrier(
                               back, plume::RenderTextureLayout::COLOR_WRITE));
  s.command_list->setFramebuffer(back_fb);
  s.command_list->clearColor(0, plume::RenderColor(0.0f, 0.0f, 0.0f, 1.0f));
  s.command_list->setViewports(plume::RenderViewport(
      0.0f, 0.0f, static_cast<float>(swap_w), static_cast<float>(swap_h)));
  s.command_list->setScissors(plume::RenderRect(0, 0, static_cast<i32>(swap_w),
                                                static_cast<i32>(swap_h)));
  if (g_overlay_draw_hook) {
    g_overlay_draw_hook(s.command_list, back_fb, swap_w, swap_h);
  }
  s.command_list->setFramebuffer(nullptr);
  s.command_list->barriers(
      plume::RenderBarrierStage::GRAPHICS,
      plume::RenderTextureBarrier(back, plume::RenderTextureLayout::PRESENT));

#if defined(SVR_NATIVE_RENDERER)
  SvrRecordingList(cur, s.command_lists[cur].get())->end();  // waits for threaded recording
#else
  s.command_lists[cur]->end();
#endif
  s.command_list_open = false;
  const plume::RenderCommandList *lists[] = {s.command_lists[cur].get()};
  plume::RenderCommandSemaphore *waits[] = {s.acquire_semaphores[cur].get()};
  plume::RenderCommandSemaphore *signals[] = {
      s.render_semaphores[texture_index].get()};
  s.queue->executeCommandLists(lists, 1, waits, 1, signals, 1,
                               s.fences[cur].get());
  s.command_list_submitted[cur] = true;
  ApplyVsync(s);
  if (!s.swap_chain->present(texture_index, signals, 1)) {
    CheckDeviceRemoved("swapchain present (overlay)");
  }
  AdvanceAndWaitReused(s);
  const u32 reclaimed = s.frame.load(std::memory_order_relaxed);
  lock.unlock();
  DrainSlot(s, reclaimed);
}

} // namespace bd::gpu
