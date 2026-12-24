// ufc3 - gameplay cuts and bleeding (FINDINGS-damage.md "## DMG5", item DMG6).
// These change the fight itself, unlike ufc3_blood (visual only, src/blood.h).
//
// sub_82C73028 (OnHit: damage object, attacker, hit, zone 0..7) fills the zone's
// meter, then sub_82C72858 rolls the cut for zones 1-7 (chance from sub_82C70588)
// and sub_82C71A70 opens the forehead from its meter alone. A new cut goes through
// StartBleed sub_82C6F700: a delay, then sub_82C722C0 adds bleed points every
// interval; hits on an open cut add more (sub_82C71FB8).
//
// Two rates each (user 2026-11-05: gloved slightly above the original, bare knuckle is the
// bloody mode): ufc3_cut_rate / ufc3_bleed_rate for gloves, ufc3_bk_cut_rate /
// ufc3_bk_bleed_rate for bare hands and wraps.
// Cut rate (0.25-5, 1 = stock): cut chance x k (bare: cheeks / bridge x their boost on top).
// Forehead rate (0.25-5): forehead meter x k (ufc3_forehead_rate / ufc3_bk_forehead_rate).
// Bleed rate (0.25-5, 1 = stock): points per interval x k, delay / k, per-hit
// bleed x k. The interval stays stock.
// sub_82B3FA48 is no online check (DMG5 thought so): it returns 1 in offline fights.
//
// Doctor (sub_82B47BD0 is the gate, called after every cut roll that passes): it reads
// [0x8333B71C] (+0x166C; DMG5 had this one wrong as +0x1670). sub_82ED9FA0 sets it
// to 1 and only the modes in sub_82230488's cases 10, 13, 14 and 27 clear it. Past
// the gate, on an eye slot (1-4): with that eye at severity 2, a roll at [0x8333B724]
// / [0x8333B728] percent (static 0.5 / 0.75) brings the first visit. After it, cut
// rolls passed on the same eye side take the hit's damage from fighter+0xF90 (120);
// at 0 the fight stops.
// ufc3_doctor_stoppage = off | stock | on (menu DOCTOR STOPPAGES OFF / RARE / OFTEN): on keeps the gate open and rolls
// at ufc3_doctor_chance percent; off closes it (no visit, so no stoppage).
//
// CUTS (GLOVES) row (SLIDERS-SPARE-SLOTS 12-05): ufc3_cuts_gloves 0-3 = OFF / LOW / NORMAL / HIGH scales the three
// gloved rates (cut, bleed, forehead) by 0 / 1/3 / 1 / 5/3. NORMAL = the rates as set (1.5 / 1.5 / 2.5); HIGH = cut 2.5,
// still under bare knuckle's 3. OFF = no cut roll and no forehead meter. Bare knuckle ignores it.

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "bare_knuckle.h"
#include "mod_pack.h"

REXCVAR_DEFINE_DOUBLE(ufc3_cut_rate, 1.5, "ufc3", "Gameplay, gloves: how easily cuts open, 1 = stock (0.25-5)");
REXCVAR_DEFINE_DOUBLE(ufc3_bleed_rate, 1.5, "ufc3", "Gameplay, gloves: how fast cuts bleed, 1 = stock (0.25-5)");
REXCVAR_DEFINE_DOUBLE(ufc3_bk_cut_rate, 3.0, "ufc3", "Gameplay, bare knuckle: how easily cuts open, 1 = stock (0.25-5)");
REXCVAR_DEFINE_DOUBLE(ufc3_bk_bleed_rate, 1.5, "ufc3", "Gameplay, bare knuckle: how fast cuts bleed, 1 = stock (0.25-5)");
REXCVAR_DEFINE_STRING(ufc3_doctor_stoppage, "stock", "ufc3",
                      "Gameplay: off (no doctor checks), stock, or on (doctor checks stay allowed and roll at "
                      "ufc3_doctor_chance percent)");
