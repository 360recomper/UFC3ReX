// ufc3 - rules mixer: rule elements independent of the UFC/PRIDE rule set, the venue and the fight area.
//
// The game has one rule byte (match settings 0x83541FE0 + 0x32922 = 0x83574902: 0 UFC, 1/2 PRIDE). About 400 places
// read it; most are presentation (sounds, HUD, camera). The gameplay ones are mapped in FINDINGS-rules-mixer.md.
// This file leaves the byte alone and overrides it only at the gameplay sites of each rule element, so presentation
// keeps following the rule set the player picked, and each element can be mixed in.
//
// Cvars (read at each site, so a change applies from the next fight load; move tables are built at fight load):
//   ufc3_rules                 game | ufc | pride | valetudo  preset the elements follow when their own cvar is -1.
//                              game = the rule set picked in the menus (stock), valetudo = early UFC: everything legal
//                              (PRIDE ground strikes AND elbows; they use different move slots, FINDINGS-rules-mixer.md),
//                              one 30-minute round while the round format follows the preset, and bare knuckle (the
//                              hands are set when the preset is picked, game_menus.h, so R3 still changes them on top).
//                              "open" is accepted as an old name for valetudo.
//   ufc3_rule_ground_strikes   -1 preset | 0 off | 1 on   PRIDE stomps, soccer kicks, knees to a downed head
//                                                         (moves + the CPU using them).
//   ufc3_rule_elbows           -1 preset | 0 off | 1 on   elbows (PRIDE swaps them for hammer fists / punches).
//   ufc3_rule_standups         -1 preset | 0 off | 1 on   the referee's clinch breaks and ground stand-ups (vale tudo:
//                                                         off, as early UFC / PRIDE vale tudo; sub_82CE6800 below).
//   ufc3_rule_round_format     preset | game | ufc | pride | custom   round lengths (see "Rounds" below)
//   ufc3_rule_rounds / ufc3_rule_round_minutes / ufc3_rule_first_round_minutes   custom values (-1 = keep)
//   ufc3_rule_real_time_clock  -1 game | 0 game clock (2x) | 1 real time   how fast the fight clock runs
//   ufc3_rule_energy           -1 menu | 0 default | 1 simulation   Match Options "Energy Settings" (rule block +7 =
//                              0x83574907). The presets leave it to the menu.
// Cage-only moves (cage transitions, head-side-cage catches) follow the FIGHT AREA, not the rules: a ring
// (match settings +0x3291C oct 2/3, written by SetStage and the arenas fight_area) removes them, a cage keeps them.
//
// Element sites:
//   ground strikes  0x82B99774 r7   move-table builder sub_82B99628: PRIDE template layer (wazatbl800-810)
//                   0x82E41890 r11  AI action evaluators: under UFC they drop kick/knee actions on a downed target
//                   0x82E57110 r6
//                   0x82E595E8 r7
//                   0x82EA4134 r7
//                   0x82DAD724 r11  AI script condition 0x1F1 (Player.GetSt(497) "PRIDE rules"): stand closer to a
//                                   downed opponent (Range_correct in every stock AI script)
//   elbows / cage   0x82B9F3DC r11  moveset setup sub_82B9F320: run the PRIDE remap (sys/p_act_tbl) at all
//                   sub_82B998F8    the remap itself (overridden: rows filtered by class, see RowAllowed)
//   rounds          sub_82EDA700 RoundSeconds, sub_82EDA660 RoundTicks, sub_82EDA738 ElapsedBeforeRound,
//                   sub_82EDA338 ElapsedToClock: overridden (end of file); rounds count = rule block +4 (byte
//                   0x83574904), written at moveset setup.
//   energy          every gameplay read of +7, before its "cmplwi rN,1": 0x82EDC03C r8 (tuning preset copy
//                   sub_82EDC020), 0x82C8D534 r7, 0x82C8F99C r7, 0x82DAD754 r11 (AI condition 0x1F2), 0x82DB7D88 r8,
//                   0x82DB7E10 r6, 0x82DCA0F8 r8, 0x82DCA180 r6, 0x82E592C4 r8, 0x82E5934C r6. Not hooked: the menu
//                   (0x82A4A194), the achievement check (0x82B84AA4) and a front-end read (0x82AD77F0).
//                   Also (no .pdata, found by the AI session): fighter-init pool getters 0x82EE7810 / 7900 / 79E8 /
//                   7AD0 / 7BB8 r3, 0x82EE7D9C r5, per-move readers 0x82EF2344 / 23C4 / 243C / 24B4 / 252C / 25A4 r5.

#pragma once

#include <cstdint>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>

#include "gameplay_sliders.h"  // ufc3_sliders::SkipCount (skip_trace counter of sub_82B6EDB8, replaced here)
#include "ref_stall_hide.h"
#include "judging.h"  // ufc3_judging: fair judging (misses, damage weights, UFC knockdown 10-8) + [judge] log

REXCVAR_DEFINE_STRING(ufc3_rules, "game", "ufc3",
                      "Rules preset: game (the rule set picked in the menus), ufc, pride, valetudo (everything legal, "
                      "one 30-min round, bare knuckle). Each ufc3_rule_* cvar left at -1 follows it");
REXCVAR_DEFINE_INT32(ufc3_rule_ground_strikes, -1, "ufc3",
                     "Stomps, soccer kicks and knees to a downed opponent: -1 follow ufc3_rules, 0 off, 1 on");
REXCVAR_DEFINE_INT32(ufc3_rule_elbows, -1, "ufc3",
                     "Elbows (PRIDE swaps them for hammer fists and punches): -1 follow ufc3_rules, 0 off, 1 on");
REXCVAR_DEFINE_INT32(ufc3_rule_standups, -1, "ufc3",
                     "Referee clinch breaks and ground stand-ups: -1 follow ufc3_rules (vale tudo: none), 0 off, 1 on");
REXCVAR_DEFINE_STRING(ufc3_ref_standups, "quick", "ufc3",
                      "How patient the referee is before he breaks a stalled clinch or stands a stalled ground fight up: "
                      "quick (stock), normal (about 2x as long), patient (about 3x), never. Vale tudo / stand-ups off "
                      "always means never");
REXCVAR_DEFINE_INT32(ufc3_rule_energy, -1, "ufc3",
                     "Energy settings: -1 the Match Options menu, 0 default, 1 simulation");
REXCVAR_DEFINE_STRING(ufc3_rules_slot_fill, "", "ufc3",
                      "Research: SLOT=MOVE,... (8-char codes) written into each fighter's move list at fight load");
REXCVAR_DEFINE_BOOL(ufc3_trace_rules, false, "ufc3", "Log rules-mixer decisions");
REXCVAR_DEFINE_INT32(ufc3_yellow_card, 2, "ufc3",
                     "PRIDE yellow cards for stalling (PRIDE rules with FAIR judging only, always on): 0 off (tests), 1 "
                     "log only (who would be warned / carded at each referee stall break, no card on screen, no "
                     "penalty), 2 on (telop + card meter; at the decision each yellow takes 10% and each red 20% off "
                     "the fighter's final PRIDE judge totals; warning, yellow, yellow, red, red ...; no DQ)");

namespace ufc3_rules {

enum class Preset { kGame, kUfc, kPride, kOpen };

inline Preset GetPreset() {
  const std::string& s = REXCVAR_GET(ufc3_rules);
  if (s == "ufc") return Preset::kUfc;
  if (s == "pride") return Preset::kPride;
  if (s == "valetudo" || s == "vale tudo" || s == "open") return Preset::kOpen;
  return Preset::kGame;
}

// An element's value for this fight: -1 = none (stock: follow the rule byte), else 0 / 1. own = the element's cvar;
// ufc_val / pride_val / open_val = what each preset means for it (-1 = follow the rule byte).
inline int Element(int32_t own, int ufc_val, int pride_val, int open_val) {
  if (own == 0 || own == 1) return own;
  switch (GetPreset()) {
    case Preset::kUfc: return ufc_val;
    case Preset::kPride: return pride_val;
    case Preset::kOpen: return open_val;
    default: return -1;
  }
}
// The hands a preset picks when it replaces `old` (bare_knuckle.h Hands: 0 gloves, 1 bare); -1 = the preset leaves
// them alone. Vale tudo picks bare; leaving vale tudo for any other preset puts the gloves back (owner 12-03: after
// VALE TUDO -> PRIDE the fighters stayed bare).
inline bool IsValeTudo(const std::string& s) { return s == "valetudo" || s == "vale tudo" || s == "open"; }
inline int PresetHands(const std::string& preset, const std::string& old = {}) {
  if (IsValeTudo(preset)) return 1;
  if (IsValeTudo(old)) return 0;
  return -1;
}

// 1 = PRIDE behaviour (ground strikes legal / long first round), 0 = UFC behaviour, -1 = follow the byte.
inline int GroundStrikes() { return Element(REXCVAR_GET(ufc3_rule_ground_strikes), 0, 1, 1); }
// 1 = elbows allowed (UFC), 0 = banned (PRIDE), -1 = follow the byte.
inline int Elbows() { return Element(REXCVAR_GET(ufc3_rule_elbows), 1, 0, 1); }
// 1 = the referee breaks stalled clinches and stands stalled ground fights up (stock), 0 = never (vale tudo).
inline int Standups() { return Element(REXCVAR_GET(ufc3_rule_standups), 1, 1, 0); }
// REF STAND-UPS (ufc3_ref_standups): the stall timer's speed. 0 quick (stock), 1 normal, 2 patient, 3 never.
enum RefPatience { kRefQuick = 0, kRefNormal = 1, kRefPatient = 2, kRefNever = 3 };
inline int RefPatienceLevel() {
  const std::string& s = REXCVAR_GET(ufc3_ref_standups);
  if (s == "normal") return kRefNormal;
  if (s == "patient") return kRefPatient;
  if (s == "never" || s == "off") return kRefNever;
  return kRefQuick;
}
// The referee never resets: the rules (vale tudo preset, rules-mixer stand-ups off) or REF STAND-UPS NEVER.
inline bool StandupsOff() { return Standups() == 0 || RefPatienceLevel() == kRefNever; }
// 1 = simulation, 0 = default, -1 = the menu value. Not part of any preset.
inline int Energy() { int32_t v = REXCVAR_GET(ufc3_rule_energy); return v == 0 || v == 1 ? v : -1; }

constexpr uint32_t kSettings = 0x83541FE0;
constexpr uint32_t kRuleByte = kSettings + 0x32922;
constexpr uint32_t kFightArea = kSettings + 0x3291C;  // oct: 0 cage, 1 small cage, 2 ring, 3 floor-level ring (arenas session)
constexpr uint32_t kActTable = 0x83577000;            // holder of sys/p_act_tbl: [[h]] = count, rows key[8] repl[8]

inline uint8_t* Mem() { return REX_KERNEL_MEMORY()->virtual_membase(); }
inline uint32_t L32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}
inline bool BytePride(const uint8_t* base) {
  uint8_t b = base[kRuleByte];
  return b == 1 || b == 2;
}

