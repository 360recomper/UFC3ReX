// ufc3 NR-F1: who passes which per-frame step into the animation steppers the anim probe found
// (select-screen previews and walkouts step a fixed amount per frame). Test only.
// --ufc3_anim_step_trace=true: every 5 s, per function, the (caller, f1) pairs seen and their counts.

#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "walkout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <chrono>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "ref_stall_hide.h"

REXCVAR_DEFINE_BOOL(ufc3_anim_step_trace, false, "ufc3",
                    "Test (NR-F1): log callers and step arguments of the per-frame animation steppers");

REXCVAR_DEFINE_BOOL(ufc3_shot_watch, false, "ufc3",
                    "Test (NR-F1, with ufc3_anim_step_trace): write watch on the cutscene script timer, log who "
                    "resets it at shot changes");
REXCVAR_DEFINE_INT32(ufc3_scene_fix_off, 0, "ufc3",
                     "Test (NR-F1): switch single scene step fixes off: 1 walkout thunk 82E82B18, 2 script "
                     "update 822ABF60, 4 counters 8223B338/82248670/82B549E0, 8 characters 82C7E760, 16 "
                     "ring girl 82BC3428, 32 previews 82B5EEF8, 64 replay position 82C510A0, 128 blood/sweat liquid update 8310CB00, 256 cutscene skip press latch, 512 flag wave clocks 82E88498, 1024 60/rate clock 82E86F40, 2048 clean-hit window 82B989E0 (strike damage), 4096 jiggle bones 82B69338/82B68D58, 8192 cage-entry root offset 8229BAF8, 16384 replay crossfade length 82746B40, 32768 AI timers 82BB52A8 + AI strike-event estimates, 65536 ragdoll stress low-pass 82BEDF60, 131072 cutscene blink rolls 82287110, 262144 referee see-through fade 82CBB898, 524288 AI/referee per-call counters, 1048576 AI action durations 82BB4BF0, 2097152 HUD timers + head look-at blend, 4194304 fight-end wait cap, 8388608 stamina regen 82DBC600, 16777216 CPU pad hold timers 82BC1218, 33554432 pose layer fade 82C9BCF0, 67108864 crowd excitement 82BDDC28, 134217728 anim layer blends 82D7FE78/82C74EB8, 268435456 crowd cross-fade 82D56248, 536870912 camera pull-back slew 82CD61E8");
REXCVAR_DEFINE_INT32(ufc3_scene_fix_off2, 0, "ufc3",
                     "Test (NR-F1): more fix switches (off when set): 1 actor height ramp 8229FE60 (corner stool, cage "
                     "steps), 2 ground struggle gauge drain 82DC1010 (side control), 4 submission struggle stamina 82E341E8 "
                     "(82C73618 factor), 8 held grapple move stamina 82EE56B0, 16 AI action durations 82BBBFF0, 32 pad-script "
                     "sequencer 82C90768");
REXCVAR_DEFINE_BOOL(ufc3_cage_offset_scale, false, "ufc3",
                    "Test (NR-F1): old cage-entry fix (scale actor+1248 by the frame share in 8229BAF8). Off: the offset "
                    "is rebuilt every call (absolute), the real cause was the 8229FE60 height ramp");
REXCVAR_DEFINE_BOOL(ufc3_script_whole_steps, false, "ufc3",
                    "NR-F1: cutscene scripts (822ABF60) step in whole 30 Hz frames carried over real time (camera moves "
                    "30 times a second: judder at 240, run ufc-fps-grab-walk). false = a fractional step every real "
                    "frame; the script's event list (822A6210) fires once per whole frame reached, as at 30");
REXCVAR_DEFINE_BOOL(ufc3_select_step_fix, true, "ufc3",
                    "NR-F1: in high-fps mode, menu previews (character select) step by the real frame "
                    "time instead of one 60 Hz tick per frame");

namespace ufc3_anim_step {

inline std::mutex g_mutex;
inline std::map<std::tuple<uint32_t, uint32_t, int32_t>, uint32_t> g_seen;  // fn, lr, step*1e4 -> calls
inline auto g_last = std::chrono::steady_clock::now();

// One host stack per function the first few times it sees a step of exactly 1.0 (symbolize the
// ufc3.exe+offsets with tools/nr_symbolize.py: the whole guest call chain in one run).
inline void StackOnce(uint32_t fn, double step) {
  static std::mutex m;
  static std::map<uint64_t, int> shown;
  if (step != 1.0 && !(fn == 0x8223B338 && step == 0.5)) return;
  void* frames[48];
  const USHORT n = RtlCaptureStackBackTrace(0, 48, frames, nullptr);
  {
    // Separately in and out of full-rate cutscenes, so menu stacks don't use up the cutscene ones; the 0.5 steps
    // (replays) once per distinct call chain.
    std::lock_guard lock(m);
    uint64_t key = fn | (uint64_t(ufc3_adaptive::g_cutscene_full.load()) << 32);
    if (step == 0.5)
      for (USHORT i = 3; i < n && i < 9; ++i) key = key * 1000003u ^ uint64_t(frames[i]);
    if (shown[key]++ >= (step == 0.5 ? 1 : 2)) return;
  }
  const uint64_t exe = uint64_t(GetModuleHandleW(nullptr));
  std::string line = fmt::format("[animstack] {:08X}:", fn);
  for (USHORT i = 0; i < n; ++i) {
    const uint64_t a = uint64_t(frames[i]);
    if (a >= exe && a < exe + 0x10000000) line += fmt::format(" ufc3.exe+0x{:X}", a - exe);
  }
  REXLOG_INFO("{}", line);
}

// NR-F1: the step for a caller's fixed 1.0 ("one frame of the scene's own rate") in high-fps mode:
// real ticks in 60/50 Hz scenes, ticks / 2 in a cutscene kept at the full rate (its 1.0 meant a 30 fps
// frame); < 0 = leave the 1.0 alone (60 fps, the fix off, or a 30 fps scene).
inline double FixedFrameStep(uint8_t* base, int fix_bit) {
  if (REXCVAR_GET(ufc3_scene_fix_off) & fix_bit) return -1;
  if (REXCVAR_GET(ufc3_high_fps_hz) <= 60 || !REXCVAR_GET(ufc3_select_step_fix)) return -1;
  const uint32_t rate = ufc3_adaptive::Load32(base, ufc3_adaptive::kRate);
  const float ticks = ufc3_adaptive::LoadF32(base, ufc3_adaptive::kTicks);
  if (!(ticks > 0.0f && ticks < 1.0f)) return -1;
  if (ufc3_adaptive::g_cutscene_full.load(std::memory_order_relaxed) &&
      (rate > 60 || !REXCVAR_GET(ufc3_cutscene_rate_field)))
    return ticks * 0.5;
  if (rate == 60 || rate == 50) return ticks;
  return -1;
}

// Test: the replay object's position (+28, previous +24; game(+18952)->+15912) - who advances it. Armed at the first
// replay 0.5 step, reported 3 s later (writer RIPs, symbolize with tools/nr_symbolize.py).
inline void ReplayWatch(uint8_t* base, uint32_t fn, double step) {
  static int phase = 0;
  static std::chrono::steady_clock::time_point armed;
  if (phase == 0 && fn == 0x8223B338 && step == 0.5) {
    const uint32_t game = REX_LOAD_U32(0x83570000 + 18952);
    const uint32_t rep = game ? REX_LOAD_U32(game + 15912) : 0;
    if (!rep) return;
    phase = 1;
    armed = std::chrono::steady_clock::now();
    if (!ufc3_anim_probe::g_veh) ufc3_anim_probe::g_veh = AddVectoredExceptionHandler(1, ufc3_anim_probe::Handler);
    const uint64_t host[2] = {uint64_t(base) + rep + 28, uint64_t(base) + rep + 24};
    ufc3_anim_probe::g_watch_va[0] = rep + 28;
    ufc3_anim_probe::g_watch_va[1] = rep + 24;
    ufc3_anim_probe::SetWatchpoints(host, 2);
    REXLOG_INFO("[replaywatch] replay object {:08X} pos {:08X}", rep, REX_LOAD_U32(rep + 28));
  } else if (phase == 1 && std::chrono::steady_clock::now() - armed > std::chrono::seconds(3)) {
    phase = 2;
    ufc3_anim_probe::ReportWriters();
  }
}

inline void Note(uint32_t fn, uint32_t lr, double step) {
  if (!REXCVAR_GET(ufc3_anim_step_trace)) return;
  StackOnce(fn, step);
  std::lock_guard lock(g_mutex);
  ++g_seen[{fn, lr, int32_t(std::lround(step * 1e4))}];
  const auto now = std::chrono::steady_clock::now();
  if (now - g_last < std::chrono::seconds(5)) return;
  g_last = now;
  std::string line;
  uint32_t cur = 0;
  for (auto& [key, n] : g_seen) {
    auto [f, l, s] = key;
    if (f != cur) {
      if (!line.empty()) REXLOG_INFO("{}", line);
      line = fmt::format("[animstep] {:08X}:", f);
      cur = f;
    }
    line += fmt::format(" {:08X}/{:.4f}x{}", l, s / 1e4, n);
  }
  if (!line.empty()) REXLOG_INFO("{}", line);
  g_seen.clear();
}

// Take start (sub_822AA9B0 below): venues.h logs which take plays (WEC-SF-INCAGE-WARMUP).
inline void (*g_take_start_hook)(uint8_t* base, uint32_t player, uint32_t take) = nullptr;

}  // namespace ufc3_anim_step

// select previews: anim->advance(f1) per fighter slot
REX_EXTERN(__imp__sub_82B5E450);
extern "C" REX_FUNC(sub_82B5E450) {
  ufc3_anim_step::Note(0x82B5E450, uint32_t(ctx.lr), ctx.f1.f64);
  __imp__sub_82B5E450(ctx, base);
}

// walkout: x += n * f1 (2.0 per frame with the walkout at full rate)
REX_EXTERN(__imp__sub_82B2D500);
extern "C" REX_FUNC(sub_82B2D500) {
  ufc3_anim_step::Note(0x82B2D500, uint32_t(ctx.lr), ctx.f1.f64);
  __imp__sub_82B2D500(ctx, base);
}

// +464 += |f1| + |+472|
REX_EXTERN(__imp__sub_8223B338);
extern "C" REX_FUNC(sub_8223B338) {
  ufc3_anim_step::Note(0x8223B338, uint32_t(ctx.lr), ctx.f1.f64);
  if (REXCVAR_GET(ufc3_anim_step_trace)) ufc3_anim_step::ReplayWatch(base, 0x8223B338, ctx.f1.f64);
  // NR-F1 fix: menus (select, via 8223E380) and cutscene scripts pass a fixed 1.0 frame; the fight passes ticks.
  if (ctx.f1.f64 == 1.0)
    if (const double step = ufc3_anim_step::FixedFrameStep(base, 4); step > 0) ctx.f1.f64 = step;
  __imp__sub_8223B338(ctx, base);
}

// passes f1 to 822485C8 (1.0 counters)
REX_EXTERN(__imp__sub_82248670);
extern "C" REX_FUNC(sub_82248670) {
  ufc3_anim_step::Note(0x82248670, uint32_t(ctx.lr), ctx.f1.f64);
  // NR-F1 fix: menus (select, via 8223E380) and cutscene scripts pass a fixed 1.0 frame; the fight passes ticks.
  if (ctx.f1.f64 == 1.0)
    if (const double step = ufc3_anim_step::FixedFrameStep(base, 4); step > 0) ctx.f1.f64 = step;
  __imp__sub_82248670(ctx, base);
}

// +56 += f1
REX_EXTERN(__imp__sub_82B549E0);
extern "C" REX_FUNC(sub_82B549E0) {
  ufc3_anim_step::Note(0x82B549E0, uint32_t(ctx.lr), ctx.f1.f64);
  // NR-F1 fix: menus (select, via 8223E380) and cutscene scripts pass a fixed 1.0 frame; the fight passes ticks.
  if (ctx.f1.f64 == 1.0)
    if (const double step = ufc3_anim_step::FixedFrameStep(base, 4); step > 0) ctx.f1.f64 = step;
  __imp__sub_82B549E0(ctx, base);
}

// select path: the step the scene update gets from the mode-speed table (states 800-899); logged as returned
REX_EXTERN(__imp__sub_82C529F8);
extern "C" REX_FUNC(sub_82C529F8) {
  const uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_82C529F8(ctx, base);
  ufc3_anim_step::Note(0x82C529F8, lr, ctx.f1.f64);
}

// scene update (previews, 3 slots): f1 = step, 0 = use ticks x speed.
// NR-F1 fix: the character select (and other menu previews) call it from 0x8290B468 with a fixed 1.0,
// one 60 Hz tick per drawn frame, so above 60 fps the previews ran fast (user, 120 fps feel test). In
// high-fps mode that 1.0 becomes the real frame's ticks (0.25 at 240; at 60 it stays 1.0).
REX_EXTERN(__imp__sub_82B5EEF8);
extern "C" REX_FUNC(sub_82B5EEF8) {
  ufc3_anim_step::Note(0x82B5EEF8, uint32_t(ctx.lr), ctx.f1.f64);
  if (uint32_t(ctx.lr) == 0x8290B468 && ctx.f1.f64 == 1.0 && REXCVAR_GET(ufc3_high_fps_hz) > 60 &&
      REXCVAR_GET(ufc3_select_step_fix) && !(REXCVAR_GET(ufc3_scene_fix_off) & 32)) {
    const uint32_t rate = ufc3_adaptive::Load32(base, ufc3_adaptive::kRate);
    const float ticks = ufc3_adaptive::LoadF32(base, ufc3_adaptive::kTicks);
    if ((rate == 60 || rate == 50) && ticks > 0.0f && ticks < 1.0f)
      ctx.f1.f64 = ticks;
  }
  __imp__sub_82B5EEF8(ctx, base);
}

