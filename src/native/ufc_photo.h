// Photo mode (src/native/ufc_photo.cpp). Native renderer only.
// Player feature: --ufc3_photo_mode=true (launcher: Settings > Photo mode). In a live round L3+R3 / F6 freezes
// the fight, hides the HUD and gives a free camera; A / F12 saves a PNG. PHOTO-MODE.md has the controls.
// Dev extras (command file, live head-asset reload, face-bone log, neutral face, draw hiding, scene triggers)
// only with --ufc3_photo_dev=true as well.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// PRIDE-venue fighter reels (src/venues.h): GetTickCount64() when our reel started playing on the BOUT-intro
// channel (0 = none). While a reel plays (14 s from the play call), the render-layer runner sub_82767DE0 skips the layers named in
// --ufc3_reel_hide_layers (the 3D ring announcer is drawn over the movie) and, with --ufc3_reel_trace_layers, logs
// the layer names in call order. Not tied to photo mode.
// 2026-11-14 (user report: the 4 s weight-class BOUT intro at PRIDE FC drew the announcer over the footage): armed for
// every BOUT intro our hook forces (fighter reels AND the venue's own UFNnn_*.bik), with the window length set from
// the movie's Bink header (g_ufc_reel_len_ms; 0 = the old fixed 14 s).
extern std::atomic<uint64_t> g_ufc_reel_start_ms;
extern std::atomic<uint64_t> g_ufc_reel_len_ms;

// XamInputGetState listener (src/bare_knuckle.h calls it first). True: photo mode took the pad
// (the state is zeroed, so the game and the other listeners see an idle pad).
bool UfcPhotoOnPad(uint8_t *base, uint32_t user, uint32_t state);

namespace bd::gpu {
// Draw hook (src/reblue/gpu/hooks/draw.cpp, DispatchDraw): dev extras only (face-bone log, hide, neutral face,
// shader watch). UfcPhotoDrawHook() is false unless photo mode AND its dev extras are on, so normal play skips
// the per-draw work entirely.
bool UfcPhotoDrawHook();
bool UfcPhotoOnDraw(uint32_t device_guest, uint32_t count, uint32_t start, int32_t base_vertex,
                    bool indexed, bool skinned, uint64_t vs_hash, uint64_t ps_hash);

// Screenshot (src/reblue/gpu/present.cpp): the next presented picture at its internal size, before the
// present pass (no ImGui overlay, no letterbox, no display curve). format: 0 BGRA8, 1 RGBA8, 2 RGBA16F,
// 3 RGBA16 unorm, -1 = failed (w = h = 0). bytes = h rows of w pixels. The callback runs on the render
// thread under the video lock: keep it short (hand the bytes to a worker). False = one is already pending.
// Blink proof (ufc_lid_blend.cpp): the next presented frame as a PNG at `path` (false = a shot is still saving);
// the dev-log folder (ufc3_photo_out).
bool UfcPhotoShotTo(const std::string &path);
std::string UfcPhotoOutDir();
// Blink proof: a photo-mode command line run at the next command poll (game thread).
void UfcPhotoQueueCommand(const std::string &line);

using UfcShotCallback = std::function<void(uint32_t w, uint32_t h, int format, std::vector<uint8_t> &&bytes)>;
bool UfcRequestScreenshot(UfcShotCallback cb);
}  // namespace bd::gpu
