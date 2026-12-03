// Strikeforce hexagon: six-wall cage fence (claude/wec-cage, WEC-SF 1b-ii).
// The game's fence code knows only the eight-wall octagon (map: FINDINGS-wec-sf-cages.md). For a venue whose
// venue_ID_fence.txt says "walls 6", its own cage load turns this on (venues.h sub_82C42DB0) and every other cage/ring
// load turns it off. While on:
//   - the fence functions sub_82C06458 / 82C06598 / 82C06130 / 82C06738 run their six-wall copies (hex_cage_gen.h,
//     tools/make_hex_cage.py): wall from Lookup below, wall angle = wall * pi/3;
//   - the loaded cage object (the r3 of those functions: +4 shape 1 = octagon, +12 fence distance, +16 corner
//     distance, +52 wall count 8, +56 / +60 wall and corner tables of 8 x 48 bytes: angle at +0, x at +32, z at +40)
//     gets six walls 60 degrees apart in its tables (slots 6 and 7 repeat walls 0 and 1, like the hex octagon.ycx),
//     fence = the venue's fence line, corner = fence / cos 30.
//   - (1b-iii) the touched-wall bitmasks (sub_82BC5C00, six-wall bits), corner distances (sub_82D6A148), the camera
//     wall + angle snap (sub_82E47BF8, wall kept an octagon number) and the inline lookup + clamp (sub_82D52AF8,
//     fence - 12 for 453) run six-wall copies too.
// Left octagon on purpose: the facing quantisers sub_82C92B68 / 82BFEE78 / 82D83358 / 82CA82B8 store octagon numbers
// that pick per-direction data; at the hexagon's wall normals the stock lookup already gives OctWall's numbers.
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_INT32(ufc3_hex_off_mask, 0, "ufc3",
                     "Research: six-wall copies to leave stock while the hexagon is on (bit per function: 1 82C06458, "
                     "2 82C06598, 4 82C06130, 8 82C06738, 16 82C005C0, 32 82C00698, 64 82BC5C00, 128 82D6A148, "
                     "256 82E47BF8, 512 82D52AF8, 1024 = no table rewrite; parts: 2048 fence distance +12, 16384 corner distance +16, 4096 wall table, "
                     "8192 corner table, 32768 = the ref's zone check at the hexagon's 384 instead of stock)");