namespace ufc3_vt { inline void FixedRowIcons(uint8_t*, uint32_t); }

// walkout chain: passes f1 down to 82B2FCF0 -> 82B2D500
REX_EXTERN(__imp__sub_82B31128);
extern "C" REX_FUNC(sub_82B31128) {
  ufc3_anim_step::Note(0x82B31128, uint32_t(ctx.lr), ctx.f1.f64);
  const uint32_t layout = ctx.r3.u32;
  __imp__sub_82B31128(ctx, base);
  ufc3_vt::FixedRowIcons(base, layout);
}

// walkout chain one level up (reached by a virtual call): who passes the fixed 1.0
REX_EXTERN(__imp__sub_82C7DE98);
extern "C" REX_FUNC(sub_82C7DE98) {
  ufc3_anim_step::Note(0x82C7DE98, uint32_t(ctx.lr), ctx.f1.f64);
  __imp__sub_82C7DE98(ctx, base);
}

// NR-F1 fix: scene characters' update (ring girl on the select screen, walkout/intro characters). Callers in
// menus and cutscenes pass a fixed 1.0 = one frame of the scene's own rate (60 in menus, 30 in cutscenes:
// trace ufc-fps-scenes-b-base30, 1.0 per 30 fps frame next to 2.0-tick steps). Others pass ticks x speed and
// are left alone. In high-fps mode the 1.0 becomes the real frame's share: ticks at 60 Hz scenes, ticks / 2
// in a cutscene kept at the full rate.
REX_EXTERN(__imp__sub_82C7E760);
extern "C" REX_FUNC(sub_82C7E760) {
  ufc3_anim_step::Note(0x82C7E760, uint32_t(ctx.lr), ctx.f1.f64);
  if (ctx.f1.f64 == 1.0)
    if (const double step = ufc3_anim_step::FixedFrameStep(base, 8); step > 0) ctx.f1.f64 = step;
  __imp__sub_82C7E760(ctx, base);
}

// select-screen counters still stepping 1.0 (writers seen by the anim probe)
REX_EXTERN(__imp__sub_82BC3428);
// NR-F1 fix: the select screen's update (sub_8290D870) calls it with a fixed 1.0 per frame.
extern "C" REX_FUNC(sub_82BC3428) {
  ufc3_anim_step::Note(0x82BC3428, uint32_t(ctx.lr), ctx.f1.f64);
  if (ctx.f1.f64 == 1.0)
    if (const double step = ufc3_anim_step::FixedFrameStep(base, 16); step > 0) ctx.f1.f64 = step;
  __imp__sub_82BC3428(ctx, base);
}

// NR-F1 fix: walkout/intro characters. sub_82E82B18 is a thunk: copies +48 to [+4]+44, then tail-calls the
// object's vtable slot 15 with f1 = 1.0 (one 30 fps frame in a cutscene). Same code here with the step
// scaled in high-fps mode.
extern "C" REX_FUNC(sub_82E82B18) {
  ufc3_anim_step::Note(0x82E82B18, uint32_t(ctx.lr), 1.0);
  const uint32_t self = ctx.r3.u32;
  const uint32_t owner = REX_LOAD_U32(self + 4);
  REX_STORE_U32(owner + 44, REX_LOAD_U32(self + 48));
  ctx.r3.u64 = owner;
  const uint32_t target = REX_LOAD_U32(REX_LOAD_U32(owner + 0) + 60);
  const double step = ufc3_anim_step::FixedFrameStep(base, 1);
  ctx.f1.f64 = step > 0 ? step : 1.0;
  ctx.ctr.u64 = target;
  REX_CALL_INDIRECT_FUNC(target);
}


// NR-F1 fix: blood/sweat liquid flows. sub_82B570A8 updates each liquid with a fixed dt 1 per drawn frame
// (FINDINGS-liquid: entry time in frames, events on whole frames: holds at 90, stops, waits), so above 60 fps the flows
// ran 2.4-4x fast (coverage probes: writer 8310CA00, values counting 1.0 per frame). In high-fps mode the real frame's
// share is carried per liquid and the update runs in whole 1.0 steps, as at 60 (in a full-rate cutscene: 30 per second,
// as on the console).
REX_EXTERN(__imp__sub_8310CB00);
extern "C" REX_FUNC(sub_8310CB00) {
  if (ctx.f1.f64 == 1.0) {
    if (const double share = ufc3_anim_step::FixedFrameStep(base, 128); share > 0) {
      static std::map<uint32_t, double> carry;
      double& acc = carry[ctx.r3.u32];
      acc += share;
      const int whole = int(std::floor(acc));
      acc -= whole;
      const uint64_t r3 = ctx.r3.u64;
      for (int i = 0; i < whole && i < 4; ++i) {
        ctx.r3.u64 = r3;
        ctx.f1.f64 = 1.0;
        __imp__sub_8310CB00(ctx, base);
      }
      return;
    }
  }
  __imp__sub_8310CB00(ctx, base);
}

// Test (ufc3_shot_watch): results of the checks a shot end goes through (822ABF60 region 822AC1FC..822AC544), logged
// when they change per (function, r4): what a stuck shot waits on.
namespace ufc3_shotcheck {
inline void Log(uint8_t* base, uint32_t fn, uint32_t self, uint32_t r4, uint32_t ret) {
  static std::mutex m;
  static std::map<std::pair<uint32_t, uint32_t>, uint32_t> last;
  static int n = 0;
  std::lock_guard lock(m);
  auto key = std::make_pair(fn, r4);
  auto it = last.find(key);
  if (it != last.end() && it->second == ret) return;
  last[key] = ret;
  if (n++ > 500) return;
  REXLOG_INFO("[shotcheck] {:08X}({:08X}, r4 {}) -> {}", fn, self, int32_t(r4), int32_t(ret));
}
}  // namespace ufc3_shotcheck
REX_EXTERN(__imp__sub_822A2FC8);
extern "C" REX_FUNC(sub_822A2FC8) {
  const uint32_t self = ctx.r3.u32, r4 = ctx.r4.u32;
  __imp__sub_822A2FC8(ctx, base);
  if (REXCVAR_GET(ufc3_shot_watch)) ufc3_shotcheck::Log(base, 0x822A2FC8, self, r4, ctx.r3.u32);
}
REX_EXTERN(__imp__sub_822A66F8);
extern "C" REX_FUNC(sub_822A66F8) {
  const uint32_t self = ctx.r3.u32, r4 = ctx.r4.u32;
  __imp__sub_822A66F8(ctx, base);
  if (REXCVAR_GET(ufc3_shot_watch)) ufc3_shotcheck::Log(base, 0x822A66F8, self, r4, ctx.r3.u32);
}
REX_EXTERN(__imp__sub_822A5070);
extern "C" REX_FUNC(sub_822A5070) {
  const uint32_t self = ctx.r3.u32, r4 = ctx.r4.u32;
  __imp__sub_822A5070(ctx, base);
  if (REXCVAR_GET(ufc3_shot_watch)) ufc3_shotcheck::Log(base, 0x822A5070, self, r4, ctx.r3.u32);
}
REX_EXTERN(__imp__sub_822A6610);
extern "C" REX_FUNC(sub_822A6610) {
  const uint32_t self = ctx.r3.u32, r4 = ctx.r4.u32;
  __imp__sub_822A6610(ctx, base);
  if (REXCVAR_GET(ufc3_shot_watch)) ufc3_shotcheck::Log(base, 0x822A6610, self, r4, ctx.r3.u32);
}
REX_EXTERN(__imp__sub_822A41A0);
extern "C" REX_FUNC(sub_822A41A0) {
  const uint32_t self = ctx.r3.u32, r4 = ctx.r4.u32;
  __imp__sub_822A41A0(ctx, base);
  if (REXCVAR_GET(ufc3_shot_watch)) ufc3_shotcheck::Log(base, 0x822A41A0, self, r4, ctx.r3.u32);
}
// NR-F1 fix: cutscene skip check (A/START "skip" input events, sub_827D77F0, live one real frame). The cutscene
// script update runs in whole 30 Hz steps at high fps (822ABF60 below), so a press on a frame between two steps was
// never seen: PRIDE opening shots sat to their 9000-frame timeout (runs ufc-fps-chk2-60/-240), walkout skips came late.
// On a skipped frame the update asks this check itself (only for objects whose last real update asked it); a press
// is kept here and handed to the real update, which then runs on that frame.
namespace ufc3_skiplatch {
inline std::map<uint32_t, bool> g_pending;   // script object -> a skip press waits for its update
inline std::map<uint32_t, bool> g_asks;      // script object -> its last real update called the skip check
inline uint32_t g_in_update = 0;             // script object whose real update is running
}  // namespace ufc3_skiplatch

REX_EXTERN(__imp__sub_822A4900);
// Event 2001 normally advances after the first ~175 frames. The player's
// skip exits via the native transition and does not require this event.
static inline void GpCameraAdvance(PPCContext& ctx, uint8_t* base, uint32_t self) {
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  using namespace bd::gpu::walkout;
  // Give the player priority even while event 2001 is being held.
  if (takeGpSkip(self)) {
    REXLOG_INFO("[GP38] ceremony skip at {:.2f} shot={} cue={}",roll.elapsed,shot.index,REX_LOAD_U32(self+6884));
    __imp__sub_822A4900(ctx,base);
    ctx.r3.u64=1;
    return;
  }
  if (roll.script && roll.script==self && shot.index==1 && shot.script==self && !roll.skip) {
    // The Event intro can reach cue 2001 in under four seconds.
    // Explicit player skips above still take precedence over the movie.
    const auto modeObject=REX_LOAD_U32(0x83574A00);
    const bool eventOpening=modeObject && base[modeObject+12]==11;
    const bool automatic=REX_LOAD_U32(self+6884)==2001 && (eventOpening || roll.elapsed>=4.0);
    __imp__sub_822A4900(ctx,base);
    // Some Event openers never report the end of movie 2001. Complete
    // only the original first shot once the entire presentation has run.
    if(eventOpening && !roll.movie && roll.elapsed>=roll.duration() &&
       shot.match==roll.match && shot.tick>=roll.tick &&
       Clock::now()-roll.stamp<std::chrono::milliseconds(150)) {
      REXLOG_INFO("[Event opening] release at {:.2f} cue={} tick={}",roll.elapsed,REX_LOAD_U32(self+6884),shot.tick);
      roll.skip=true;
      ctx.r3.u64=1;
      return;
    }
    if (ctx.r3.u32 && !automatic) {
      roll.skip=true;
      REXLOG_INFO("[GP14] native advance at {:.2f} script={} remaining={:08X}",roll.elapsed,REX_LOAD_U32(self+6884),REX_LOAD_U32(self+796));
    } else if (automatic && ctx.r3.u32 && roll.eligible(self,shot)) {
      if(!roll.movie)REXLOG_INFO("[GP14] hold automatic movie cue at {:.2f}",roll.elapsed);
      roll.movie=true;
      ctx.r3.u64=0;
    } else if (roll.movie && !roll.eligible(self,shot)) {
      roll.movie=false;
      ctx.r3.u64=1;
      REXLOG_INFO("[GP14] release movie cue at {:.2f}",roll.elapsed);
    }
    return;
  }
#endif
  __imp__sub_822A4900(ctx,base);
}
// PRIDE opening on a machine slower than real time. Shot 2001 ends on a marker in the opening sound, 13 s after shot 2000
// starts (sub_827D71A0 lists Wwise markers for one frame, sub_822A4900 asks for two of them). When shot 2000 still ran
// then, the marker ended shot 2000 instead and shot 2001 never ended (up to its 9000-frame limit). A marker during shot
// 2000 is now kept for shot 2001, which then ends at its usual length (209 frames at full speed).
namespace ufc3_opening {
constexpr uint32_t kList = 0x833DFEA8, kSlots = 8, kSlot = 72, kNames[] = {0x820F2054, 0x820F2048};
constexpr uint32_t kFlag = 0x833DFEA0, kEnded = 0x3BD56385;   // the check's other source, cleared when read
inline uint32_t g_early = 0;                                  // script object whose marker came during shot 2000
inline bool Same(uint8_t* base, uint32_t a, uint32_t b) {
  for (int i = 0; i < 63; ++i) {
    const uint8_t x = REX_LOAD_U8(a + i), y = REX_LOAD_U8(b + i);
    if (x != y) return false;
    if (!x) return i > 0;
  }
  return true;
}
inline void Advance(PPCContext& ctx, uint8_t* base, uint32_t self) {
  const uint32_t shot = REX_LOAD_U32(self + 6884);
  if (shot == 2000) {
    for (uint32_t slot = kList; slot < kList + kSlots * kSlot; slot += kSlot)
      if (REX_LOAD_U32(slot) && (Same(base, slot + 8, kNames[0]) || Same(base, slot + 8, kNames[1]))) {
        REX_STORE_U32(slot, 0);
        if (g_early != self) REXLOG_INFO("[opening] the sound is ahead of the picture: its cue is kept for the next shot");
        g_early = self;
      }
  } else if (g_early == self) {
    const uint32_t raw = REX_LOAD_U32(self + 1972);
    float timer;
    std::memcpy(&timer, &raw, 4);
    if (shot != 2001) g_early = 0;
    else if (timer >= 208.0f) g_early = 0, REX_STORE_U32(kFlag, kEnded);
  }
  GpCameraAdvance(ctx,base,self);
}
}  // namespace ufc3_opening
extern "C" REX_FUNC(sub_822A4900) {
  const uint32_t self = ctx.r3.u32, r4 = ctx.r4.u32;
  if (ufc3_skiplatch::g_in_update == self) ufc3_skiplatch::g_asks[self] = true;
  if (auto it = ufc3_skiplatch::g_pending.find(self); it != ufc3_skiplatch::g_pending.end() && it->second &&
                                                      ufc3_skiplatch::g_in_update == self) {
    it->second = false;
    ctx.r3.u64 = 1;
    if (REXCVAR_GET(ufc3_shot_watch)) REXLOG_INFO("[skiplatch] obj {:08X}: latched skip press handed over", self);
    return;
  }
  ufc3_opening::Advance(ctx, base, self);
  if (REXCVAR_GET(ufc3_shot_watch)) ufc3_shotcheck::Log(base, 0x822A4900, self, r4, ctx.r3.u32);
}

