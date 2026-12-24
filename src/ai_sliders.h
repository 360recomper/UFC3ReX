// ufc3 - CPU AI sliders: cvars the AI scripts read through Player.GetSt(600..608).  Plan: PLAN-ai.md.
//
// The AI Lua (DAT/ai/ai_script.pac, built by mods_src/ai_overhaul/build.py) asks Player.GetSt(id) for ids the game
// does not have. The stock exe answers -1 for any id above 523 and the scripts then use the defaults baked into the
// pack. With this header the answer comes from a cvar, read on every call (the cuts.h pattern), so a UI only has to
// set cvars and a change shows on the CPU's next decision, mid-fight included.
//
//   id   cvar                  type    range     default  script value
//   600  ufc3_ai_fair          bool              true     0 / 1: the fairness fixes (false = stock formulas)
//   601  ufc3_ai_reaction      double  0 - 3     1.0      percent: CPU reaction delay (0 = instant)
//   602  ufc3_ai_reversal      double  0 - 2     1.0      percent: ground reversal / transition-block chance
//   603  ufc3_ai_aggression    double  0 - 2     1.0      percent: how rarely it waits before a stand-up attack
//   604  ufc3_ai_td_defence    double  0 - 1     1.0      percent: share of takedown / clinch shots it tries to stop
//   605  ufc3_ai_sub_speed     double  0.5 - 1.5 1.0      percent: its speed in the submission mini-game
//   606  ufc3_ai_counter       double  0 - 2     1.0      percent: counter vs lead (reserved, no script reads it yet)
//   607  ufc3_ai_skill         int32   -1 - 100  -1       -1 = the menu's CPU level; 0-100 = blend across the 5 levels
//   608  ufc3_ai_adapt         double  0 - 1     0.0      percent: habit learning (reserved, no script reads it yet)
//   601-603 also have _red / _blue (same range, x the plain cvar; the product is clamped to the range): the corner
//   whose script asks (AskingCorner), so CPU vs CPU can be tuned per corner (settings-file lines only, no menu row:
//   game_menus.h kCornerCvars). 604 (td_defence) is the CPU TAKEDOWN DEFENCE row. Note: the scripts read 601 (reaction)
//   only with ufc3_ai_fair on; with fair off it changes nothing.
//   609  (no cvar)             int     0 - 255   0        AI profile of the asking corner, set by C++ for one fight:
//                                                         ufc3_ai::SetProfile(corner, id) at fight setup, ClearProfiles()
//                                                         after it. 0 = none, 1 = boss, 2 = boss HARD: no script reads 609, the exe
//                                                         applies it to that corner's 601-607 (BossValue; legend fights)
//   650  ufc3_ai_leglock       string            ""       1 = the asking fighter hunts leg locks (listed in the cvar,
//                                                         or while it is empty in the pack's legend_strikes.txt
//                                                         'leglock' lines), else 0. Read by the ai_overhaul hook in
//                                                         Action_0 / Action_2 (mods_src/ai_overhaul/build.py LEGLOCK)
//   651  ufc3_ai_clinchthrow   string            ""       1 = the asking fighter ties up whenever he is at clinch range
//                                                         ('clinchthrow' lines), else 0. Read by the ai_overhaul hook
//                                                         in Action_0 (build.py CLINCHTHROW)
//   652  (no cvar)             int     0 / 1              the asking corner (0 red, 1 blue): keys the overhaul's
//                                                         per-fighter pattern memory (build.py AIO_Rep)
//
// Simulation safety (online lockstep): the values feed GameSys.Random draws, so both peers must run the same numbers.
// They live only in cvars; the netplay handshake sends All() and refuses a mismatch, or applies the host's set.
//
// Hook: Player.GetSt's Lua binding sub_82D95C70 (table at 0x82151638; it calls sub_82DA9D18(id, player, 0)).
// sub_82DA9D18 itself is taken by cs60_trace.h and has many native callers, so the binding is the hook point.
// Ids below 600 go straight to the game. Included from main.cpp.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "legend_power.h"  // PackSpec: legend_strikes.txt 'leglock' lines

