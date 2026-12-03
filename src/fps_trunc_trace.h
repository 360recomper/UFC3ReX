// ufc3 - NR-F1: call counters on the 17 frame-time truncation candidates not covered by cs60_trace
// (tools/find_frametime_truncs.py). Logged with [fps-timers] every 10 s under ufc3_fps_timer_trace.
// Written out literally (not via a macro) so tools/gen_skip_trace.py sees them as overridden.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>

#include <rex/ppc/func.h>

#include "ref_stall_hide.h"

namespace ufc3_fps_truncs {
constexpr int kCount = 17;
inline std::atomic<uint32_t> g_calls[kCount];
inline std::atomic<uint32_t> g_held_max{0};
inline std::atomic<uint32_t> g_flag_on[5];  // 82BE4080: slot flag (obj+44+4k) went 0 -> 1, per slot, per window  // 82BE4080: highest of its 5 counters (obj+64..+80) per window
inline const uint32_t kAddr[kCount] = {0x82226968, 0x8223BB78, 0x82BAFDE8, 0x82BBBFF0, 0x82BE4080, 0x82C8A288, 0x82C90768, 0x82CB7198, 0x82CBA300, 0x82CC01E8, 0x82A1F428, 0x82DFF810, 0x82E0C038, 0x82E0C7C0, 0x82E0CEB8, 0x82E60DA0, 0x82EFC5A8};
}  // namespace ufc3_fps_truncs

REX_EXTERN(__imp__sub_82226968);
extern "C" REX_FUNC(sub_82226968) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[0].fetch_add(1, std::memory_order_relaxed); __imp__sub_82226968(ctx, base); }
REX_EXTERN(__imp__sub_8223BB78);
extern "C" REX_FUNC(sub_8223BB78) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[1].fetch_add(1, std::memory_order_relaxed); __imp__sub_8223BB78(ctx, base); }
REX_EXTERN(__imp__sub_82BAFDE8);
extern "C" REX_FUNC(sub_82BAFDE8) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[2].fetch_add(1, std::memory_order_relaxed); __imp__sub_82BAFDE8(ctx, base); }
// sub_82BBBFF0: now hooked by anim_step_trace.h (fps fix 11-14); counter slot 3 unused
namespace ufc3_fps_truncs {
inline uint32_t LoadBe(uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return _byteswap_ulong(v);
}
// Flags before the call, to count 0 -> 1 edges after it.
inline void FlagsBefore(uint8_t* base, uint32_t obj, uint32_t out[5]) {
  for (int k = 0; k < 5; ++k) out[k] = obj ? LoadBe(base, obj + 44 + 4 * k) : 0;
}
inline void FlagsAfter(uint8_t* base, uint32_t obj, const uint32_t before[5]) {
  if (!REXCVAR_GET(ufc3_fps_timer_trace) || !obj) return;
  for (int k = 0; k < 5; ++k)
    if (!before[k] && LoadBe(base, obj + 44 + 4 * k)) g_flag_on[k].fetch_add(1, std::memory_order_relaxed);
}
inline void NoteHeld(uint8_t* base, uint32_t obj) {
  if (!REXCVAR_GET(ufc3_fps_timer_trace) || !obj) return;
  for (int k = 0; k < 5; ++k) {
    uint32_t v;
    std::memcpy(&v, base + obj + 64 + 4 * k, 4);
    v = _byteswap_ulong(v);
    if (v < 100000) {
      uint32_t cur = g_held_max.load(std::memory_order_relaxed);
      while (v > cur && !g_held_max.compare_exchange_weak(cur, v)) {}
    }
  }
}
}  // namespace ufc3_fps_truncs