// NR-F1 fix (fractional script steps): the script's event list fires the events whose frame equals int(timer +1972),
// with no "already fired" mark: at 30 fps each whole frame is seen once, with fractional steps several times. Here
// it runs once per whole frame reached per script object (at 60 fps and with whole steps nothing changes).
REX_EXTERN(__imp__sub_822A6210);
extern "C" REX_FUNC(sub_822A6210) {
  if (REXCVAR_GET(ufc3_high_fps_hz) > 60 && !REXCVAR_GET(ufc3_script_whole_steps) &&
      ufc3_adaptive::g_cutscene_full.load(std::memory_order_relaxed) && !(REXCVAR_GET(ufc3_scene_fix_off) & 2)) {
    static std::map<uint32_t, int32_t> last;
    const uint32_t self = ctx.r3.u32;
    const uint32_t tr = REX_LOAD_U32(self + 1972);
    float tf;
    std::memcpy(&tf, &tr, 4);
    const int32_t frame = int32_t(tf);
    auto it = last.find(self);
    if (it != last.end() && it->second == frame) return;
    last[self] = frame;
  }
  __imp__sub_822A6210(ctx, base);
}

// NR-F1 fix: replays (KO replay, results-screen replay). The replay position (+28, previous +24) advances by
// speed (+20) x a constant on every drawn frame (run ufc-fps-rep-watch: writer sub_82C510A0 once per frame), so above
// 60 fps replays ran 2.4-4x fast and everything stepped by the position change (82C53AF0) with them. In high-fps
// mode the speed is scaled by the real frame's share for the call (ticks at 60 Hz, ticks / 2 in a full-rate
// cutscene) and put back after; replay positions are fractional already (slow motion).
REX_EXTERN(__imp__sub_82C510A0);
REXCVAR_DEFINE_BOOL(ufc3_replay_log, false, "ufc3",
                    "Test (NR-F1): log the replay position object (82C510A0) whenever its speed or range changes, "
                    "and its position every 0.5 s");
extern "C" REX_FUNC(sub_82C510A0) {
  const uint32_t self = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 64);
  if (REXCVAR_GET(ufc3_replay_log) && self) {
    static std::map<uint32_t, std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> last;
    static auto last_t = std::chrono::steady_clock::now();
    const uint32_t clip = REX_LOAD_U32(self + 8);
    const uint32_t sp = REX_LOAD_U32(self + 20);
    const auto key = std::make_tuple(sp, clip ? REX_LOAD_U32(clip + 28) : 0, clip ? REX_LOAD_U32(clip + 32) : 0,
                                     clip ? REX_LOAD_U32(clip + 36) : 0);
    const auto now = std::chrono::steady_clock::now();
    if (last[self] != key || now - last_t > std::chrono::milliseconds(500)) {
      last[self] = key;
      last_t = now;
      float spf, pos;
      std::memcpy(&spf, &sp, 4);
      const uint32_t pw = REX_LOAD_U32(self + 28);
      std::memcpy(&pos, &pw, 4);
      REXLOG_INFO("[replaylog] obj {:08X} speed {:.3f} pos {:.2f} clip {:08X} +28 {} +32 {} +36 {} share {:.3f}", self,
                  spf, pos, clip, int32_t(std::get<1>(key)), int32_t(std::get<2>(key)), int32_t(std::get<3>(key)),
                  share);
    }
  }
  if (share <= 0 || !self) {
    __imp__sub_82C510A0(ctx, base);
    return;
  }
  const uint32_t raw = REX_LOAD_U32(self + 20);
  float speed;
  std::memcpy(&speed, &raw, 4);
  const float scaled = float(speed * share);
  uint32_t bits;
  std::memcpy(&bits, &scaled, 4);
  REX_STORE_U32(self + 20, bits);
  __imp__sub_82C510A0(ctx, base);
  if (REX_LOAD_U32(self + 20) == bits) REX_STORE_U32(self + 20, raw);
}

// NR-F1 fix: flag/cloth wave clocks (20 objects in the arena, tale of the tape flags; user: "flags animate way too fast").
// sub_82E88498 ends with obj+976 += obj+980 on every drawn frame (anim probe ufc-fps-probe-tott: +0.0145..0.0183 per
// frame, the same with frame-step jitter), so above 60 fps they ran 2.4-4x fast. In high-fps mode the rate is scaled
// by the real frame's share for the call (ticks at 60 Hz, ticks / 2 in a full-rate cutscene) and put back after.
REX_EXTERN(__imp__sub_82E88498);
extern "C" REX_FUNC(sub_82E88498) {
  const uint32_t self = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 512);
  if (share <= 0 || !self) {
    __imp__sub_82E88498(ctx, base);
    return;
  }
  const uint32_t raw = REX_LOAD_U32(self + 980);
  float rate;
  std::memcpy(&rate, &raw, 4);
  const float scaled = float(rate * share);
  uint32_t bits;
  std::memcpy(&bits, &scaled, 4);
  REX_STORE_U32(self + 980, bits);
  __imp__sub_82E88498(ctx, base);
  if (REX_LOAD_U32(self + 980) == bits) REX_STORE_U32(self + 980, raw);
}

// NR-F1 fix: a "60 Hz units" clock that ends with obj+36 += 60 / rate (rate = the block's frame-rate field) on every
// drawn frame (sub_82E86F40; tale of the tape probe ufc-fps-probe-tott3: +2 per frame with rate 30 = 8x fast at 240,
// likely the flags' animation). In high-fps mode only the real frame's share of that step is kept (ticks in 60 Hz
// scenes, ticks / 2 in a full-rate cutscene: the fraction of one rate-frame this drawn frame is).
REX_EXTERN(__imp__sub_82E86F40);
extern "C" REX_FUNC(sub_82E86F40) {
  const uint32_t self = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 1024);
  __imp__sub_82E86F40(ctx, base);
  if (share <= 0 || !self) return;
  const uint32_t rate = ufc3_adaptive::Load32(base, ufc3_adaptive::kRate);
  if (rate == 0 || rate > 240) return;
  const float inc = float(60.0 / double(rate));
  const uint32_t raw = REX_LOAD_U32(self + 36);
  float v;
  std::memcpy(&v, &raw, 4);
  v = float(v - inc * (1.0 - share));
  uint32_t bits;
  std::memcpy(&bits, &v, 4);
  REX_STORE_U32(self + 36, bits);
}

// NR-F1 fix: strike damage at high fps (user: rocked "never" at 240). The clean-hit check sub_82D8A398 sets the strike
// record's window (fighter+12228 +10) = trunc((speed * W + 0.09) * 10) * 0.1, with speed = sub_82B989E0(fighter, 0) at
// 0x82D8AA5C: the fighter's PER-FRAME animation step (rate fields x ticks). At 60 ticks = 1; at 240 the window shrank
// 4x while the contact offset x stayed the same, so most hits failed and sub_82C74760 cut damage to base/(1+1.5x)
// (logs ufc-fps-hit2/3: move 507D 12 at 60, 3-4 at 240). For that call only, the step is returned without ticks
// (as at 60); the override returns (no ticks) and the other 15 callers are unchanged.
REX_EXTERN(__imp__sub_82B989E0);
extern "C" REX_FUNC(sub_82B989E0) {
  const uint32_t lr = uint32_t(ctx.lr), f = ctx.r3.u32;
  __imp__sub_82B989E0(ctx, base);
  // 0x82D8AA60 clean-hit window (bit 2048); the AI's "frames until the opponent's strike event" estimates divide an
  // event frame by the step and compare with 60 Hz constants (82BAD640, 82BAD778, 82BB2360 -> 82BBDE28; bit 32768).
  const bool hit = lr == 0x82D8AA60 && !(REXCVAR_GET(ufc3_scene_fix_off) & 2048);
  const bool ai = (lr == 0x82BAD700 || lr == 0x82BAD894 || lr == 0x82BB2914) &&
                  !(REXCVAR_GET(ufc3_scene_fix_off) & 32768);
  if (!(hit || ai) || REXCVAR_GET(ufc3_high_fps_hz) <= 60) return;
  const float ticks = ufc3_adaptive::LoadF32(base, ufc3_adaptive::kTicks);
  if (!(ticks > 0.0f) || ticks == 1.0f) return;
  auto F = [&](uint32_t a) {
    const uint32_t w = REX_LOAD_U32(a);
    float v;
    std::memcpy(&v, &w, 4);
    return v;
  };
  // the main path's product, in the game's float order, without the ticks factor
  float p = float(F(f + 26840) * 1.0f);
  const float g = F(uint32_t(-2093744128 + -24508));
  float with = float(float(F(f + 26840) * ticks) * g);
  p = float(p * g);
  for (uint32_t o = 26844; o <= 26884; o += 4) {
    with = float(F(f + o) * with);
    p = float(F(f + o) * p);
  }
  const float got = float(ctx.f1.f64);
  if (std::fabs(got - with) <= std::fabs(with) * 1e-5f + 1e-12f) ctx.f1.f64 = double(p);
}

// NR-F1 fix: jiggle/shake bones (damped wobble after impacts + spring step). sub_82B69338(mgr, f1) updates each bone
// with sub_82B68D58(bone, f1); in fights its caller sub_82CA0978 passes a fixed 1.0 per drawn frame (probe: +600
// countdown -1 and +596 phase +2pi/30 per drawn frame = 4x fast at 240). The 1.0 becomes the real frame's share, and
// the wobble phase, which steps 2pi/period per call ignoring f1 (ufc3_recomp.19.cpp loc_82B68E8C), is pre-scaled by
// f1. Static trace by a Fable agent (FINDINGS 2q).
REX_EXTERN(__imp__sub_82B69338);
extern "C" REX_FUNC(sub_82B69338) {
  if (ctx.f1.f64 == 1.0)
    if (const double step = ufc3_anim_step::FixedFrameStep(base, 4096); step > 0) ctx.f1.f64 = step;
  __imp__sub_82B69338(ctx, base);
}
REX_EXTERN(__imp__sub_82B68D58);
extern "C" REX_FUNC(sub_82B68D58) {
  const uint32_t self = ctx.r3.u32;
  const double f1 = ctx.f1.f64;
  if (self && f1 > 0.0 && f1 != 1.0 && REXCVAR_GET(ufc3_high_fps_hz) > 60 &&
      !(REXCVAR_GET(ufc3_scene_fix_off) & 4096) && REX_LOAD_U32(self + 552) != 0) {
    auto F = [&](uint32_t a) {
      const uint32_t w = REX_LOAD_U32(a);
      float v;
      std::memcpy(&v, &w, 4);
      return v;
    };
    if (!(F(self + 608) > 0.0f)) {  // the original steps the phase only when the start delay is over
      const uint32_t def = REX_LOAD_U32(self + 592);
      if (def) {
        float period = float(int32_t(REX_LOAD_U32(def + 44)));
        if (!(float(F(self + 604) - F(self + 600)) < F(0x820BF428))) period = float(period * F(0x82001308));
        if (period != 0.0f) {
          const float d = float(F(0x820012F0) / period);
          const float ph = float(F(self + 596) - float(d * (1.0 - f1)));
          uint32_t bits;
          std::memcpy(&bits, &ph, 4);
          REX_STORE_U32(self + 596, bits);
        }
      }
    }
  }
  __imp__sub_82B68D58(ctx, base);
}

// NR-F1 fix: walkout cage entry, fighter too high at 240 (user). sub_8229BAF8 (from the script's actor loop
// 822AA680, once per script update = every drawn frame at the full rate) adds the actor's link/height offset
// (actor+1248, built by 822954B0 from the partner link and height factor) to the model's root translation, with no step
// argument. Probe ufc-fps-probe-cage1: root Y -0.036460 per drawn frame, -0.2552 = 7 adds within one 30 Hz frame. In
// high-fps mode the offset is scaled by the real frame's share for the call (8 x 1/8 per 30 Hz frame = one add, as on
// the console, whether the root is reset per frame or accumulates). Static trace by a Fable agent.
REX_EXTERN(__imp__sub_8229BAF8);
extern "C" REX_FUNC(sub_8229BAF8) {
  const uint32_t actor = ctx.r3.u32;
  const double share = REXCVAR_GET(ufc3_cage_offset_scale) ? ufc3_anim_step::FixedFrameStep(base, 8192) : -1.0;
  if (share <= 0 || !actor) {
    __imp__sub_8229BAF8(ctx, base);
    return;
  }
  uint32_t raw[3], bits[3];
  for (int i = 0; i < 3; ++i) {
    raw[i] = REX_LOAD_U32(actor + 1248 + 4 * i);
    float v;
    std::memcpy(&v, &raw[i], 4);
    v = float(v * share);
    std::memcpy(&bits[i], &v, 4);
    REX_STORE_U32(actor + 1248 + 4 * i, bits[i]);
  }
  __imp__sub_8229BAF8(ctx, base);
  for (int i = 0; i < 3; ++i)
    if (REX_LOAD_U32(actor + 1248 + 4 * i) == bits[i]) REX_STORE_U32(actor + 1248 + 4 * i, raw[i]);
}