namespace ufc3_hex_cage {
constexpr double kPi = 3.14159265358979323846;
inline std::atomic<bool> g_on{false};
inline std::atomic<float> g_fence{0.0f};
inline std::atomic<float> g_stock_fence{0.0f};   // the cage object's +12 before Tables() (465 at 60)
inline std::atomic<int> g_in_calls{0}, g_in_out{0};   // sub_82C06458 calls / "outside" results (ref_path_trace.h)

// The hexagon is on and the six-wall copy with this bit of ufc3_hex_off_mask is wanted.
inline bool On(int bit) {
  return g_on.load(std::memory_order_relaxed) && !(REXCVAR_GET(ufc3_hex_off_mask) & bit);
}
inline void Set(bool on, float fence) {
  if (on != g_on.load() || fence != g_fence.load())
    REXLOG_INFO("[venues] hexagon fence: {} (fence {:.2f})", on ? "six walls" : "off", fence);
  g_fence = fence;
  g_on = on;
}

// sub_82BC3FB0 for six walls: f1 = angle (rad), r3 = wall 0-5, wall i centred at i * 60 degrees.
inline void Lookup(PPCContext& __restrict ctx, uint8_t* base) {
  const uint64_t lr = ctx.lr;
  ctx.r1.u32 -= 96;   // the stock lookup's frame, so sub_827A47F8 sees the same stack
  ctx.lr = 0x82BC3FC0;
  sub_827A47F8(ctx, base);   // angle -> [-pi, pi]
  ctx.r1.u32 += 96;
  ctx.lr = lr;
  const double a = ctx.f1.f64;
  const int w = int((a > 0 ? a + kPi / 6 : a + 2 * kPi + kPi / 6) * (3 / kPi));   // truncates like fctiwz
  ctx.r3.u64 = uint32_t(w % 6);
}

// Nearest octagon wall to six-wall wall h (callers outside the copies keep octagon numbers): 0 1 3 4 5 7.
inline uint32_t OctWall(uint32_t h) { return uint32_t(std::lround(double(h % 6) * 4.0 / 3.0)) & 7; }
// Lookup for callers that keep the wall as an octagon number (the camera's +11392).
inline void OctLookup(PPCContext& __restrict ctx, uint8_t* base) {
  Lookup(ctx, base);
  ctx.r3.u64 = OctWall(ctx.r3.u32);
}
// Lookup for sub_82D6A148, which only tests `wall & 1` (octagon diagonal): a hexagon has none.
inline void EvenLookup(PPCContext& __restrict ctx, uint8_t* base) {
  Lookup(ctx, base);
  ctx.r3.u64 = ctx.r3.u32 * 2;
}
inline uint32_t Bits(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  return u;
}

inline float LoadF(uint8_t* base, uint32_t a) {
  uint32_t u = REX_LOAD_U32(a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void StoreF(uint8_t* base, uint32_t a, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  REX_STORE_U32(a, u);
}
inline float Wrap(double t) {
  while (t > kPi) t -= 2 * kPi;
  while (t < -kPi) t += 2 * kPi;
  return float(t);
}
// The loaded cage object's tables, rewritten once per cage object (its fence distance then equals g_fence).
inline void Tables(uint8_t* base, uint32_t obj) {
  const int mask = REXCVAR_GET(ufc3_hex_off_mask);
  if (mask & 1024) return;
  static uint32_t done = 0;   // research parts below can leave +12 stock, so remember the object too
  const float fence = g_fence.load();
  if (obj < 0x10000 || obj == done || REX_LOAD_U32(obj + 4) != 1 || REX_LOAD_U32(obj + 52) != 8 ||
      LoadF(base, obj + 12) == fence)
    return;
  const uint32_t ta = REX_LOAD_U32(obj + 56), tb = REX_LOAD_U32(obj + 60);
  const float z0 = LoadF(base, ta + 40);
  if (ta < 0x10000 || tb < 0x10000 || LoadF(base, ta) != 0.0f || std::fabs(LoadF(base, ta + 32)) > 0.01f ||
      !(z0 > 300 && z0 < 500)) {
    static bool said = false;
    if (!said) REXLOG_WARN("[venues] hexagon fence: cage object 0x{:08X} tables not as expected, left as octagon", obj);
    said = true;
    return;
  }
  const float corner = float(fence / std::cos(kPi / 6));
  g_stock_fence = LoadF(base, obj + 12);
  for (int i = 0; i < 8; ++i) {
    const double t = (i % 6) * kPi / 3;
    if (!(mask & 4096)) {
      StoreF(base, ta + 48 * i, Wrap(-t));
      StoreF(base, ta + 48 * i + 32, float(fence * std::sin(t)));
      StoreF(base, ta + 48 * i + 40, float(fence * std::cos(t)));
    }
    const double c = t + kPi / 6;
    if (!(mask & 8192)) {
      StoreF(base, tb + 48 * i, Wrap(-Wrap(c)));
      StoreF(base, tb + 48 * i + 32, float(corner * std::sin(c)));
      StoreF(base, tb + 48 * i + 40, float(corner * std::cos(c)));
    }
  }
  if (!(mask & 2048)) StoreF(base, obj + 12, fence);
  if (!(mask & 16384)) StoreF(base, obj + 16, corner);
  done = obj;
  REXLOG_INFO("[venues] hexagon fence: cage object 0x{:08X} set to six walls (fence {:.2f}, corner {:.2f}, corner zone "
              "{:.2f}, +40 {:.2f}, +48 {:.2f})", obj, fence, corner, LoadF(base, obj + 44), LoadF(base, obj + 40),
              LoadF(base, obj + 48));
}
}  // namespace ufc3_hex_cage

#include "hex_cage_gen.h"

// The four fence functions (r3 = the cage object): stock unless the hexagon is on.
REX_EXTERN(__imp__sub_82C06458);
REX_EXTERN(__imp__sub_82C06598);
REX_EXTERN(__imp__sub_82C06130);
REX_EXTERN(__imp__sub_82C06738);
// SF-HEX-REFEREE-FIX: the ref's zone check (returns to 0x82E7D470) tests his standing spots, ~352 out on the fighters'
// side, against fence - 65. Its spots are laid out for the stock 465 fence (WEC 69 keeps 465 in its cage object and is
// fine); against our 384 every spot failed, his zone brain found none and he ran laps. That caller alone tests at the
// stock distance (margin less by stock - fence); his containment and every other caller keep the hexagon's 384.
extern "C" REX_FUNC(sub_82C06458) {
  if (!ufc3_hex_cage::On(1)) __imp__sub_82C06458(ctx, base);
  else {
    ufc3_hex_cage::Tables(base, ctx.r3.u32);
    if (uint32_t(ctx.lr) == 0x82E7D470 && !(REXCVAR_GET(ufc3_hex_off_mask) & 32768)) {
      const float grow = ufc3_hex_cage::g_stock_fence.load() - ufc3_hex_cage::LoadF(base, ctx.r3.u32 + 12);
      if (grow > 0) ctx.f1.f64 -= grow;
    }
    ufc3_hex_cage::Hex_sub_82C06458(ctx, base);
  }
  ++ufc3_hex_cage::g_in_calls;
  if (!ctx.r3.u32) ++ufc3_hex_cage::g_in_out;
}
extern "C" REX_FUNC(sub_82C06598) {
  if (!ufc3_hex_cage::On(2)) return __imp__sub_82C06598(ctx, base);
  ufc3_hex_cage::Tables(base, ctx.r3.u32);
  ufc3_hex_cage::Hex_sub_82C06598(ctx, base);
}
extern "C" REX_FUNC(sub_82C06130) {
  if (!ufc3_hex_cage::On(4)) return __imp__sub_82C06130(ctx, base);
  ufc3_hex_cage::Tables(base, ctx.r3.u32);
  ufc3_hex_cage::Hex_sub_82C06130(ctx, base);
}
extern "C" REX_FUNC(sub_82C06738) {
  if (!ufc3_hex_cage::On(8)) return __imp__sub_82C06738(ctx, base);
  ufc3_hex_cage::Tables(base, ctx.r3.u32);
  ufc3_hex_cage::Hex_sub_82C06738(ctx, base);
}

// Wall / corner of an actor (r3 = the cage object): six-wall numbers for the six-wall tables.
REX_EXTERN(__imp__sub_82C005C0);
REX_EXTERN(__imp__sub_82C00698);
extern "C" REX_FUNC(sub_82C005C0) {
  if (!ufc3_hex_cage::On(16)) return __imp__sub_82C005C0(ctx, base);
  ufc3_hex_cage::Tables(base, ctx.r3.u32);
  ufc3_hex_cage::Hex_sub_82C005C0(ctx, base);
}
extern "C" REX_FUNC(sub_82C00698) {
  if (!ufc3_hex_cage::On(32)) return __imp__sub_82C00698(ctx, base);
  ufc3_hex_cage::Tables(base, ctx.r3.u32);
  ufc3_hex_cage::Hex_sub_82C00698(ctx, base);
}

// 1b-iii: the other cage users (no cage object in r3).
REX_EXTERN(__imp__sub_82BC5C00);
REX_EXTERN(__imp__sub_82D6A148);
REX_EXTERN(__imp__sub_82E47BF8);
REX_EXTERN(__imp__sub_82D52AF8);
extern "C" REX_FUNC(sub_82BC5C00) {
  if (!ufc3_hex_cage::On(64)) return __imp__sub_82BC5C00(ctx, base);
  ufc3_hex_cage::Hex_sub_82BC5C00(ctx, base);
}
extern "C" REX_FUNC(sub_82D6A148) {
  if (!ufc3_hex_cage::On(128)) return __imp__sub_82D6A148(ctx, base);
  ufc3_hex_cage::Hex_sub_82D6A148(ctx, base);
}
extern "C" REX_FUNC(sub_82E47BF8) {
  if (!ufc3_hex_cage::On(256)) return __imp__sub_82E47BF8(ctx, base);
  ufc3_hex_cage::Hex_sub_82E47BF8(ctx, base);
}
extern "C" REX_FUNC(sub_82D52AF8) {
  if (!ufc3_hex_cage::On(512)) return __imp__sub_82D52AF8(ctx, base);
  ufc3_hex_cage::Hex_sub_82D52AF8(ctx, base);
}