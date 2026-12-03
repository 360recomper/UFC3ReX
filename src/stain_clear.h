// ufc3 - mat blood (stain map) cleared for every new fight (claude/venue-blood-clear, 2026-11-14).
//
// Bug (user play test, build play1113): blood from an earlier fight showed on the cage canvas of the next fight, at a
// different venue with other fighters (WEC 69, then Strikeforce 60).
//
// How the mat blood works (static trace + [stain] trace runs 2026-11-14):
// - yVStainEffect: one object at [0x83574A64] (0x38 bytes, ctor sub_82C16070), created by the match init (match class
//   vtable slot 6, sub_82B48908) when that pointer is 0, set up by sub_82C16800, freed by the match teardown sub_82B49830
//   (sub_82C160B8). Its +0x28 is the stain map object (sub_82E2D568 sets it up: 256x256 8888 render target at +0,
//   565 textures at +4 / +0x10).
// - Each frame (sub_82E2F5B8): prev = map+0x40 == 1 ? map+4 : map+0x10; if map+0x48 (clear request) is set, sub_82E2D290
//   clears the target to 0xFF000000, resolves it into map+4 and resets +0x48 (and +0x40 = 1); then sub_82E2D950 draws the
//   new stain frame on top of prev (3x3 feedback) and resolves it back.
// - The clear request (sub_82E2CE48: map+0x48 = 1) comes only from the match "reset effects" sub_82BC2A88 (rematch / restart
//   paths). A NEW fight (results -> SELECT FIGHTER, any venue) frees the effect and builds a new map whose +0x48 is 0, so
//   nothing clears it: its first frame starts from stale target/texture contents, which on our renderer are the previous
//   fight's stains (traced 2026-11-14: the new map sits at another guest address, so it is the 256x256 stain render target /
//   host copy that is reused, not the texture memory). Stock venues do it too (Palms -> Bell Centre), so it is not the venue
//   redirects; a rematch is clean because the game requests the clear there.
//
// Fix: right after a stain map is set up (sub_82E2D568), set its clear request, so the first stain frame of every fight
// starts from a cleared map, exactly as the game's own reset does. Rematches and restarts still use the game's request.
// --ufc3_stain_clear_new=false = stock behaviour. --ufc3_stain_trace logs setups, clear requests and clears.

#pragma once

#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(ufc3_stain_clear_new, true, "ufc3",
                    "Mat blood: clear the stain map when a fight sets it up, so no earlier fight's blood carries over "
                    "(false = stock)");
REXCVAR_DEFINE_BOOL(ufc3_stain_trace, false, "ufc3", "Log the mat stain map setup, clear requests and clears ([stain] lines)");

namespace ufc3_stain {

constexpr uint32_t kEffectPtr = 0x83574A64;  // yVStainEffect singleton
constexpr uint32_t kClearReq = 0x48;          // map: clear request (sub_82E2CE48 sets it, sub_82E2D290 runs it)

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
inline void S32(uint8_t* base, uint32_t a, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + a, &v, 4);
}
// Guest base address of a D3D texture header (fetch constant at +0x1C, dword 1 = base >> 12).
inline uint32_t TexBase(uint8_t* base, uint32_t tex) { return tex ? (L32(base, tex + 0x20) & 0xFFFFF000u) : 0; }
inline bool Trace() { return REXCVAR_GET(ufc3_stain_trace); }

}  // namespace ufc3_stain

REX_EXTERN(__imp__sub_82E2D568);
REX_EXTERN(__imp__sub_82E2CE48);
REX_EXTERN(__imp__sub_82E2D290);
REX_EXTERN(__imp__sub_82C16800);
REX_EXTERN(__imp__sub_82C160B8);

// Stain map setup (r3 = map; called from the stain effect's set-up sub_82C16800 with 256x256).
extern "C" REX_FUNC(sub_82E2D568) {
  using namespace ufc3_stain;
  const uint32_t map = ctx.r3.u32;
  __imp__sub_82E2D568(ctx, base);
  if (!map) return;
  if (REXCVAR_GET(ufc3_stain_clear_new)) S32(base, map + kClearReq, 1);
  if (Trace())
    REXLOG_INFO("[stain] map {:08X} set up: rt {:08X} tex4 {:08X} (base {:08X}) tex10 {:08X} (base {:08X}); clear request {}",
                map, L32(base, map), L32(base, map + 4), TexBase(base, L32(base, map + 4)), L32(base, map + 0x10),
                TexBase(base, L32(base, map + 0x10)), L32(base, map + kClearReq));
}

// Clear request (game: match reset sub_82BC2A88 -> sub_82C0D568).
extern "C" REX_FUNC(sub_82E2CE48) {
  if (ufc3_stain::Trace()) REXLOG_INFO("[stain] map {:08X}: clear requested by the game", ctx.r3.u32);
  __imp__sub_82E2CE48(ctx, base);
}

// Per-frame clear step (runs the request when map+0x48 is set).
extern "C" REX_FUNC(sub_82E2D290) {
  using namespace ufc3_stain;
  const uint32_t map = ctx.r3.u32;
  const bool req = map && L32(base, map + kClearReq) != 0;
  __imp__sub_82E2D290(ctx, base);
  if (req && Trace())
    REXLOG_INFO("[stain] map {:08X}: cleared (request now {})", map, L32(base, map + kClearReq));
}

// Stain effect set-up / free (trace only).
extern "C" REX_FUNC(sub_82C16800) {
  const uint32_t fx = ctx.r3.u32;
  __imp__sub_82C16800(ctx, base);
  if (ufc3_stain::Trace())
    REXLOG_INFO("[stain] effect {:08X} set up (map {:08X}); stage {}", fx, ufc3_stain::L32(base, fx + 0x28),
                ufc3_stain::L32(base, 0x83541FE0 + 0x32914));
}
extern "C" REX_FUNC(sub_82C160B8) {
  if (ufc3_stain::Trace()) REXLOG_INFO("[stain] effect {:08X} freed", ctx.r3.u32);
  __imp__sub_82C160B8(ctx, base);
}