// NR-F1 fix: actor height ramp (user: Evans sat in the air above the corner stool at 240; also the cage-entry float).
// sub_8229FE60 (actor update, f1 = script step; the share of a script frame in high-fps mode) runs a ramp armed by script
// commands 1099/1100 (822A0650): while actor+4140 (frames left) > 0: actor+4132 += actor+4136 (rate, full per call),
// actor+4140 -= f1; +4132 then moves the root along local Y. With f1 = 1/8 the ramp runs 8x the calls, each adding the
// full rate -> ends at 8x the height offset. Fix: rate x min(f1, frames left) for the call (total = N x rate, as on the
// console). Fable trace 11-13.
REXCVAR_DEFINE_BOOL(ufc3_height_ramp_log, false, "ufc3",
                    "Test (NR-F1): log the actor height ramp (8229FE60 actor+4132) when it ends");
namespace ufc3_hramp {
inline float F(uint8_t* base, uint32_t a) {
  const uint32_t b = REX_LOAD_U32(a);
  float v;
  std::memcpy(&v, &b, 4);
  return v;
}
inline void LogEnd(uint8_t* base, uint32_t actor, float left_before, double f1) {
  if (!REXCVAR_GET(ufc3_height_ramp_log) || !(left_before > 0.0f)) return;
  if (F(base, actor + 4140) > 0.0f) return;
  REXLOG_INFO("[hramp] actor {:08X} ramp done: +4132 = {:.4f} (rate {:.5f}, f1 {:.4f})", actor, F(base, actor + 4132),
          F(base, actor + 4136), f1);
}
}  // namespace ufc3_hramp
REX_EXTERN(__imp__sub_8229FE60);
extern "C" REX_FUNC(sub_8229FE60) {
  const uint32_t actor = ctx.r3.u32;
  const double f1 = ctx.f1.f64;
  const float left = actor ? ufc3_hramp::F(base, actor + 4140) : 0.0f;
  if (!actor || !(f1 > 0.0 && f1 < 1.0) || !(left > 0.0f) || REXCVAR_GET(ufc3_high_fps_hz) <= 60 ||
      (REXCVAR_GET(ufc3_scene_fix_off2) & 1)) {
    __imp__sub_8229FE60(ctx, base);
    if (actor) ufc3_hramp::LogEnd(base, actor, left, f1);
    return;
  }
  const uint32_t raw = REX_LOAD_U32(actor + 4136);
  float rate;
  std::memcpy(&rate, &raw, 4);
  const float scaled = float(rate * std::min(f1, double(left)));
  uint32_t bits;
  std::memcpy(&bits, &scaled, 4);
  REX_STORE_U32(actor + 4136, bits);
  __imp__sub_8229FE60(ctx, base);
  if (REX_LOAD_U32(actor + 4136) == bits) REX_STORE_U32(actor + 4136, raw);
  ufc3_hramp::LogEnd(base, actor, left, f1);
}

// NR-F1 fix: ground struggle gauge (user: side control, holding the stick to block transitions, bodies spasm at 240).
// sub_82DC1010 runs every call while the struggle move 501 is active and drains fighter+29468 by a table amount
// (sub_82EDDC80 at lr 0x82DC119C -> 82C5DD68: gauge -= f1, copied to the opponent) with no ticks factor: the struggle
// resolves 4x fast and re-arms -> twitching. Fix: that lookup's result x the frame share. Fable trace 11-13.
REX_EXTERN(__imp__sub_82EDDC80);
extern "C" REX_FUNC(sub_82EDDC80) {
  const uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_82EDDC80(ctx, base);
  if (lr == 0x82DC119C && !(REXCVAR_GET(ufc3_scene_fix_off2) & 2)) {
    const double share = ufc3_anim_step::FixedFrameStep(base, 0);
    if (share > 0) ctx.f1.f64 = double(float(ctx.f1.f64 * share));
  }
}

// NR-F1 fix: stamina drains charged per drawn frame (user: gassed fast in round 2 at 240). Fable trace 11-13:
// (a) submission struggle sub_82E341E8 charges -(K + table) x cost x sub_82C73618(fighter) to +3872 every call while
//     its bar callees step by ticks: the 82C73618 factor at the five struggle call sites x the frame share;
// (b) held grapple move (layer 11) sub_82C7A160 -> sub_82EE56B0(r4 = already charged): the repeat charge (0.1 x cost
//     per call) x the frame share; the first charge is an event and stays.
REX_EXTERN(__imp__sub_82C73618);
extern "C" REX_FUNC(sub_82C73618) {  // [hooks REX_FUNC(sub_82C73618)]
  const uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_82C73618(ctx, base);
  if ((lr == 0x82E345C4 || lr == 0x82E34628 || lr == 0x82E34678 || lr == 0x82E346F4 || lr == 0x82E3473C) &&
      !(REXCVAR_GET(ufc3_scene_fix_off2) & 4)) {
    const double share = ufc3_anim_step::FixedFrameStep(base, 0);
    if (share > 0) ctx.f1.f64 = double(float(ctx.f1.f64 * share));
  }
}
REX_EXTERN(__imp__sub_82EE56B0);
extern "C" REX_FUNC(sub_82EE56B0) {
  const bool repeat = ctx.r4.u32 != 0;
  __imp__sub_82EE56B0(ctx, base);
  if (repeat && !(REXCVAR_GET(ufc3_scene_fix_off2) & 8)) {
    const double share = ufc3_anim_step::FixedFrameStep(base, 0);
    if (share > 0) ctx.f1.f64 = double(float(ctx.f1.f64 * share));
  }
}

// NR-F1 fix: replay clip crossfades (post-fight highlight recap; user: "the fade lingers, you can barely see the next
// replay"). At a clip switch sub_82CED0A0 arms the captured-frame fade with sub_82746B40(obj, N = int(block fps x 0.5))
// and the game update steps it by ticks x replay scale (82B4A510 -> 82746B90). On the console fps x ticks = 60, so the
// fade is the same time at any rate; we write the real fps, so it grew with the frame rate (frame grabs ufc-fps-recap-60
// / -240: 0.8 s vs 1.7 s at ~144 fps). N becomes half the scene's own rate (15 in 30 fps scenes, 30 at 60), as on
// the console. Other callers pass N = 0 (left alone). Static trace by a Fable agent.
REX_EXTERN(__imp__sub_82746B40);
extern "C" REX_FUNC(sub_82746B40) {
  if (ctx.r4.s32 > 0 && REXCVAR_GET(ufc3_high_fps_hz) > 60 && !(REXCVAR_GET(ufc3_scene_fix_off) & 16384)) {
    uint32_t rate = ufc3_adaptive::Load32(base, ufc3_adaptive::kRate);
    if (ufc3_adaptive::g_cutscene_full.load(std::memory_order_relaxed) && rate > 60) rate = 30;
    if (rate == 60 || rate == 50 || rate == 30 || rate == 25) ctx.r4.s64 = int32_t(rate / 2);
  }
  __imp__sub_82746B40(ctx, base);
}

// NR-F1 fix: AI timers at high fps. sub_82BB52A8 sets ai+1836 = max(int(clock) - ai+1824, 2) whenever the game clock
// (game+15848, += ticks per frame) moved (ufc3_recomp.216.cpp loc_82BB5414); sub_82BB92F8 counts the AI timers down by
// it. At 60 the clock moves 1 per frame -> 2 per 60 Hz tick; at 240 it moves 0.25 per frame but the delta is still
// forced to 2 -> 4x fast. In high-fps mode the delta becomes 2 x the clock change, fraction carried per AI object
// (bit 32768; Fable audit). ufc3_ai_log: total delta per AI object every 5 s (expect ~120/s at 60 and at 240).
REXCVAR_DEFINE_BOOL(ufc3_ai_log, false, "ufc3", "Test (NR-F1): log the AI timer delta (ai+1836) summed per 5 s");
REX_EXTERN(__imp__sub_82BB52A8);
extern "C" REX_FUNC(sub_82BB52A8) {
  const uint32_t ai = ctx.r3.u32;
  const uint32_t game = REX_LOAD_U32(0x83570000 + 18952);
  auto F = [&](uint32_t a) {
    const uint32_t w = REX_LOAD_U32(a);
    float v;
    std::memcpy(&v, &w, 4);
    return v;
  };
  const float clock = game ? F(game + 15848) : 0.0f;
  const bool moved = game && float(int32_t(REX_LOAD_U32(ai + 1824))) != clock;
  __imp__sub_82BB52A8(ctx, base);
  if (moved && REXCVAR_GET(ufc3_high_fps_hz) > 60 && !(REXCVAR_GET(ufc3_scene_fix_off) & 32768)) {
    static std::map<uint32_t, std::pair<double, double>> st;  // ai -> (last clock, carry)
    auto it = st.find(ai);
    if (it == st.end() || clock < it->second.first || clock - it->second.first > 600.0) {
      st[ai] = {clock, 0.0};  // first update / clock reset: keep the game's own value
    } else {
      // whole 60 Hz steps of 2, as at 60: sub_82BB92F8 skips its whole AI block when the delta is 0 and its per-call
      // counters (ai+1820, +1828, +12056) then run once per 60 Hz tick, not 120/s with deltas 0,1,0,1 (Fable sweep)
      double carry = it->second.second + 2.0 * (double(clock) - it->second.first);
      const int32_t d = 2 * int32_t(std::floor(carry / 2.0));
      carry -= d;
      it->second = {clock, carry};
      REX_STORE_U32(ai + 1836, uint32_t(d));
    }
  }
  if (REXCVAR_GET(ufc3_ai_log)) {
    static std::map<uint32_t, int64_t> sum;
    static auto t0 = std::chrono::steady_clock::now();
    sum[ai] += int32_t(REX_LOAD_U32(ai + 1836));
    if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(5)) {
      std::string line;
      for (auto& [k, v] : sum) line += fmt::format(" {:08X}={}", k, v);
      REXLOG_INFO("[ailog] AI timer delta per 5 s:{} clock {:.1f}", line, clock);
      sum.clear();
      t0 = std::chrono::steady_clock::now();
    }
  }
}

// NR-F1 fix: ragdoll body "stress" low-pass. sub_82BEDF60 (fighter+2996 physics drive) blends
// *(obj+47980)[i] += (drive[i] - cur) * 0.1 for each body per drawn frame (probe: x0.90 per frame); only sub_82BE4080
// reads it (per-limb sums vs a threshold -> limb flags). The delta is rescaled after the call to 1-(0.9^share), the
// same time constant as at 60 (bit 65536; Fable trace).
REX_EXTERN(__imp__sub_82BEDF60);
extern "C" REX_FUNC(sub_82BEDF60) {
  const uint32_t obj = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 65536);
  auto F = [&](uint32_t a) {
    const uint32_t w = REX_LOAD_U32(a);
    float v;
    std::memcpy(&v, &w, 4);
    return v;
  };
  uint32_t arr = 0, n = 0;
  float prev[64];
  if (share > 0 && obj && (REX_LOAD_U32(obj + 272) & 1)) {
    arr = REX_LOAD_U32(obj + 47980);
    const uint32_t a12 = REX_LOAD_U32(obj + 12);
    const uint32_t a44 = a12 ? REX_LOAD_U32(a12 + 44) : 0;
    n = a44 ? REX_LOAD_U32(a44 + 28) : 0;
    if (!arr || n > 64 || n > REX_LOAD_U32(obj + 47984)) n = 0;
    for (uint32_t i = 0; i < n; ++i) prev[i] = F(arr + 4 * i);
  }
  __imp__sub_82BEDF60(ctx, base);
  if (!n || REX_LOAD_U32(obj + 47980) != arr) return;
  const float k = float((1.0 - std::pow(0.9, share)) / 0.1);
  for (uint32_t i = 0; i < n; ++i) {
    const float cur = F(arr + 4 * i);
    if (cur == prev[i]) continue;
    const float v = prev[i] + (cur - prev[i]) * k;
    uint32_t b;
    std::memcpy(&b, &v, 4);
    REX_STORE_U32(arr + 4 * i, b);
  }
}

// NR-F1 fix: referee see-through fade. sub_82CBB898 moves the ref's alpha (+30488) toward its target by
// (1 - min) / (+30496 = 30 frames) per drawn frame (any-probe: -1/30 per frame), so at 240 it faded 4x fast. The frame
// count is divided by the frame share for the call (bit 262144; Fable trace).
namespace ufc3_refpath {
inline void (*g_tick)(uint8_t* base, uint32_t ref) = nullptr;   // ref_path_trace.h (--ufc3_trace_refpath)
}
REX_EXTERN(__imp__sub_82CBB898);
extern "C" REX_FUNC(sub_82CBB898) {
  const uint32_t self = ctx.r3.u32;
  if (ufc3_refpath::g_tick && self) ufc3_refpath::g_tick(base, self);
  const double share = ufc3_anim_step::FixedFrameStep(base, 262144);
  if (share <= 0 || !self) {
    __imp__sub_82CBB898(ctx, base);
    return;
  }
  const uint32_t raw = REX_LOAD_U32(self + 30496);
  float frames;
  std::memcpy(&frames, &raw, 4);
  if (!(frames > 0.0f)) {
    __imp__sub_82CBB898(ctx, base);
    return;
  }
  const float scaled = float(frames / share);
  uint32_t bits;
  std::memcpy(&bits, &scaled, 4);
  REX_STORE_U32(self + 30496, bits);
  __imp__sub_82CBB898(ctx, base);
  if (REX_LOAD_U32(self + 30496) == bits) REX_STORE_U32(self + 30496, raw);
}