REX_EXTERN(__imp__sub_82BE4080);
// 82BE4080: every read of the block's ticks here is truncated (int(ticks*speed[*C])); at ticks 0.5
// the int is 0 (82BE4080: 5 per-object "held N frames" counters never grow). The call sees the
// frame's carried whole ticks (0,1,0,1 at 0.5), like the 2 timers in fps_timer_trace.h.
extern "C" REX_FUNC(sub_82BE4080) {
  const uint32_t obj = ctx.r3.u32;
  uint32_t flags[5];
  ufc3_fps_truncs::FlagsBefore(base, obj, flags);
  if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[4].fetch_add(1, std::memory_order_relaxed);
  const float whole = ufc3_adaptive::g_whole_ticks.load(std::memory_order_relaxed);
  if (whole < 0) {
    __imp__sub_82BE4080(ctx, base);
    ufc3_fps_truncs::NoteHeld(base, obj);
    ufc3_fps_truncs::FlagsAfter(base, obj, flags);
    return;
  }
  uint8_t* ticks = base + 0x833C80B8 + 0x38;
  uint32_t saved, bits;
  std::memcpy(&saved, ticks, 4);
  std::memcpy(&bits, &whole, 4);
  bits = _byteswap_ulong(bits);
  std::memcpy(ticks, &bits, 4);
  __imp__sub_82BE4080(ctx, base);
  std::memcpy(ticks, &saved, 4);
  ufc3_fps_truncs::NoteHeld(base, obj);
  ufc3_fps_truncs::FlagsAfter(base, obj, flags);
}
REX_EXTERN(__imp__sub_82C8A288);
extern "C" REX_FUNC(sub_82C8A288) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[5].fetch_add(1, std::memory_order_relaxed); __imp__sub_82C8A288(ctx, base); }
// sub_82C90768: now hooked by anim_step_trace.h (fps fix 11-14); counter slot 6 unused
REX_EXTERN(__imp__sub_82CB7198);
extern "C" REX_FUNC(sub_82CB7198) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[7].fetch_add(1, std::memory_order_relaxed); __imp__sub_82CB7198(ctx, base); }
REX_EXTERN(__imp__sub_82CBA300);
// 82CBA300: every read of the block's ticks here is truncated (int(ticks*speed[*C])); at ticks 0.5
// the int is 0 (82BE4080: 5 per-object "held N frames" counters never grow). The call sees the
// frame's carried whole ticks (0,1,0,1 at 0.5), like the 2 timers in fps_timer_trace.h.
extern "C" REX_FUNC(sub_82CBA300) {
  if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[8].fetch_add(1, std::memory_order_relaxed);
  const float whole = ufc3_adaptive::g_whole_ticks.load(std::memory_order_relaxed);
  if (whole < 0) {
    __imp__sub_82CBA300(ctx, base);
    return;
  }
  uint8_t* ticks = base + 0x833C80B8 + 0x38;
  uint32_t saved, bits;
  std::memcpy(&saved, ticks, 4);
  std::memcpy(&bits, &whole, 4);
  bits = _byteswap_ulong(bits);
  std::memcpy(ticks, &bits, 4);
  __imp__sub_82CBA300(ctx, base);
  std::memcpy(ticks, &saved, 4);
}
REX_EXTERN(__imp__sub_82CC01E8);
// ... also the referee's gesture step: vale tudo hides the stall request from it (ref_stall_hide.h)
extern "C" REX_FUNC(sub_82CC01E8) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[9].fetch_add(1, std::memory_order_relaxed); ufc3_rules::CallStallHidden(ctx, base, &__imp__sub_82CC01E8); }
REX_EXTERN(__imp__sub_82A1F428);
extern "C" REX_FUNC(sub_82A1F428) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[10].fetch_add(1, std::memory_order_relaxed); __imp__sub_82A1F428(ctx, base); }
REX_EXTERN(__imp__sub_82DFF810);
extern "C" REX_FUNC(sub_82DFF810) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[11].fetch_add(1, std::memory_order_relaxed); __imp__sub_82DFF810(ctx, base); }
REX_EXTERN(__imp__sub_82E0C038);
extern "C" REX_FUNC(sub_82E0C038) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[12].fetch_add(1, std::memory_order_relaxed); __imp__sub_82E0C038(ctx, base); }
REX_EXTERN(__imp__sub_82E0C7C0);
extern "C" REX_FUNC(sub_82E0C7C0) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[13].fetch_add(1, std::memory_order_relaxed); __imp__sub_82E0C7C0(ctx, base); }
REX_EXTERN(__imp__sub_82E0CEB8);
extern "C" REX_FUNC(sub_82E0CEB8) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[14].fetch_add(1, std::memory_order_relaxed); __imp__sub_82E0CEB8(ctx, base); }
REX_EXTERN(__imp__sub_82E60DA0);
extern "C" REX_FUNC(sub_82E60DA0) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[15].fetch_add(1, std::memory_order_relaxed); __imp__sub_82E60DA0(ctx, base); }
REX_EXTERN(__imp__sub_82EFC5A8);
extern "C" REX_FUNC(sub_82EFC5A8) { if (REXCVAR_GET(ufc3_fps_timer_trace)) ufc3_fps_truncs::g_calls[16].fetch_add(1, std::memory_order_relaxed); __imp__sub_82EFC5A8(ctx, base); }