REXCVAR_DEFINE_INT32(ufc3_cuts_gloves, 2, "ufc3",
                     "Gameplay, gloves: CUTS level 0 off, 1 low (1/3), 2 normal (the gloved rates as set), 3 high (5/3)");
REXCVAR_DEFINE_DOUBLE(ufc3_doctor_chance, 5.0, "ufc3", "Doctor visit chance in percent when ufc3_doctor_stoppage = on");
REXCVAR_DEFINE_BOOL(ufc3_cut_force, false, "ufc3", "Debug: every head hit that can cut opens a cut");
REXCVAR_DEFINE_INT32(ufc3_doctor_left, 0, "ufc3", "Debug: after a doctor visit, cap the damage left until the stoppage (0 = stock)");
REXCVAR_DEFINE_BOOL(ufc3_cut_ramp, true, "ufc3", "Cut chance boost follows the strike's value: light strikes little, heavy ones more (off = flat)");
REXCVAR_DEFINE_BOOL(ufc3_cut_trace, false, "ufc3", "Log cuts, bleed points and doctor checks ([cut] lines; debug)");
// Forehead (blood-cuts-1114, advisor review B2a): the forehead has no roll, only its meter (first cut at 600 points), so
// it used the cut rate as the meter gain. When the defaults went from 5 to bare 3 / gloves 1.5 the forehead needed 200 /
// 400 raw damage instead of 120 and forehead cuts became rare. Own rates now; forehead cuts never reach the doctor
// (eye slots only).
REXCVAR_DEFINE_DOUBLE(ufc3_forehead_rate, 2.5, "ufc3", "Gameplay, gloves: how fast the forehead cuts open, 1 = stock (0.25-5)");
REXCVAR_DEFINE_DOUBLE(ufc3_bk_forehead_rate, 5.0, "ufc3",
                      "Gameplay, bare knuckle: how fast the forehead cuts open, 1 = stock (0.25-5)");
// Cheek and bridge cuts are rare by stock design (rule block: cheeks 0.005 / 0.001 vs eyes 0.02 / 0.015). Bare knuckle
// multiplies their chance on top of the cut rate, so cuts land in more places than the eyes.
REXCVAR_DEFINE_DOUBLE(ufc3_bk_cheek_boost, 3.0, "ufc3", "Gameplay, bare knuckle: cheek cut chance x this on top of the cut rate (1 = off)");
REXCVAR_DEFINE_BOOL(ufc3_cut_alternate, true, "ufc3",
                    "Gameplay, bare knuckle: once an eye's brow (or lid, or one lip corner) is fully cut, the next cuts there "
                    "go to the other one (stock: the same one all fight)");
REXCVAR_DEFINE_DOUBLE(ufc3_bk_bridge_boost, 2.0, "ufc3", "Gameplay, bare knuckle: nose-bridge cut chance x this on top of the cut rate (1 = off)");