// NR-F1 fix: cutscene look/blink manager (actor+3152, sub_82287110 via 82292ED0, f1 = actor+960 = the fractional
// script step at high fps). Per call: blink rolls rand() % int(f1*120) == 0 (82286060 -> 82285518 at lr 0x82286264;
// 82287110 -> 82285590 at lr 0x822873E0), +100 blend counter ++ and +108 lockout --. Rate per second = 0.25/f1^2:
// ~16 blinks/s at 240 vs 0.25/s on the console. The manager still runs every frame (bone rotations); rolls only pass
// on whole scene frames with the console odds 1/120, and the per-node counters advance once per whole frame
// (bit 131072; Fable trace; the scenes are data-driven: actor flag desc+1900 & 0x400000, script cmds 1041/1042).
namespace ufc3_blink {
inline bool g_in = false, g_whole = false;
inline int g_n = 0;
inline bool Keep() { return g_whole && (std::rand() % 120) < g_n; }
}  // namespace ufc3_blink
REX_EXTERN(__imp__sub_82287110);
extern "C" REX_FUNC(sub_82287110) {
  const uint32_t mgr = ctx.r3.u32;
  const double f1 = ctx.f1.f64;
  if (!mgr || !(f1 > 0.0 && f1 < 1.0) || REXCVAR_GET(ufc3_high_fps_hz) <= 60 ||
      (REXCVAR_GET(ufc3_scene_fix_off) & 131072)) {
    __imp__sub_82287110(ctx, base);
    return;
  }
  static std::map<uint32_t, double> carry;
  double& acc = carry[mgr];
  acc += f1;
  const bool whole = acc >= 1.0;
  if (whole) acc -= std::floor(acc);
  struct S {
    uint32_t node, c100, c108;
  } s[16];
  int n = 0;
  if (!whole)
    for (uint32_t nd = REX_LOAD_U32(mgr + 36); nd && n < 16; nd = REX_LOAD_U32(nd + 4))
      s[n++] = {nd, REX_LOAD_U32(nd + 100), REX_LOAD_U32(nd + 108)};
  ufc3_blink::g_in = true;
  ufc3_blink::g_whole = whole;
  ufc3_blink::g_n = int(float(f1) * 120.0f);
  __imp__sub_82287110(ctx, base);
  ufc3_blink::g_in = false;
  for (int i = 0; i < n; ++i) {
    if (REX_LOAD_U32(s[i].node + 100) == s[i].c100 + 1) REX_STORE_U32(s[i].node + 100, s[i].c100);
    if (int32_t(s[i].c108) >= 0 && REX_LOAD_U32(s[i].node + 108) == s[i].c108 - 1)
      REX_STORE_U32(s[i].node + 108, s[i].c108);
  }
}
REX_EXTERN(__imp__sub_82285518);
extern "C" REX_FUNC(sub_82285518) {
  if (ufc3_blink::g_in && uint32_t(ctx.lr) == 0x82286264 && !ufc3_blink::Keep()) return;
  __imp__sub_82285518(ctx, base);
}
REX_EXTERN(__imp__sub_82285590);
extern "C" REX_FUNC(sub_82285590) {
  if (ufc3_blink::g_in && uint32_t(ctx.lr) == 0x822873E0 && !ufc3_blink::Keep()) return;
  __imp__sub_82285590(ctx, base);
}

// Test (ufc3_anim_step_trace): cutscene eyelid/blink update per eye (f1 = the actor's step). Its blink roll is
// rand() % int(f1 * 120) per call and it counts +100/+108 per call; this logs the f1 values before any fix.
REX_EXTERN(__imp__sub_82286060);
extern "C" REX_FUNC(sub_82286060) {
  ufc3_anim_step::Note(0x82286060, uint32_t(ctx.lr), ctx.f1.f64);
  __imp__sub_82286060(ctx, base);
}

