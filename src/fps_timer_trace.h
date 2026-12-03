// ufc3 - NR-F1: call counters on the 8 guest functions that add int(ticks) to a frame counter
// (FINDINGS-fps-unlock.md 1d). At ticks under 1.0 that int is 0, so these timers stop. This shows
// whether any of them runs during menus or a fight (--ufc3_fps_timer_trace, logged every 10 s).
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(ufc3_fps_timer_trace, false, "ufc3",
                    "NR-F1 test: count calls to the 8 int(ticks) timers, log every 10 s ([fps-timers])");

#include "fps_trunc_trace.h"
#include "career_hot_trace_calls.h"  // these hooks also bump the career hot-trace counters (chained, claude/career-roster)

namespace ufc3_fps_timers {
constexpr int kCount = 8;
inline std::atomic<uint32_t> g_calls[kCount];
inline const char* const kName[kCount] = {
    "8232C3F8 countdown+1680", "8233AB08 count+72 to 60",   "8233C2D8 count+76 to 3600",
    "8233D950 count+84 to 3600", "82340CF0 count+76 to 7200/3600", "82341710 set+1640",
    "82341A48 count+1640 to 1800", "827A0E80 pad hold"};

inline void Hit(int i) {
  if (REXCVAR_GET(ufc3_fps_timer_trace)) g_calls[i].fetch_add(1, std::memory_order_relaxed);
}

// Called once per frame from the render loop hook.
inline void Tick(uint8_t* base) {
  if (!REXCVAR_GET(ufc3_fps_timer_trace)) return;
  static auto start = std::chrono::steady_clock::now();
  auto now = std::chrono::steady_clock::now();
  if (now - start < std::chrono::seconds(10)) return;
  start = now;
  uint32_t bits;
  std::memcpy(&bits, base + 0x833C80B8 + 0x38, 4);
  bits = _byteswap_ulong(bits);
  float ticks;
  std::memcpy(&ticks, &bits, 4);
  std::string line;
  for (int i = 0; i < kCount; ++i) {
    uint32_t n = g_calls[i].exchange(0, std::memory_order_relaxed);
    if (n) line += fmt::format(" [{}]={}", kName[i], n);
  }
  for (int i = 0; i < ufc3_fps_truncs::kCount; ++i) {
    uint32_t n = ufc3_fps_truncs::g_calls[i].exchange(0, std::memory_order_relaxed);
    if (n) line += fmt::format(" [{:08X}]={}", ufc3_fps_truncs::kAddr[i], n);
  }
  line += fmt::format(" held_max={}", ufc3_fps_truncs::g_held_max.exchange(0, std::memory_order_relaxed));
  line += " flag_on=";
  for (int k = 0; k < 5; ++k)
    line += fmt::format("{}{}", k ? "/" : "", ufc3_fps_truncs::g_flag_on[k].exchange(0, std::memory_order_relaxed));
  REXLOG_INFO("[fps-timers] ticks={:.3f}{}", ticks, line.empty() ? " none called" : line);
}
}  // namespace ufc3_fps_timers

// These functions read the block's ticks (+0x38) only to truncate it (checked: every lfs 56 in
// them is followed by fctidz). With ticks under 1.0 the call sees the frame's carried whole value
// (ufc3_adaptive::g_whole_ticks: 0,1,0,1 at 0.5), then the real value comes back.
namespace ufc3_fps_timers {
inline uint32_t LoadTicksBits(uint8_t* base) {
  uint32_t v;
  std::memcpy(&v, base + 0x833C80B8 + 0x38, 4);
  return v;  // raw (guest order), restored as is
}
inline void StoreTicksBits(uint8_t* base, uint32_t v) { std::memcpy(base + 0x833C80B8 + 0x38, &v, 4); }
inline uint32_t GuestFloatBits(float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  return _byteswap_ulong(v);
}
}  // namespace ufc3_fps_timers

#define UFC3_FPS_TIMER_HOOK(fn, idx, carry)                                            \
  REX_EXTERN(__imp__##fn);                                                             \
  extern "C" REX_FUNC(fn) {                                                            \
    ufc3_fps_timers::Hit(idx);                                                         \
    ufc3_career_hot::HitName(#fn);                                                     \
    const float whole = ufc3_adaptive::g_whole_ticks.load(std::memory_order_relaxed);  \
    if (!(carry) || whole < 0) {                                                       \
      __imp__##fn(ctx, base);                                                          \
      return;                                                                          \
    }                                                                                  \
    const uint32_t saved = ufc3_fps_timers::LoadTicksBits(base);                       \
    ufc3_fps_timers::StoreTicksBits(base, ufc3_fps_timers::GuestFloatBits(whole));     \
    __imp__##fn(ctx, base);                                                            \
    ufc3_fps_timers::StoreTicksBits(base, saved);                                      \
  }

UFC3_FPS_TIMER_HOOK(sub_8232C3F8, 0, true)
UFC3_FPS_TIMER_HOOK(sub_8233AB08, 1, false)
UFC3_FPS_TIMER_HOOK(sub_8233C2D8, 2, false)
UFC3_FPS_TIMER_HOOK(sub_8233D950, 3, false)
UFC3_FPS_TIMER_HOOK(sub_82340CF0, 4, false)
UFC3_FPS_TIMER_HOOK(sub_82341710, 5, false)
UFC3_FPS_TIMER_HOOK(sub_82341A48, 6, false)
UFC3_FPS_TIMER_HOOK(sub_827A0E80, 7, true)