// Site helper: r = rule byte loaded for a "== 1 (PRIDE)" test. Forces 1 / 0 when the element is overridden.
inline void ForceByte(PPCRegister& r, int v, const char* site) {
  if (v < 0) return;
  uint32_t was = r.u32 & 0xFF;
  uint32_t now = v ? 1u : 0u;
  if (REXCVAR_GET(ufc3_trace_rules) && was != now) REXLOG_INFO("[rules] {}: rule byte {} -> {}", site, was, now);
  r.s64 = now;
}

// Fighter objects seen at moveset setup (for --ufc3_trace_fighter_dump).
inline std::atomic<uint32_t> g_fighters[2];
inline void NoteFighter(uint32_t f) {
  if (!f || g_fighters[0] == f || g_fighters[1] == f) return;
  uint32_t z = 0;
  if (!g_fighters[0].compare_exchange_strong(z, f)) g_fighters[1] = f;
}

void StartFighterDumps();  // --ufc3_trace_fighter_dump, at the end of this file
void StartRoundTrace();    // --ufc3_trace_round, at the end of this file
void ApplyRoundsCount();   // ufc3_rule_rounds, at the end of this file
void YellowCardFightStart();  // ufc3_yellow_card, after CallStallHidden
inline int g_rounds_before = -1;   // rule-block round count before our first override (game_menus.h puts it back)
inline int g_rounds_written = -1;  // ... and the count written (a preset's goes back once the preset is gone)
inline std::atomic<bool> g_fight_on{false};   // per-fight rules (career / legend fight) are on: PushFightRules below

struct Moveset {
  bool elbows_banned, ring, gs;
};
inline Moveset Resolve(const uint8_t* base) {
  Moveset m;
  int e = Elbows();
  m.elbows_banned = e < 0 ? BytePride(base) : e == 0;
  uint32_t oct = L32(base, kFightArea);  // a u32 field (the arenas session's fight_area writes it too)
  m.ring = oct == 2 || oct == 3;
  int g = GroundStrikes();
  m.gs = g < 0 ? base[kRuleByte] == 1 : g == 1;
  return m;
}

// p_act_tbl row classes (FINDINGS-rules-mixer.md): cage rows ("cc"/"dc" at chars 3-4 = cage transitions and
// head-side-cage catches; B16/B17 = back clinch cage), the one ground-strike row (A002d1 -> A063da), everything
// else = elbows (to hammer fist / punch / back fist, or removed).
inline bool RowAllowed(const char* key, const Moveset& m) {
  bool cage = (key[3] == 'c' || key[3] == 'd') && key[4] == 'c';
  if (key[0] == 'B' && key[1] == '1' && (key[2] == '6' || key[2] == '7')) cage = true;
  if (cage) return m.ring || (m.elbows_banned && key[0] == 'B' && key[2] == '7');  // B178 = cage back elbow
  if (std::memcmp(key, "A002d", 5) == 0) return m.gs;
  return m.elbows_banned;
}

}  // namespace ufc3_rules

// 0x82B99774 (sub_82B99628, before "cmplwi cr6,r7,1"): load the PRIDE ground-strike template layer.
void ufc3_rules_gs_table(PPCRegister& r7) {
  int v = ufc3_rules::GroundStrikes();
  if (v >= 0 && (r7.u32 & 0xFF) != static_cast<uint32_t>(v))
    REXLOG_INFO("[rules] move tables: ground-strike template layer {}", v ? "ON" : "OFF");
  ufc3_rules::ForceByte(r7, v, "gs table");
}

// AI action evaluators (before "cmplwi cr6,rN,1"): kick/knee actions on a downed target are only kept under PRIDE.
void ufc3_rules_gs_ai_r11(PPCRegister& r11) { ufc3_rules::ForceByte(r11, ufc3_rules::GroundStrikes(), "gs ai"); }
void ufc3_rules_gs_ai_r6(PPCRegister& r6) { ufc3_rules::ForceByte(r6, ufc3_rules::GroundStrikes(), "gs ai"); }
void ufc3_rules_gs_ai_r7(PPCRegister& r7) { ufc3_rules::ForceByte(r7, ufc3_rules::GroundStrikes(), "gs ai"); }

// 0x82B9F3DC (sub_82B9F320, before "cmplwi cr6,r11,1"): run the remap + "ZFFFFF" delete pass when any row class applies.
void ufc3_rules_moveset(PPCRegister& r11) {
  using namespace ufc3_rules;
  const uint8_t* base = Mem();
  Moveset m = Resolve(base);
  bool need = m.elbows_banned || m.ring || m.gs || !REXCVAR_GET(ufc3_rules_slot_fill).empty();
  StartFighterDumps();
  StartRoundTrace();
  ApplyRoundsCount();
  YellowCardFightStart();
  uint32_t was = r11.u32 & 0xFF;
  r11.s64 = need ? 1 : 0;
  if (REXCVAR_GET(ufc3_trace_rules) || need != (was == 1 || was == 2))
    REXLOG_INFO("[rules] moveset: rule byte {} -> remap {} (elbows {}, area {}, ground strikes {})", was,
                need ? "on" : "off", m.elbows_banned ? "banned" : "allowed", m.ring ? "ring" : "cage",
                m.gs ? "on" : "off");
}

// --ufc3_rules_slot_fill: SLOT=MOVE pairs written into fighter f's move list (entries 0x20 bytes, slot at +4, move at
// +0xC, both 8 chars; '?' in SLOT matches any char). Research tool for the stick-direction knee study.
inline void ApplySlotFill(uint8_t* base, uint32_t f) {
  const std::string& spec = REXCVAR_GET(ufc3_rules_slot_fill);
  if (spec.empty() || !f) return;
  uint32_t list = ufc3_rules::L32(base, f + 0x7248);
  if (!list) return;
  int32_t n = static_cast<int32_t>(ufc3_rules::L32(base, list));
  size_t pos = 0;
  while (pos < spec.size()) {
    size_t end = spec.find(',', pos);
    std::string item = spec.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
    pos = end == std::string::npos ? spec.size() : end + 1;
    size_t eq = item.find('=');
    if (eq != 8 || item.size() != 17) continue;
    int hits = 0;
    for (int32_t i = 0; i < n; ++i) {
      char* slot = reinterpret_cast<char*>(base + list + 0x20u * i + 4);
      bool match = true;
      for (int k = 0; k < 8 && match; ++k) match = item[k] == '?' || item[k] == slot[k];
      if (!match) continue;
      std::memcpy(slot + 8, item.data() + 9, 8);
      ++hits;
    }
    REXLOG_INFO("[rules] slot fill {:08X}: {} -> {} ({} entries)", f, item.substr(0, 8), item.substr(9), hits);
  }
}