namespace ufc3_cuts {

constexpr uint32_t kRulesHolder = 0x83576FD0;  // {UFC rule block, PRIDE rule block}
constexpr uint32_t kMatchFlags = 0x83541FE0;
constexpr uint32_t kDoctorGate = 0x8333B71C;
constexpr uint32_t kDoctorChanceA = 0x8333B724;
constexpr uint32_t kDoctorChanceB = 0x8333B728;
constexpr int kSlots = 11;

inline uint32_t Load32(uint8_t* base, uint32_t addr) { return ufc3_bk::Load32(base, addr); }
inline float LoadF(uint8_t* base, uint32_t addr) {
  uint32_t u = Load32(base, addr);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void Store32(uint8_t* base, uint32_t addr, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + addr, &v, 4);
}
inline void StoreF(uint8_t* base, uint32_t addr, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  Store32(base, addr, u);
}

// CUTS (GLOVES) level factor on the gloved rates (bare knuckle: 1).
inline double GloveLevelK() {
  if (ufc3_bk::Hands() == ufc3_bk::kBare) return 1.0;
  switch (REXCVAR_GET(ufc3_cuts_gloves)) {
    case 0: return 0.0;
    case 1: return 1.0 / 3.0;
    case 3: return 5.0 / 3.0;
    default: return 1.0;
  }
}
inline double CutK() {
  if (!ufc3_pack::Active()) return 1.0;  // stock mode: stock cuts
  bool bare = ufc3_bk::Hands() == ufc3_bk::kBare;
  return std::clamp(bare ? REXCVAR_GET(ufc3_bk_cut_rate) : REXCVAR_GET(ufc3_cut_rate), 0.25, 5.0) * GloveLevelK();
}
// OFF opens no cut, so bleeding keeps the rate as set (a k of 0 would divide the bleed delay by 0).
inline double BleedK() {
  if (!ufc3_pack::Active()) return 1.0;
  bool bare = ufc3_bk::Hands() == ufc3_bk::kBare;
  const double lv = GloveLevelK();
  return std::clamp(bare ? REXCVAR_GET(ufc3_bk_bleed_rate) : REXCVAR_GET(ufc3_bleed_rate), 0.25, 5.0) * (lv > 0 ? lv : 1.0);
}
inline double ForeheadK() {
  if (!ufc3_pack::Active()) return 1.0;
  bool bare = ufc3_bk::Hands() == ufc3_bk::kBare;
  return std::clamp(bare ? REXCVAR_GET(ufc3_bk_forehead_rate) : REXCVAR_GET(ufc3_forehead_rate), 0.25, 5.0) * GloveLevelK();
}
inline bool CutsOff() { return ufc3_pack::Active() && GloveLevelK() == 0.0; }
// Extra chance factor for a face slot (0 fore, 1-4 eyes, 5 nose, 6 bridge, 7-8 mouth, 9-10 cheeks): bare knuckle only.
inline double SlotBoost(int slot) {
  if (!ufc3_pack::Active() || ufc3_bk::Hands() != ufc3_bk::kBare) return 1.0;
  if (slot == 9 || slot == 10) return std::clamp(REXCVAR_GET(ufc3_bk_cheek_boost), 1.0, 10.0);
  if (slot == 6) return std::clamp(REXCVAR_GET(ufc3_bk_bridge_boost), 1.0, 10.0);
  return 1.0;
}
inline bool DoctorOn() { return ufc3_pack::Active() && REXCVAR_GET(ufc3_doctor_stoppage) == "on"; }
inline bool DoctorOff() { return ufc3_pack::Active() && REXCVAR_GET(ufc3_doctor_stoppage) == "off"; }

inline bool TraceBudget() {
  static std::atomic<int> n{0};
  int c = ++n;
  return c <= 1500 || c % 100 == 0;
}

// Rule block values and doctor settings, once per damage object.
inline void TraceRules(uint8_t* base, uint32_t dmg) {
  static uint32_t seen[4] = {};
  for (uint32_t s : seen)
    if (s == dmg) return;
  static int next = 0;
  seen[next++ & 3] = dmg;
  uint8_t kind = base[kMatchFlags + 0x32922];
  uint32_t holder = Load32(base, kRulesHolder);
  uint32_t r = holder ? Load32(base, holder + (kind == 1 || kind == 2 ? 4 : 0)) : 0;
  if (r) {
    std::string a;
    for (uint32_t off = 0x460; off <= 0x47C; off += 4) a += " " + std::to_string(LoadF(base, r + off)).substr(0, 7);
    REXLOG_INFO("[cut] rules {:08X} kind {} R460..47C{} R480 {} R484 {} R498 {} R4FC {} R500 {} R514 {} R518 {}", r, kind, a,
                Load32(base, r + 0x480), Load32(base, r + 0x484), Load32(base, r + 0x498), Load32(base, r + 0x4FC),
                Load32(base, r + 0x500), LoadF(base, r + 0x514), LoadF(base, r + 0x518));
  }
  REXLOG_INFO("[cut] doctor gate [8333B71C] = {}, [8333B720] = {}, chance {} / {}, cut k {:.2f}, bleed k {:.2f}, hands {}",
              Load32(base, kDoctorGate), Load32(base, kDoctorGate + 4), LoadF(base, kDoctorChanceA), LoadF(base, kDoctorChanceB),
              CutK(), BleedK(), ufc3_bk::Hands());
}

// One line whenever a fighter's cuts, bleed points or doctor state changed.
struct Seen {
  uint32_t dmg = 0, state[kSlots + 3] = {};
};
inline void TraceChange(uint8_t* base, uint32_t dmg, int zone) {
  static Seen seen[4];
  static int next = 0;
  Seen* s = nullptr;
  for (auto& e : seen)
    if (e.dmg == dmg) s = &e;
  if (!s) {
    s = &seen[next++ & 3];
    *s = Seen{};
    s->dmg = dmg;
  }
  uint32_t fighter = Load32(base, dmg);
  Seen now;
  std::string sev, pts;
  for (int i = 0; i < kSlots; ++i) {
    uint32_t v = Load32(base, dmg + 0x60 + 4 * i), p = Load32(base, dmg + 0x110 + 4 * i);
    now.state[i] = v * 100000 + p;
    sev += " " + std::to_string(v);
    pts += " " + std::to_string(static_cast<int32_t>(p));
  }
  now.state[kSlots] = Load32(base, fighter + 0xF80);      // doctor visits
  now.state[kSlots + 1] = Load32(base, fighter + 0xF90);  // what's left after a visit
  now.state[kSlots + 2] = Load32(base, dmg + 0x1C8);      // peak
  if (!std::memcmp(now.state, s->state, sizeof(now.state))) return;
  if (now.state[kSlots] != s->state[kSlots])
    REXLOG_INFO("[cut] DOCTOR VISIT fighter {:08X}: visits {} eye side {} left {}", fighter, now.state[kSlots],
                Load32(base, fighter + 0xF84), static_cast<int32_t>(now.state[kSlots + 1]));
  std::memcpy(s->state, now.state, sizeof(now.state));
  if (TraceBudget())
    REXLOG_INFO("[cut] dmg {:08X} zone {} severity{} points{} peak {} doctor {}/{}", dmg, zone, sev, pts,
                static_cast<int32_t>(now.state[kSlots + 2]), now.state[kSlots], static_cast<int32_t>(now.state[kSlots + 1]));
}

}  // namespace ufc3_cuts

