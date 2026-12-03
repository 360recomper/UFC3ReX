// ufc3 - UFC HUD clock for rounds longer than 5:00 (rules mixer round format, src/rules.h).
//
// The UFC-style clock layouts (hud/exh_ppv, exh_ufn, exh_wfa and the era HUDs built on them) draw each digit with a
// layout label "<d>m" / "<d>xs" / "<d>s" and only have 0m-5m, no tens of minutes: a 10:00 round would read "5:ss" or
// "0:ss" (FINDINGS-rules-mixer.md "Round format proofs"). User decision 2026-11-13: copy stock PRIDE instead, whose
// HUD does not show a clock early in its 10-minute round: the UFC clock is HIDDEN while more than 5:00 is left and comes
// back at 5:00 as the normal countdown.
//
// How: after the clock object's own per-frame update (vtable slot 0xA0: sub_82D147B0 for the PPV clock class,
// sub_82D38FC0 for the Fight Night / other clock classes), read its time digits (+0x23C tens of minutes, +0x23D
// minutes, +0x23E / +0x23F seconds, filled by that update) and play the layout's own "timer_close" / "timer_open"
// labels (the strings the game uses, 0x8214576C / 0x8214591C) through the object's play-label method (vtable +0x44,
// called as the game does: r4 -1, r5 name, r7 1, r8 0, f1 0.0).
// The labels alone hide the whole Fight Night clock (venues 51/69/71), but on the PPV clock (MGM and the PPV-based era
// venues 54/55/60/67/70) they only slide the digits under the badge: ppv_clock.mad's badge node (clockbar / clockppv,
// the octagon or a venue's own plate) has position/scale keys only, no label can hide it, and an EMPTY BADGE stayed up
// all round (PT-VALETUDO-CLOCK-VENUES). So while closed we also clear the object's draw bit 0x2000 in its +280 flags
// (the HUD base show sub_82B50450 sets 0x3100; test vtf-8192: badge gone, clock back at 5:00) every frame, and put it
// back on open. 0x1000 is NOT it: clearing that stops the object's update (no timer_open, run vtf-4096). The round-start
// "Trunks" ticker lives in the same widget, so it is hidden with the clock in a long round.
// - more than 5:00 left and not yet closed by us: timer_close + draw bit off;
// - 5:00 or less and closed by us: draw bit back + timer_open;
// - the time jumping up (a new round) resets the state.
// Rounds of 5:00 or less never reach the first case, so stock is untouched. The PRIDE clock class (vtable 0x8214DE18,
// its own "Last N min" display) is left alone. --ufc3_trace_clock logs each open/close.

#pragma once

#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(ufc3_clock_hide_long_rounds, true, "ufc3",
                    "UFC HUD clock: hidden while more than 5:00 of a long round is left (like stock PRIDE)");
REXCVAR_DEFINE_BOOL(ufc3_trace_clock, false, "ufc3", "Log the UFC clock hide/show for long rounds");

namespace ufc3_clock {

constexpr uint32_t kPrideClockVt = 0x8214DE18;
constexpr uint32_t kTimerClose = 0x8214576C;  // "timer_close"
constexpr uint32_t kTimerOpen = 0x8214591C;   // "timer_open"
constexpr uint32_t kFlags = 280;       // u16 HUD object flags
constexpr uint16_t kDrawBit = 0x2000;  // drawn (set by the HUD base show sub_82B50450)

inline uint32_t L32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}

struct ObjState {
  bool closed = false;
  int last = -1;
  bool was_drawn = false;  // the draw bit when we closed it
};

inline uint16_t L16(const uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, base + a, 2);
  return __builtin_bswap16(v);
}
inline void S16(uint8_t* base, uint32_t a, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(base + a, &v, 2);
}
inline std::mutex g_mu;
inline std::unordered_map<uint32_t, ObjState> g_objs;

inline void PlayLabel(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t name) {
  PPCContext saved = ctx;
  ctx.r3.u64 = obj;
  ctx.r4.s64 = -1;
  ctx.r5.u64 = name;
  ctx.r7.u64 = 1;
  ctx.r8.u64 = 0;
  ctx.f1.f64 = 0.0;
  ctx.ctr.u64 = L32(base, L32(base, obj) + 0x44);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  ctx = saved;
}

inline void AfterUpdate(PPCContext& ctx, uint8_t* base, uint32_t obj) {
  if (!obj || !REXCVAR_GET(ufc3_clock_hide_long_rounds)) return;
  if (L32(base, obj) == kPrideClockVt) return;
  const uint8_t* t = base + obj + 0x23C;
  if (t[0] > 9 || t[1] > 9 || t[2] > 5 || t[3] > 9) return;
  int secs = (t[0] * 10 + t[1]) * 60 + t[2] * 10 + t[3];
  std::lock_guard<std::mutex> lock(g_mu);
  ObjState& s = g_objs[obj];
  if (s.last >= 0 && secs > s.last + 5 && s.closed) {  // a new round (the clock jumped up): draw bit back, start over
    if (s.was_drawn) S16(base, obj + kFlags, uint16_t(L16(base, obj + kFlags) | kDrawBit));
    s.closed = false;
  }
  s.last = secs;
  if (secs > 300 && !s.closed) {
    PlayLabel(ctx, base, obj, kTimerClose);
    s.closed = true;
    s.was_drawn = (L16(base, obj + kFlags) & kDrawBit) != 0;
    if (REXCVAR_GET(ufc3_trace_clock))
      REXLOG_INFO("[clock] {:08X}: {}:{:02} left > 5:00, timer_close, hidden (flags {:04X})", obj, secs / 60, secs % 60,
                  L16(base, obj + kFlags));
  } else if (secs <= 300 && s.closed) {
    if (s.was_drawn) S16(base, obj + kFlags, uint16_t(L16(base, obj + kFlags) | kDrawBit));
    PlayLabel(ctx, base, obj, kTimerOpen);
    s.closed = false;
    if (REXCVAR_GET(ufc3_trace_clock))
      REXLOG_INFO("[clock] {:08X}: {}:{:02} left, timer_open, shown (flags {:04X})", obj, secs / 60, secs % 60,
                  L16(base, obj + kFlags));
  }
  if (s.closed) S16(base, obj + kFlags, uint16_t(L16(base, obj + kFlags) & ~kDrawBit));
}

}  // namespace ufc3_clock

REX_EXTERN(__imp__sub_82D147B0);
REX_EXTERN(__imp__sub_82D38FC0);
// Clock per-frame update, PPV clock class (vtable 0x82145638 slot 0xA0).
extern "C" REX_FUNC(sub_82D147B0) {
  uint32_t obj = ctx.r3.u32;
  __imp__sub_82D147B0(ctx, base);
  ufc3_clock::AfterUpdate(ctx, base, obj);
}
// Clock per-frame update, Fight Night / PRIDE / other clock classes (slot 0xA0).
extern "C" REX_FUNC(sub_82D38FC0) {
  uint32_t obj = ctx.r3.u32;
  __imp__sub_82D38FC0(ctx, base);
  ufc3_clock::AfterUpdate(ctx, base, obj);
}
