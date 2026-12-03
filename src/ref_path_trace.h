// Referee path trace (SF-HEX-REFEREE-PATHING, claude/wec-cage). Research only: --ufc3_trace_refpath logs.
// Every 0.25 s (from the referee's per-frame fade, sub_82CBB898 in anim_step_trace.h): the ref's position (+80 / +88),
// distance from the cage centre and angle, the two fighters (ref +29976 / +29980, positions at +80), and the spot
// picks in that window: sub_82CBB230(ref, f1 = min distance, f2 = max distance, r6 = candidate mask, r7 = mode,
// r8 = out spot) builds 9 candidate spots round the fighters, drops each one outside the fence (sub_82C06458, the
// hex copy at venue 60) and returns 1 when one lies in [f1, f2] of the ref (mode 1 = the nearest, written to r8).
#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "hex_cage.h"

REXCVAR_DEFINE_BOOL(ufc3_trace_refpath, false, "ufc3", "Log the referee's position and spot picks ([refpath] lines; debug)");
REXCVAR_DEFINE_BOOL(ufc3_trace_refstate, false, "ufc3", "Log the referee's state fields as they change ([refstate] lines; research)");

namespace ufc3_refpath {
inline float F(uint8_t* base, uint32_t a) {
  uint32_t u = REX_LOAD_U32(a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
struct Window {
  std::chrono::steady_clock::time_point t0{};
  int calls = 0, hits = 0;
  uint32_t last_lr = 0, last_mode = 0;
  float lo = 0, hi = 0;
  float ray[2] = {-1, -1};   // sub_82CBBE08(ref, fighter 0/1): distance to the first hit 2000 units behind him (0 = none)
};
inline Window g_w;

// --ufc3_trace_refstate (PT-VALETUDO-STANDUP research): every frame, each small-int field (-1..64) of the ref's
// state block (+29900..+30700) and the match phase, logged when it changes (a field stops logging after 400 changes,
// so frame counters fall silent and state fields stay), with the two fighters' +27704 and [+28388]+820.
inline void StateTick(uint8_t* base, uint32_t ref) {
  constexpr uint32_t kLo = 29900, kN = 200;
  static uint32_t last_ref = 0;
  static int32_t prev[kN + 1];
  static uint16_t count[kN + 1];
  static const auto t0 = std::chrono::steady_clock::now();
  const uint32_t match = REX_LOAD_U32(0x83574A08);
  int32_t now[kN + 1];
  for (uint32_t i = 0; i < kN; ++i) now[i] = int32_t(REX_LOAD_U32(ref + kLo + 4 * i));
  now[kN] = match >= 0x10000 ? int32_t(REX_LOAD_U32(match + 15632)) : -2;
  if (ref != last_ref) {
    last_ref = ref;
    std::memcpy(prev, now, sizeof prev);
    std::memset(count, 0, sizeof count);
    REXLOG_INFO("[refstate] ref {:08X} match {:08X}", ref, match);
    return;
  }
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  for (uint32_t i = 0; i <= kN; ++i) {
    if (now[i] == prev[i]) continue;
    const bool small_int = prev[i] >= -1 && prev[i] <= 64 && now[i] >= -1 && now[i] <= 64;
    if ((small_int || i == kN) && count[i] < 400) {
      ++count[i];
      const uint32_t a = REX_LOAD_U32(ref + 29976), b = REX_LOAD_U32(ref + 29980);
      auto fs = [&](uint32_t f, int32_t& g, int32_t& m) {
        g = f >= 0x10000 ? int32_t(REX_LOAD_U32(f + 27704)) : -9;
        const uint32_t p = f >= 0x10000 ? REX_LOAD_U32(f + 28388) : 0;
        m = p >= 0x10000 ? int32_t(REX_LOAD_U32(p + 820)) : -9;
      };
      int32_t ag, am, bg, bm;
      fs(a, ag, am);
      fs(b, bg, bm);
      REXLOG_INFO("[refstate] t {:.2f} {} {} -> {} | A {} {} B {} {}", t, i == kN ? "phase" : "+" + std::to_string(kLo + 4 * i),
                  prev[i], now[i], ag, am, bg, bm);
    }
    prev[i] = now[i];
  }
}

inline void Tick(uint8_t* base, uint32_t ref) {
  if (REXCVAR_GET(ufc3_trace_refstate)) StateTick(base, ref);
  if (!REXCVAR_GET(ufc3_trace_refpath)) return;
  Window& w = g_w;
  const auto now = std::chrono::steady_clock::now();
  if (now - w.t0 < std::chrono::milliseconds(250)) return;
  w.t0 = now;
  const uint32_t a = REX_LOAD_U32(ref + 29976), b = REX_LOAD_U32(ref + 29980);
  const float rx = F(base, ref + 80), rz = F(base, ref + 88);
  const float ax = a ? F(base, a + 80) : 0, az = a ? F(base, a + 88) : 0;
  const float bx = b ? F(base, b + 80) : 0, bz = b ? F(base, b + 88) : 0;
  REXLOG_INFO("[refpath] ref ({:.0f},{:.0f}) r {:.0f} ang {:.0f} | A ({:.0f},{:.0f}) B ({:.0f},{:.0f}) | picks {}/{} lr {:08X} "
              "mode {} band {:.0f}-{:.0f} | cage dist {:.0f} / {:.0f} ray {:.0f} {:.0f}",
              rx, rz, std::hypot(rx, rz), std::atan2(rx, rz) * 57.29578f, ax, az, bx, bz, w.hits, w.calls, w.last_lr,
              w.last_mode, w.lo, w.hi, F(base, ref + 30628), F(base, ref + 30632), w.ray[0], w.ray[1]);
  // The ref's two zone brains ([ref +30504] +12 / +16): zone +16, +20, gate +56, +60, +28, +68; fence inside-tests.
  const uint32_t c = REX_LOAD_U32(ref + 30504);
  for (int k = 0; c >= 0x10000 && k < 2; ++k) {
    const uint32_t b = REX_LOAD_U32(c + 12 + 4 * k);
    if (b < 0x10000) continue;
    REXLOG_INFO("[refpath]   brain{} zone {} {} gate {} {} +28 {} +68 {} +72 {:.2f}", k, int32_t(REX_LOAD_U32(b + 16)),
                int32_t(REX_LOAD_U32(b + 20)), REX_LOAD_U32(b + 56), REX_LOAD_U32(b + 60), REX_LOAD_U32(b + 28),
                REX_LOAD_U32(b + 68), F(base, b + 72));
  }
  REXLOG_INFO("[refpath]   fence tests {} outside {}", ufc3_hex_cage::g_in_calls.exchange(0),
              ufc3_hex_cage::g_in_out.exchange(0));  w.calls = w.hits = 0;
}
inline const bool g_hooked = (g_tick = Tick, true);
}  // namespace ufc3_refpath

REX_EXTERN(__imp__sub_82CBB230);
extern "C" REX_FUNC(sub_82CBB230) {
  if (!REXCVAR_GET(ufc3_trace_refpath)) return __imp__sub_82CBB230(ctx, base);
  using namespace ufc3_refpath;
  const uint32_t mode = ctx.r7.u32, lr = uint32_t(ctx.lr);
  const float lo = float(ctx.f1.f64), hi = float(ctx.f2.f64);
  __imp__sub_82CBB230(ctx, base);
  Window& w = g_w;
  ++w.calls;
  if (ctx.r3.u32) ++w.hits;
  w.last_lr = lr, w.last_mode = mode, w.lo = lo, w.hi = hi;
}

REX_EXTERN(__imp__sub_82CBBE08);
extern "C" REX_FUNC(sub_82CBBE08) {
  const uint32_t i = ctx.r4.u32;
  __imp__sub_82CBBE08(ctx, base);
  if (REXCVAR_GET(ufc3_trace_refpath) && i < 2) ufc3_refpath::g_w.ray[i] = float(ctx.f1.f64);
}