REX_EXTERN(__imp__sub_82C73028);
REX_EXTERN(__imp__sub_82B47BD0);

REXCVAR_DEFINE_BOOL(ufc3_hit_log, false, "ufc3",
                    "Test (NR-F1 damage at high fps): log every head hit OnHit sees: damage int (hit+0x60), blocked "
                    "(hit+0x64), zone, and the hit record's words +0x00..+0x5C (floats) to compare 60 vs 240");

// Test (ufc3_hit_log): the damage formula in sub_82C7A2C8 is int(82EDB768(f27, f29, f31, f30, f28) * f26 * share),
// f27 = attacker+29772 * 82EDB748(...), f26 = 82F9CA20(...). Log their inputs/results to see which one depends on fps.
// (82EDB768 is hooked by src/gameplay_sliders.h since main 5725723; the fps damage logger for it was dropped.)
REX_EXTERN(__imp__sub_82F9CA20);
extern "C" REX_FUNC(sub_82F9CA20) {
  const uint32_t lr = uint32_t(ctx.lr), r3 = ctx.r3.u32;
  const double a1 = ctx.f1.f64, a2 = ctx.f2.f64;
  __imp__sub_82F9CA20(ctx, base);
  if (REXCVAR_GET(ufc3_hit_log)) {
    auto F = [&](uint32_t a) {
      const uint32_t w = ufc3_cuts::Load32(base, a);
      float f;
      std::memcpy(&f, &w, 4);
      return f;
    };
    REXLOG_INFO("[dmgf] 82F9CA20 lr {:08X} f1 {:.4f} f2 {:.4f} -> {:.4f} | r3 {:08X} +29768 {:.4f} +29772 {:.4f} "
                "+11424 {:.4f} +11428 {:.4f}", lr, a1, a2, ctx.f1.f64, r3, F(r3 + 29768), F(r3 + 29772),
                F(r3 + 11424), F(r3 + 11428));
  }
}
REX_EXTERN(__imp__sub_82EDB748);
extern "C" REX_FUNC(sub_82EDB748) {
  const uint32_t lr = uint32_t(ctx.lr);
  const double a1 = ctx.f1.f64, a2 = ctx.f2.f64;
  __imp__sub_82EDB748(ctx, base);
  if (REXCVAR_GET(ufc3_hit_log))
    REXLOG_INFO("[dmgf] 82EDB748 lr {:08X} f1 {:.4f} f2 {:.4f} -> {:.4f}", lr, a1, a2, ctx.f1.f64);
}