// NR-F1 fix: per-call +-1 counters in fight AI / referee code (Fable sweep, FINDINGS 2u). Each runs once per drawn
// frame, so at 240 they ran 4x fast (AI command timeout, circling re-roll, movement re-decision, 1 s flags, referee
// "minimum 1 s" step). The counter only moves on calls that complete a whole 60 Hz tick (ticks carried per object
// and function); a change by exactly +-1 on the other calls is undone (reloads/resets pass through). Bit 524288.
namespace ufc3_tickctr {
inline bool WholeTick(uint8_t* base, uint32_t fn, uint32_t self) {
  static std::map<uint64_t, double> acc;
  double& a = acc[(uint64_t(fn) << 32) | self];
  a += double(ufc3_adaptive::LoadF32(base, ufc3_adaptive::kTicks));
  if (a >= 1.0) {
    a -= std::floor(a);
    return true;
  }
  return false;
}
template <size_t N>
inline void Run(PPCContext& ctx, uint8_t* base, uint32_t fn, const uint32_t (&offs)[N],
                void (*orig)(PPCContext&, uint8_t*)) {
  const uint32_t self = ctx.r3.u32;
  if (!self || REXCVAR_GET(ufc3_high_fps_hz) <= 60 || (REXCVAR_GET(ufc3_scene_fix_off) & 524288) ||
      ufc3_adaptive::Load32(base, ufc3_adaptive::kRate) != 60) {
    orig(ctx, base);
    return;
  }
  const float ticks = ufc3_adaptive::LoadF32(base, ufc3_adaptive::kTicks);
  if (!(ticks > 0.0f && ticks < 1.0f)) {
    orig(ctx, base);
    return;
  }
  const bool whole = WholeTick(base, fn, self);
  int32_t before[N];
  for (size_t i = 0; i < N; ++i) before[i] = int32_t(REX_LOAD_U32(self + offs[i]));
  orig(ctx, base);
  if (whole) return;
  for (size_t i = 0; i < N; ++i) {
    const int32_t now = int32_t(REX_LOAD_U32(self + offs[i]));
    if (now == before[i] + 1 || now == before[i] - 1) REX_STORE_U32(self + offs[i], uint32_t(before[i]));
  }
}
}  // namespace ufc3_tickctr
#define UFC3_TICK_COUNTERS(FN, ...)                                              \
  REX_EXTERN(__imp__sub_##FN);                                                   \
  extern "C" REX_FUNC(sub_##FN) {                                                \
    static const uint32_t offs[] = {__VA_ARGS__};                                \
    ufc3_tickctr::Run(ctx, base, 0x##FN, offs, &__imp__sub_##FN);                \
  }
UFC3_TICK_COUNTERS(82BB92F8, 14720)        // AI command age (> 150 calls clears the current command) [hooks REX_FUNC(sub_82BB92F8)]
UFC3_TICK_COUNTERS(82BB0168, 12592)        // AI circling direction re-roll countdown [hooks REX_FUNC(sub_82BB0168)]
UFC3_TICK_COUNTERS(82BB29D8, 12596)        // AI movement re-decision countdown [hooks REX_FUNC(sub_82BB29D8)]
UFC3_TICK_COUNTERS(82BBCA30, 76, 80)       // AI 1 s periodic flags (count vs rate) [hooks REX_FUNC(sub_82BBCA30)]
UFC3_TICK_COUNTERS(82BBDE28, 3524)         // AI countdown set to rate by 82BB8CF0 [hooks REX_FUNC(sub_82BBDE28)]
// referee "minimum 1 s" counter (stoppage / approach steps); also the walk-over step: vale tudo hides the stall
// request from it (ref_stall_hide.h) [hooks REX_FUNC(sub_82CBF820)]
REX_EXTERN(__imp__sub_82CBF820);
inline void RefWalkTick(PPCContext& ctx, uint8_t* base) {
  static const uint32_t offs[] = {30280};
  ufc3_tickctr::Run(ctx, base, 0x82CBF820, offs, &__imp__sub_82CBF820);
}
extern "C" REX_FUNC(sub_82CBF820) { ufc3_rules::CallStallHidden(ctx, base, &RefWalkTick); }
UFC3_TICK_COUNTERS(82CBFC78, 30280)// [hooks REX_FUNC(sub_82CBFC78)]
UFC3_TICK_COUNTERS(82CBFE58, 30280)// [hooks REX_FUNC(sub_82CBFE58)]
UFC3_TICK_COUNTERS(82CC0068, 30280)// [hooks REX_FUNC(sub_82CC0068)]
UFC3_TICK_COUNTERS(82CC0470, 30280)  // [hooks REX_FUNC(sub_82CC0470)]
UFC3_TICK_COUNTERS(82CB66E8, 30008)  // referee mode/pose cycle (reloads 300/20/240 calls) [hooks REX_FUNC(sub_82CB66E8)]

// NR-F1 fix: AI action durations. sub_82BB4BF0 (638 calls from the AI action emitter 82D9FC20) turns frame counts into
// durations as int(frames x inverse ticks x scale); 82BBDE28 then counts ai+12372 down by the AI delta ai+1836. With
// our delta fix (2 per 60 Hz tick, bit 32768) the inverse ticks (4 at 240) made every AI wait/hold 4x long. The call
// sees inverse ticks 1.0, as at 60 (bit 1048576; Fable trace).
REX_EXTERN(__imp__sub_82BB4BF0);
extern "C" REX_FUNC(sub_82BB4BF0) {
  const bool fix = REXCVAR_GET(ufc3_high_fps_hz) > 60 && ufc3_adaptive::Load32(base, ufc3_adaptive::kRate) == 60 &&
                   !(REXCVAR_GET(ufc3_scene_fix_off) & 32768) && !(REXCVAR_GET(ufc3_scene_fix_off) & 1048576);
  const uint32_t inv = REX_LOAD_U32(ufc3_adaptive::kTicksInv);
  if (fix) REX_STORE_U32(ufc3_adaptive::kTicksInv, 0x3F800000u);
  __imp__sub_82BB4BF0(ctx, base);
  if (fix) REX_STORE_U32(ufc3_adaptive::kTicksInv, inv);
}

// NR-F1 fix: more AI action durations (Opus trace 11-14): sub_82BBBFF0 (pad generator 82BC1218 -> 82BBDE28, lr
// 0x82BBE4F4) builds AI action records with duration int(inverse ticks x 4 or 30 x speed) at five sites outside its
// 82BB4BF0 call; with the AI delta fix those holds/waits lasted 4x long at 240 (CPU slower to act). Same fix as
// 82BB4BF0: the call sees inverse ticks 1.0 (its call tree reads the block nowhere else).
REX_EXTERN(__imp__sub_82BBBFF0);
extern "C" REX_FUNC(sub_82BBBFF0) {
  const bool fix = REXCVAR_GET(ufc3_high_fps_hz) > 60 && ufc3_adaptive::Load32(base, ufc3_adaptive::kRate) == 60 &&
                   !(REXCVAR_GET(ufc3_scene_fix_off) & 32768) && !(REXCVAR_GET(ufc3_scene_fix_off2) & 16);
  const uint32_t inv = REX_LOAD_U32(ufc3_adaptive::kTicksInv);
  if (fix) REX_STORE_U32(ufc3_adaptive::kTicksInv, 0x3F800000u);
  __imp__sub_82BBBFF0(ctx, base);
  if (fix) REX_STORE_U32(ufc3_adaptive::kTicksInv, inv);
}

// NR-F1 fix: pad-script sequencer (scripted stick input, e.g. 82E468A0 from the move state machine 82E5D7F8: holds
// of 30 / 120 calls). sub_82C90768 counts script+216 +1 per call against the entry's count and its delay script+220
// -= int(ticks x speed) (0 under 1 tick: a delayed entry never ends). Fix: it runs only on calls that complete a whole
// 60 Hz tick, with ticks 1.0; other calls keep its output (r3) and put its state words back. Opus trace 11-14.
REX_EXTERN(__imp__sub_82C90768);
extern "C" REX_FUNC(sub_82C90768) {
  const uint32_t self = ctx.r3.u32;
  const float ticks = ufc3_adaptive::LoadF32(base, ufc3_adaptive::kTicks);
  if (!self || REXCVAR_GET(ufc3_high_fps_hz) <= 60 || (REXCVAR_GET(ufc3_scene_fix_off2) & 32) ||
      ufc3_adaptive::Load32(base, ufc3_adaptive::kRate) != 60 || !(ticks > 0.0f && ticks < 1.0f)) {
    __imp__sub_82C90768(ctx, base);
    return;
  }
  if (ufc3_tickctr::WholeTick(base, 0x82C90768, self)) {
    const uint32_t raw = REX_LOAD_U32(ufc3_adaptive::kTicks);
    REX_STORE_U32(ufc3_adaptive::kTicks, 0x3F800000u);
    __imp__sub_82C90768(ctx, base);
    if (REX_LOAD_U32(ufc3_adaptive::kTicks) == 0x3F800000u) REX_STORE_U32(ufc3_adaptive::kTicks, raw);
    return;
  }
  static const uint32_t offs[] = {8, 208, 216, 220};
  uint32_t keep[4];
  for (int i = 0; i < 4; ++i) keep[i] = REX_LOAD_U32(self + offs[i]);
  __imp__sub_82C90768(ctx, base);
  for (int i = 0; i < 4; ++i) REX_STORE_U32(self + offs[i], keep[i]);
}

// NR-F1 fix: commentary event cooldowns (40 words at game+15924..16080: 4 event groups x 10 fighters), -1 per call in
// sub_82B82E08 (every frame from 82B868E0), reloaded with seconds x rate: lines repeated up to 4x sooner at 240.
UFC3_TICK_COUNTERS(82B82E08, 15924, 15928, 15932, 15936, 15940, 15944, 15948, 15952, 15956, 15960, 15964, 15968,
                   15972, 15976, 15980, 15984, 15988, 15992, 15996, 16000, 16004, 16008, 16012, 16016, 16020, 16024,
                   16028, 16032, 16036, 16040, 16044, 16048, 16052, 16056, 16060, 16064, 16068, 16072, 16076, 16080)
// [hooks REX_FUNC(sub_82B82E08)]

// NR-F1 fix: per-call float steps (bit 2097152; Fable trace). PRIDE clock HUD (82D13D60: +580 += 1 per call while +584,
// closes above rate x 5) and a HUD widget (82D14700: +568 += 1 while +572, "dec_end" above rate x 20) step by the frame
// share instead; fighter head look-at blend (82BA6848: +26832 += +-0.05/0.125 per call, clamped 0..1) likewise.
namespace ufc3_fstep {
inline float F(uint8_t* base, uint32_t a) {
  const uint32_t w = REX_LOAD_U32(a);
  float v;
  std::memcpy(&v, &w, 4);
  return v;
}
inline void S(uint8_t* base, uint32_t a, float v) {
  uint32_t w;
  std::memcpy(&w, &v, 4);
  REX_STORE_U32(a, w);
}
}  // namespace ufc3_fstep
#define UFC3_HUD_TIMER(FN, OFF)                                                                       \
  REX_EXTERN(__imp__sub_##FN);                                                                        \
  extern "C" REX_FUNC(sub_##FN) {                                                                     \
    const uint32_t self = ctx.r3.u32;                                                                 \
    const double share = ufc3_anim_step::FixedFrameStep(base, 2097152);                               \
    const float b = self ? ufc3_fstep::F(base, self + OFF) : 0.0f;                                    \
    __imp__sub_##FN(ctx, base);                                                                       \
    if (share > 0 && self && ufc3_fstep::F(base, self + OFF) == float(b + 1.0f))                      \
      ufc3_fstep::S(base, self + OFF, float(b + share));                                              \
  }
UFC3_HUD_TIMER(82D13D60, 580)  // [hooks REX_FUNC(sub_82D13D60)]
UFC3_HUD_TIMER(82D14700, 568)  // [hooks REX_FUNC(sub_82D14700)]
REX_EXTERN(__imp__sub_82BA6848);
extern "C" REX_FUNC(sub_82BA6848) {
  const uint32_t f = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 2097152);
  const float b = f ? ufc3_fstep::F(base, f + 26832) : 0.0f;
  __imp__sub_82BA6848(ctx, base);
  if (share > 0 && f) {
    const float a = ufc3_fstep::F(base, f + 26832);
    if (a != b) ufc3_fstep::S(base, f + 26832, std::clamp(float(b + (a - b) * share), 0.0f, 1.0f));
  }
}

// NR-F1 fix: fight-end wait cap. sub_82CEF770 holds the fight-end event until the referee's stoppage finishes, at most
// while game+15744 (+= ticks) < fps x 5: 5 s on the console, 20 s at 240 since we write the real fps. When the timer
// has passed 5 s worth of 60 Hz ticks, it is raised to fps x 5 so the original takes its cap branch (bit 4194304).
REX_EXTERN(__imp__sub_82CEF770);
extern "C" REX_FUNC(sub_82CEF770) {
  if (ctx.r3.u32 && REXCVAR_GET(ufc3_high_fps_hz) > 60 && !(REXCVAR_GET(ufc3_scene_fix_off) & 4194304)) {
    const uint32_t game = REX_LOAD_U32(ctx.r3.u32);
    const uint32_t rate = ufc3_adaptive::Load32(base, ufc3_adaptive::kRate);
    if (game && (rate == 60 || rate == 50) && ufc3_fstep::F(base, game + 15744) >= float(rate * 5)) {
      const float fps5 = float(ufc3_adaptive::LoadF32(base, ufc3_adaptive::kFps) * 5.0f);
      if (fps5 > ufc3_fstep::F(base, game + 15744)) ufc3_fstep::S(base, game + 15744, fps5);
    }
  }
  __imp__sub_82CEF770(ctx, base);
}

// NR-F1 fix: stamina regeneration. The fighter update sub_82C7B4D0 adds sub_82DBC600(fighter+21800) (a product of
// stat factors x 0.01, no ticks) to stamina fighter+3872 every drawn frame (ufc3_recomp.20.cpp ~21091-21104); max
// stamina (+3868) recovers at 0.12 x that through 82C79B98. At 240 both refilled 4x fast. The regen value is scaled by
// the frame share at that call (bit 8388608; Fable trace, probe ufc-fps-s28-sub: +0.566 / +0.068 per frame).
REXCVAR_DEFINE_BOOL(ufc3_stamina_log, false, "ufc3",
                    "Test (NR-F1): once a second per fighter: stamina +3872, max +3868, regen added that second, round "
                    "clock (60/120/240 log comparison)");
namespace ufc3_stamlog {
struct Slot {
  uint32_t fighter = 0;
  double regen = 0;
  int calls = 0;
};
inline Slot g_slot[2];
inline auto g_last = std::chrono::steady_clock::now();
inline float F(uint8_t* base, uint32_t a) {
  const uint32_t w = REX_LOAD_U32(a);
  float v;
  std::memcpy(&v, &w, 4);
  return v;
}
inline void Add(uint8_t* base, uint32_t fighter, double regen) {
  if (fighter < 0x40000000u) return;
  const uint32_t side = REX_LOAD_U32(fighter + 1636);
  if (side > 1) return;
  Slot& sl = g_slot[side];
  sl.fighter = fighter;
  sl.regen += regen;
  ++sl.calls;
  const auto now = std::chrono::steady_clock::now();
  if (now - g_last < std::chrono::seconds(1)) return;
  const double secs = std::chrono::duration<double>(now - g_last).count();
  g_last = now;
  const uint32_t match = REX_LOAD_U32(0x83574A08);
  const float clock = match >= 0x40000000u ? F(base, match + 15832) : -1.0f;
  for (int i = 0; i < 2; ++i) {
    Slot& o = g_slot[i];
    if (!o.fighter) continue;
    REXLOG_INFO("[stamina] side {} clock {:.1f} stamina {:.1f} max {:.1f} regen/s {:.2f} calls/s {:.0f}", i, clock,
                F(base, o.fighter + 3872), F(base, o.fighter + 3868), o.regen / secs, o.calls / secs);
    o.regen = 0;
    o.calls = 0;
  }
}
}  // namespace ufc3_stamlog
REX_EXTERN(__imp__sub_82DBC600);
extern "C" REX_FUNC(sub_82DBC600) {
  const uint32_t lr = uint32_t(ctx.lr);
  const uint32_t fighter = ctx.r31.u32;  // sub_82C7B4D0: mr r31,r3 (fighter) before the call
  __imp__sub_82DBC600(ctx, base);
  if (lr != 0x82C7B4F4) return;
  if (const double share = ufc3_anim_step::FixedFrameStep(base, 8388608); share > 0) ctx.f1.f64 *= share;
  if (REXCVAR_GET(ufc3_stamina_log)) ufc3_stamlog::Add(base, fighter, ctx.f1.f64);
}

// NR-F1 fix: CPU pad button hold timers. The AI pad generator sub_82BC1218 adds 1.0 per call to 32 per-button hold
// timers (pad+460, pad = [ai+1984]+17004) while a button is held; the human pad code adds ticks x game speed. At 240 the
// CPU's holds read 4x long. A +1.0 change becomes +share (bit 16777216; Fable trace).
REX_EXTERN(__imp__sub_82BC1218);
extern "C" REX_FUNC(sub_82BC1218) {
  const uint32_t ai = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 16777216);
  uint32_t pad = 0;
  float before[32];
  if (share > 0 && ai) {
    const uint32_t p = REX_LOAD_U32(ai + 1984);
    pad = p ? REX_LOAD_U32(p + 17004) : 0;  // the game loads the pad pointer (lwz r29,17004(r11))
    for (int i = 0; pad && i < 32; ++i) before[i] = ufc3_fstep::F(base, pad + 460 + 4 * i);
  }
  __imp__sub_82BC1218(ctx, base);
  for (int i = 0; pad && i < 32; ++i) {
    const uint32_t a = pad + 460 + 4 * i;
    if (ufc3_fstep::F(base, a) == float(before[i] + 1.0f)) ufc3_fstep::S(base, a, float(before[i] + share));
  }
}

// NR-F1 fix: procedural pose layer fade (fighter+28368 -> +12): -0.0625 or +1/300 per drawn frame in the fighter anim
// update sub_82C9BCF0 (ufc3_recomp.42.cpp ~24562-24651). The change is scaled by the frame share (bit 33554432).
REX_EXTERN(__imp__sub_82C9BCF0);
extern "C" REX_FUNC(sub_82C9BCF0) {
  const uint32_t f = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 33554432);
  const uint32_t layer = (share > 0 && f) ? REX_LOAD_U32(f + 28368) : 0;
  const float b = layer ? ufc3_fstep::F(base, layer + 12) : 0.0f;
  __imp__sub_82C9BCF0(ctx, base);
  if (!layer || REX_LOAD_U32(f + 28368) != layer) return;
  const float a = ufc3_fstep::F(base, layer + 12);
  if (a != b) ufc3_fstep::S(base, layer + 12, float(b + (a - b) * share));
}

// NR-F1 fix: crowd excitement level stepper (crowd-reaction manager 82BDFC98 -> 82BDDC28 on object+60): every path
// steps per call (+40 += +44, +-3, N-call interpolations), so the crowd swelled/decayed 4x fast at 240. In high-fps
// fights it runs only on calls that complete a whole 60 Hz tick (bit 67108864; Fable trace).
REX_EXTERN(__imp__sub_82BDDC28);
extern "C" REX_FUNC(sub_82BDDC28) {
  if (ctx.r3.u32 && REXCVAR_GET(ufc3_high_fps_hz) > 60 && !(REXCVAR_GET(ufc3_scene_fix_off) & 67108864) &&
      ufc3_adaptive::Load32(base, ufc3_adaptive::kRate) == 60) {
    const float ticks = ufc3_adaptive::LoadF32(base, ufc3_adaptive::kTicks);
    if (ticks > 0.0f && ticks < 1.0f && !ufc3_tickctr::WholeTick(base, 0x82BDDC28, ctx.r3.u32)) return;
  }
  __imp__sub_82BDDC28(ctx, base);
}

// NR-F1 fix: partial-body animation layer blends (bit 134217728; Fable trace). 82D7FE78 blends 16 layers with rate
// r = 1/N per call (fighter+24244+4i) and then turns 1/N into 1/(N-1) (linear blend over N drawn frames); the layer-11
// weight (fighter+24788) ramps by fighter+26844 x 0.05 per call in 82C74EB8. Both now advance by the frame share:
// rate r*share for the call, then 1/(N - share) (1.0 once N - share <= 1); the ramp step x share.
REX_EXTERN(__imp__sub_82D7FE78);
extern "C" REX_FUNC(sub_82D7FE78) {
  const uint32_t f = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 134217728);
  if (share <= 0 || !f) {
    __imp__sub_82D7FE78(ctx, base);
    return;
  }
  float orig[16], used[16];
  bool on[16];
  for (int i = 0; i < 16; ++i) {
    const uint32_t a = f + 24244 + 4 * i;
    orig[i] = ufc3_fstep::F(base, a);
    on[i] = orig[i] > 0.0f && orig[i] < 1.0f;
    used[i] = on[i] ? float(orig[i] * share) : orig[i];
    if (on[i]) ufc3_fstep::S(base, a, used[i]);
  }
  __imp__sub_82D7FE78(ctx, base);
  for (int i = 0; i < 16; ++i) {
    if (!on[i]) continue;
    const uint32_t a = f + 24244 + 4 * i;
    const float now = ufc3_fstep::F(base, a);
    const float nu = float(1.0 / double(used[i]) - 1.0);
    const float expect = nu > 1.0f ? float(1.0 / nu) : 1.0f;
    if (now == used[i]) {
      ufc3_fstep::S(base, a, orig[i]);  // not advanced this call: put the real rate back
    } else if (std::fabs(now - expect) <= std::fabs(expect) * 1e-3f + 1e-6f) {
      const double n2 = 1.0 / double(orig[i]) - share;
      ufc3_fstep::S(base, a, n2 > 1.0 ? float(1.0 / n2) : 1.0f);
    }
  }
}
REX_EXTERN(__imp__sub_82C74EB8);
extern "C" REX_FUNC(sub_82C74EB8) {
  const uint32_t f = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 134217728);
  const float b = (share > 0 && f) ? ufc3_fstep::F(base, f + 24788) : 0.0f;
  const float step = (share > 0 && f) ? float(ufc3_fstep::F(base, f + 26844) * 0.05f) : 0.0f;
  __imp__sub_82C74EB8(ctx, base);
  if (share <= 0 || !f || step <= 0.0f) return;
  const float a = ufc3_fstep::F(base, f + 24788);
  if (a > b && std::fabs(a - std::min(b + step, 1.0f)) <= 1e-5f) ufc3_fstep::S(base, f + 24788, float(b + (a - b) * share));
}