REXCVAR_DEFINE_BOOL(ufc3_ai_fair, true, "ufc3",
                    "CPU AI: fairness fixes (reaction delay at every level, one reversal roll per window, capped rates); "
                    "false = stock formulas");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_reaction, 1.0, "ufc3", "CPU AI: reaction delay, 1 = default, 0 = instant (0-3)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_reversal, 1.0, "ufc3", "CPU AI: ground reversal / transition block chance, 1 = default (0-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_aggression, 1.0, "ufc3", "CPU AI: stand-up aggression, 1 = default, 2 = never waits (0-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_td_defence, 1.0, "ufc3",
                      "CPU AI: share of takedown / clinch attempts it tries to defend, 1 = stock (0-1)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_sub_speed, 1.0, "ufc3", "CPU AI: speed in the submission mini-game, 1 = stock (0.5-1.5)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_counter, 1.0, "ufc3", "CPU AI: counter vs lead, 1 = default (0-2; reserved, not used yet)");
REXCVAR_DEFINE_INT32(ufc3_ai_skill, -1, "ufc3",
                     "CPU AI: skill 0-100 blended across the five CPU levels for the overhaul's own values; -1 = menu level");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_adapt, 0.0, "ufc3", "CPU AI: habit learning, 0 = off (0-1; reserved, not used yet)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_reaction_red, 1.0, "ufc3", "CPU AI: reaction delay, red corner, x ufc3_ai_reaction (0-3)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_reaction_blue, 1.0, "ufc3", "CPU AI: reaction delay, blue corner, x ufc3_ai_reaction (0-3)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_reversal_red, 1.0, "ufc3", "CPU AI: reversal chance, red corner, x ufc3_ai_reversal (0-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_reversal_blue, 1.0, "ufc3", "CPU AI: reversal chance, blue corner, x ufc3_ai_reversal (0-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_aggression_red, 1.0, "ufc3", "CPU AI: aggression, red corner, x ufc3_ai_aggression (0-2)");
REXCVAR_DEFINE_DOUBLE(ufc3_ai_aggression_blue, 1.0, "ufc3", "CPU AI: aggression, blue corner, x ufc3_ai_aggression (0-2)");
REXCVAR_DEFINE_BOOL(ufc3_ai_trace, false, "ufc3", "CPU AI: log the slider values the scripts get and each corner's CPU level ([ai] lines)");
REXCVAR_DEFINE_INT32(ufc3_ai_level_force, -1, "ufc3",
                     "Test only: force each CPU corner's level (brain+15352, 0 = Beginner .. 4) at its next GetSt(324) read; -1 = off");
REXCVAR_DEFINE_STRING(ufc3_ai_leglock, "", "ufc3",
                      "CPU AI: fighter ids that hunt leg locks ('271,272'; GetSt 650); empty = the pack's 'leglock' lines");
REXCVAR_DEFINE_STRING(ufc3_ai_clinchthrow, "", "ufc3",
                      "CPU AI: fighter ids that tie up at clinch range ('334,260'; GetSt 651); empty = the pack's "
                      "'clinchthrow' lines");

REX_EXTERN(__imp__sub_82D95C70);  // Player.GetSt (Lua C function)
REX_EXTERN(sub_827B4558);         // lua_gettop(L)
REX_EXTERN(sub_827B4A70);         // lua_tonumber(L, idx) -> f1
REX_EXTERN(sub_827B4EA0);         // lua_pushnumber(L, f1)

namespace ufc3_ai {

constexpr int kFirst = 600, kCount = 9;  // the cvar sliders; id 609 is the per-corner profile
constexpr int kProfileId = 609;
constexpr int kProfileNone = 0, kProfileBoss = 1, kProfileBossHard = 2;
constexpr int kLegLockId = 650;  // 610-614 + 630-643 are taken on claude/ai-stage-b
constexpr int kClinchThrowId = 651;
constexpr int kCornerId = 652;

// Per-fight, per-corner AI profile (career special encounters and the like). Set at fight setup by the code that
// builds the fight and knows the corner (0 = red, 1 = blue); clear when the fight is over. Simulation state: an
// online fight must set the same profiles on both peers (or none).
inline std::atomic<int> g_profile[2] = {0, 0};
inline void SetProfile(int corner, int id) {
  if (corner == 0 || corner == 1) g_profile[corner].store(std::clamp(id, 0, 255));
}
inline void ClearProfiles() {
  g_profile[0].store(0);
  g_profile[1].store(0);
}
// The fighter whose script is running: [[0x83532B60] + 68] + 1984 (what Player.GetSt itself passes on), index at +1636.
inline int AskingCorner(uint8_t* base) {
  auto rd = [&](uint32_t a) {
    uint32_t v;
    std::memcpy(&v, base + a, 4);
    return _byteswap_ulong(v);
  };
  uint32_t ai = rd(0x83532B60);
  if (ai < 0x10000) return -1;
  uint32_t cur = rd(ai + 68);
  if (cur < 0x10000) return -1;
  uint32_t player = rd(cur + 1984);
  if (player < 0x10000) return -1;
  uint32_t idx = rd(player + 1636);
  return idx < 2 ? int(idx) : -1;
}

// GetSt 650 / 651: 1 when the asking fighter (match character by corner, +1644 = id * 100 + attire) is on the list
// (cvar, or while it is empty the pack spec lines of that kind).
struct FighterList {
  std::mutex mu;
  std::string src = "\x01";
  std::vector<int> ids;
};
inline int Listed(uint8_t* base, FighterList& l, const std::string& cvar, const char* kind) {
  int corner = AskingCorner(base);
  if (corner < 0) return 0;
  auto rd = [&](uint32_t a) {
    uint32_t v;
    std::memcpy(&v, base + a, 4);
    return _byteswap_ulong(v);
  };
  const uint32_t m = rd(0x83574A08);
  const uint32_t ch = m >= 0x10000 ? rd(m + 380 + 4 * uint32_t(corner)) : 0;
  if (ch < 0x10000) return 0;
  const int fid = int(rd(ch + 1644) / 100);
  std::lock_guard<std::mutex> lk(l.mu);
  std::string c = cvar;
  if (c.empty()) c = ufc3_legend_power::PackSpec(kind);
  if (c != l.src) {
    l.src = c;
    l.ids.clear();
    for (const char* p = c.c_str(); *p;) {
      char* e = nullptr;
      long v = std::strtol(p, &e, 10);
      if (e == p) {
        ++p;
        continue;
      }
      if (v > 0) l.ids.push_back(int(v));
      p = e;
    }
    REXLOG_INFO("[ai] {} fighters: '{}' ({} ids)", kind, c, l.ids.size());
  }
  return std::find(l.ids.begin(), l.ids.end(), fid) != l.ids.end() ? 1 : 0;
}
inline int LegLock(uint8_t* base) {
  static FighterList l;
  return Listed(base, l, REXCVAR_GET(ufc3_ai_leglock), "leglock");
}
inline int ClinchThrow(uint8_t* base) {
  static FighterList l;
  return Listed(base, l, REXCVAR_GET(ufc3_ai_clinchthrow), "clinchthrow");
}

inline int Pct(double v, double lo, double hi) { return int(std::lround(std::clamp(v, lo, hi) * 100.0)); }

// The _red / _blue factor of the asking corner (1.0 when unknown).
inline double CornerK(int corner, double red, double blue) { return corner == 0 ? red : corner == 1 ? blue : 1.0; }

// Boss profile (legend_fights.h, LEGEND-HARDER 12-06): the user's sliders may not weaken him. Reaction 0.6 of the
// fair delay (still a floor, not frame one), reversal / aggression / sub speed at least these, full takedown defence,
// the overhaul's top-level values (skill 100). Fair stays as set: no rate above the level-4 caps.
// Profile 2 = HARD (GAMEPLAY SETTINGS row LEGENDARY ENCOUNTERS, LEGEND-HARD-SWITCH 12-12): reaction 0.4, reversal 1.3,
// aggression 1.5, sub speed 1.3. The reversal factor applies after the level cap (build.py AIO_Rate), so it lifts the
// rate up to FAIL_CAP (90 %) without a script change.
inline void BossValue(int profile, int id, int& out) {
  const bool hard = profile == kProfileBossHard;
  switch (id) {
    case 601: out = std::min(out, hard ? 40 : 60); break;
    case 602: out = std::max(out, hard ? 130 : 100); break;
    case 603: out = std::max(out, hard ? 150 : 130); break;
    case 604: out = 100; break;
    case 605: out = std::max(out, hard ? 130 : 115); break;
    case 607: out = 100; break;
    default: break;
  }
}

inline bool ValueRaw(int id, int& out, int corner);

// Script value of slider id (600..608) for the asking corner (-1 = unknown); false for an id that is not a slider.
inline bool Value(int id, int& out, int corner = -1) {
  if (!ValueRaw(id, out, corner)) return false;
  if (corner == 0 || corner == 1) {
    const int p = g_profile[corner].load();
    if (p == kProfileBoss || p == kProfileBossHard) BossValue(p, id, out);
  }
  return true;
}

inline bool ValueRaw(int id, int& out, int corner) {
  switch (id) {
    case 600: out = REXCVAR_GET(ufc3_ai_fair) ? 1 : 0; return true;
    case 601:
      out = Pct(REXCVAR_GET(ufc3_ai_reaction) *
                    CornerK(corner, REXCVAR_GET(ufc3_ai_reaction_red), REXCVAR_GET(ufc3_ai_reaction_blue)),
                0.0, 3.0);
      return true;
    case 602:
      out = Pct(REXCVAR_GET(ufc3_ai_reversal) *
                    CornerK(corner, REXCVAR_GET(ufc3_ai_reversal_red), REXCVAR_GET(ufc3_ai_reversal_blue)),
                0.0, 2.0);
      return true;
    case 603:
      out = Pct(REXCVAR_GET(ufc3_ai_aggression) *
                    CornerK(corner, REXCVAR_GET(ufc3_ai_aggression_red), REXCVAR_GET(ufc3_ai_aggression_blue)),
                0.0, 2.0);
      return true;
    case 604: out = Pct(REXCVAR_GET(ufc3_ai_td_defence), 0.0, 1.0); return true;
    case 605: out = Pct(REXCVAR_GET(ufc3_ai_sub_speed), 0.5, 1.5); return true;
    case 606: out = Pct(REXCVAR_GET(ufc3_ai_counter), 0.0, 2.0); return true;
    case 607: out = std::clamp(int(REXCVAR_GET(ufc3_ai_skill)), -1, 100); return true;
    case 608: out = Pct(REXCVAR_GET(ufc3_ai_adapt), 0.0, 1.0); return true;
    default: return false;
  }
}

// Every slider's script value for a corner, in id order: what the netplay handshake compares (both corners).
inline std::array<int, kCount> All(int corner = -1) {
  std::array<int, kCount> a{};
  for (int i = 0; i < kCount; ++i) Value(kFirst + i, a[i], corner);
  return a;
}

// Per corner (2 = unknown): logs the first read and every change, plus a count of script reads per id every 10 s
// (how often the scripts asked, e.g. 603 = WaitAttack decisions).
inline void Trace(int corner, int id) {
  static std::atomic<uint64_t> last[3] = {~0ull, ~0ull, ~0ull};
  static std::atomic<uint32_t> reads[3][kCount] = {};
  static std::atomic<uint64_t> next{0};
  int c = corner < 0 ? 2 : corner;
  if (id >= kFirst && id < kFirst + kCount) reads[c][id - kFirst].fetch_add(1, std::memory_order_relaxed);
  auto a = All(corner);
  uint64_t h = 1469598103934665603ull;
  for (int v : a) h = (h ^ uint64_t(uint32_t(v))) * 1099511628211ull;
  if (last[c].exchange(h) != h)
    REXLOG_INFO("[ai] sliders corner {}: fair {} reaction {} reversal {} aggression {} td_defence {} sub_speed {} counter {} "
                "skill {} adapt {}", corner, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8]);
  uint64_t now = GetTickCount64(), n = next.load();
  if (now < n || !next.compare_exchange_strong(n, now + 10000)) return;
  for (int k = 0; k < 3; ++k)
    REXLOG_INFO("[ai] reads corner {}: 600 {} 601 {} 602 {} 603 {} 604 {} 605 {} 607 {}", k == 2 ? -1 : k,
                reads[k][0].load(), reads[k][1].load(), reads[k][2].load(), reads[k][3].load(), reads[k][4].load(),
                reads[k][5].load(), reads[k][7].load());
}

// Counter pings: the overhaul's AIO_P(base, v, hi) asks Player.GetSt(base + v) at its decision points, so the
// effect of a slider shows as counts per corner (build.py docstring has the table). Answered with 0, never used.
//   700+w  WaitAttack outcome, w = wait ticks (0 = attacks now)    800  stock WaitAttack path (fair off, aggression 100)
//   801    reaction gate asked     802  gate open (acts this tick) 900+r  reversal / transition-block rate in %
//   1100+w reaction delay ticks (fair on)   1300+r  that rate before the reversal slider   2000+s  submission speed / 1000
//   1500+r pattern read at a transition window, r = repeats of that start spot (0 = fresh)
//   1600+o*10+r  a transition window closed: o = 0 went through (the CPU's spot changed), 1 reversed (spot changed
//                after a CPU reversal act), 2 blocked (same spot after a CPU reversal / block act), 3 no change (same
//                spot, no act: stopped elsewhere / faked / a retry inside the window); r = its repeats
//   803    stand-up defence flag asked (FAIR gate, Hard / Ultimate)   804  armed this tick
constexpr int kPingFirst = 700, kPingEnd = 4000;
enum PingKind { kWait, kStockWait, kGate, kGateOpen, kRate, kSubSpeed, kDelay, kRateBase, kRep, kArmAsk, kArmed, kKinds };
inline std::atomic<uint32_t> g_outcome[3][4][4] = {};  // corner, outcome, repeats
inline std::atomic<uint32_t> g_ping_n[3][kKinds] = {};
inline std::atomic<uint64_t> g_ping_sum[3][kKinds] = {};

inline void Ping(int corner, int id) {
  int k, v;
  if (id < 800) k = kWait, v = id - 700;
  else if (id == 800) k = kStockWait, v = 0;
  else if (id == 801) k = kGate, v = 0;
  else if (id == 802) k = kGateOpen, v = 0;
  else if (id == 803) k = kArmAsk, v = 0;
  else if (id == 804) k = kArmed, v = 0;
  else if (id >= 1600 && id < 1640) {
    if ((id - 1600) % 10 < 4) g_outcome[corner < 0 ? 2 : corner][(id - 1600) / 10][(id - 1600) % 10].fetch_add(1);
    return;
  }
  else if (id >= 900 && id <= 1000) k = kRate, v = id - 900;  // rate 0..100 inclusive
  else if (id >= 1100 && id < 1300) k = kDelay, v = id - 1100;
  else if (id >= 1300 && id <= 1400) k = kRateBase, v = id - 1300;
  else if (id >= 1500 && id < 1510) k = kRep, v = id - 1500;
  else if (id >= 2000) k = kSubSpeed, v = id - 2000;
  else return;
  int c = corner < 0 ? 2 : corner;
  g_ping_n[c][k].fetch_add(1, std::memory_order_relaxed);
  g_ping_sum[c][k].fetch_add(uint64_t(v), std::memory_order_relaxed);
  static std::atomic<uint32_t> no_wait[3] = {};
  if (k == kWait && v == 0) no_wait[c].fetch_add(1, std::memory_order_relaxed);
  static std::atomic<uint32_t> repeats[3] = {};
  if (k == kRep && v > 0) repeats[c].fetch_add(1, std::memory_order_relaxed);
  if (!REXCVAR_GET(ufc3_ai_trace)) return;
  static std::atomic<uint64_t> next{0};
  uint64_t now = GetTickCount64(), n = next.load();
  if (now < n || !next.compare_exchange_strong(n, now + 10000)) return;
  auto mean = [&](int cc, int kk) {
    uint32_t m = g_ping_n[cc][kk].load();
    return m ? double(g_ping_sum[cc][kk].load()) / m : 0.0;
  };
  for (int cc = 0; cc < 3; ++cc)
    REXLOG_INFO("[ai] count corner {}: attack decisions {} (at once {}, mean wait {:.1f}) stock {} gate {}/{} open "
                "rate rolls {} (mean {:.1f} %, before slider {:.1f} %) sub {} (mean speed {:.0f}) delays {} (mean {:.1f}) "
                "windows {} (repeats {}, mean {:.2f})",
                cc == 2 ? -1 : cc, g_ping_n[cc][kWait].load(), no_wait[cc].load(), mean(cc, kWait),
                g_ping_n[cc][kStockWait].load(), g_ping_n[cc][kGateOpen].load(), g_ping_n[cc][kGate].load(),
                g_ping_n[cc][kRate].load(), mean(cc, kRate), mean(cc, kRateBase), g_ping_n[cc][kSubSpeed].load(), mean(cc, kSubSpeed) * 1000.0,
                g_ping_n[cc][kDelay].load(), mean(cc, kDelay), g_ping_n[cc][kRep].load(), repeats[cc].load(),
                mean(cc, kRep));
  // one line per corner: closed windows by outcome x repeats, and the fail share (reversal + block acts)
  static const char* kOut[4] = {"through", "reversed", "blocked", "no-change"};
  for (int cc = 0; cc < 3; ++cc) {
    uint32_t all = 0, fail = 0;
    std::string s;
    for (int o = 0; o < 4; ++o) {
      uint32_t row = 0;
      s += fmt::format(" {} [", kOut[o]);
      for (int r = 0; r < 4; ++r) {
        uint32_t m = g_outcome[cc][o][r].load();
        row += m;
        s += fmt::format("{}{}", r ? "/" : "", m);
      }
      s += "]";
      all += row;
      if (o == 1 || o == 2) fail += row;
    }
    if (!all && !g_ping_n[cc][kArmAsk].load()) continue;
    REXLOG_INFO("[ai] outcome corner {}: windows {} (r0/r1/r2/r3){} fail {:.0f} % | stand-up armed {}/{}",
                cc == 2 ? -1 : cc, all, s, all ? 100.0 * fail / all : 0.0, g_ping_n[cc][kArmed].load(),
                g_ping_n[cc][kArmAsk].load());
  }
}

// PT-CPU-TAKEDOWNS: every stand-up / clinch takedown node is masked out at CPU level 0 (tree mask bit 0x20; walker
// sub_82D9A6D0: mask & (1 << (5 - [brain+15352]))). Log each corner's level (GetSt 324 = brain+15352) with its
// match-settings record (+4 pad, -1 = CPU; +32 level code, read by sub_82BBDB00) on the first read and every change.
inline void TraceLevel(uint8_t* base) {
  auto rd = [&](uint32_t a) {
    uint32_t v;
    std::memcpy(&v, base + a, 4);
    return _byteswap_ulong(v);
  };
  static std::atomic<int64_t> last[2] = {-1, -1};
  uint32_t ai = rd(0x83532B60);
  if (ai < 0x10000) return;
  uint32_t brain = rd(ai + 68);
  if (brain < 0x10000) return;
  uint32_t player = rd(brain + 1984);
  if (player < 0x10000) return;
  uint32_t corner = rd(player + 1636);
  if (corner >= 2) return;
  const uint32_t rec = 0x83541FE0 + corner * 20712;
  const int32_t force = REXCVAR_GET(ufc3_ai_level_force), pad0 = int32_t(rd(rec + 4));
  if (force >= 0 && force <= 4 && pad0 == -1) {  // test aid: CPU corners only
    const uint32_t v = _byteswap_ulong(uint32_t(force));
    std::memcpy(base + brain + 15352, &v, 4);
  }
  const int32_t level = int32_t(rd(brain + 15352)), pad = pad0, code = int32_t(rd(rec + 32));
  // PT-CPU-SUB-MINIGAME: tactics.dat column of this CPU ([[brain+12932]+4], picked by sub_82BAE9D8 from the fighter's
  // ftactics dials; columns 98-119 / 123-130 switch off every node of tree 3 = the submission mini-game) + fighter id.
  const uint32_t tac = rd(brain + 12932), m = rd(0x83574A08);
  const int32_t column = tac >= 0x10000 ? int32_t(rd(tac + 4)) : -1;
  const uint32_t ch = m >= 0x10000 ? rd(m + 380 + 4 * corner) : 0;
  const int32_t fid = ch >= 0x10000 ? int32_t(rd(ch + 1644) / 100) : -1;
  const int64_t key = (int64_t(level) << 40) ^ (int64_t(uint32_t(pad)) << 8) ^ int64_t(uint8_t(code)) ^
                      (int64_t(column & 0xFF) << 48) ^ (int64_t(fid & 0xFFF) << 28);
  if (last[corner].exchange(key) == key) return;
  REXLOG_INFO("[ai] level corner {}: GetSt324 {} (settings +4 pad {}, +32 code {}, brain+14728 mode {}) fighter {} "
              "tactic column {}", corner, level, pad, code, int32_t(rd(brain + 14728)), fid, column);
}

}  // namespace ufc3_ai