namespace ufc3_cuts {
inline thread_local int gpChance=-1, gpSlot=-1;
inline void AuditGP(uint8_t*,uint32_t,int,int,int);
}
// OnHit(dmg, attacker, hit, zone): trace.
extern "C" REX_FUNC(sub_82C73028) {
  namespace cu = ufc3_cuts;
  uint32_t dmg = ctx.r3.u32;
  int zone = static_cast<int>(ctx.r6.s32);
  uint32_t fighter = cu::Load32(base, dmg);
  // Visual transfer only. Read the same head-hit fields as the trace below.
  if (fighter && zone >= 0 && zone <= 7 && ctx.r5.u32 && ufc3_blood::KnucklesOn()) {
    const uint32_t hit = ctx.r5.u32;
    ufc3_blood::NoteContact(dmg, static_cast<int32_t>(cu::Load32(base, hit + 0x60)),
                            cu::Load32(base, hit + 0x64) != 0);
  }
  if (REXCVAR_GET(ufc3_hit_log)) {
    const uint32_t hit = ctx.r5.u32;
    std::string words;
    for (uint32_t o = 0; o < 0x60; o += 4) {
      const uint32_t w = cu::Load32(base, hit + o);
      float f;
      std::memcpy(&f, &w, 4);
      if (std::isfinite(f) && std::fabs(f) > 1e-6f && std::fabs(f) < 1e7f)
        words += fmt::format(" +{:02X}={:.4g}", o, f);
      else
        words += fmt::format(" +{:02X}=#{:08X}", o, w);
    }
    REXLOG_INFO("[hit] dmg {:08X} fighter {:08X} zone {} damage {} blocked {} lr {:08X}:{}", dmg, fighter, zone,
                static_cast<int32_t>(cu::Load32(base, hit + 0x60)), static_cast<int32_t>(cu::Load32(base, hit + 0x64)),
                uint32_t(ctx.lr), words);
  }
  bool trace = REXCVAR_GET(ufc3_cut_trace);
  if (trace && fighter) cu::TraceRules(base, dmg);
  int left = ufc3_pack::Active() ? REXCVAR_GET(ufc3_doctor_left) : 0;
  if (left > 0 && fighter && static_cast<int32_t>(cu::Load32(base, fighter + 0xF80)) >= 1 &&
      static_cast<int32_t>(cu::Load32(base, fighter + 0xF90)) > left)
    cu::Store32(base, fighter + 0xF90, left);
  // B2c: each eye zone cuts its top or its bottom slot, the mouth its left or right, picked once per fight by
  // sub_82C6EE68 (random flags dmg+0x16C / +0x170 / +0x174). Once the picked slot is fully open (severity 2), later cuts
  // on that zone go to the other slot, so both brow and lid, both lip corners get used (bare knuckle, pack only).
  if (fighter && zone >= 1 && zone <= 5 && REXCVAR_GET(ufc3_cut_alternate) && ufc3_pack::Active() &&
      ufc3_bk::Hands() == ufc3_bk::kBare) {
    struct Pair { int zone; uint32_t flag; int if_zero, if_set; };
    static const Pair kPairs[] = {{1, 0x16C, 1, 3}, {2, 0x170, 2, 4}, {5, 0x174, 7, 8}};
    for (const auto& p : kPairs) {
      if (p.zone != zone) continue;
      const uint32_t f = cu::Load32(base, dmg + p.flag);
      const int now = f ? p.if_set : p.if_zero, other = f ? p.if_zero : p.if_set;
      if (static_cast<int32_t>(cu::Load32(base, dmg + 0x60 + 4 * now)) >= 2 &&
          static_cast<int32_t>(cu::Load32(base, dmg + 0x60 + 4 * other)) < 2) {
        cu::Store32(base, dmg + p.flag, f ? 0 : 1);
        if (trace) REXLOG_INFO("[cut] dmg {:08X} zone {}: slot {} fully open, next cuts go to slot {}", dmg, zone, now, other);
      }
    }
  }
  const float fore_before = trace && zone == 0 ? cu::LoadF(base, dmg + 4) : 0.0f;
  const auto oldChance=cu::gpChance, oldSlot=cu::gpSlot;
  cu::gpChance=cu::gpSlot=-1;
  __imp__sub_82C73028(ctx, base);
  if(fighter && zone>=0 && zone<=7) cu::AuditGP(base,dmg,zone,cu::gpChance,cu::gpSlot);
  cu::gpChance=oldChance; cu::gpSlot=oldSlot;
  if (trace && fighter) cu::TraceChange(base, dmg, zone);
  // Forehead: no roll; the stamp shows from meter 240 (level 1), the cut opens at 600 (FINDINGS-damage DMG5).
  if (trace && fighter && zone == 0)
    REXLOG_INFO("[cut] forehead dmg {:08X} meter {:.0f} -> {:.0f} (k {:.2f})", dmg, fore_before, cu::LoadF(base, dmg + 4),
                cu::ForeheadK());
}