REX_EXTERN(__imp__sub_82B998F8);
// The PRIDE remap (sys/p_act_tbl over the fighter's move list [f+0x7248]: count at +0, 0x20-byte entries, move code
// at +0xC). Stock: every row, first 6 chars compared, later rows see earlier replacements. Here: only rows whose
// class applies (RowAllowed). With every class on it is the stock function.
extern "C" REX_FUNC(sub_82B998F8) {
  using namespace ufc3_rules;
  Moveset m = Resolve(base);
  NoteFighter(ctx.r3.u32);
  if (m.elbows_banned && m.ring && m.gs) {
    uint32_t fighter = ctx.r3.u32;
    __imp__sub_82B998F8(ctx, base);
    ApplySlotFill(base, fighter);
    return;
  }
  uint32_t holder = L32(base, kActTable);
  uint32_t f = ctx.r3.u32;
  if (!holder || !f) return;
  uint32_t tbl = L32(base, holder);
  uint32_t list = L32(base, f + 0x7248);
  if (!tbl || !list) return;
  int32_t rows = static_cast<int32_t>(L32(base, tbl)), n = static_cast<int32_t>(L32(base, list));
  int changed = 0;
  for (int32_t i = 0; i < n; ++i) {
    char* code = reinterpret_cast<char*>(base + list + 0x20u * i + 0xC);
    if (code[0] == '?') continue;
    for (int32_t r = 0; r < rows; ++r) {
      const char* key = reinterpret_cast<const char*>(base + tbl + 4 + 16u * r);
      if (std::memcmp(code, key, 6) != 0 || !RowAllowed(key, m)) continue;
      std::memcpy(code, key + 8, 8);
      ++changed;
    }
  }
  ApplySlotFill(base, f);
  if (REXCVAR_GET(ufc3_trace_rules))
    REXLOG_INFO("[rules] remap fighter {:08X}: {} moves changed (elbows {}, area {}, ground strikes {})", f, changed,
                m.elbows_banned ? "banned" : "allowed", m.ring ? "ring" : "cage", m.gs ? "on" : "off");
}

// Energy settings: force the +7 byte at each gameplay read (before "cmplwi rN,1").
void ufc3_rules_energy_r3(PPCRegister& r3) { ufc3_rules::ForceByte(r3, ufc3_rules::Energy(), "energy"); }
void ufc3_rules_energy_r5(PPCRegister& r5) { ufc3_rules::ForceByte(r5, ufc3_rules::Energy(), "energy"); }
void ufc3_rules_energy_r6(PPCRegister& r6) { ufc3_rules::ForceByte(r6, ufc3_rules::Energy(), "energy"); }
void ufc3_rules_energy_r7(PPCRegister& r7) { ufc3_rules::ForceByte(r7, ufc3_rules::Energy(), "energy"); }
void ufc3_rules_energy_r8(PPCRegister& r8) { ufc3_rules::ForceByte(r8, ufc3_rules::Energy(), "energy"); }
void ufc3_rules_energy_r11(PPCRegister& r11) { ufc3_rules::ForceByte(r11, ufc3_rules::Energy(), "energy"); }

// --ufc3_trace_moves: move-code lookups (sub_82EF2AA8(table, code8*, flag) -> motion record) after fight load.
// Logs every PRIDE ground-strike code (see GroundStrikeCode) with the caller, and every 10 s a count of calls per caller, to find the move-start path.
#include <array>
#include <chrono>
#include <map>
#include <mutex>
REXCVAR_DEFINE_BOOL(ufc3_trace_moves, false, "ufc3", "Log move-code lookups (ground strikes) and per-caller counts");
namespace ufc3_rules {
// The PRIDE template codes carry a lowercase 'a' at char 5 (A0630a stomp, A0631a, M0621a / M0631a soccer kicks,
// J0522a / J0620a / M1022a / M1120a knees to the head); A063da00 = the p_act_tbl stomp over a downed opponent.
inline bool GroundStrikeCode(const char* c) { return c[5] == 'a' || std::memcmp(c, "A063d", 5) == 0; }
// An elbow = a code whose first 6 chars are the key of a p_act_tbl elbow row (RowAllowed's elbow class).
inline bool IsElbowCode(const uint8_t* base, const char* c) {
  uint32_t holder = L32(base, kActTable);
  if (!holder) return false;
  uint32_t tbl = L32(base, holder);
  if (!tbl) return false;
  int32_t rows = static_cast<int32_t>(L32(base, tbl));
  Moveset only_elbows{true, false, false};
  for (int32_t r = 0; r < rows && r < 512; ++r) {
    const char* key = reinterpret_cast<const char*>(base + tbl + 4 + 16u * r);
    if (std::memcmp(c, key, 6) == 0 && RowAllowed(key, only_elbows)) return true;
  }
  return false;
}
struct MoveTrace {
  std::mutex mu;
  std::map<uint32_t, uint64_t> calls;
  std::map<std::string, uint64_t> gs;
  std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
};
inline MoveTrace& Trace() {
  static MoveTrace t;
  return t;
}
}  // namespace ufc3_rules

REX_EXTERN(__imp__sub_82EF1738);
// sub_82EF1738(table, slot6*, list): binary search of a fighter's move list (count +0, 0x20-byte entries, slot at +4)
// by slot; returns the entry's slot pointer (move code at +8) or 0. Play-time move resolution goes through here.
extern "C" REX_FUNC(sub_82EF1738) {
  __imp__sub_82EF1738(ctx, base);
  if (!REXCVAR_GET(ufc3_trace_moves) || !ctx.r3.u32) return;
  using namespace ufc3_rules;
  char code[9] = {};
  std::memcpy(code, base + ctx.r3.u32 + 8, 8);
  uint32_t lr = static_cast<uint32_t>(ctx.lr);
  auto& t = Trace();
  std::lock_guard<std::mutex> lock(t.mu);
  ++t.calls[lr];
  if (GroundStrikeCode(code)) {
    uint64_t n = ++t.gs[code];
    if (n <= 30 || n % 50 == 0) REXLOG_INFO("[moves] ground strike {} via {:08X} (#{})", code, lr, n);
  } else if (IsElbowCode(base, code)) {
    uint64_t n = ++t.gs[std::string("elbow:") + code];
    if (n <= 30 || n % 50 == 0) REXLOG_INFO("[moves] elbow {} via {:08X} (#{})", code, lr, n);
  }
  auto now = std::chrono::steady_clock::now();
  if (now - t.last > std::chrono::seconds(10)) {
    t.last = now;
    std::string c, g;
    for (auto& [k, v] : t.calls) c += fmt::format(" {:08X}:{}", k, v);
    for (auto& [k, v] : t.gs) g += fmt::format(" {}:{}", k, v);
    REXLOG_INFO("[moves] lookups per caller:{}", c);
    if (!g.empty()) REXLOG_INFO("[moves] totals:{}", g);
  }
}

