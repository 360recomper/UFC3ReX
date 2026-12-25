// ufc3 - gameplay sliders, backend (cvars a menu binds to). FINDINGS-slider-backend.md, plan FINDINGS-sliders.md.
//
// Each slider is a double cvar, 1.0 = stock, clamped, read on every use (the cuts.h pattern). At 1.0 the hooks
// return the game's own value untouched. Not gated on the mod pack. Online lockstep: both peers need the same values.
//
// User / CPU split: a corner is the user's when its match-settings record has a pad (0x83541FE0 + side*20712 + 4 >= 0;
// -1 = CPU; the quick fight's pad: key writes the same field). The side of a fighter is fighter+1636. Rule: the
// effective k = plain cvar x the _user or _cpu cvar of the side that ACTS (damage: the attacker; stamina: the fighter
// itself; toughness / stamina pool: the fighter itself). So a menu can expose only the plain cvars, only the split
// ones, or both; all default 1.0.
// Red / blue corner layer (user 11-23, for CPU vs CPU where user/cpu can't tell the corners apart): side 0 = red, 1 =
// blue (the quick fight's pad:red writes side 0). k = plain x user/cpu x _red/_blue of the same acting side, each
// clamped to the slider's range; the product is not clamped again.
//
// Strike damage per zone (sub_82C7A2C8 stand-up/clinch, sub_82C7AB68 the other strike path; both loop over the
// defender's 7 zones, r30 = zone, r31 = defender). Zone damage = int(sub_82EDB768(...) x weight[zone]) -> zone health
// (fighter+3904+4z, the KO meter) via sub_82EE8580 / sub_82C76338. Hooked at LR 0x82C7A794, 0x82C7A8C8, 0x82C7B0DC.
// Zones: 0 head (chin stat), 1-2 body, 3-4 arms (guard; follow the body slider), 5-6 legs (GUESS, rarely hit by the CPU).
//
// Stamina (fighter+3868 now / +3856 max / +3872 long-term): sub_82C79B98 (short) and sub_82C79DB8 (long) take the delta
// in f1 (r3 = fighter). Own actions drain, a per-frame call recovers, and four strike-path calls take stamina from
// the fighter who was hit (HitLr). The inner calls of sub_82C79DB8 into sub_82C79B98 (0x82C79E80, 0x82C7A050) pass an
// already scaled delta on and are skipped.
//
// Fighter init sub_82C75BE8 (r31 = fighter+3824): stamina max = sub_82EE7778 (LR 0x82C75C98; long-term 0x82C75CB8), zone health max =
// sub_82EE7880 (head), 7A50 x2 (body), 7968 x2 (arms), 7B38 x2 (legs) at LR 0x82C75CCC..0x82C75D14. Those apply from
// the next fight (or round load) on.
//
//   cvar                       range    label
//   ufc3_dmg_head/body/legs    0.25-4   Head / body / leg strike damage (live)
//   ufc3_dmg_user / _cpu       0.25-4   Strike damage dealt by the user / the CPU (live)
//   ufc3_stamina_drain[_user|_cpu]     0.25-4  Stamina use by own actions (live)
//   ufc3_stamina_recovery[_user|_cpu]  0.25-4  Stamina recovery (live)
//   ufc3_hit_stamina           0-4      Stamina lost when hit (live)
//   ufc3_toughness[_user|_cpu] 0.5-2    Zone health (KO resistance) (next fight)
//   ufc3_stamina_max[_user|_cpu] 0.5-2  Stamina pool (next fight)
//   ufc3_td_offense[_user|_cpu] 0.25-4  Takedown attack (live)
//   ufc3_td_defense[_user|_cpu] 0.25-4  Takedown defence (live)
//   every slider above (dmg = ufc3_dmg_red/_blue) also has _red / _blue, same range, the corner that acts
//   ufc3_slider_trace          bool     Debug: [slider] log lines (off)
//
// sub_82C79B98 / sub_82C79DB8 / sub_82C8B4A0 also have counters in the walkout-skip trace (skip_trace_calls.h, kept
// by tools/gen_skip_trace.py SHARED); the hooks here bump them so that trace keeps working.

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "quick_fight.h"  // ufc3_quick::Readable / Since
#include "legend_power.h"  // signature strike power (one fighter, one move)
#include "skip_trace.h"  // ufc3_skip_trace::g_calls / kAddr