// The doctor gate: open it for "on", close it for "off" (the stock gate value goes back after the call), count the
// checks for the trace.
extern "C" REX_FUNC(sub_82B47BD0) {
  namespace cu = ufc3_cuts;
  // "on" overwrites the gate and both chances; keep the stock values from before the first overwrite so RARE (stock)
  // after OFTEN in the same session puts them back.
  static uint32_t stock_gate = 0;
  static float stock_a = 0, stock_b = 0;
  static bool have_stock = false, overridden = false;
  if (!have_stock && !overridden) {
    stock_gate = cu::Load32(base, cu::kDoctorGate);
    stock_a = cu::LoadF(base, cu::kDoctorChanceA);
    stock_b = cu::LoadF(base, cu::kDoctorChanceB);
    have_stock = true;
  }
  if (cu::DoctorOn()) {
    float chance = std::clamp(static_cast<float>(REXCVAR_GET(ufc3_doctor_chance)), 0.0f, 100.0f);
    cu::Store32(base, cu::kDoctorGate, 1);
    cu::StoreF(base, cu::kDoctorChanceA, chance);
    cu::StoreF(base, cu::kDoctorChanceB, chance);
    overridden = true;
  } else if (overridden && have_stock) {
    cu::Store32(base, cu::kDoctorGate, stock_gate);
    cu::StoreF(base, cu::kDoctorChanceA, stock_a);
    cu::StoreF(base, cu::kDoctorChanceB, stock_b);
    overridden = false;
  }
  uint32_t gate = cu::Load32(base, cu::kDoctorGate);
  const bool off = cu::DoctorOff();
  if (off) cu::Store32(base, cu::kDoctorGate, 0);
  __imp__sub_82B47BD0(ctx, base);
  if (off) {
    cu::Store32(base, cu::kDoctorGate, gate);
    ctx.r3.u64 = 0;
  }
  if (REXCVAR_GET(ufc3_cut_trace)) {
    static std::atomic<int> n{0}, open{0};
    int o = ctx.r3.u32 ? ++open : open.load();
    REXLOG_INFO("[cut] doctor check #{}: gate {} display {:X} -> {} ({} open so far)", ++n, gate,
                cu::Load32(base, cu::kMatchFlags + 0x32980) & 0x30, ctx.r3.u32, o);
  }
}