// NR-F1 fix: 3D crowd animation cross-fade (82D56248, bit 268435456; Fable trace): a byte counter ([r3+4]+4) +1 per
// call drives the cross-fade weight and a 60-call re-change lockout (r3+56) counts -1 per call. On calls that do not
// complete a whole 60 Hz tick those +1 / -1 changes are undone.
REX_EXTERN(__imp__sub_82D56248);
extern "C" REX_FUNC(sub_82D56248) {
  const uint32_t o = ctx.r3.u32;
  if (!o || REXCVAR_GET(ufc3_high_fps_hz) <= 60 || (REXCVAR_GET(ufc3_scene_fix_off) & 268435456) ||
      ufc3_adaptive::Load32(base, ufc3_adaptive::kRate) != 60) {
    __imp__sub_82D56248(ctx, base);
    return;
  }
  const float ticks = ufc3_adaptive::LoadF32(base, ufc3_adaptive::kTicks);
  const bool whole = !(ticks > 0.0f && ticks < 1.0f) || ufc3_tickctr::WholeTick(base, 0x82D56248, o);
  const uint32_t m = REX_LOAD_U32(o + 4);
  const uint8_t cnt = m ? REX_LOAD_U8(m + 4) : 0;
  const int32_t lock = int32_t(REX_LOAD_U32(o + 56));
  __imp__sub_82D56248(ctx, base);
  if (whole) return;
  if (m && REX_LOAD_U32(o + 4) == m && REX_LOAD_U8(m + 4) == uint8_t(cnt + 1)) REX_STORE_U8(m + 4, cnt);
  if (int32_t(REX_LOAD_U32(o + 56)) == lock - 1) REX_STORE_U32(o + 56, uint32_t(lock));
}

// NR-F1 fix: fight camera "keep both fighters in frame" pull-back (sub_82CD61E8(cam, f1 = FOV, f2 = base distance)):
// cam+1660 slews toward the target extra distance by a fixed 10 / 3 / 10 / 1 per call (table 0x8333A864), then
// cam+1664 = cam+1660 + f2. At 240 the correction ran 4x fast. Only an exact slew step (|change| = 1, 3 or 10) is scaled
// by the frame share; resets/snaps pass (bit 536870912; Fable trace, probe ufc-fps-s34b-title +3/frame).
REX_EXTERN(__imp__sub_82CD61E8);
extern "C" REX_FUNC(sub_82CD61E8) {
  const uint32_t cam = ctx.r3.u32;
  const double share = ufc3_anim_step::FixedFrameStep(base, 536870912);
  const double f2 = ctx.f2.f64;
  const float b = (share > 0 && cam) ? ufc3_fstep::F(base, cam + 1660) : 0.0f;
  __imp__sub_82CD61E8(ctx, base);
  if (share <= 0 || !cam) return;
  const float a = ufc3_fstep::F(base, cam + 1660);
  const float d = std::fabs(a - b);
  if (!(std::fabs(d - 10.0f) < 1e-3f || std::fabs(d - 3.0f) < 1e-3f || std::fabs(d - 1.0f) < 1e-3f)) return;
  const float n = float(b + (a - b) * share);
  ufc3_fstep::S(base, cam + 1660, n);
  ufc3_fstep::S(base, cam + 1664, float(n + f2));
}

// Test (NR-F1 damage at high fps): sub_82C74760 = base damage, or base / (1 + k * x) when the strike record [hooks REX_FUNC(sub_82CC0470)]
// (fighter+0xFC4: +00/+04 flags, +0C x, +10 threshold) says it wasn't clean. At 240 the threshold +10 is ~0.8-1.2 vs
// 2.0-2.7 at 60 and most hits lose 60-70%. ufc3_hit_watch: log each call; on the first one, hardware write watch on
// the record's +00, +0C, +10 (and +04), writers reported 3 s later (symbolize with tools/nr_symbolize.py).
REXCVAR_DEFINE_BOOL(ufc3_hit_watch, false, "ufc3",
                    "Test (NR-F1): log the strike record behind the damage cut (82C74760) and name its writers");
REX_EXTERN(__imp__sub_82C74760);
extern "C" REX_FUNC(sub_82C74760) {
  const uint32_t lr = uint32_t(ctx.lr), rec = ctx.r6.u32, att = ctx.r3.u32, r5 = ctx.r5.u32;
  __imp__sub_82C74760(ctx, base);
  if (!REXCVAR_GET(ufc3_hit_watch)) return;
  auto F = [&](uint32_t a) {
    const uint32_t w = REX_LOAD_U32(a);
    float f;
    std::memcpy(&f, &w, 4);
    return f;
  };
  if (rec)
    REXLOG_INFO("[hitrec] lr {:08X} att {:08X} r5 {} -> {:.4f} rec {:08X} +00 {} +04 {} +08 {} +0C {:.4f} +10 {:.4f} "
                "+14 {:.4f}", lr, att, r5, ctx.f1.f64, rec, REX_LOAD_U32(rec), REX_LOAD_U32(rec + 4),
                REX_LOAD_U32(rec + 8), F(rec + 12), F(rec + 16), F(rec + 20));
  static int phase = 0;
  static std::chrono::steady_clock::time_point armed;
  static int rounds = 0;
  if (phase == 2 && rounds < 4) phase = 0;  // re-arm on the next non-clean hit (up to 4 windows)
  if (phase == 0 && rec && lr == 0x82C7A3D8 && r5 == 0) {
    phase = 1;
    ++rounds;
    armed = std::chrono::steady_clock::now();
    if (!ufc3_anim_probe::g_veh) ufc3_anim_probe::g_veh = AddVectoredExceptionHandler(1, ufc3_anim_probe::Handler);
    const uint32_t va[4] = {rec + 0, rec + 4, rec + 12, rec + 16};
    uint64_t host[4];
    for (int i = 0; i < 4; ++i) {
      ufc3_anim_probe::g_watch_va[i] = va[i];
      host[i] = uint64_t(base) + va[i];
    }
    ufc3_anim_probe::SetWatchpoints(host, 4);
    REXLOG_INFO("[hitrec] watching rec {:08X} (+00 +04 +0C +10)", rec);
  } else if (phase == 1 && std::chrono::steady_clock::now() - armed > std::chrono::seconds(8)) {
    phase = 2;
    ufc3_anim_probe::ReportWriters();
    for (auto& h : ufc3_anim_probe::g_hits) {
      h.rip = 0;
      h.n = 0;
      h.slot_bits = 0;
    }
  }
}

// Test (ufc3_shot_watch): shot switch request (+936 = 1). Host stack of every call: which path ends a shot.
REX_EXTERN(__imp__sub_822A8A18);
extern "C" REX_FUNC(sub_822A8A18) {
  if (REXCVAR_GET(ufc3_shot_watch)) {
    static int shown = 0;
    if (shown++ < 30) {
      const uint32_t self = ctx.r3.u32;
      const uint32_t tr = REX_LOAD_U32(self + 1972);
      float tf;
      std::memcpy(&tf, &tr, 4);
      void* frames[48];
      const USHORT n = RtlCaptureStackBackTrace(0, 48, frames, nullptr);
      const uint64_t exe = uint64_t(GetModuleHandleW(nullptr));
      std::string line = fmt::format("[shotreq] obj {:08X} timer {:.2f} r4 {} lr {:08X}:", self, tf, ctx.r4.s32,
                                     uint32_t(ctx.lr));
      for (USHORT i = 0; i < n; ++i) {
        const uint64_t a = uint64_t(frames[i]);
        if (a >= exe && a < exe + 0x10000000) line += fmt::format(" ufc3.exe+0x{:X}", a - exe);
      }
      REXLOG_INFO("{}", line);
    }
  }
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  auto& roll=bd::gpu::walkout::roll;
  if(roll.movie && roll.script && roll.script==ctx.r3.u32 && ctx.r4.u32==1 &&
     roll.eligible(ctx.r3.u32,bd::gpu::walkout::shot)){
    if(!roll.waiting)REXLOG_INFO("[GP14] defer automatic camera cut at {:.2f} from {:08X}",roll.elapsed,uint32_t(ctx.lr));
    roll.waiting=true;
    ctx.r3.u64=2;
    return;
  }
#endif
  __imp__sub_822A8A18(ctx, base);
}

// Test (ufc3_shot_watch): the cutscene script's shot start (timer +1972 = 0, run ufc-fps watch: the only writer
// besides the step). Host stack of every call, to find what decides a shot change.
REX_EXTERN(__imp__sub_822AA9B0);
extern "C" REX_FUNC(sub_822AA9B0) {
  if (REXCVAR_GET(ufc3_shot_watch)) {
    static int shown = 0;
    if (shown++ < 24) {
      const uint32_t self = ctx.r3.u32;
      const uint32_t tr = REX_LOAD_U32(self + 1972);
      float tf;
      std::memcpy(&tf, &tr, 4);
      void* frames[48];
      const USHORT n = RtlCaptureStackBackTrace(0, 48, frames, nullptr);
      const uint64_t exe = uint64_t(GetModuleHandleW(nullptr));
      std::string line = fmt::format("[shotstart] obj {:08X} timer {:.2f} r4 {:08X} r5 {:08X} lr {:08X}:", self, tf,
                                     ctx.r4.u32, ctx.r5.u32, uint32_t(ctx.lr));
      for (USHORT i = 0; i < n; ++i) {
        const uint64_t a = uint64_t(frames[i]);
        if (a >= exe && a < exe + 0x10000000) line += fmt::format(" ufc3.exe+0x{:X}", a - exe);
      }
      REXLOG_INFO("{}", line);
    }
  }
  if (ufc3_anim_step::g_take_start_hook) ufc3_anim_step::g_take_start_hook(base, ctx.r3.u32, ctx.r4.u32);
  __imp__sub_822AA9B0(ctx, base);
}

// Test (ufc3_shot_watch): the shot switch (822BB0C0 -> here -> vtable+20 -> 822A4FE8 -> next shot). Logs its
// state (+936 switch, +940, +320), the fader (global at 0x833C80A8: +48 progress, +52 length, +56 flag) and the
// script timer at every change.
REX_EXTERN(__imp__sub_822AA0A0);
extern "C" REX_FUNC(sub_822AA0A0) {
  if (REXCVAR_GET(ufc3_shot_watch)) {
    static uint32_t last[6] = {~0u, ~0u, ~0u, ~0u, ~0u, ~0u};
    static int lines = 0;
    static const auto t0 = std::chrono::steady_clock::now();
    const uint32_t self = ctx.r3.u32;
    const uint32_t fader = REX_LOAD_U32(0x833C80A8);
    const uint32_t cur[6] = {REX_LOAD_U32(self + 936), REX_LOAD_U32(self + 940), REX_LOAD_U32(self + 320),
                             fader ? REX_LOAD_U32(fader + 56) : 0, REX_LOAD_U32(self + 12),
                             REX_LOAD_U32(self + 928)};
    if (std::memcmp(cur, last, sizeof(cur)) != 0 && lines++ < 400) {
      auto f = [&](uint32_t a) {
        const uint32_t v = REX_LOAD_U32(a);
        float x;
        std::memcpy(&x, &v, 4);
        return x;
      };
      REXLOG_INFO("[shotsw] t {:.3f} obj {:08X} sw {} s940 {} s320 {} st12 {} s928 {} fader {:08X} flag {} prog {:.2f} "
                  "len {:.2f} timer {:.2f} rate {}",
                  std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), self, cur[0], cur[1],
                  cur[2], cur[4], cur[5], fader, cur[3], fader ? f(fader + 48) : 0.f, fader ? f(fader + 52) : 0.f,
                  f(self + 1972), REX_LOAD_U32(0x833C80C0));
      std::memcpy(last, cur, sizeof(cur));
    }
  }
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  auto& roll=bd::gpu::walkout::roll;
  if(roll.movie && roll.script && roll.script==ctx.r3.u32 && REX_LOAD_U32(ctx.r3.u32+932)==1 &&
     roll.eligible(ctx.r3.u32,bd::gpu::walkout::shot)){
    if(!roll.waiting)REXLOG_INFO("[GP14] defer scheduled cut at {:.2f}",roll.elapsed);
    roll.waiting=true;ctx.r3.u64=0;return;
  }
#endif
  __imp__sub_822AA0A0(ctx, base);
}

// Test (ufc3_shot_watch): sub_822A6B08 sets a shot's countdown (+796) to this * 30 (run fps-w796: 150 at console
// 30 fps, 300 at the full rate). Logs its arguments and parts.
REX_EXTERN(__imp__sub_82C36900);
extern "C" REX_FUNC(sub_82C36900) {
  const uint32_t r3 = ctx.r3.u32, r4 = ctx.r4.u32, lr = uint32_t(ctx.lr);
  __imp__sub_82C36900(ctx, base);
  if (REXCVAR_GET(ufc3_shot_watch)) {
    static int lines = 0;
    if (lines++ < 60) {
      const uint32_t r9 = REX_LOAD_U32(r3 + 4);
      const uint32_t a = REX_LOAD_U32(r3 + (r4 + 16) * 4), b = REX_LOAD_U32(r3 + (r4 + 14) * 4);
      const uint32_t ia = a ? a : r9 + 32, ib = b ? b : r9 + 32;
      REXLOG_INFO("[shotlen] obj {:08X} idx {} lr {:08X} -> {} (a {:08X} +40 {} b {:08X} +40 {} base {}) rate {}", r3, r4, lr,
                  int32_t(ctx.r3.u32), a, int32_t(REX_LOAD_U32(ia + 40)), b, int32_t(REX_LOAD_U32(ib + 40)),
                  int32_t(REX_LOAD_U32(r9 + 4)), REX_LOAD_U32(0x833C80C0));
    }
  }
}