extern "C" REX_FUNC(sub_82D95C70) {
  const uint32_t L = ctx.r3.u32;
  const PPCContext saved = ctx;
  sub_827B4558(ctx, base);          // top
  ctx.r4.s64 = -int64_t(ctx.r3.s32);  // first argument, as the game's own binding reads it
  ctx.r3.u64 = L;
  sub_827B4A70(ctx, base);
  const double id = ctx.f1.f64;
  ctx = saved;
  int value = 0;
  const bool ping = id >= ufc3_ai::kPingFirst && id < ufc3_ai::kPingEnd;
  if (!ping && (!(id >= ufc3_ai::kFirst) || !(id < ufc3_ai::kFirst + 100))) {
    if (id == 324 && (REXCVAR_GET(ufc3_ai_trace) || REXCVAR_GET(ufc3_ai_level_force) >= 0)) ufc3_ai::TraceLevel(base);
    __imp__sub_82D95C70(ctx, base);
    return;
  }
  int corner = ufc3_ai::AskingCorner(base);
  if (ping) {
    ufc3_ai::Ping(corner, int(id));
  } else if (id == ufc3_ai::kProfileId) {
    value = corner < 0 ? 0 : ufc3_ai::g_profile[corner].load();
  } else if (id == ufc3_ai::kLegLockId) {
    value = ufc3_ai::LegLock(base);
  } else if (id == ufc3_ai::kClinchThrowId) {
    value = ufc3_ai::ClinchThrow(base);
  } else if (id == ufc3_ai::kCornerId) {
    value = corner;
  } else if (!ufc3_ai::Value(int(id), value, corner)) {
    __imp__sub_82D95C70(ctx, base);
    return;
  }
  if (!ping && REXCVAR_GET(ufc3_ai_trace)) ufc3_ai::Trace(corner, int(id));
  ctx.r3.u64 = L;
  ctx.f1.f64 = double(value);
  sub_827B4EA0(ctx, base);
  ctx = saved;
  ctx.r3.s64 = 1;  // one result
}