// 0x82C72ECC: f0 = the first-visit roll (0-100), f13 = the chance it must not pass.
void ufc3_doctor_roll(PPCRegister& f0, PPCRegister& f13, PPCRegister& r24) {
  if (f0.f64 <= f13.f64) ufc3_blood::g_paint_pause_until = static_cast<int64_t>(GetTickCount64()) + 25000;  // the visit's cutscene
  if (REXCVAR_GET(ufc3_cut_trace))
    REXLOG_INFO("[cut] doctor roll slot={} {:.2f} vs {:.2f} -> {}", r24.s32, f0.f64, f13.f64, f0.f64 > f13.f64 ? "no" : "VISIT");
}

// 0x82C72F6C: the damage left after a visit ran out, r11 = fighter.
void ufc3_doctor_stop(PPCRegister& r11) {
  if (REXCVAR_GET(ufc3_cut_trace)) REXLOG_INFO("[cut] DOCTOR STOPPAGE fighter {:08X}", r11.u32);
}

// 0x82C70658, inside sub_82C70588(dmg, slot, class, value): r4 = the attack's class, r5 = the integer value the game hands
// to the slot's chance function, r21 = the caller's hit and r24 = the slot (sub_82C72858's own registers, untouched by
// this function; it is the only caller).
inline thread_local uint32_t g_roll_class = 0, g_roll_value = 0, g_roll_hit = 0;
inline thread_local int g_roll_slot = -1;
void ufc3_cut_hit(PPCRegister& r4, PPCRegister& r5, PPCRegister& r21, PPCRegister& r24) {
  g_roll_class = r4.u32;
  g_roll_value = r5.u32;
  g_roll_hit = r21.u32;
  g_roll_slot = r24.s32;
}

// 0x82C70660: r3 = cut chance in percent, just returned by the slot's function.
void ufc3_cut_chance(PPCRegister& r3) {
  namespace cu = ufc3_cuts;
  int in = r3.s32;
  if (in <= 0) return;  // this attack can't cut
  cu::gpChance=r3.s32;
  cu::gpSlot=g_roll_slot;
  double k = cu::CutK();
  bool force = REXCVAR_GET(ufc3_cut_force) && ufc3_pack::Active();
  if (cu::CutsOff() && !force) {   // CUTS (GLOVES) OFF: no cut (the ramp below would turn k 0 into about 0.9)
    if (REXCVAR_GET(ufc3_cut_trace) && cu::TraceBudget())
      REXLOG_INFO("[cut] chance {} -> 0 (CUTS OFF) slot {} value {}", in, g_roll_slot, static_cast<int32_t>(g_roll_value));
    cu::gpChance=0; r3.s64 = 0;
    return;
  }
  const double boost = cu::SlotBoost(g_roll_slot);
  if (k == 1.0 && boost == 1.0 && !force && !REXCVAR_GET(ufc3_cut_trace)) return;
  // The game's chance is already value x a rate (about 1.2 or 0.1): a flat k makes every strike from about 28 a sure cut.
  // Ramp: value <= 12 gets 1 + (k-1)/8, value >= 40 gets 1 + (k-1)*1.25 (bare k 3: 1.25 ... 3.5). User: jabs rarely cut, heavy shots do.
  double t = 1.0;
  if (REXCVAR_GET(ufc3_cut_ramp)) t = 0.125 + 1.125 * std::clamp((static_cast<int32_t>(g_roll_value) - 12) / 28.0, 0.0, 1.0);
  k = (1.0 + (k - 1.0) * t) * boost;
  int out = force ? 100 : std::min(100, static_cast<int>(in * k + 0.5));
  cu::gpChance=out;
  if (REXCVAR_GET(ufc3_cut_trace) && cu::TraceBudget()) {
    uint8_t* mem = REX_KERNEL_MEMORY()->virtual_membase();
    uint32_t hit = g_roll_hit;
    bool ok = hit >= 0x10000 && hit < 0xE0000000u;  // a guest pointer: never fault in a trace
    REXLOG_INFO("[cut] chance {} -> {} (k {:.2f}) slot {} class {} value {} hit {:08X} +60 {:.2f} [{:08X}]", in, out, k, g_roll_slot,
                g_roll_class,
                static_cast<int32_t>(g_roll_value), hit, ok ? cu::LoadF(mem, hit + 0x60) : 0.0f, ok ? cu::Load32(mem, hit + 0x60) : 0u);
  }
  r3.s64 = out;
}