// NR-F1 fix: cutscene script update (walkout/intro scripts): its timer (+1972 += step) and everything it drives
// (822AA680 -> 8229F6A8 -> 82289F50 -> ... -> 8223B1E0) step by f1, which its caller passes as a fixed 1.0.
REX_EXTERN(__imp__sub_822ABF60);
extern "C" REX_FUNC(sub_822ABF60) {
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  if (bd::gpu::walkout::requested.load(std::memory_order_relaxed)) {
    const uint32_t script = ctx.r3.u32;
    const uint32_t item = REX_LOAD_U32(script+16);
    if (item && REX_LOAD_U32(item)==0x8200EF18) {
      const uint32_t raw = REX_LOAD_U32(script+1972);
      float timer;
      std::memcpy(&timer, &raw, sizeof(timer));
      bd::gpu::walkout::shot = {script,REX_LOAD_U32(0x83574A08),REX_LOAD_U32(item+12),timer,
                                bd::gpu::walkout::Clock::now()};
    } else {
      bd::gpu::walkout::shot = {};
    }
  }
#endif
  ufc3_anim_step::Note(0x822ABF60, uint32_t(ctx.lr), ctx.f1.f64);
  if (REXCVAR_GET(ufc3_anim_step_trace)) {
    // Every change of the script's timer going down (a new shot / segment), its state or compare value, with the
    // time, so the shots of a full-rate walkout line up one by one with the 30 fps one.
    {
      static std::map<uint32_t, std::tuple<float, uint32_t, uint32_t>> prev;
      static const auto t0 = std::chrono::steady_clock::now();
      const uint32_t self = ctx.r3.u32;
      const uint32_t tr = REX_LOAD_U32(self + 1972), cr = REX_LOAD_U32(self + 316), st = REX_LOAD_U32(self + 340);
      float tf;
      std::memcpy(&tf, &tr, 4);
      auto it = prev.find(self);
      if (it == prev.end() || tf < std::get<0>(it->second) || cr != std::get<1>(it->second) ||
          st != std::get<2>(it->second)) {
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        float cf;
        std::memcpy(&cf, &cr, 4);
        REXLOG_INFO("[shot] t {:.3f} obj {:08X} timer {:.2f} (was {:.2f}) compare {:.2f} state {} full {} gate {}", secs,
                    self, tf, it == prev.end() ? -1.0f : std::get<0>(it->second), cf, st,
                    int(ufc3_adaptive::g_cutscene_full.load()), REX_LOAD_U32(0x83575E94));
      }
      // Write watch on the timer of the first script object seen: who resets it at a shot change (writer
      // RIPs, symbolize with tools/nr_symbolize.py). Reported and cleared at the 7th shot.
      static uint32_t watched = 0, shots = 0;
      if (REXCVAR_GET(ufc3_shot_watch)) {
        if (!watched) {
          watched = self;
          if (!ufc3_anim_probe::g_veh) ufc3_anim_probe::g_veh = AddVectoredExceptionHandler(1, ufc3_anim_probe::Handler);
          // +936: the shot switch request (set by sub_822A8A18, taken by sub_822AA0A0); +796: the shot's
          // countdown (sub_822A47B0 steps it, the shot ends at 0).
          // 0x83575E94: global the shot end needs (sub_82ECFB78 via 82ECF7C0; 0 = shots wait for the 9000-frame
          // timeout: PRIDE opening at 240).
          const uint64_t host[4] = {uint64_t(base) + self + 1972, uint64_t(base) + self + 936,
                                    uint64_t(base) + self + 796, uint64_t(base) + 0x83575E94};
          ufc3_anim_probe::g_watch_va[0] = self + 1972;
          ufc3_anim_probe::g_watch_va[1] = self + 936;
          ufc3_anim_probe::g_watch_va[2] = self + 796;
          ufc3_anim_probe::g_watch_va[3] = 0x83575E94;
          ufc3_anim_probe::SetWatchpoints(host, 4);
        } else if (self == watched && it != prev.end() && tf < std::get<0>(it->second) && ++shots == 7) {
          ufc3_anim_probe::ReportWriters();
        }
      }
      prev[self] = {tf, cr, st};
      // Every change of the script's shot-end state words (822AC430..822AC538 reads them), to compare a 60 fps shot
      // end with a stuck one.
      if (REXCVAR_GET(ufc3_shot_watch)) {
        static constexpr uint32_t kOffs[] = {12, 264, 272, 276, 280, 284, 320, 324, 340, 344, 348, 352, 692, 696, 700,
                                             704, 728, 744, 788, 792, 796, 800, 920, 924, 928, 932, 936, 940,
                                             6884, 6888, 6892, 6896};
        static std::map<uint32_t, std::array<uint32_t, std::size(kOffs)>> last_words;
        std::array<uint32_t, std::size(kOffs)> cur{};
        for (size_t k = 0; k < std::size(kOffs); ++k) cur[k] = REX_LOAD_U32(self + kOffs[k]);
        auto lw = last_words.find(self);
        if (lw != last_words.end()) {
          std::string ch;
          for (size_t k = 0; k < std::size(kOffs); ++k)
            if (cur[k] != lw->second[k]) ch += fmt::format(" +{}:{:08X}->{:08X}", kOffs[k], lw->second[k], cur[k]);
          static int n = 0;
          if (!ch.empty() && n++ < 600)
            REXLOG_INFO("[shotword] obj {:08X} timer {:.2f} vt84 {:08X} kind {} cam {:08X} cam-vt {:08X}{}", self, tf,
                        REX_LOAD_U32(REX_LOAD_U32(self) + 84),
                        REX_LOAD_U32(self + 16) ? REX_LOAD_U8(REX_LOAD_U32(self + 16) + 1912) : 255u,
                        REX_LOAD_U32(self + 8), REX_LOAD_U32(self + 8) ? REX_LOAD_U32(REX_LOAD_U32(self + 8)) : 0u, ch);
        }
        last_words[self] = cur;
        // The shot's actors (list +40, element +12; sub_822A2FC8: the shot is done when every actor's +948 is 0).
        std::string actors;
        int count = 0;
        for (uint32_t node = REX_LOAD_U32(self + 40); node && count < 12; node = REX_LOAD_U32(node + 4), ++count) {
          const uint32_t actor = REX_LOAD_U32(node + 12);
          if (actor) actors += fmt::format(" {:08X}/vt{:08X}/u{:08X}/b{}", actor, REX_LOAD_U32(actor),
                                           REX_LOAD_U32(REX_LOAD_U32(actor) + 36), REX_LOAD_U32(actor + 948));
        }
        static std::map<uint32_t, std::string> last_actors;
        static int na = 0;
        if (last_actors[self] != actors && na++ < 400) {
          REXLOG_INFO("[shotactors] obj {:08X} timer {:.2f}{}", self, tf, actors);
          last_actors[self] = actors;
        }
      }
      // Shot kind 4 (822AC038): the shot ends when [+8]->vtable+44(-4) says done. Log that object's type and check
      // function once per object (PRIDE opening shot 2 ran 8999 frames at 240 vs 114 at 60).
      if (REXCVAR_GET(ufc3_shot_watch)) {
        const uint32_t p16 = REX_LOAD_U32(self + 16);
        if (p16 && REX_LOAD_U8(p16 + 1912) == 4) {
          static std::map<uint32_t, int> seen8;
          const uint32_t o8 = REX_LOAD_U32(self + 8);
          if (o8 && seen8[o8]++ == 0) {
            const uint32_t vt8 = REX_LOAD_U32(o8);
            REXLOG_INFO("[shotkind4] obj {:08X} timer {:.2f} player {:08X} vt {:08X} done-check {:08X} vt+64 {:08X} "
                        "arg {:08X}",
                        self, tf, o8, vt8, REX_LOAD_U32(vt8 + 44), REX_LOAD_U32(vt8 + 64),
                        REX_LOAD_U32(REX_LOAD_U32(p16 + 4) + 1876));
          }
        }
      }
      // The shot end check (822AC4B0..822AC538): +344 = id of a cue started through the global at 0x83574A14
      // (vtable 140 start, 144 finished?), which forwards to element [+28][id] and its vtable 136/144.
      if (REXCVAR_GET(ufc3_shot_watch)) {
        static std::map<uint32_t, uint32_t> last_id;
        const uint32_t id = REX_LOAD_U32(self + 344);
        auto li = last_id.find(self);
        if (li == last_id.end() || li->second != id) {
          last_id[self] = id;
          const uint32_t mgr = REX_LOAD_U32(0x83574A14);
          uint32_t elem = 0, vt = 0, f136 = 0, f144 = 0;
          if (mgr && id < 65534 && REX_LOAD_U32(mgr + 28) && (id & 0xFFFF) < REX_LOAD_U16(mgr + 24)) {
            elem = REX_LOAD_U32(REX_LOAD_U32(mgr + 28) + (id & 0xFFFF) * 4);
            if (elem) {
              vt = REX_LOAD_U32(elem);
              f136 = REX_LOAD_U32(vt + 136);
              f144 = REX_LOAD_U32(vt + 144);
            }
          }
          REXLOG_INFO("[shotcue] obj {:08X} timer {:.2f} id {} elem {:08X} vt {:08X} start {:08X} done {:08X} s796 {:.2f}",
                      self, tf, id, elem, vt, f136, f144, [&] {
                        const uint32_t v = REX_LOAD_U32(self + 796);
                        float x;
                        std::memcpy(&x, &v, 4);
                        return x;
                      }());
        }
      }
    }
    // Once a second: the script object's timer (+1972), its compare value (+316), state (+340) and the
    // calls / summed step since the last line, to line a full-rate walkout up with the 30 fps one.
    static auto last = std::chrono::steady_clock::now();
    static uint32_t calls = 0;
    static double sum = 0;
    ++calls;
    const double step_in = ctx.f1.f64;
    const double fixed = (step_in == 1.0) ? ufc3_anim_step::FixedFrameStep(base, 2) : -1;
    sum += fixed > 0 ? fixed : step_in;
    const auto now = std::chrono::steady_clock::now();
    if (now - last >= std::chrono::seconds(1)) {
      const uint32_t self = ctx.r3.u32;
      uint32_t t, c;
      t = REX_LOAD_U32(self + 1972);
      c = REX_LOAD_U32(self + 316);
      float tf, cf;
      std::memcpy(&tf, &t, 4);
      std::memcpy(&cf, &c, 4);
      REXLOG_INFO("[scripttime] obj {:08X} timer {:.2f} compare {:.2f} state {} calls {} step_sum {:.3f}", self, tf,
                  cf, REX_LOAD_U32(self + 340), calls, sum);
      last = now;
      calls = 0;
      sum = 0;
    }
  }
  // Whole steps, as on the console (runs ufc-fps-stime-*): the script's segments end on checks that only work
  // with whole-frame timer values, so fractional steps (0.21) ran past them and the walkout played 80 s instead
  // of 73. The real frame's share is carried per script object and the update runs with whole frames only;
  // on frames in between it is not called, and the caller gets the same "finished" flag it returns
  // (+12 == 2) without it.
  if (ctx.f1.f64 == 1.0) {
    if (const double step = ufc3_anim_step::FixedFrameStep(base, 2); step > 0 && !REXCVAR_GET(ufc3_script_whole_steps)) {
      ctx.f1.f64 = step;  // every real frame, fractional; events deduplicated in sub_822A6210 below
    } else if (step > 0) {
      static std::map<uint32_t, double> carry;
      double& acc = carry[ctx.r3.u32];
      acc += step;
      bool run_now = false;
      if (acc < 1.0) {
        // A skip press on this in-between frame: catch it now (see sub_822A4900 above) and run the update.
        const uint32_t self = ctx.r3.u32;
        if (ufc3_skiplatch::g_asks[self] && !(REXCVAR_GET(ufc3_scene_fix_off) & 256)) {
          PPCContext saved = ctx;
          ctx.r3.u64 = self;
          ufc3_opening::Advance(ctx, base, self);
          const bool pressed = ctx.r3.u32 != 0;
          ctx = saved;
          if (pressed) {
            ufc3_skiplatch::g_pending[self] = true;
            run_now = true;
          }
        }
        if (!run_now) {
          ctx.r3.u64 = REX_LOAD_U32(ctx.r3.u32 + 12) == 2 ? 1 : 0;
          return;
        }
        acc = 1.0;
      }
      const double whole = std::floor(acc);
      acc -= whole;
      ctx.f1.f64 = whole;
    }
  }
  const uint32_t self = ctx.r3.u32;
  const uint32_t outer = ufc3_skiplatch::g_in_update;
  ufc3_skiplatch::g_in_update = self;
  ufc3_skiplatch::g_asks[self] = false;
  __imp__sub_822ABF60(ctx, base);
  ufc3_skiplatch::g_in_update = outer;
  ufc3_skiplatch::g_pending[self] = false;  // a press the update did not ask for is dropped, as on the console
}