REXCVAR_DEFINE_BOOL(ufc3_slider_trace, false, "ufc3", "Debug: log what the gameplay sliders change ([slider] lines)");
REXCVAR_DEFINE_DOUBLE(ufc3_dmg_head, 1.0, "ufc3", "Gameplay slider: head strike damage, 1 = stock (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_dmg_body, 1.0, "ufc3", "Gameplay slider: body strike damage, 1 = stock (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_dmg_legs, 1.0, "ufc3", "Gameplay slider: leg strike damage, 1 = stock (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_dmg_user, 1.0, "ufc3", "Gameplay slider: strike damage dealt by the user, x the zone sliders (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_dmg_cpu, 1.0, "ufc3", "Gameplay slider: strike damage dealt by the CPU, x the zone sliders (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_drain, 1.0, "ufc3", "Gameplay slider: stamina used by own actions, 1 = stock (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_drain_user, 1.0, "ufc3", "Gameplay slider: stamina use, user corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_drain_cpu, 1.0, "ufc3", "Gameplay slider: stamina use, CPU corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_recovery, 1.0, "ufc3", "Gameplay slider: stamina recovery speed, 1 = stock (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_recovery_user, 1.0, "ufc3", "Gameplay slider: stamina recovery, user corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_recovery_cpu, 1.0, "ufc3", "Gameplay slider: stamina recovery, CPU corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_hit_stamina, 1.0, "ufc3", "Gameplay slider: stamina lost when hit, 1 = stock (0-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_toughness, 1.0, "ufc3", "Gameplay slider: zone health / KO resistance, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_toughness_user, 1.0, "ufc3", "Gameplay slider: toughness, user corner, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_toughness_cpu, 1.0, "ufc3", "Gameplay slider: toughness, CPU corner, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_max, 1.0, "ufc3", "Gameplay slider: stamina pool, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_max_user, 1.0, "ufc3", "Gameplay slider: stamina pool, user corner, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_max_cpu, 1.0, "ufc3", "Gameplay slider: stamina pool, CPU corner, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_offense, 1.0, "ufc3", "Gameplay slider: takedown attack strength, 1 = stock (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_offense_user, 1.0, "ufc3", "Gameplay slider: takedown attack, user corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_offense_cpu, 1.0, "ufc3", "Gameplay slider: takedown attack, CPU corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_defense, 1.0, "ufc3", "Gameplay slider: takedown defence strength, 1 = stock (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_defense_user, 1.0, "ufc3", "Gameplay slider: takedown defence, user corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_defense_cpu, 1.0, "ufc3", "Gameplay slider: takedown defence, CPU corner (0.25-4)");
// Red / blue corner layer.
REXCVAR_DEFINE_DOUBLE(ufc3_dmg_red, 1.0, "ufc3", "Gameplay slider: strike damage dealt by the red corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_dmg_blue, 1.0, "ufc3", "Gameplay slider: strike damage dealt by the blue corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_drain_red, 1.0, "ufc3", "Gameplay slider: stamina use, red corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_drain_blue, 1.0, "ufc3", "Gameplay slider: stamina use, blue corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_recovery_red, 1.0, "ufc3", "Gameplay slider: stamina recovery, red corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_recovery_blue, 1.0, "ufc3", "Gameplay slider: stamina recovery, blue corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_hit_stamina_red, 1.0, "ufc3", "Gameplay slider: stamina lost when hit, red corner (0-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_hit_stamina_blue, 1.0, "ufc3", "Gameplay slider: stamina lost when hit, blue corner (0-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_toughness_red, 1.0, "ufc3", "Gameplay slider: toughness, red corner, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_toughness_blue, 1.0, "ufc3", "Gameplay slider: toughness, blue corner, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_max_red, 1.0, "ufc3", "Gameplay slider: stamina pool, red corner, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_stamina_max_blue, 1.0, "ufc3", "Gameplay slider: stamina pool, blue corner, next fight (0.5-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_offense_red, 1.0, "ufc3", "Gameplay slider: takedown attack, red corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_offense_blue, 1.0, "ufc3", "Gameplay slider: takedown attack, blue corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_defense_red, 1.0, "ufc3", "Gameplay slider: takedown defence, red corner (0.25-4)");
REXCVAR_DEFINE_DOUBLE(ufc3_td_defense_blue, 1.0, "ufc3", "Gameplay slider: takedown defence, blue corner (0.25-4)");

namespace ufc3_sliders {

constexpr uint32_t kSettings = 0x83541FE0;
constexpr uint32_t kCorner = 20712;

// Walkout-skip trace counter of a function this header replaces (index looked up in its address table).
inline void SkipCount(uint32_t addr) {
  if (!REXCVAR_GET(ufc3_skip_trace)) return;
  const uint32_t* end = ufc3_skip_trace::kAddr + ufc3_skip_trace::kCount;
  const uint32_t* it = std::lower_bound(ufc3_skip_trace::kAddr, end, addr);
  if (it != end && *it == addr) ufc3_skip_trace::g_calls[it - ufc3_skip_trace::kAddr].fetch_add(1, std::memory_order_relaxed);
}

inline uint32_t L32(uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return _byteswap_ulong(v);
}
inline float LF(uint8_t* b, uint32_t a) {
  uint32_t u = L32(b, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void Store32(uint8_t* b, uint32_t a, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(b + a, &v, 4);
}

inline double Clamp(double k, double lo = 0.25, double hi = 4.0) { return std::clamp(k, lo, hi); }

// -1 = unknown, 0 / 1 = side.
inline int SideOf(uint8_t* b, uint32_t fighter) {
  if (fighter < 0x10000 || !ufc3_quick::Readable(b, fighter + 1636, 4)) return -1;
  uint32_t s = ufc3_sliders::L32(b, fighter + 1636);
  return s < 2 ? static_cast<int>(s) : -1;
}
inline bool IsUser(uint8_t* b, int side) {
  if (side < 0) return false;
  return static_cast<int32_t>(ufc3_sliders::L32(b, kSettings + side * kCorner + 4)) >= 0;
}
// Open weight size factor of the acting side (size_matters.h, needs titles.h); null = none.
enum SizeOf { kSizeStrike, kSizeTakedown };
inline double (*g_size_k)(uint8_t*, int, int) = nullptr;
// The _user / _cpu factor x the _red / _blue factor for a side (1.0 when the side is unknown).
inline double SideK(uint8_t* b, int side, double user, double cpu, double red, double blue, double lo = 0.25,
                    double hi = 4.0) {
  if (side < 0) return 1.0;
  return Clamp(IsUser(b, side) ? user : cpu, lo, hi) * Clamp(side == 0 ? red : blue, lo, hi);
}
inline const char* CornerName(int side) { return side == 0 ? "red" : side == 1 ? "blue" : "?"; }

inline double ZoneK(uint32_t zone) {
  switch (zone) {
    case 0: return Clamp(REXCVAR_GET(ufc3_dmg_head));
    case 5:
    case 6: return Clamp(REXCVAR_GET(ufc3_dmg_legs));
    case 1:
    case 2:
    case 3:
    case 4: return Clamp(REXCVAR_GET(ufc3_dmg_body));
    default: return 1.0;
  }
}

inline bool TraceBudget() {
  static std::atomic<int> n{0};
  return ++n <= 4000;
}

// Stamina taken from the fighter who was hit (strike paths).
inline bool HitLr(uint32_t lr) { return lr == 0x82C7AA30 || lr == 0x82C7AAA8 || lr == 0x82C7B218 || lr == 0x82C7B238; }

// Per-caller sums for the trace, per corner, printed every 10 s with the corner's stamina now / max / long-term.
struct Agg {
  uint32_t lr = 0;
  int n = 0;
  double neg = 0, pos = 0;
};
inline void TraceDelta(uint8_t* b, int id, const char* what, uint32_t f, uint32_t lr, double d) {
  static std::mutex mu;
  static Agg tables[2][3][64];
  static uint32_t fighters[3] = {};
  static uint64_t nexts[2] = {};
  int side = SideOf(b, f);
  int c = side < 0 ? 2 : side;
  uint64_t& next = nexts[id & 1];
  std::lock_guard<std::mutex> lk(mu);
  Agg* a = tables[id & 1][c];
  if (side >= 0) fighters[c] = f;
  Agg* s = nullptr;
  for (int i = 0; i < 64; ++i)
    if (a[i].lr == lr || !a[i].lr) { s = &a[i]; break; }
  if (s) {
    s->lr = lr;
    ++s->n;
    (d < 0 ? s->neg : s->pos) += d;
  }
  uint64_t now = GetTickCount64();
  if (now < next) return;
  next = now + 10000;
  for (int k = 0; k < 3; ++k) {
    std::string out;
    double neg = 0, pos = 0;
    for (int i = 0; i < 64; ++i)
      if (const Agg& e = tables[id & 1][k][i]; e.lr) {
        out += fmt::format(" {:08X}:n{}/{:.0f}/+{:.0f}", e.lr, e.n, e.neg, e.pos);
        neg += e.neg;
        pos += e.pos;
      }
    if (out.empty()) continue;
    std::string st;
    if (uint32_t g = fighters[k]; k < 2 && g && ufc3_quick::Readable(b, g + 3856, 20))
      st = fmt::format(" stamina {:.0f}/{:.0f} long {:.0f}", LF(b, g + 3868), LF(b, g + 3856), LF(b, g + 3872));
    REXLOG_INFO("[slider] {:.1f} s {} corner {} total {:.0f}/+{:.0f}{} by caller (n/neg/pos since start):{}",
                ufc3_quick::Since(), what, CornerName(k), neg, pos, st, out);
  }
}

// k for a stamina delta of fighter f.
inline double StaminaK(uint8_t* b, uint32_t f, uint32_t lr, double d) {
  int side = SideOf(b, f);
  if (HitLr(lr))
    return Clamp(REXCVAR_GET(ufc3_hit_stamina), 0.0, 4.0) *
           (side < 0 ? 1.0 : Clamp(side == 0 ? REXCVAR_GET(ufc3_hit_stamina_red) : REXCVAR_GET(ufc3_hit_stamina_blue), 0.0, 4.0));
  if (d < 0)
    return Clamp(REXCVAR_GET(ufc3_stamina_drain)) *
           SideK(b, side, REXCVAR_GET(ufc3_stamina_drain_user), REXCVAR_GET(ufc3_stamina_drain_cpu),
                 REXCVAR_GET(ufc3_stamina_drain_red), REXCVAR_GET(ufc3_stamina_drain_blue));
  return Clamp(REXCVAR_GET(ufc3_stamina_recovery)) *
         SideK(b, side, REXCVAR_GET(ufc3_stamina_recovery_user), REXCVAR_GET(ufc3_stamina_recovery_cpu),
               REXCVAR_GET(ufc3_stamina_recovery_red), REXCVAR_GET(ufc3_stamina_recovery_blue));
}

// Fighter init: side of the fighter whose block (fighter+3824) is r31.
inline int InitSide(uint8_t* b, uint32_t r31) { return r31 >= 3824 ? SideOf(b, r31 - 3824) : -1; }

}  // namespace ufc3_sliders

REX_EXTERN(__imp__sub_82C79B98);
REX_EXTERN(__imp__sub_82C79DB8);

// Short-term stamina (fighter+3868): delta in f1, r3 = fighter.
extern "C" REX_FUNC(sub_82C79B98) {
  ufc3_sliders::SkipCount(0x82C79B98);
  uint32_t lr = uint32_t(ctx.lr);
  double d = ctx.f1.f64;
  if (lr != 0x82C79E80 && lr != 0x82C7A050) {  // inner calls of sub_82C79DB8: already scaled there
    double k = ufc3_sliders::StaminaK(base, ctx.r3.u32, lr, d);
    if (k != 1.0) ctx.f1.f64 = static_cast<float>(d * k);
  }
  if (REXCVAR_GET(ufc3_slider_trace)) ufc3_sliders::TraceDelta(base, 0, "stamina+3868", ctx.r3.u32, lr, d);
  __imp__sub_82C79B98(ctx, base);
}

// Long-term stamina (fighter+3872): delta in f1, r3 = fighter.
extern "C" REX_FUNC(sub_82C79DB8) {
  ufc3_sliders::SkipCount(0x82C79DB8);
  uint32_t lr = uint32_t(ctx.lr);
  double d = ctx.f1.f64;
  double k = ufc3_sliders::StaminaK(base, ctx.r3.u32, lr, d);
  if (k != 1.0) ctx.f1.f64 = static_cast<float>(d * k);
  if (REXCVAR_GET(ufc3_slider_trace)) ufc3_sliders::TraceDelta(base, 1, "stamina+3872", ctx.r3.u32, lr, d);
  __imp__sub_82C79DB8(ctx, base);
}

REX_EXTERN(__imp__sub_82EDB768);

// Five-factor product: per-zone strike damage at the three zone-loop calls (r30 = zone, r31 = defender).
extern "C" REX_FUNC(sub_82EDB768) {
  uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_82EDB768(ctx, base);
  if (lr != 0x82C7A794 && lr != 0x82C7A8C8 && lr != 0x82C7B0DC) return;
  namespace sl = ufc3_sliders;
  uint32_t zone = ctx.r30.u32, def = ctx.r31.u32;
  int dside = sl::SideOf(base, def);
  int aside = dside < 0 ? -1 : 1 - dside;
  double k = sl::ZoneK(zone) * sl::SideK(base, aside, REXCVAR_GET(ufc3_dmg_user), REXCVAR_GET(ufc3_dmg_cpu),
                                         REXCVAR_GET(ufc3_dmg_red), REXCVAR_GET(ufc3_dmg_blue));
  k *= ufc3_legend_power::K(base, def, ctx.r21.u32,
                            [](uint8_t* b, uint32_t a, uint32_t n) { return ufc3_quick::Readable(b, a, n); });
  if (sl::g_size_k) k *= sl::g_size_k(base, aside, sl::kSizeStrike);
  double in = ctx.f1.f64;
  if (k != 1.0) ctx.f1.f64 = static_cast<float>(in * k);
  if (REXCVAR_GET(ufc3_slider_trace) && sl::TraceBudget()) {
    REXLOG_INFO("[slider] {:.1f} s zone dmg from {:08X} zone {} defender side {} (attacker {}) hit {:08X} {:.3f} -> {:.3f} "
                "(k {:.2f}) def stamina {:.1f} head {}",
                ufc3_quick::Since(), lr, zone, dside, sl::IsUser(base, aside) ? "user" : "cpu", ctx.r21.u32, in, ctx.f1.f64,
                k, ufc3_sliders::LF(base, def + 3868), static_cast<int32_t>(ufc3_sliders::L32(base, def + 3904)));
  }
}

// Fighter init getters.
REX_EXTERN(__imp__sub_82EE7778);
extern "C" REX_FUNC(sub_82EE7778) {  // stamina max (float)
  uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_82EE7778(ctx, base);
  // 0x82C75C98: max (copied to +3860 / +3864 cap / +3868 now); 0x82C75CB8: long-term +3872 (through the thunk
  // sub_82EE7878 = b sub_82EE7778, so the LR is the init's own).
  if (lr != 0x82C75C98 && lr != 0x82C75CB8) return;
  namespace sl = ufc3_sliders;
  int side = sl::InitSide(base, ctx.r31.u32);
  double k = sl::Clamp(REXCVAR_GET(ufc3_stamina_max), 0.5, 2.0) *
             sl::SideK(base, side, REXCVAR_GET(ufc3_stamina_max_user), REXCVAR_GET(ufc3_stamina_max_cpu),
                       REXCVAR_GET(ufc3_stamina_max_red), REXCVAR_GET(ufc3_stamina_max_blue), 0.5, 2.0);
  double in = ctx.f1.f64;
  if (k != 1.0) ctx.f1.f64 = static_cast<float>(in * k);
  if (REXCVAR_GET(ufc3_slider_trace))
    REXLOG_INFO("[slider] stamina max side {} ({}) {:.1f} -> {:.1f}", side, sl::IsUser(base, side) ? "user" : "cpu", in,
                ctx.f1.f64);
}

namespace ufc3_sliders {
// Zone health max (int in r3) at fighter init.
inline void Toughness(PPCContext& ctx, uint8_t* b, uint32_t lr) {
  if (lr < 0x82C75CCC || lr > 0x82C75D14) return;
  int side = InitSide(b, ctx.r31.u32);
  double k = Clamp(REXCVAR_GET(ufc3_toughness), 0.5, 2.0) *
             SideK(b, side, REXCVAR_GET(ufc3_toughness_user), REXCVAR_GET(ufc3_toughness_cpu),
                   REXCVAR_GET(ufc3_toughness_red), REXCVAR_GET(ufc3_toughness_blue), 0.5, 2.0);
  int32_t in = ctx.r3.s32;
  if (k != 1.0) ctx.r3.s64 = static_cast<int32_t>(in * k + 0.5);
  if (REXCVAR_GET(ufc3_slider_trace))
    REXLOG_INFO("[slider] zone max from {:08X} side {} ({}) {} -> {}", lr, side, IsUser(b, side) ? "user" : "cpu", in,
                ctx.r3.s32);
}
}  // namespace ufc3_sliders

#define UFC3_SLIDER_TOUGH(ADDR)                 \
  REX_EXTERN(__imp__sub_##ADDR);                \
  extern "C" REX_FUNC(sub_##ADDR) {             \
    uint32_t lr = uint32_t(ctx.lr);             \
    __imp__sub_##ADDR(ctx, base);               \
    ufc3_sliders::Toughness(ctx, base, lr);     \
  }
UFC3_SLIDER_TOUGH(82EE7880)  // head
UFC3_SLIDER_TOUGH(82EE7A50)  // body
UFC3_SLIDER_TOUGH(82EE7968)  // arms
UFC3_SLIDER_TOUGH(82EE7B38)  // legs
#undef UFC3_SLIDER_TOUGH

// ---- Takedowns ----
// sub_82C8B4A0(score, attacker, ...) sums the takedown contest: score+4 = attack (ratings x R weights: sub_82C89C30,
// 82C8A088, 82C8A210 strength x R+0x76C, 82C8A198 TD offence x R+0x774, a random part sub_82EE3808, ...), score+8 =
// defence (82C8A3F8, 82C8A620 strength x R+0x770, 82C8A5A0 TD defence (sub_82EE6288) x R+0x778, ...). The outcome
// sub_82C89720 takes attack - defence: >= 0 = the takedown lands (codes 10 / 17 / 18), < 0 = stuffed (9); a second
// mode passes |diff| and its sign to sub_82EDDDF0. So a bigger attack total = more takedowns. The hook scales the two
// totals after the sum: attack x offence k (attacker's side), defence x defence k (the other side).
// Also a walkout-skip counter (gen_skip_trace.py SHARED).
REX_EXTERN(__imp__sub_82C8B4A0);

extern "C" REX_FUNC(sub_82C8B4A0) {
  ufc3_sliders::SkipCount(0x82C8B4A0);
  namespace sl = ufc3_sliders;
  uint32_t score = ctx.r3.u32;
  int aside = sl::SideOf(base, ctx.r4.u32);
  int dside = aside < 0 ? -1 : 1 - aside;
  __imp__sub_82C8B4A0(ctx, base);
  double ko = sl::Clamp(REXCVAR_GET(ufc3_td_offense)) *
              sl::SideK(base, aside, REXCVAR_GET(ufc3_td_offense_user), REXCVAR_GET(ufc3_td_offense_cpu),
                        REXCVAR_GET(ufc3_td_offense_red), REXCVAR_GET(ufc3_td_offense_blue));
  double kd = sl::Clamp(REXCVAR_GET(ufc3_td_defense)) *
              sl::SideK(base, dside, REXCVAR_GET(ufc3_td_defense_user), REXCVAR_GET(ufc3_td_defense_cpu),
                        REXCVAR_GET(ufc3_td_defense_red), REXCVAR_GET(ufc3_td_defense_blue));
  if (sl::g_size_k) ko *= sl::g_size_k(base, aside, sl::kSizeTakedown);
  if (score < 0x10000) return;
  int32_t a = static_cast<int32_t>(ufc3_sliders::L32(base, score + 4)), d = static_cast<int32_t>(ufc3_sliders::L32(base, score + 8));
  int32_t a2 = a, d2 = d;
  if (ko != 1.0) a2 = static_cast<int32_t>(a * ko + (a >= 0 ? 0.5 : -0.5));
  if (kd != 1.0) d2 = static_cast<int32_t>(d * kd + (d >= 0 ? 0.5 : -0.5));
  if (a2 != a) sl::Store32(base, score + 4, static_cast<uint32_t>(a2));
  if (d2 != d) sl::Store32(base, score + 8, static_cast<uint32_t>(d2));
  if (REXCVAR_GET(ufc3_slider_trace))
    REXLOG_INFO("[slider] {:.1f} s takedown contest attacker side {} ({}): attack {} -> {} (k {:.2f}), defence {} -> {} (k {:.2f})",
                ufc3_quick::Since(), aside, sl::IsUser(base, aside) ? "user" : "cpu", a, a2, ko, d, d2, kd);
}