// 0x82C73088: f0 = meter gain factor, r30 = zone. The forehead has no roll, only this (its own rate, ForeheadK).
void ufc3_cut_meter(PPCRegister& f0, PPCRegister& r30) {
  if (r30.s32 != 0) return;
  double k = ufc3_cuts::ForeheadK();
  if (k != 1.0) f0.f64 = static_cast<float>(f0.f64 * k);
}

// 0x82C7237C: r3 = bleed points per interval, r26 = damage object, r27 = slot (sub_82C722C0's loop).
// The stock step is 1 point, so int(1 * k + 0.5) made the rate a staircase (1.25 = stock, 1.5 = 2x, < 0.5 = no timed
// bleeding at all; advisor review bug 1). The fraction is carried per fighter and slot instead, so k 1.5 adds 1, 2, 1, 2.
namespace ufc3_cuts {
struct BleedCarry {
  uint32_t dmg = 0;
  float carry[kSlots] = {};
};
inline BleedCarry g_carry[4];
inline int g_carry_next = 0;
inline float& CarryFor(uint32_t dmg, int slot) {
  for (auto& c : g_carry)
    if (c.dmg == dmg) return c.carry[slot];
  BleedCarry& c = g_carry[g_carry_next++ & 3];
  c = BleedCarry{};
  c.dmg = dmg;
  return c.carry[slot];
}
}  // namespace ufc3_cuts
void ufc3_bleed_step(PPCRegister& r3, PPCRegister& r26, PPCRegister& r27) {
  double k = ufc3_cuts::BleedK();
  if (k == 1.0) return;
  const int slot = r27.s32;
  if (slot < 0 || slot >= ufc3_cuts::kSlots) {
    r3.s64 = static_cast<int>(r3.s32 * k + 0.5);
    return;
  }
  float& carry = ufc3_cuts::CarryFor(r26.u32, slot);
  double want = r3.s32 * k + carry;
  int out = static_cast<int>(std::floor(want));
  carry = static_cast<float>(want - out);
  r3.s64 = out;
}

// 0x82C6F748: r3 = frames until a new cut starts bleeding, r30 = slot.
void ufc3_bleed_delay(PPCRegister& r3, PPCRegister& r30) {
  double k = ufc3_cuts::BleedK();
  if (REXCVAR_GET(ufc3_cut_trace)) REXLOG_INFO("[cut] open slot={} delay {} (k {:.2f})", r30.s32, r3.s32, k);
  if (k != 1.0) r3.s64 = static_cast<int>(r3.s32 / k);
}

// 0x82C72080: f0 = bleed points per damage on a hit to an open cut.
void ufc3_bleed_hit(PPCRegister& f0) {
  double k = ufc3_cuts::BleedK();
  if (k != 1.0) f0.f64 = static_cast<float>(f0.f64 * k);
}