// --ufc3_trace_fighter_dump=N: write both fighter objects (first 0x8000 bytes) to <exe dir>/fdump_<i>_<n>.bin every 2 s,
// N times, from the moment ufc3_trace_fighter_dump_after seconds have passed since the first moveset setup. Used once
// to find the field holding the move being played.
#include <fstream>
#include <thread>
#include <windows.h>
REXCVAR_DEFINE_INT32(ufc3_trace_fighter_dump, 0, "ufc3", "Dump the fighter objects N times (2 s apart), research only");
REXCVAR_DEFINE_INT32(ufc3_trace_fighter_dump_after, 90, "ufc3", "Seconds after fight load before the first fighter dump");
namespace ufc3_rules {
void StartFighterDumps() {
  static std::atomic<bool> started{false};
  if (REXCVAR_GET(ufc3_trace_fighter_dump) <= 0 || started.exchange(true)) return;
  std::thread([] {
    std::this_thread::sleep_for(std::chrono::seconds(REXCVAR_GET(ufc3_trace_fighter_dump_after)));
    for (int n = 0; n < REXCVAR_GET(ufc3_trace_fighter_dump); ++n) {
      const uint8_t* base = Mem();
      for (int i = 0; i < 2; ++i) {
        uint32_t f = g_fighters[i];
        if (!f) continue;
        std::ofstream o(fmt::format("fdump_{}_{:02}.bin", i, n), std::ios::binary);
        o.write(reinterpret_cast<const char*>(base + f), 0x8000);
        // Pointer fields whose target holds a move code at +0 / +8 / +0x10 (motion records keep it at +0x10).
        std::string found;
        for (uint32_t off = 0; off < 0x8000; off += 4) {
          uint32_t p = L32(base, f + off);
          if (p < 0xA0000000u || p > 0xBFFF0000u) continue;  // physical heap only (fighters, lists, records)
          MEMORY_BASIC_INFORMATION mi;
          if (!VirtualQuery(base + p, &mi, sizeof mi) || mi.State != MEM_COMMIT ||
              (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !(mi.Protect & (PAGE_READONLY | PAGE_READWRITE |
              PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY)) ||
              static_cast<const uint8_t*>(mi.BaseAddress) + mi.RegionSize < base + p + 0x18)
            continue;
          for (uint32_t at : {0u, 8u, 0x10u}) {
            const char* c = reinterpret_cast<const char*>(base + p + at);
            bool ok = c[0] >= 'A' && c[0] <= 'Z';
            for (int k = 1; ok && k < 8; ++k) ok = (c[k] >= '0' && c[k] <= '9') || (c[k] >= 'a' && c[k] <= 'z');
            if (ok) found += fmt::format(" +{:X}->{:08X}+{:X}:{}", off, p, at, std::string(c, 8));
          }
        }
        REXLOG_INFO("[rules] fighter {} dump {} code pointers:{}", i, n, found);
      }
      REXLOG_INFO("[rules] fighter dump {} ({:08X} {:08X})", n, uint32_t(g_fighters[0]), uint32_t(g_fighters[1]));
      std::this_thread::sleep_for(std::chrono::seconds(2));
    }
  }).detach();
}
}  // namespace ufc3_rules

// --ufc3_trace_round: once a second from the first moveset setup, log the match clock state (research for the round
// format work): match [0x83574A08] +15832 elapsed (float, counts up while the clock runs), +732 round index,
// +0x2DC / +0x2E0 (HUD: RoundSeconds(rb, [+0x2DC]); remaining = [+0x2E0] - scaled elapsed), the time-scale float
// 0x8333A480 and the frame struct 0x833C80B8 (+0x38 frame delta, +0x40 the RoundTicks factor), rule block +0xA / +0xC.
REXCVAR_DEFINE_BOOL(ufc3_trace_round, false, "ufc3", "Log the match clock state once a second (research)");
namespace ufc3_rules {
inline float LF(const uint8_t* base, uint32_t a) {
  uint32_t u = L32(base, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
void StartRoundTrace() {
  static std::atomic<bool> started{false};
  if (!REXCVAR_GET(ufc3_trace_round) || started.exchange(true)) return;
  std::thread([] {
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      const uint8_t* base = Mem();
      uint32_t m = L32(base, 0x83574A08);
      uint16_t secs = static_cast<uint16_t>((base[kSettings + 0x3292A] << 8) | base[kSettings + 0x3292B]);
      uint16_t flags = static_cast<uint16_t>((base[kSettings + 0x3292C] << 8) | base[kSettings + 0x3292D]);
      if (!m) continue;
      {  // the HUD clock source sub_82B7F0F0: [m+0x2E0] - int(int(m+0x3DE8) * ts) / int(f40)
        float e = LF(base, m + 0x3DE8);
        int32_t te = e > 0 ? static_cast<int32_t>(e) : 0;
        int32_t hud = static_cast<int32_t>(L32(base, m + 0x2E0)) -
                      static_cast<int32_t>(static_cast<float>(te) * LF(base, 0x8333A480)) /
                          static_cast<int32_t>(LF(base, 0x833C80F8));
        REXLOG_INFO("[round] hud {} (3DE8 {:.1f} 3DDC {:.1f})", hud, e, LF(base, m + 0x3DDC));
      }
      REXLOG_INFO("[round] elapsed {:.1f} idx {} 2DC {} 2E0 {} ts {:.4f} fd {:.4f} f40 {:.3f} rb secs {} flags {:04X} byte {} rounds {}",
                  LF(base, m + 15832), static_cast<int32_t>(L32(base, m + 732)), static_cast<int32_t>(L32(base, m + 0x2DC)),
                  static_cast<int32_t>(L32(base, m + 0x2E0)), LF(base, 0x8333A480), LF(base, 0x833C80B8 + 0x38),
                  LF(base, 0x833C80B8 + 0x40), secs, flags, base[kRuleByte], base[kSettings + 0x32924]);
    }
  }).detach();
}
}  // namespace ufc3_rules

// ---------------------------------------------------------------------------------------------------------------
// Rounds (FINDINGS-rules-mixer.md "Rounds"). Stock engine:
//   RoundSeconds(rb, i) = rb+0xA (300), doubled for round 1 when byte == 1 and flags & 0x80 (PRIDE presets); the HUD
//     clock starts from it (match +0x2E0) and is clamped to it.
//   RoundTicks(rb, i) = those seconds * int([0x833C80F8] = 60) * (1.0 / ts); the round is over when the match's
//     elapsed counter (+0x3DD8, ~60 per real second at 60 fps) reaches it. ts = float 0x8333A480 = 2.0: the fight
//     clock runs at 2x real time (a 5:00 UFC round lasts ~2.5 real minutes, PRIDE's 10:00 ~5).
//   ElapsedToClock(rb, ticks) = int(ticks * ts) (the HUD divides by 60). ElapsedBeforeRound(rb, n) = seconds before n.
// Overrides: one per-round length for all four, and ts = 1.0 when the real-time clock is on. With every round cvar
// at its default they call the original (stock timing untouched).
REXCVAR_DEFINE_STRING(ufc3_rule_round_format, "", "ufc3",
                      "Round lengths: empty = follow ufc3_rules, game (stock), ufc (all rounds equal), pride (round 1 "
                      "twice as long, the stock PRIDE 10-5-5), custom (only the minute cvars)");
REXCVAR_DEFINE_INT32(ufc3_rule_rounds, -1, "ufc3", "Number of rounds 1-5 (-1 = the rule screen's)");
REXCVAR_DEFINE_INT32(ufc3_rule_round_minutes, -1, "ufc3",
                     "Round length in clock minutes 1-99, every round (-1 = the rule screen's)");
REXCVAR_DEFINE_INT32(ufc3_rule_first_round_minutes, -1, "ufc3",
                     "First round length in clock minutes 1-99 (-1 = from the round format)");
REXCVAR_DEFINE_INT32(ufc3_rule_real_time_clock, -1, "ufc3",
                     "Fight clock speed: -1 or 0 the game's 2x clock, 1 real time (a 5:00 round lasts 5 minutes)");

namespace ufc3_rules {
enum class RoundFormat { kGame, kUfc, kPride, kCustom };
inline RoundFormat GetRoundFormat() {
  const std::string& s = REXCVAR_GET(ufc3_rule_round_format);
  if (s == "game") return RoundFormat::kGame;
  if (s == "ufc") return RoundFormat::kUfc;
  if (s == "pride") return RoundFormat::kPride;
  if (s == "custom") return RoundFormat::kCustom;
  switch (GetPreset()) {  // empty: follow the rules preset (valetudo keeps the rule screen's format)
    case Preset::kUfc: return RoundFormat::kUfc;
    case Preset::kPride: return RoundFormat::kPride;
    default: return RoundFormat::kGame;
  }
}
// Vale tudo's one long round (early UFC) while the round format follows the preset; never on a career / legend
// fight's own rules (g_fight_on: they keep their rounds).
constexpr int32_t kValeTudoMinutes = 30;
inline bool PresetLongRound() {
  return GetPreset() == Preset::kOpen && REXCVAR_GET(ufc3_rule_round_format).empty() && !g_fight_on;
}
// Round length in clock minutes: the cvar (1-99), else vale tudo's 30, else -1 = the rule screen's.
inline int32_t RoundMinutes() {
  int32_t rm = REXCVAR_GET(ufc3_rule_round_minutes);
  if (rm >= 1 && rm <= 99) return rm;
  return PresetLongRound() ? kValeTudoMinutes : -1;
}
// Round count: the cvar (1-5), else vale tudo's 1, else -1 = the rule screen's.
inline int32_t RoundsCount() {
  int32_t n = REXCVAR_GET(ufc3_rule_rounds);
  if (n >= 1 && n <= 5) return n;
  return PresetLongRound() ? 1 : -1;
}
inline uint16_t L16(const uint8_t* base, uint32_t a) { return static_cast<uint16_t>((base[a] << 8) | base[a + 1]); }
inline bool RoundsTouched() {
  return GetRoundFormat() != RoundFormat::kGame || RoundMinutes() > 0 ||
         REXCVAR_GET(ufc3_rule_first_round_minutes) > 0 || REXCVAR_GET(ufc3_rule_real_time_clock) == 1;
}
// Clock seconds of round i (0-based); rb = rule block address. kGame = the stock formula.
inline uint32_t RoundSecs(const uint8_t* base, uint32_t rb, int32_t i) {
  uint32_t secs = L16(base, rb + 0xA);
  bool stock_long = base[rb + 2] == 1 && (L16(base, rb + 0xC) & 0x80);
  RoundFormat f = GetRoundFormat();
  bool long1 = f == RoundFormat::kGame ? stock_long : f == RoundFormat::kPride;
  int32_t rm = RoundMinutes(), fm = REXCVAR_GET(ufc3_rule_first_round_minutes);
  if (rm >= 1 && rm <= 99) {
    secs = static_cast<uint32_t>(rm) * 60;
    // A set ROUND LENGTH (or vale tudo's 30) is every round's length, as the menu row says: no automatic round-1
    // doubling. PRIDE rules / preset made 10 MIN a 20:00 first round (10 real minutes, no clock shown): players read it
    // as a round that never ends (QUEUE CUSTOM-ROUND-TIME-NEVER-ENDS 12-05). ufc3_rule_round_format=pride or
    // ufc3_rule_first_round_minutes still set a longer round 1.
    if (REXCVAR_GET(ufc3_rule_round_format) != "pride") long1 = false;
  }
  if (i == 0) {
    if (fm >= 1 && fm <= 99) return static_cast<uint32_t>(fm) * 60;
    if (long1) return secs * 2;
  }
  return secs;
}
inline float ClockScale(const uint8_t* base) {
  if (REXCVAR_GET(ufc3_rule_real_time_clock) == 1) return 1.0f;
  return LF(base, 0x8333A480);
}
}  // namespace ufc3_rules

REX_EXTERN(__imp__sub_82EDA700);
REX_EXTERN(__imp__sub_82EDA660);
REX_EXTERN(__imp__sub_82EDA738);
REX_EXTERN(__imp__sub_82EDA338);
// RoundSeconds(rb, round) -> u16 clock seconds.
extern "C" REX_FUNC(sub_82EDA700) {
  using namespace ufc3_rules;
  if (!RoundsTouched()) return __imp__sub_82EDA700(ctx, base);
  ctx.r3.u64 = RoundSecs(base, ctx.r3.u32, ctx.r4.s32) & 0xFFFF;
}
// RoundTicks(rb, round) -> elapsed-counter units at which the round ends (0 when the clock scale is 0).
extern "C" REX_FUNC(sub_82EDA660) {
  using namespace ufc3_rules;
  if (!RoundsTouched()) return __imp__sub_82EDA660(ctx, base);
  float ts = ClockScale(base);
  if (ts == 0.0f) {
    ctx.r3.u64 = 0;
    return;
  }
  int32_t per_sec = static_cast<int32_t>(LF(base, 0x833C80F8));
  int32_t ticks = static_cast<int32_t>(RoundSecs(base, ctx.r3.u32, ctx.r4.s32)) * per_sec;
  ctx.r3.s64 = static_cast<int32_t>((1.0f / ts) * static_cast<float>(ticks));
}
// ElapsedBeforeRound(rb, n) -> clock seconds of rounds 0..n-1.
extern "C" REX_FUNC(sub_82EDA738) {
  using namespace ufc3_rules;
  if (!RoundsTouched()) return __imp__sub_82EDA738(ctx, base);
  uint32_t rb = ctx.r3.u32, sum = 0;
  for (int32_t i = 0; i < ctx.r4.s32 && i < 99; ++i) sum += RoundSecs(base, rb, i);
  ctx.r3.u64 = sum;
}
// ElapsedToClock(rb, ticks) -> int(ticks * ts) (the HUD divides by 60).
extern "C" REX_FUNC(sub_82EDA338) {
  using namespace ufc3_rules;
  if (REXCVAR_GET(ufc3_rule_real_time_clock) != 1) return __imp__sub_82EDA338(ctx, base);
  ctx.r3.s64 = static_cast<int32_t>(static_cast<float>(ctx.r4.s32) * ClockScale(base));
}

// Referee resets (PT-VALETUDO-STANDUP, FINDINGS-valetudo-standup.md). The ref's reset step sub_82CE6800 reads the
// stall request [[ref]+28388]+1264 (ref = sub_82B7BAA8(match manager [0x83574A08], 0)) and, when set, runs the reset
// sub_82CE5880 -> sub_82CB74F0: clinch break, ground stand-up or the class-5 reset (kind picked from the fighters'
// motion class by sub_82CBE5B8). With resets off the request is hidden from that one call and put back after, so
// whatever owns the flag sees no change and the ref never steps in.
// PT-VALETUDO-REF-LOOP: two more ref steps read the same request, the walk-over sub_82CBF820 (anim_step_trace.h) and
// the gesture sub_82CC01E8 (fps_trunc_trace.h); hidden from the reset alone, the ref kept walking over and waving
// without ever breaking them. All three go through CallStallHidden (ref_stall_hide.h).
REX_EXTERN(__imp__sub_82CE6800);
REX_EXTERN(__imp__sub_82B7BAA8);
namespace ufc3_rules {
void YellowCardStallTick(PPCContext& ctx, uint8_t* base);
void StallPoll(PPCContext& ctx, uint8_t* base);
void CallStallHidden(PPCContext& ctx, uint8_t* base, void (*orig)(PPCContext&, uint8_t*)) {
  if (orig == &__imp__sub_82CE6800) {
    YellowCardStallTick(ctx, base);
    if (REXCVAR_GET(ufc3_trace_refstate)) StallPoll(ctx, base);
  }
  if (!StandupsOff()) return orig(ctx, base);
  const uint32_t match = L32(base, 0x83574A08);
  if (match < 0x10000) return orig(ctx, base);
  // The characters that carry the request: the two fighters (match slots 95/96, as the walk steps read them) and
  // sub_82B7BAA8(match, 0) (what the reset step reads).
  uint32_t chars[3] = {L32(base, match + 380), L32(base, match + 384), 0};
  {
    PPCContext c = ctx;  // own registers; the callee's frame goes below the caller's r1
    c.r3.u64 = match;
    c.r4.u64 = 0;
    __imp__sub_82B7BAA8(c, base);
    chars[2] = c.r3.u32;
  }
  uint32_t flag[3] = {}, req[3] = {};
  bool any = false;
  for (int i = 0; i < 3; ++i) {
    const uint32_t ctl = chars[i] >= 0x10000 ? L32(base, chars[i] + 28388) : 0;
    if (ctl < 0x10000) continue;
    bool dup = false;
    for (int j = 0; j < i; ++j) dup |= flag[j] == ctl + 1264;
    if (dup) continue;
    flag[i] = ctl + 1264;
    req[i] = L32(base, flag[i]);
    if (req[i]) {
      any = true;
      std::memset(base + flag[i], 0, 4);
    }
  }
  if (!any) return orig(ctx, base);
  static uint32_t last_req = 0;
  const uint32_t shown = req[0] | req[1] | req[2];
  if (REXCVAR_GET(ufc3_trace_rules) && last_req != shown)
    REXLOG_INFO("[rules] ref stall request {} {} {} hidden (stand-ups off)", req[0], req[1], req[2]);
  last_req = shown;
  orig(ctx, base);
  for (int i = 0; i < 3; ++i) {
    if (!req[i] || L32(base, flag[i]) != 0) continue;
    const uint32_t be = __builtin_bswap32(req[i]);
    std::memcpy(base + flag[i], &be, 4);
  }
}
}  // namespace ufc3_rules
extern "C" REX_FUNC(sub_82CE6800) { ufc3_rules::CallStallHidden(ctx, base, &__imp__sub_82CE6800); }

// TRACE (REF-STANDUPS research): every stall event 212 / 247 into the controller message handler, with the guest
// call chain, and every change of the request on the ref / fighters.
REX_EXTERN(__imp__sub_82C28058);
namespace ufc3_rules {
inline uint32_t StallChar(uint8_t* base, uint32_t ctl) {
  const uint32_t match = L32(base, 0x83574A08);
  if (match < 0x10000) return 9;
  for (int i = 0; i < 2; ++i) {
    const uint32_t c = L32(base, match + 380 + 4 * i);
    if (c >= 0x10000 && L32(base, c + 28388) == ctl) return i;
  }
  return 2;
}
inline void StallEventTrace(PPCContext& ctx, uint8_t* base) {
  const uint32_t ctl = ctx.r3.u32, pkt = ctx.r4.u32;
  if (pkt < 0x10000) return;
  const uint8_t id = base[pkt];
  if (id != 212 && id != 247) return;
  std::string chain = fmt::format("{:08X}", uint32_t(ctx.lr));
  uint32_t sp = ctx.r1.u32;
  for (int i = 0; i < 10 && sp >= 0x10000; ++i) {
    const uint32_t up = L32(base, sp);
    if (up <= sp || up - sp > 0x10000) break;
    chain += fmt::format(" {:08X}", L32(base, up - 8));
    sp = up;
  }
  REXLOG_INFO("[stall] event {} payload {} ctl {:08X} char {} req {} pkt {:08X} {:08X} {:08X} {:08X} | {}", id,
              int32_t(L32(base, pkt + 4)), ctl, StallChar(base, ctl), L32(base, ctl + 1264), L32(base, pkt),
              L32(base, pkt + 4), L32(base, pkt + 8), L32(base, pkt + 12), chain);
}
void StallPoll(PPCContext& ctx, uint8_t* base) {
  const uint32_t match = L32(base, 0x83574A08);
  if (match < 0x10000) return;
  PPCContext c = ctx;
  c.r3.u64 = match;
  c.r4.u64 = 0;
  __imp__sub_82B7BAA8(c, base);
  const uint32_t chars[3] = {L32(base, match + 380), L32(base, match + 384), c.r3.u32};
  static uint32_t last[3] = {};
  for (int i = 0; i < 3; ++i) {
    const uint32_t ctl = chars[i] >= 0x10000 ? L32(base, chars[i] + 28388) : 0;
    const uint32_t req = ctl >= 0x10000 ? L32(base, ctl + 1264) : 0;
    if (req == last[i]) continue;
    REXLOG_INFO("[stall] req char {} ({:08X} ctl {:08X}) {} -> {}", i, chars[i], ctl, last[i], req);
    last[i] = req;
  }
}
}  // namespace ufc3_rules
// REF STAND-UPS (FINDINGS-valetudo-standup.md "The stall timer"). The referee manager's state 0 step sub_82CE6B58
// calls sub_82CE6650(mgr, f1 = frame dt): while a stall watch is on (mgr+0), mgr+8 += rate * dt, rate = sub_82CE6460
// (max of 1 and the tuning multipliers); at mgr+8 >= threshold mgr+12 (set when the watch starts, sub_82CE5EE8) the
// reset starts: mgr+56 (resets this fight) + 1, state 1, sub_82CC0E10(ref, 1). NORMAL / PATIENT feed the timer a
// smaller dt, so the threshold takes 2x / 3x as long and the stock reset (walk over, wave, act) runs unchanged.
// NEVER / vale tudo / rules-mixer stand-ups off (StandupsOff): the timer step does not run, so no reset ever starts.
// (With the timer left running, rs-vt / rs-never 12-05: the reset started after the stock 18 s, the ref walked over and
// played his wave, the hidden request kept him from acting, and he stayed in the reset state for the rest of the fight:
// the PT-VALETUDO-REF-LOOP picture.) CallStallHidden stays as the second guard.
REX_EXTERN(__imp__sub_82CE6650);
namespace ufc3_rules {
inline double RefPatienceScale(int level) { return level == kRefNormal ? 0.5 : level == kRefPatient ? 1.0 / 3.0 : 1.0; }
struct StallWatch {
  uint32_t on = 0, resets = 0;
  uint32_t frames = 0, counting = 0;   // frames since the watch started / frames the timer moved
};
inline StallWatch g_watch;
// dt is in frames (1.0 a frame at 60 fps), the threshold too (stock 480 = 8 s of stall).
inline void StallTimerStep(PPCContext& ctx, uint8_t* base) {
  const uint32_t mgr = ctx.r3.u32;
  const int level = StandupsOff() ? kRefNever : RefPatienceLevel();
  const double dt = ctx.f1.f64;
  if (level == kRefNormal || level == kRefPatient) ctx.f1.f64 = dt * RefPatienceScale(level);
  const bool trace = REXCVAR_GET(ufc3_trace_refstate) && mgr >= 0x10000;
  const float acc0 = trace ? LF(base, mgr + 8) : 0.f;
  if (level != kRefNever) __imp__sub_82CE6650(ctx, base);
  if (!trace) return;
  StallWatch& w = g_watch;
  const uint32_t on = L32(base, mgr), resets = L32(base, mgr + 56);
  const float acc = LF(base, mgr + 8), thr = LF(base, mgr + 12);
  if (on && !w.on) {
    w.frames = w.counting = 0;
    REXLOG_INFO("[stall] watch on: threshold {:.0f} frames ({:.1f} s), level {}", thr, thr / 60.0, level);
  }
  if (on) {
    ++w.frames;
    if (acc != acc0) ++w.counting;
    if (w.frames % 120 == 0)
      REXLOG_INFO("[stall] watch {:.0f} s: timer {:.0f} / {:.0f} ({} frames paused)", w.frames / 60.0, acc, thr,
                  w.frames - w.counting);
  }
  if (resets > w.resets)
    REXLOG_INFO("[stall] RESET #{} {:.1f} s after the watch started ({:.1f} s paused), level {}", resets,
                w.frames / 60.0, (w.frames - w.counting) / 60.0, level);
  w.resets = resets;
  if (!on && w.on) REXLOG_INFO("[stall] watch off after {:.1f} s", w.frames / 60.0);
  w.on = on;
}
}  // namespace ufc3_rules
extern "C" REX_FUNC(sub_82CE6650) {
  ufc3_sliders::SkipCount(0x82CE6650);
  ufc3_rules::StallTimerStep(ctx, base);
}

extern "C" REX_FUNC(sub_82C28058) {
  ufc3_sliders::SkipCount(0x82C28058);
  if (REXCVAR_GET(ufc3_trace_refstate)) ufc3_rules::StallEventTrace(ctx, base);
  __imp__sub_82C28058(ctx, base);
}

// PRIDE yellow cards (PRIDE-YELLOW-CARD-BUILD, scout notes in QUEUE.md). The game's stall request names no staller
// (it sits on the referee only), so the staller is our rule, decided at the request's rising edge in the reset step:
// activity since the last break / round start = judge stat events per corner (sub_82B6EDB8(J, corner, event, scale),
// J = [0x8344AC80]; every attempt the judges see, landed or not; event 3 = damage, scale = amount). A fighter is
// passive when the other did >= 2x his events, his rate is under a low floor and he was not taking the damage. Ladder
// per fighter (JUDGING-YC-BUILD, owner 12-05): warning (free), yellow -10%, yellow -10%, red "REPEAT WARNINGS" -20%,
// every later card red -20%; no DQ. ufc3_yellow_card 1: log only. 2: the telop + card meter (yellow_card_telop.h) on
// every warning / card; the cards are counted through the fight and their % taken off each judge's FINAL total right
// before a decision (judging.h result hook), off slot 0 of the last round (the PRIDE decision sub_82B6E700 sums every
// slot of every round per judge; slot int = [J+8] + judge*412 + round*32 + corner*16 + slot*4, judging.h). Gate:
// PRIDE-judged fight under FAIR judging only (ufc3_judging::g_cards; review B1: a UFC-judged fight with the PRIDE
// preset read the penalty as a 10-point-must band). Rates are per minute of fight time = real time summed over the
// judges' ticks, each step capped at 0.1 s: a pause (no ticks) or a hitch adds nothing (review B2). Not a frame count:
// jyc-p2-close 12-05 counted 73 s of 60 Hz ticks in a 121 s window (4 games at once, fewer ticks than 60 a second).
// PRIDE-YELLOW-CARD-TOPSTALLER: on a ground lay-and-pray both fighters sit under the floor, so the top fighter is the
// staller. Ground side per fighter = the CPU AI's Player.GetSt(36) "ground_side" (0 top, 1 bottom: the AI script
// weighs its top-defence stats on 0, bottom-defence on 1): snapshot bit 26 written by sub_82BB7C10 from
// sub_82B9A478(char, 0) = (char+27744 != -1). char+27744 = slot of the fighter holding this one down (-1 = none); runs
// yc-top-5a/5blue 12-02: set on the bottom fighter at the takedown, cleared at the stand-up, but left over in a
// standing front headlock, so it only counts with both fighters in a ground position. Read straight from the char so
// it works for pad fighters too. Corner c's char = match slot 95 + [J+16+136c] (as the judges' tick sub_82B6F6C0).
REX_EXTERN(__imp__sub_82B6EDB8);
namespace ufc3_yc_telop {
// yellow_card_telop.h (after titles.h): the telop for corner c (kind 0 warning, 1 yellow, 2 red; meter = the
// fighter's cards oldest first, 1 yellow / 2 red) for secs; returns "id <n> '<name>'" for the log.
std::string Show(const PPCContext& ctx, uint8_t* base, int corner, const std::string& line, int kind,
                 const std::vector<uint8_t>& meter, float secs);
}
namespace ufc3_rules {
// Per judge: the corner's PRIDE total so far (every slot of rounds 0..round), as sub_82B6E700 sums it at the end.
inline int32_t YcJudgeTotal(const uint8_t* base, uint32_t rows, uint32_t judge, int round, int c) {
  int32_t t = 0;
  for (int r = 0; r <= round && r < int(ufc3_judging::kRounds); ++r)
    for (int s = 0; s < 4; ++s)
      t += static_cast<int32_t>(L32(base, rows + judge * ufc3_judging::kJudgeStride + 32 * r + 16 * c + 4 * s));
  return t;
}
// The cards' penalty at the decision: pct of each judge's final total for corner c, off slot 0 of the last round.
inline void YcPenalty(uint8_t* base, int c, int pct, const std::string& cards) {
  const uint32_t j = L32(base, 0x8344AC80);
  if (j < 0x10000) return;
  const uint32_t rows = L32(base, j + 8), judges = L32(base, j + 4);
  const int round = static_cast<int>(L32(base, j + 12));
  if (rows < 0x10000 || judges == 0 || judges > ufc3_judging::kJudges || round < 0 ||
      round >= int(ufc3_judging::kRounds)) {
    REXLOG_WARN("[yc] decision penalty {} -{}% not applied (judges {} round {})", c ? "blue" : "red", pct, judges,
                round);
    return;
  }
  std::string log;
  for (uint32_t k = 0; k < judges; ++k) {
    const int32_t total = YcJudgeTotal(base, rows, k, round, c);
    const int32_t pen = total > 0 ? (total * pct + 50) / 100 : 0;
    const uint32_t a = rows + k * ufc3_judging::kJudgeStride + 32 * round + 16 * c;
    const uint32_t v = __builtin_bswap32(static_cast<uint32_t>(static_cast<int32_t>(L32(base, a)) - pen));
    std::memcpy(base + a, &v, 4);
    ufc3_judging::Penalty(static_cast<unsigned>(round), static_cast<unsigned>(c), k, pen);
    log += fmt::format(" J{} {}-{}", k + 1, total, pen);
  }
  REXLOG_INFO("[yc] decision penalty {} R{} -{}% ({}) off final totals:{}", c ? "blue" : "red", round + 1, pct, cards,
              log);
}
// Per judge red-blue totals (log: proof of the card in the decision).
inline std::string YcTotals(const uint8_t* base) {
  const uint32_t j = L32(base, 0x8344AC80);
  if (j < 0x10000) return "-";
  const uint32_t rows = L32(base, j + 8), judges = L32(base, j + 4);
  const int round = static_cast<int>(L32(base, j + 12));
  if (rows < 0x10000 || judges == 0 || judges > ufc3_judging::kJudges) return "-";
  std::string s;
  for (uint32_t k = 0; k < judges; ++k)
    s += fmt::format("{}J{} {}-{}", k ? " " : "", k + 1, YcJudgeTotal(base, rows, k, round, 0),
                     YcJudgeTotal(base, rows, k, round, 1));
  return s;
}
inline uint32_t YcChar(const uint8_t* base, uint32_t match, int c) {
  const uint32_t j = L32(base, 0x8344AC80);
  if (j < 0x10000) return 0;
  const uint32_t slot = L32(base, j + 16 + 136 * c);
  return slot < 10 ? L32(base, match + 4 * (95 + slot)) : 0;
}
// char+27744 (-1 = none; -2 = no char).
inline int32_t YcGroundSide(const uint8_t* base, uint32_t chr) {
  return chr >= 0x10000 ? static_cast<int32_t>(L32(base, chr + 27744)) : -2;
}
// Body position = Player.GetSt(13) "pos" (snapshot +14 from sub_82C5D3E8(char) = int16 char+22078 when in range;
// 100s stand/clinch, 200-253 ground).
inline int32_t YcPos(const uint8_t* base, uint32_t chr) {
  if (chr < 0x10000) return -2;
  return static_cast<int16_t>(__builtin_bswap16(*reinterpret_cast<const uint16_t*>(base + chr + 22078)));
}
struct YellowCardState {
  uint32_t ev[2][16] = {};     // judge events per corner and event id, this window
  float dmg[2] = {};           // event 3 amounts per corner (damage dealt), this window
  uint32_t fight_ev[2] = {};   // whole fight
  int passive[2] = {};         // passive breaks per corner (1st = warning, then cards)
  std::vector<uint8_t> cards[2];  // cards per corner, oldest first: 1 yellow, 2 red (the meter; % at the decision)
  int breaks = 0, round = -1;
  bool ended = false;
  uint32_t last_req = 0;
  double fight_secs = 0;       // fight time this window (judges' ticks, capped steps; none while paused)
  std::chrono::steady_clock::time_point tick{};  // last judges' tick
  int32_t side[2] = {-3, -3};  // last logged ground side per corner (trace on change)
  int32_t pos[2] = {-3, -3};   // last logged body position per corner
  std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
};
inline YellowCardState g_yc;
inline std::mutex g_yc_mu;
constexpr int kYcPct[3] = {0, 10, 20};  // warning, yellow, red
constexpr double kYcMaxStep = 0.1;  // s per judges' tick at most

inline bool YellowCardOn(const uint8_t* base) {
  if (REXCVAR_GET(ufc3_yellow_card) <= 0 || !ufc3_judging::g_cards.load(std::memory_order_acquire)) return false;
  const Preset p = GetPreset();
  return p == Preset::kPride || (p == Preset::kGame && BytePride(base));
}
// Card n of a fighter (1 = his 1st passive break): 0 warning, 1 yellow (2nd, 3rd), 2 red (4th on).
inline int YcKind(int n) { return n <= 1 ? 0 : n <= 3 ? 1 : 2; }
inline int YcCardsPct(const std::vector<uint8_t>& cards) {
  int pct = 0;
  for (uint8_t k : cards) pct += kYcPct[k];
  return pct;
}
// "YELLOW CARD x2 + RED CARD x1" (decision line, log).
inline std::string YcCardsText(const std::vector<uint8_t>& cards) {
  int y = 0, r = 0;
  for (uint8_t k : cards) (k == 2 ? r : y) += 1;
  std::string s = y ? fmt::format("YELLOW CARD x{}", y) : "";
  if (r) s += fmt::format("{}RED CARD x{}", s.empty() ? "" : " + ", r);
  return s;
}

inline uint32_t YcActivity(int c) {
  uint32_t n = 0;
  for (int e = 0; e < 16; ++e) n += g_yc.ev[c][e];
  return n;
}
inline std::string YcEvents(int c) {
  std::string s;
  for (int e = 0; e < 16; ++e)
    if (g_yc.ev[c][e]) s += fmt::format("{}{}:{}", s.empty() ? "" : " ", e, g_yc.ev[c][e]);
  return s.empty() ? "-" : s;
}
// Logs the window (why = "break" / "round end") and starts the next one.
// The log keeps the wall secs next to the fight secs the rates use.
inline void YcCloseWindow(const char* why, const char* verdict) {
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_yc.since).count();
  REXLOG_INFO("[yc] {} #{} R{} {:.0f}s fight {:.0f}s act red {} blue {} | dmg red {:.1f} blue {:.1f} | ev red [{}] "
              "blue [{}] | fight red {} blue {} -> {}",
              why, g_yc.breaks, g_yc.round + 1, secs, g_yc.fight_secs, YcActivity(0), YcActivity(1),
              g_yc.dmg[0], g_yc.dmg[1], YcEvents(0), YcEvents(1), g_yc.fight_ev[0], g_yc.fight_ev[1], verdict);
  std::memset(g_yc.ev, 0, sizeof(g_yc.ev));
  g_yc.dmg[0] = g_yc.dmg[1] = 0.0f;
  g_yc.fight_secs = 0;
  g_yc.since = std::chrono::steady_clock::now();
}

void YellowCardFightStart() {
  std::lock_guard<std::mutex> lk(g_yc_mu);
  if (!g_yc.ended && (g_yc.breaks || g_yc.fight_ev[0] || g_yc.fight_ev[1]))
    REXLOG_INFO("[yc] fight end: {} stall breaks, passive red {} blue {}", g_yc.breaks, g_yc.passive[0],
                g_yc.passive[1]);
  g_yc = YellowCardState{};
}

// Every frame (judges' tick sub_82B6F6C0, cs60_trace.h): trace position / ground side changes. The stall tick below
// only runs while the referee steps in, so it can't show a position before the break.
void YellowCardFrame(uint8_t* base) {
  if (!YellowCardOn(base)) return;
  const uint32_t match = L32(base, 0x83574A08);
  if (match < 0x10000) return;
  const uint32_t chr[2] = {YcChar(base, match, 0), YcChar(base, match, 1)};
  const int32_t side[2] = {YcGroundSide(base, chr[0]), YcGroundSide(base, chr[1])};
  const int32_t pos[2] = {YcPos(base, chr[0]), YcPos(base, chr[1])};
  std::lock_guard<std::mutex> lk(g_yc_mu);
  const auto now = std::chrono::steady_clock::now();
  if (g_yc.tick.time_since_epoch().count())
    g_yc.fight_secs += std::min(std::chrono::duration<double>(now - g_yc.tick).count(), kYcMaxStep);
  g_yc.tick = now;
  if (side[0] == g_yc.side[0] && side[1] == g_yc.side[1] && pos[0] == g_yc.pos[0] && pos[1] == g_yc.pos[1]) return;
  REXLOG_INFO("[yc] pos red {} blue {} | ground side red {} blue {}", pos[0], pos[1], side[0], side[1]);
  for (int c = 0; c < 2; ++c) {
    g_yc.side[c] = side[c];
    g_yc.pos[c] = pos[c];
  }
}

void YellowCardStallTick(PPCContext& ctx, uint8_t* base) {
  if (!YellowCardOn(base)) return;
  const uint32_t match = L32(base, 0x83574A08);
  if (match < 0x10000) return;
  PPCContext c = ctx;
  c.r3.u64 = match;
  c.r4.u64 = 0;
  __imp__sub_82B7BAA8(c, base);
  const uint32_t ref = c.r3.u32;
  const uint32_t ctl = ref >= 0x10000 ? L32(base, ref + 28388) : 0;
  const uint32_t req = ctl >= 0x10000 ? L32(base, ctl + 1264) : 0;
  const int32_t side[2] = {YcGroundSide(base, YcChar(base, match, 0)), YcGroundSide(base, YcChar(base, match, 1))};
  std::lock_guard<std::mutex> lk(g_yc_mu);
  const int32_t pos[2] = {YcPos(base, YcChar(base, match, 0)), YcPos(base, YcChar(base, match, 1))};
  // Match phase +15632: -1 / 0 through the rounds, 101-116 round end, 200+ stoppage or decision.
  const int32_t phase = static_cast<int32_t>(L32(base, match + 15632));
  if (phase >= 200 && !g_yc.ended) {
    g_yc.ended = true;
    YcCloseWindow("fight end", fmt::format("{} stall breaks, passive red {} blue {} | judge totals red-blue {}",
                                           g_yc.breaks, g_yc.passive[0], g_yc.passive[1], YcTotals(base)).c_str());
  }
  const bool edge = req && !g_yc.last_req;
  g_yc.last_req = req;
  if (!edge) return;
  ++g_yc.breaks;
  // Rates per minute of the window in fight time (yc1-* runs 12-02: CPU fighters do ~35-65 judge events a minute,
  // mostly strike attempts; tools/yellow_card_eval.py re-scores a run's log with other numbers).
  constexpr double kFloorPerMin = 10.0;  // passive = at most this many events a minute since the last break
  constexpr double kOtherPerMin = 20.0;  // ... while the other did at least this many and >= 2x
  constexpr double kTopPerMin = 20.0;    // ground: the top fighter is the staller under this (review F3; was 10)
  constexpr float kTakingDamage = 1.0f;
  const double mins = std::max(g_yc.fight_secs, 1.0) / 60.0;
  const uint32_t a0 = YcActivity(0), a1 = YcActivity(1);
  std::string verdict = "normal break";
  auto card = [&](int p) {
    const char* name = p ? "blue" : "red";
    const int n = ++g_yc.passive[p], kind = YcKind(n);
    if (kind) g_yc.cards[p].push_back(static_cast<uint8_t>(kind));
    const std::string line = kind == 0 ? "WARNING" : kind == 1 ? "YELLOW CARD" : "RED CARD: REPEAT WARNINGS";
    verdict = kind == 0 ? fmt::format("WARNING {}", name)
                        : fmt::format("{} {} #{} (-{}% at the decision, {}% total)", kind == 1 ? "YELLOW CARD" : "RED CARD",
                                      name, g_yc.cards[p].size(), kYcPct[kind], YcCardsPct(g_yc.cards[p]));
    if (REXCVAR_GET(ufc3_yellow_card) < 2) return;
    verdict += " [telop " + ufc3_yc_telop::Show(ctx, base, p, line, kind, g_yc.cards[p], 4.5f) + "]";
  };
  // On a ground position (both 200-253) the fighter whose ground side is NOT set is on top (GetSt(36) = 1 = bottom:
  // the AI weighs its bottom-defence stats then). Off the ground the side can be stale: no top.
  auto ground = [](int32_t p) { return p >= 200 && p <= 253; };
  const int top = ground(pos[0]) && ground(pos[1]) && (side[0] >= 0) != (side[1] >= 0) ? (side[0] >= 0 ? 1 : 0) : -1;
  if (top >= 0) {
    // Ground break with a known top (review B3): only the top fighter can be carded, the bottom one never (he is the
    // one held down). Staller = top under kTopPerMin who landed no damage, whatever the bottom did.
    const uint32_t at = top ? a1 : a0;
    if (at / mins < kTopPerMin) {
      if (g_yc.dmg[top] >= kTakingDamage)
        verdict = fmt::format("{} on top but landing damage, no card", top ? "blue" : "red");
      else
        card(top);
    }
  } else if (a0 != a1) {
    const int p = a0 < a1 ? 0 : 1, o = 1 - p;
    const uint32_t ap = p ? a1 : a0, ao = o ? a1 : a0;
    const char* name = p ? "blue" : "red";
    if (ao >= 2 * ap && ao / mins >= kOtherPerMin && ap / mins <= kFloorPerMin) {
      if (g_yc.dmg[o] >= kTakingDamage)
        verdict = fmt::format("{} quiet but taking damage, no card", name);
      else
        card(p);
    }
  }
  verdict += fmt::format(" | top {} (pos {}/{} side {}/{})", top < 0 ? "-" : top ? "blue" : "red", pos[0], pos[1],
                         side[0], side[1]);
  YcCloseWindow("break", verdict.c_str());
}

// Result routine before a decision (judging.h g_decision_hook, judging lock held): each carded fighter loses the sum
// of his cards' % off every judge's final total (review B4: the same card costs the same whenever it came), then the
// decision line (I2) "YELLOW CARD x1 (-10%)" under his name with the card meter.
void YellowCardDecision(PPCContext& ctx, uint8_t* base) {
  if (!YellowCardOn(base) || REXCVAR_GET(ufc3_yellow_card) < 2) return;
  std::vector<uint8_t> cards[2];
  {
    std::lock_guard<std::mutex> lk(g_yc_mu);
    cards[0] = g_yc.cards[0];
    cards[1] = g_yc.cards[1];
  }
  for (int c = 0; c < 2; ++c) {
    if (cards[c].empty()) continue;
    const int pct = YcCardsPct(cards[c]);
    const std::string text = YcCardsText(cards[c]);
    YcPenalty(base, c, pct, text);
    const std::string line = fmt::format("{} (-{}%)", text, pct);
    const std::string who = ufc3_yc_telop::Show(ctx, base, c, line, cards[c].back(), cards[c], 12.0f);
    REXLOG_INFO("[yc] decision line {}: {} [telop {}]", c ? "blue" : "red", line, who);
  }
}
inline const bool g_yc_decision_hook_set = (ufc3_judging::g_decision_hook = YellowCardDecision, true);
}  // namespace ufc3_rules

// Judges' tick (every frame in a fight): the stock function, then the yellow-card position trace.
REX_EXTERN(__imp__sub_82B6F6C0);
extern "C" REX_FUNC(sub_82B6F6C0) {
  __imp__sub_82B6F6C0(ctx, base);
  ufc3_rules::YellowCardFrame(base);
}

// Judge stat event: counted for the yellow-card staller rule, then the stock function.
extern "C" REX_FUNC(sub_82B6EDB8) {
  using namespace ufc3_rules;
  ufc3_sliders::SkipCount(0x82B6EDB8);
  if (YellowCardOn(base) && ctx.r4.u32 < 2 && ctx.r5.u32 < 16 && ctx.r3.u32 >= 0x10000 &&
      L32(base, ctx.r3.u32 + 288) != 0) {
    std::lock_guard<std::mutex> lk(g_yc_mu);
    const int round = static_cast<int>(L32(base, ctx.r3.u32 + 12));
    if (round != g_yc.round) {
      if (g_yc.round >= 0) YcCloseWindow("round end", "-");
      g_yc.round = round;
    }
    const int c = static_cast<int>(ctx.r4.u32);
    ++g_yc.ev[c][ctx.r5.u32];
    ++g_yc.fight_ev[c];
    if (ctx.r5.u32 == 3) g_yc.dmg[c] += static_cast<float>(ctx.f1.f64);
  }
  // Fair judging (judging.h) may hold back a strike attempt or rescale the event; the yellow card above saw it as stock.
  const ufc3_judging::StatEventLock judging_lock;
  if (!judging_lock.Locked() || ufc3_judging::OnStatEvent(ctx, base))
    __imp__sub_82B6EDB8(ctx, base);
}

// Rounds count: rule block +4, written at each moveset setup (fight load) when RoundsCount() is 1-5 (the cvar or vale
// tudo's one round). Without one, the count we wrote goes back if nothing (MATCH OPTIONS) changed it since.
namespace ufc3_rules {
void ApplyRoundsCount() {
  int32_t n = RoundsCount();
  uint8_t* base = Mem();
  if (n < 1 || n > 5) {
    if (g_rounds_before >= 0 && base[kSettings + 0x32924] == g_rounds_written) {
      REXLOG_INFO("[rules] rounds: {} -> {} (back)", base[kSettings + 0x32924], g_rounds_before);
      base[kSettings + 0x32924] = static_cast<uint8_t>(g_rounds_before);
    }
    g_rounds_before = g_rounds_written = -1;
    return;
  }
  if (base[kSettings + 0x32924] != n) {
    REXLOG_INFO("[rules] rounds: {} -> {}", base[kSettings + 0x32924], n);
    if (g_rounds_before < 0) g_rounds_before = base[kSettings + 0x32924];
    base[kSettings + 0x32924] = static_cast<uint8_t>(n);
  }
  g_rounds_written = n;
}

// Per-fight rules (career encounters, career_director.h): the rules cvars for one fight, the player's own values put
// back after it (PopFightRules: after the fight's result, at the next career fight, on the main menu). Nothing here is
// written to disk (game_settings.txt is written only by the GAMEPLAY SETTINGS screen, from FightRulesOriginal), so a
// quit or crash mid-fight leaves the player's settings as they were.
inline std::mutex g_fight_mutex;
inline std::vector<std::pair<std::string, std::string>> g_fight_saved;  // cvar, the player's value

inline void PushFightRules(const std::vector<std::pair<std::string, std::string>>& set, const std::string& who) {
  std::lock_guard<std::mutex> lk(g_fight_mutex);
  for (const auto& [k, v] : set) {
    bool kept = false;
    for (const auto& s : g_fight_saved) kept |= s.first == k;
    if (!kept) g_fight_saved.emplace_back(k, rex::cvar::GetFlagByName(k));  // a second setup keeps the first original
    rex::cvar::SetFlagByName(k, v);
  }
  g_fight_on = true;
  std::string line;
  for (const auto& [k, v] : set) line += fmt::format(" {}={}", k, v);
  REXLOG_INFO("[rules] fight rules for {}:{}", who, line);
}

inline void PopFightRules(uint8_t* base, const char* why) {
  if (!g_fight_on.exchange(false)) return;
  std::lock_guard<std::mutex> lk(g_fight_mutex);
  std::string line;
  for (const auto& [k, v] : g_fight_saved) {
    rex::cvar::SetFlagByName(k, v);
    line += fmt::format(" {}={}", k, v.empty() ? "\"\"" : v);
  }
  g_fight_saved.clear();
  // ApplyRoundsCount wrote the rule block's round count; with the player's ufc3_rule_rounds off nothing rewrites it.
  const int32_t n = RoundsCount();
  if (g_rounds_before >= 0 && (n < 1 || n > 5)) {
    base[kSettings + 0x32924] = static_cast<uint8_t>(g_rounds_before);
    line += fmt::format(" (round count {} back)", g_rounds_before);
  }
  g_rounds_before = g_rounds_written = -1;
  REXLOG_INFO("[rules] player's rules back ({}):{}", why, line);
}

// The player's own value of a cvar while per-fight rules are on (the settings file must never get the fight's values).
inline std::string FightRulesOriginal(const std::string& cvar) {
  std::lock_guard<std::mutex> lk(g_fight_mutex);
  for (const auto& [k, v] : g_fight_saved)
    if (k == cvar) return v;
  return rex::cvar::GetFlagByName(cvar);
}

// The stock fight rules (ufc3_rules = game, every rule row following it) plus `over` on top: tournament bouts and
// career fights push these, so the player's saved exhibition preset (MATCH RULES / GAMEPLAY SETTINGS, e.g. VALE TUDO)
// never reaches them (TOUR-RULES-LEAK, owner 12-06). Clock speed, ref stand-up patience, judging and energy stay the
// player's.
using RuleSet = std::vector<std::pair<std::string, std::string>>;
inline RuleSet StockFightRules(const RuleSet& over = {}) {
  RuleSet set = {{"ufc3_rules", "game"},
                 {"ufc3_rule_ground_strikes", "-1"},
                 {"ufc3_rule_elbows", "-1"},
                 {"ufc3_rule_standups", "-1"},
                 {"ufc3_rule_round_format", ""},
                 {"ufc3_rule_rounds", "-1"},
                 {"ufc3_rule_round_minutes", "-1"},
                 {"ufc3_rule_first_round_minutes", "-1"}};
  for (const auto& [k, v] : over) {
    auto it = std::find_if(set.begin(), set.end(), [&](const auto& s) { return s.first == k; });
    if (it != set.end()) it->second = v;
    else set.emplace_back(k, v);
  }
  return set;
}
}  // namespace ufc3_rules
