// ufc3 - career director: special encounters (legends, rematches, rivals, comeback fights) in career mode.
//
// Design: FINDINGS-career-mods-design.md (foundation F1-F5) and FINDINGS-career-encounters.md (hook points).
// Decisions for this build (2026-11-12):
//   - Chance: after each fight every rule whose conditions hold rolls once, p = chance + pity x misses. Misses are
//     saved and kept until the encounter happens. Legends 30 % +15 % per miss; cooldown of 3 fights between
//     encounters; an offer passed over twice is withdrawn and can roll again.
//   - Retry: a LOST encounter is not gone (user requirement). The loss stays on the record; the same opponent goes
//     back on the next offer list with a "REVENGE" call-out. `retries` per rule (legends 2). A beaten legend coming
//     back (rematch / trilogy) is not built; the rules file reserves `rematch` for it.
//   - Reveal: host-drawn cards (career_reveal.h): call-out on the career menu, ribbon on the matchup window,
//     lower-third at fight setup, aftermath card on the result screen. Game-native text is untraced.
//   - AI: career levels are 20 + table[difficulty][rank tier], table 0..9. "champ+1" = one above the champion level
//     of the player's own difficulty. Stats +N on the per-fight record copy.
//   - Era venue: a rule's `venue` stages the fight there (venues.h g_career_pick). A rule whose first installed venue
//     is a PRIDE ring turns its offer into the stock one-off PRIDE offer (ToPrideOffer), so the game's own PRIDE path
//     stages the ring, PRIDE rules and HUD (CAREER-RING-LEGENDS 12-02).
//   - Rules (user 11-22): a rule's `rules` / `rounds` / `round_minutes` set the rules-mixer cvars for that fight only
//     (rules.h PushFightRules at fight setup); the player's own values go back after its result, at the next career
//     fight and on the main menu (PopFightRules). Never saved to game_settings.txt.
//   - Not built: reserved table entries (add the fighter to the pack's career_ranking.bin tail instead),
//     bonuses (inferred save fields). Exclusive legends: rule key `exclusive` (ApplyExclusive).
// Included by career_roster.h after its ufc3_career helpers; the stock wrappers there call the On* functions.
//
// One "directive" (armed encounter) at a time:
//   result hook   sub_822F8918 (player entry, bout, corner), after: streaks, per-opponent record, then either the
//                 armed encounter is closed or the rules are rolled (chance + pity per rule, cooldown between
//                 encounters). A hit arms the rule.
//   offer hook    OnOffers (from the sub_82308608 wrapper): the armed fighter replaces the opponent of the first
//                 regular offer (type 6; type 12 while the player is in the WFA). Never title/GP/PRIDE offers.
//   scene hook    OnScene (from the sub_82A3FA88 wrapper): the call-out card on the career main menu, the ribbon on
//                 the matchup window, the aftermath card on the player result screen (src/career_reveal.h).
//   fight hooks   sub_82309F10 (career fight from a bout) marks the directive's fight; sub_82309B50 (corner setup)
//                 then overrides the opponent's AI level (corner +32) and adds the stat boost to the per-fight copy
//                 of his record (corner +40: main stats +156..+159, sub stats +160..+177). Nothing reaches plpm or
//                 the save. SetBossProfile() there is the one call site for PLAN-ai.md's per-fight boss profile.
//   state         <user_data_root>/career_extra/<save key>.enc.toml, written with the career save (same key as the
//                 CEX1 sidecar), read on load, emptied by a new career.
//   rules         <mods_root>/career/career_rules.toml, re-read when it changes.
//
// --ufc3_career_encounters=false: log-only (streaks and state are still tracked; no swap, no AI/stat change, no cards).
// --ufc3_career_encounter_test=<rule>: arms that rule at the next offer build, whatever its conditions.
// --ufc3_career_encounter_chance=<x>: scales every rule's odds (0 = never, 1 = as written).
// --ufc3_career_encounter_test_win=1|2 (TEST ONLY, default 0 = off; 2 = only the REVENGE retry fight, so one run can
//   lose the first fight and win the retry): in the encounter fight the player's corner is CPU-driven
//   (corner +4 pad = -1, +32 AI level = top) and the opponent drops to the lowest level with -40 stats, so a self-test
//   can reach the win path. The player corner's pad field is put back at the next corner setup.
// --ufc3_trace_career also logs every result, roll, swap and corner value.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <toml++/toml.hpp>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "career_cap.h"
#include "career_length.h"
#include "career_reveal.h"
#include "career_test_drive.h"
#include "rules.h"

REXCVAR_DEFINE_BOOL(ufc3_career_encounters, true, "ufc3",
                    "Career special encounters (legends, rematches, rivals) from <mods_root>/career/career_rules.toml; "
                    "false = only track and log");
REXCVAR_DEFINE_STRING(ufc3_career_encounter_test, "", "ufc3",
                      "Test: arm this encounter rule at the next career offer build, ignoring its conditions");
REXCVAR_DEFINE_DOUBLE(ufc3_career_encounter_chance, 1.0, "ufc3",
                      "Scales the odds of every career special encounter (0 = never, 1 = as the rules say)");
REXCVAR_DEFINE_BOOL(ufc3_career_sting, true, "ufc3",
                    "Play the call-out stinger (<mods_root>/career/sting.wav or the rule's sting) with the card (on in "
                    "v1, user 11-13; false = silent). A rule's own sting key plays only when this is on");
REXCVAR_DEFINE_BOOL(ufc3_debug_force_title_bout, false, "ufc3",
                    "TEST ONLY: the player's next career bout is forced to bout type 1 (title) on org 1 (UFN) to prove "
                    "the title-rounds path (CAREER-TITLE-3-ROUNDS) without playing up to a title shot");
REXCVAR_DEFINE_INT32(ufc3_career_encounter_test_win, 0, "ufc3",
                     "TEST ONLY: 1 = in every encounter fight, 2 = only in a REVENGE (retry) fight: the player's corner "
                     "is CPU-driven at the top AI level and the opponent gets the lowest level and -40 stats "
                     "(self-tests of the win path; never for play)");

REX_EXTERN(__imp__sub_822F8918);  // player entry: record a fight result (entry, bout index, corner)
REX_EXTERN(__imp__sub_82309B50);  // career corner setup (obj, corner, entry index, flag)
REX_EXTERN(__imp__sub_82309F10);  // career fight from a bout (obj, event, bout)
REX_EXTERN(sub_82302E28);         // schedule -> the current event
REX_EXTERN(sub_82ECF2B0);         // weight class -> PRIDE career class (HW 0, LHW 2, MW/WW 3, lighter 4)

namespace ufc3_director {

using ufc3_career::L16;
using ufc3_career::L32;

constexpr uint32_t kCornerBase = 0x83541FE0, kCornerSize = 20712;
constexpr uint32_t kSceneAction = 0x8391AD15, kSceneEventDlg = 0xC64C3603, kScenePlayerRslt = 0x0D0248DF;
constexpr int kPlayerIdx = 1000;
constexpr int kAiBase = 20;  // corner +32 = 20 + table value (sub_822E97F0); the table holds 0..9

// ---- rules -----------------------------------------------------------------------------------------------------

struct Rule {
  std::string name;
  std::string kind = "legend";  // legend | rematch | rival | comeback
  int fighter = 0;              // fighter ID; rematch/rival pick the opponent from the career's own history
  int win = 0, ko = 0, sub = 0, dec = 0, loss = 0;  // streaks needed (0 = not asked)
  int wins_total = 0;
  int rank_max = -1;   // player's rank byte at most this (0 = champion); -1 = not asked
  int league = -1;     // 1 UFC, 0 WFA, -1 any
  std::vector<int> classes;
  bool open_weight = false;
  double chance = 1.0, pity = 0.0;
  int cooldown = 2;     // fights since the last encounter fight
  int retries = 0;      // tries after a loss (legend default 2); the loss stays on the record
  int retry_after = 0;  // fights before he is offered again (0 = the next offer list)
  int expires = 2;      // other fights taken while the offer is up before it is withdrawn
  std::string ai;       // "", "max", "champ", "champ+N", "stock+N", "stock-N" or a raw level
  int stats = 0, stat_cap = 100;
  int boss_profile = 0;
  bool exclusive = false;   // the fighter only ever appears in his encounter: kept out of rank lists, offers, cards
  std::vector<int> venues;  // extra venue IDs to stage the fight in, first one installed wins (empty = the game's)
  std::string rules;        // "" = the player's, else game / ufc / pride / valetudo (ufc3_rules) for this fight
  int rounds = 0;           // 1-5 (0 = the game's); with round_minutes: ufc3_rule_round_format = custom
  int round_minutes = 0;    // clock minutes per round 1-99 (0 = the game's)
  std::string title, tagline, kicker, body, win_text, loss_text, sting;
};

struct Rules {
  std::filesystem::path file;
  std::filesystem::file_time_type mtime{};
  bool loaded = false;
  std::vector<Rule> list;
};

inline Rules& R() {
  static Rules r;
  return r;
}

inline std::filesystem::path CareerModDir() {
  std::string mods = rex::cvar::GetFlagByName("mods_root");
  if (!mods.empty()) return rex::to_path(mods) / "career";
  return rex::filesystem::GetExecutableFolder() / "mods" / "career";
}

inline bool ParseToml(const std::filesystem::path& file, toml::table& tbl) {
#if TOML_EXCEPTIONS
  try {
    tbl = toml::parse_file(file.u8string());
  } catch (const toml::parse_error& e) {
    REXLOG_WARN("[director] {}: {}", file.string(), e.description());
    return false;
  }
#else
  auto result = toml::parse_file(file.u8string());
  if (!result) {
    REXLOG_WARN("[director] {}: {}", file.string(), result.error().description());
    return false;
  }
  tbl = std::move(result).table();
#endif
  return true;
}

inline int ClassByName(const std::string& s) {
  static const char* names[] = {"HW", "LHW", "MW", "WW", "LW", "FW", "BW"};
  for (int i = 0; i < 7; ++i) {
    if (s == names[i]) return i;
  }
  return -1;
}

inline void RefreshRules() {
  Rules& r = R();
  r.file = CareerModDir() / "career_rules.toml";
  std::error_code ec;
  auto mtime = std::filesystem::last_write_time(r.file, ec);
  if (ec) {
    if (r.loaded) REXLOG_WARN("[director] {} is gone; no encounter rules", r.file.string());
    r.loaded = false;
    r.list.clear();
    return;
  }
  if (r.loaded && mtime == r.mtime) return;
  r.loaded = true;
  r.mtime = mtime;
  r.list.clear();
  toml::table tbl;
  if (!ParseToml(r.file, tbl)) return;
  auto* arr = tbl["encounter"].as_array();
  if (!arr) return;
  for (auto&& node : *arr) {
    auto* t = node.as_table();
    if (!t) continue;
    Rule x;
    x.name = (*t)["name"].value_or(std::string());
    if (x.name.empty()) continue;
    x.kind = (*t)["kind"].value_or(std::string("legend"));
    x.fighter = int((*t)["fighter"].value_or(int64_t(0)));
    if (auto* w = (*t)["when"].as_table()) {
      x.win = int((*w)["win"].value_or(int64_t(0)));
      x.ko = int((*w)["ko"].value_or(int64_t(0)));
      x.sub = int((*w)["sub"].value_or(int64_t(0)));
      x.dec = int((*w)["dec"].value_or(int64_t(0)));
      x.loss = int((*w)["loss"].value_or(int64_t(0)));
      x.wins_total = int((*w)["wins_total"].value_or(int64_t(0)));
      x.rank_max = int((*w)["rank_max"].value_or(int64_t(-1)));
    }
    std::string lg = (*t)["league"].value_or(std::string());
    x.league = lg == "UFC" ? 1 : (lg == "WFA" ? 0 : -1);
    if (auto* cl = (*t)["classes"].as_array()) {
      for (auto&& c : *cl) {
        int k = ClassByName(c.value_or(std::string()));
        if (k >= 0) x.classes.push_back(k);
      }
    }
    x.open_weight = (*t)["open_weight"].value_or(false);
    x.chance = (*t)["chance"].value_or(1.0);
    x.pity = (*t)["pity"].value_or(0.0);
    x.cooldown = int((*t)["cooldown"].value_or(int64_t(2)));
    x.retries = int((*t)["retries"].value_or(int64_t(x.kind == "legend" ? 2 : 0)));
    x.retry_after = int((*t)["retry_after"].value_or(int64_t(0)));
    x.expires = std::max(1, int((*t)["expires"].value_or(int64_t(2))));
    if (auto v = (*t)["ai"].value<int64_t>()) {
      x.ai = std::to_string(*v);
    } else {
      x.ai = (*t)["ai"].value_or(std::string());
    }
    x.stats = int((*t)["stats"].value_or(int64_t(0)));
    x.stat_cap = std::clamp(int((*t)["stat_cap"].value_or(int64_t(100))), 1, 120);
    x.boss_profile = int((*t)["boss_profile"].value_or(int64_t(0)));
    if (auto v = (*t)["venue"].value<int64_t>()) {
      x.venues.push_back(int(*v));
    } else if (auto* va = (*t)["venue"].as_array()) {
      for (auto&& e : *va)
        if (auto id = e.value<int64_t>()) x.venues.push_back(int(*id));
    }
    x.rules = (*t)["rules"].value_or(std::string());
    if (!x.rules.empty() && x.rules != "game" && x.rules != "ufc" && x.rules != "pride" && x.rules != "valetudo") {
      REXLOG_WARN("[director] rule '{}': rules '{}' unknown (game / ufc / pride / valetudo); the player's", x.name, x.rules);
      x.rules.clear();
    }
    x.rounds = std::clamp(int((*t)["rounds"].value_or(int64_t(0))), 0, 5);
    x.round_minutes = std::clamp(int((*t)["round_minutes"].value_or(int64_t(0))), 0, 99);
    x.title = (*t)["title"].value_or(std::string());
    x.tagline = (*t)["tagline"].value_or(std::string());
    x.kicker = (*t)["kicker"].value_or(std::string());
    x.body = (*t)["body"].value_or(std::string());
    x.win_text = (*t)["win_text"].value_or(std::string());
    x.loss_text = (*t)["loss_text"].value_or(std::string());
    x.sting = (*t)["sting"].value_or(std::string());
    x.exclusive = (*t)["exclusive"].value_or(false);
    bool dynamic = x.kind == "rematch" || x.kind == "rival" || x.kind == "comeback";
    if (!dynamic && x.fighter <= 0) {
      REXLOG_WARN("[director] rule '{}': no fighter; skipped", x.name);
      continue;
    }
    r.list.push_back(std::move(x));
  }
  REXLOG_INFO("[director] {} encounter rules from {}", r.list.size(), r.file.string());
}

inline const Rule* FindRule(const std::string& name) {
  for (const Rule& x : R().list) {
    if (x.name == name) return &x;
  }
  return nullptr;
}

// ---- state (saved next to the career save) ---------------------------------------------------------------------

struct Armed {
  std::string rule;
  int entry = -1;  // career table index; -1 = bound at the next offer build (comeback: the offered opponent)
  int id = 0;      // fighter ID at that entry (checked again on load)
  int passed = 0;  // other fights taken since it was armed
  bool revealed = false;
  bool retry = false;
};

struct OppRec {
  int w = 0, l = 0, last_no = 0;
};

struct State {
  int league = -1;
  int win = 0, ko = 0, sub = 0, dec = 0, loss = 0;
  int fights = 0;       // fights seen by the director
  int since = 99;       // fights since the last encounter fight
  int legends_beaten = 0;
  int last_loss_entry = -1;
  std::set<std::string> done;
  std::map<std::string, int> misses;      // failed rolls per rule (pity)
  std::map<std::string, int> tries;       // encounter fights fought per rule
  std::map<std::string, int> retry_wait;  // fights left before a lost encounter is offered again
  std::map<int, OppRec> opp;              // by career entry index
  std::optional<Armed> armed;
};

struct Runtime {
  State st;
  uint64_t load_key = 0;
  bool in_setup = false;    // inside sub_82309F10 for the directive's fight
  bool fight_live = false;  // the directive's fight is set up / running
  bool callout_pending = false;
  std::optional<ufc3_reveal::Card> aftermath;
  bool test_used = false;
  int boss_profile[2] = {0, 0};
  bool table_logged = false;
  bool pad_saved = false;    // test_win: the player's corner +4 (pad) before the autopilot fight
  uint32_t pad_value = 0;
};

inline Runtime& G() {
  static Runtime g;
  return g;
}

inline bool Enabled() { return REXCVAR_GET(ufc3_career_encounters); }
inline bool Trace() { return REXCVAR_GET(ufc3_trace_career); }

inline std::filesystem::path StatePath(uint64_t key) {
  char name[40];
  std::snprintf(name, sizeof name, "%016llx.enc.toml", static_cast<unsigned long long>(key));
  return ufc3_career::SidecarDir() / name;
}

inline void WriteState(uint64_t key) {
  const State& s = G().st;
  toml::table t;
  t.insert("v", 1);
  t.insert("league", s.league);
  t.insert("fights", s.fights);
  t.insert("since", s.since);
  t.insert("legends_beaten", s.legends_beaten);
  t.insert("last_loss_entry", s.last_loss_entry);
  toml::table streak;
  streak.insert("win", s.win);
  streak.insert("ko", s.ko);
  streak.insert("sub", s.sub);
  streak.insert("dec", s.dec);
  streak.insert("loss", s.loss);
  t.insert("streak", std::move(streak));
  toml::array done;
  for (auto& d : s.done) done.push_back(d);
  t.insert("done", std::move(done));
  auto put_map = [&](const char* key_name, const std::map<std::string, int>& m) {
    toml::table mt;
    for (auto& [k, v] : m) mt.insert(k, v);
    t.insert(key_name, std::move(mt));
  };
  put_map("misses", s.misses);
  put_map("tries", s.tries);
  put_map("retry_wait", s.retry_wait);
  toml::table opp;
  for (auto& [e, o] : s.opp) {
    toml::table ot;
    ot.insert("w", o.w);
    ot.insert("l", o.l);
    ot.insert("last_no", o.last_no);
    opp.insert(std::to_string(e), std::move(ot));
  }
  t.insert("opp", std::move(opp));
  if (s.armed) {
    toml::table a;
    a.insert("rule", s.armed->rule);
    a.insert("entry", s.armed->entry);
    a.insert("id", s.armed->id);
    a.insert("passed", s.armed->passed);
    a.insert("revealed", s.armed->revealed);
    a.insert("retry", s.armed->retry);
    t.insert("armed", std::move(a));
  }
  std::error_code ec;
  std::filesystem::create_directories(ufc3_career::SidecarDir(), ec);
  auto path = StatePath(key);
  {
    std::ofstream f(path, std::ios::trunc);
    f << t << "\n";
  }
  REXLOG_INFO("[director] state saved: {} (streak w{} ko{} sub{} dec{} l{}, armed '{}', done {})", path.string(), s.win,
              s.ko, s.sub, s.dec, s.loss, s.armed ? s.armed->rule : std::string("-"), s.done.size());
  // Keep the newest few, like the CEX1 files.
  std::vector<std::filesystem::directory_entry> files;
  for (auto& de : std::filesystem::directory_iterator(ufc3_career::SidecarDir(), ec)) {
    if (de.is_regular_file() && de.path().extension() == ".toml") files.push_back(de);
  }
  if (int(files.size()) > ufc3_career::kKeepSidecars) {
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return a.last_write_time() > b.last_write_time(); });
    for (size_t i = ufc3_career::kKeepSidecars; i < files.size(); ++i) std::filesystem::remove(files[i].path(), ec);
  }
}

inline bool ReadState(uint64_t key, State& s) {
  auto path = StatePath(key);
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) return false;
  toml::table t;
  if (!ParseToml(path, t)) return false;
  auto num = [](toml::node_view<toml::node> n, int def) { return int(n.value_or(int64_t(def))); };
  s = State{};
  s.league = num(t["league"], -1);
  s.fights = num(t["fights"], 0);
  s.since = num(t["since"], 99);
  s.legends_beaten = num(t["legends_beaten"], 0);
  s.last_loss_entry = num(t["last_loss_entry"], -1);
  s.win = num(t["streak"]["win"], 0);
  s.ko = num(t["streak"]["ko"], 0);
  s.sub = num(t["streak"]["sub"], 0);
  s.dec = num(t["streak"]["dec"], 0);
  s.loss = num(t["streak"]["loss"], 0);
  if (auto* d = t["done"].as_array()) {
    for (auto&& n : *d) {
      if (auto v = n.value<std::string>()) s.done.insert(*v);
    }
  }
  auto get_map = [&](const char* key_name, std::map<std::string, int>& m) {
    if (auto* mt = t[key_name].as_table()) {
      for (auto&& [k, v] : *mt) m[std::string(k.str())] = int(v.value_or(int64_t(0)));
    }
  };
  get_map("misses", s.misses);
  get_map("tries", s.tries);
  get_map("retry_wait", s.retry_wait);
  if (auto* ot = t["opp"].as_table()) {
    for (auto&& [k, v] : *ot) {
      auto* rec = v.as_table();
      if (!rec) continue;
      OppRec o;
      o.w = int((*rec)["w"].value_or(int64_t(0)));
      o.l = int((*rec)["l"].value_or(int64_t(0)));
      o.last_no = int((*rec)["last_no"].value_or(int64_t(0)));
      s.opp[std::atoi(std::string(k.str()).c_str())] = o;
    }
  }
  if (auto* a = t["armed"].as_table()) {
    Armed ar;
    ar.rule = (*a)["rule"].value_or(std::string());
    ar.entry = int((*a)["entry"].value_or(int64_t(-1)));
    ar.id = int((*a)["id"].value_or(int64_t(0)));
    ar.passed = int((*a)["passed"].value_or(int64_t(0)));
    ar.revealed = (*a)["revealed"].value_or(false);
    ar.retry = (*a)["retry"].value_or(false);
    if (!ar.rule.empty()) s.armed = ar;
  }
  return true;
}

// ---- game memory -----------------------------------------------------------------------------------------------

inline uint32_t Mgr(uint8_t* base) { return L32(base, ufc3_career::kCareerMgr); }

inline uint32_t PlayerEntry(uint8_t* base) {
  uint32_t mgr = Mgr(base);
  uint32_t rank = mgr ? L32(base, mgr + 20) : 0;
  return rank ? L32(base, rank + 4) : 0;
}

inline uint32_t EntryAt(uint8_t* base, int idx) {
  uint32_t table = ufc3_career::Table(base);
  if (!table || idx < 0 || idx >= int(ufc3_career::kCareerCap)) return 0;
  return table + uint32_t(idx) * ufc3_career::kEntrySize;
}

inline bool EntryLive(uint8_t* base, int idx) {
  uint32_t e = EntryAt(base, idx);
  return e && L16(base, e + 52) < 0x8000;
}

inline int EntryId(uint8_t* base, int idx) {
  uint32_t e = EntryAt(base, idx);
  return e ? int16_t(L16(base, e + 54)) : -1;
}

inline int FindEntryById(uint8_t* base, int id) {
  uint32_t table = ufc3_career::Table(base);
  if (!table) return -1;
  for (uint32_t i = 0; i < ufc3_career::kCareerCap; ++i) {
    uint32_t e = table + i * ufc3_career::kEntrySize;
    if (L16(base, e + 52) < 0x8000 && int16_t(L16(base, e + 54)) == id) return int(i);
  }
  return -1;
}

// The career's AI level table: params[(difficulty*8 + tier + 49)*4], 5 difficulties x 8 rank tiers (sub_822E97F0).
inline int AiTable(uint8_t* base, int diff, int tier) {
  uint32_t mgr = Mgr(base);
  uint32_t params = mgr ? L32(base, mgr + 220) : 0;
  if (!params) return -1;
  return int32_t(L32(base, params + uint32_t(diff * 8 + tier + 49) * 4));
}

inline int Difficulty(uint8_t* base) {
  uint32_t mgr = Mgr(base);
  uint32_t p = mgr ? L32(base, mgr + 8) : 0;
  return p ? base[p + 142] : 0;
}

// Rule "ai" -> corner +32 level. stock = what the game wrote. 0 = leave it.
inline int ResolveAi(uint8_t* base, const std::string& ai, int stock) {
  if (ai.empty() || ai == "0") return 0;
  int gmax = 0, row = 0, diff = std::clamp(Difficulty(base), 0, 4);
  for (int d = 0; d < 5; ++d) {
    for (int t = 0; t < 8; ++t) {
      int v = AiTable(base, d, t);
      if (v < 0 || v > 20) return 0;  // not the table we expect: leave the level alone
      gmax = std::max(gmax, v);
      if (d == diff) row = std::max(row, v);
    }
  }
  auto tail = [&](size_t from) { return ai.size() > from ? std::atoi(ai.c_str() + from) : 0; };
  int want;
  if (ai == "max") {
    want = kAiBase + gmax;
  } else if (ai.rfind("champ", 0) == 0) {
    want = kAiBase + row + tail(5);
  } else if (ai.rfind("stock", 0) == 0) {
    want = stock + tail(5);
  } else {
    want = std::atoi(ai.c_str());
    if (want <= 0) return 0;
  }
  return std::clamp(want, kAiBase, kAiBase + gmax);
}

// ---- boss AI profile (PLAN-ai.md) ------------------------------------------------------------------------------

// Per-corner boss profile ID for the current career fight, 0 = none. The AI side (Player.GetSt 600+, ai_sliders.h)
// reads it with BossProfile(corner). Set in the corner hook below, cleared when a fight is set up or finished.
inline int BossProfile(int corner) { return G().boss_profile[corner & 1]; }
inline void SetBossProfile(int corner, int profile) {
  G().boss_profile[corner & 1] = profile;
  if (profile) REXLOG_INFO("[director] boss AI profile {} for corner {}", profile, corner);
}

// ---- cards -----------------------------------------------------------------------------------------------------

inline int StyleOf(const Rule& r) {
  if (r.kind == "rematch" || r.kind == "rival") return ufc3_reveal::kRival;
  if (r.kind == "comeback") return ufc3_reveal::kComeback;
  return ufc3_reveal::kLegend;
}

inline std::string DefaultKicker(const Rule& r, bool retry) {
  if (retry) return "REVENGE";
  if (r.kind == "rematch") return "UNFINISHED BUSINESS";
  if (r.kind == "rival") return "THE RIVALRY";
  if (r.kind == "comeback") return "BACKS AGAINST THE CAGE";
  return "A LEGEND HAS CALLED YOU OUT";
}

inline std::string FightLabel(const Rule& r) {
  if (r.kind == "rematch") return "REMATCH";
  if (r.kind == "rival") return "GRUDGE MATCH";
  if (r.kind == "comeback") return "COMEBACK FIGHT";
  return "LEGENDARY ENCOUNTER";
}

inline ufc3_reveal::Card CalloutCard(const Rule& r, bool retry) {
  ufc3_reveal::Card c;
  c.layout = ufc3_reveal::kFull;
  c.style = StyleOf(r);
  c.kicker = !retry && !r.kicker.empty() ? r.kicker : DefaultKicker(r, retry);
  c.title = r.title.empty() ? FightLabel(r) : r.title;
  c.tagline = r.tagline;
  c.body = retry ? "He beat you. He is offering you another night.\nTake it back." : r.body;
  c.footer = "CHECK YOUR MATCHUPS  -  THIS OFFER WILL NOT WAIT";
  c.seconds = 7.5f;
  if (r.kind == "legend" && r.fighter > 0) c.portrait = r.fighter;  // his arena-screen picture (career_portrait.h)
  if (REXCVAR_GET(ufc3_career_sting)) c.sting = CareerModDir() / (r.sting.empty() ? "sting.wav" : r.sting);
  return c;
}

inline ufc3_reveal::Card RibbonCard(const Rule& r, bool booked) {
  ufc3_reveal::Card c;
  c.layout = ufc3_reveal::kRibbon;
  c.style = StyleOf(r);
  c.kicker = FightLabel(r) + (booked ? " BOOKED" : " ON OFFER");
  c.title = r.title;
  c.tagline = r.tagline;
  c.seconds = 10;
  return c;
}

// ---- hooks' logic ----------------------------------------------------------------------------------------------

inline void ResetRuntime() {
  Runtime& g = G();
  g.in_setup = g.fight_live = g.callout_pending = false;
  g.aftermath.reset();
  g.boss_profile[0] = g.boss_profile[1] = 0;
  ufc3_reveal::ClearRibbon();
}

// New career (sub_822E5568; a load runs this first and then OnLoaded).
// Exclusive legends (rule key `exclusive = true`): the fighter must only ever meet the player in his encounter. His
// entry gets flag 0x40 before every rank-list refresh (from the sub_822E3EB0 wrapper, after a save-load restore):
// sub_822F2028, the "goes in the rank lists" test used by the list refresh, the ranking rebuild and the card fill,
// refuses 0x40, so he leaves every rank list. The stock opponent pick (sub_82306330) and the simulated card fills read
// those lists, so he is never a regular offer, never on a fight card and never ranked. The encounter swap and
// FindEntryById go by the table, not the lists, so his encounter (and test rules on the same fighter) still finds him.
// The flag is part of the entry, so it is saved with the career (the 360-entry block or the career_extra sidecar).
inline void ApplyExclusive(uint8_t* base) {
  if (!Enabled()) return;
  RefreshRules();
  static std::set<int> logged;
  for (const Rule& r : R().list) {
    if (!r.exclusive || r.fighter <= 0) continue;
    int idx = FindEntryById(base, r.fighter);
    if (idx < 0) continue;
    uint32_t e = EntryAt(base, idx);
    uint32_t f = L32(base, e + 40);
    if (f & 0x40) continue;
    ufc3_career::S32(base, e + 40, f | 0x40);
    if (Trace() || !logged.count(r.fighter)) {
      logged.insert(r.fighter);
      REXLOG_INFO("[director] exclusive '{}': entry {} (id {}) flags {:08X} -> {:08X}: out of the rank lists", r.name,
                  idx, r.fighter, f, f | 0x40);
    }
  }
}

inline void OnBuild() {
  G().st = State{};
  ResetRuntime();
}

inline void OnSaved(uint8_t* base, uint32_t obj) {
  uint32_t d = L32(base, obj + 56);
  if (!d || !ufc3_career::Table(base)) return;
  WriteState(ufc3_career::SaveKey(base, d));
}

// Before sub_822EC188: the key of the block the loader is about to read (as ufc3_career::ArmRestore).
inline void OnLoading(uint8_t* base, uint32_t obj) {
  uint32_t d = 0;
  if (L32(base, obj + 28) == 0) {
    uint32_t s = L32(base, ufc3_career::kSaveMain);
    d = s ? s + 152 : 0;
  } else {
    uint32_t p = L32(base, obj + 60);
    d = p ? L32(base, p + 8) : 0;
  }
  G().load_key = d ? ufc3_career::SaveKey(base, d) : 0;
}

inline void OnLoaded(uint8_t* base) {
  Runtime& g = G();
  ResetRuntime();
  State s;
  if (g.load_key && ReadState(g.load_key, s)) {
    g.st = s;
    if (g.st.armed && g.st.armed->entry >= 0 && EntryId(base, g.st.armed->entry) != g.st.armed->id) {
      REXLOG_WARN("[director] load: armed '{}' entry {} no longer holds fighter {}; disarmed", g.st.armed->rule,
                  g.st.armed->entry, g.st.armed->id);
      g.st.armed.reset();
    }
    REXLOG_INFO("[director] state loaded ({}): streak w{} ko{} sub{} dec{} l{}, armed '{}', done {}",
                StatePath(g.load_key).filename().string(), s.win, s.ko, s.sub, s.dec, s.loss,
                g.st.armed ? g.st.armed->rule : std::string("-"), s.done.size());
  } else {
    // A save from before the director: plain streaks from the game's own counters (entry +134 / +135).
    g.st = State{};
    if (uint32_t p = PlayerEntry(base)) {
      g.st.win = base[p + 134];
      g.st.loss = base[p + 135];
      g.st.league = int(L32(base, p + 60));
    }
    REXLOG_INFO("[director] no saved state for this career; starting from the game's streaks (w{} l{})", g.st.win,
                g.st.loss);
  }
  g.load_key = 0;
}

// The opponent a rule would bring, as a career entry index. -1 = none right now; kAnyEntry = whoever the next
// regular offer holds (a comeback rule without a fighter: no swap, only the easier fight).
constexpr int kAnyEntry = -2;
inline int RuleEntry(PPCContext& ctx, uint8_t* base, const Rule& r, int just_fought, bool force) {
  const State& s = G().st;
  uint32_t player = PlayerEntry(base);
  if (!player) return -1;
  int pcls = L16(base, player + 56), pid = int16_t(L16(base, player + 54));
  int entry = -1;
  if (r.kind == "comeback" && r.fighter <= 0) return kAnyEntry;
  if (r.kind == "rematch") {
    entry = s.last_loss_entry;
    if (!force && entry != just_fought) return -1;  // only straight after that loss
  } else if (r.kind == "rival") {
    int best_no = -1;
    for (auto& [e, o] : s.opp) {
      if (o.w < 1 || o.l < 1 || e == just_fought) continue;  // split series, and not the man just fought
      if (o.last_no > best_no) best_no = o.last_no, entry = e;
    }
  } else {
    if (!ufc3_career::Usable(ctx, base, r.fighter) || r.fighter == pid) return -1;
    entry = FindEntryById(base, r.fighter);
  }
  if (entry < 0 || !EntryLive(base, entry)) return -1;
  uint32_t e = EntryAt(base, entry);
  if (!r.open_weight && !force && L16(base, e + 56) != pcls) return -1;
  return entry;
}

inline bool Eligible(uint8_t* base, const Rule& r) {
  const State& s = G().st;
  uint32_t player = PlayerEntry(base);
  if (!player) return false;
  if (s.done.count(r.name) || s.retry_wait.count(r.name)) return false;
  if (s.since < r.cooldown) return false;
  if (r.league >= 0 && int(L32(base, player + 60)) != r.league) return false;
  if (!r.classes.empty() &&
      std::find(r.classes.begin(), r.classes.end(), int(L16(base, player + 56))) == r.classes.end()) {
    return false;
  }
  if (s.win < r.win || s.ko < r.ko || s.sub < r.sub || s.dec < r.dec || s.loss < r.loss) return false;
  if (r.wins_total > 0 && int(base[player + 108]) < r.wins_total) return false;
  if (r.rank_max >= 0) {
    int rank = int8_t(base[player + 70]);
    if (rank < 0 || rank > r.rank_max) return false;
  }
  return true;
}

inline void Arm(uint8_t* base, const Rule& r, int entry, bool retry) {
  Armed a;
  a.rule = r.name;
  a.entry = entry >= 0 ? entry : -1;
  a.id = entry >= 0 ? EntryId(base, entry) : 0;
  a.retry = retry;
  G().st.armed = a;
  REXLOG_INFO("[director] ARMED '{}' ({}): entry {} (id {}){}", r.name, r.kind, entry, a.id, retry ? ", retry" : "");
}

inline void Roll(PPCContext& ctx, uint8_t* base, int just_fought) {
  State& s = G().st;
  static std::mt19937 rng{std::random_device{}()};
  // Lost encounters that allow another try come back without a roll.
  for (auto it = s.retry_wait.begin(); it != s.retry_wait.end(); ++it) {
    if (--it->second > 0) continue;
    const Rule* r = FindRule(it->first);
    int entry = r ? RuleEntry(ctx, base, *r, just_fought, true) : -1;
    if (!r || (entry < 0 && entry != kAnyEntry)) continue;  // not available right now: try again after the next fight
    s.retry_wait.erase(it);
    Arm(base, *r, entry, true);
    return;
  }
  double scale = std::max(0.0, REXCVAR_GET(ufc3_career_encounter_chance));
  for (const Rule& r : R().list) {
    if (!Eligible(base, r)) continue;
    int entry = RuleEntry(ctx, base, r, just_fought, false);
    if (entry < 0 && entry != kAnyEntry) continue;
    int misses = s.misses[r.name];
    double p = std::min(1.0, (r.chance + r.pity * misses) * scale);
    double x = std::uniform_real_distribution<double>(0.0, 1.0)(rng);
    bool hit = x < p;
    REXLOG_INFO("[director] roll '{}': chance {:.2f} (base {:.2f} + {} misses x {:.2f}) rolled {:.3f} -> {}", r.name, p,
                r.chance, misses, r.pity, x, hit ? "HIT" : "miss");
    if (hit) {
      s.misses.erase(r.name);
      Arm(base, r, entry, false);
      return;
    }
    s.misses[r.name] = misses + 1;
  }
}

// After the stock result function. result byte: even = win, odd = loss, 10 = draw, 8/9 DQ or no contest. The win
// method comes from the record's method field, not the byte (the findings file's byte labels are wrong for TKO).
inline void OnResult(PPCContext& ctx, uint8_t* base, uint32_t player, uint32_t bout, uint32_t corner) {
  ufc3_career_drive::OnResult();  // TEST ONLY (--ufc3_career_test_drive)
  Runtime& g = G();
  State& s = g.st;
  g.fight_live = g.in_setup = false;
  g.boss_profile[0] = g.boss_profile[1] = 0;
  uint32_t mgr = Mgr(base);
  if (!mgr || !player || corner > 1 || bout > 6) return;
  PPCContext c = ctx;
  c.r3.u64 = L32(base, mgr + 24);
  sub_82302E28(c, base);
  uint32_t ev = c.r3.u32;
  uint32_t recs = ev ? L32(base, ev + 8) : 0;
  if (!recs) return;
  uint32_t rec = recs + bout * 28;
  int rb = base[rec + 5 + corner];
  int opp = int16_t(L16(base, rec + (corner == 0 ? 2 : 0)));
  int league = int(L32(base, player + 60));
  // Method (record +8, sub_823010F0): 1 = KO (bytes 4..7), 2 = submission (2/3), 3 = decision, 4 = TKO, 5 = other
  // stoppage; 3..5 all store byte 0/1. Seen in game: a 25 s TKO loss = byte 1, method 4, finish 2 (run a3).
  int method = int32_t(L32(base, rec + 8));
  bool nc = rb >= 8;
  bool won = !nc && (rb & 1) == 0, lost = !nc && (rb & 1) == 1;
  if (league != s.league) {
    if (s.league >= 0) REXLOG_INFO("[director] league {} -> {}: streaks reset", s.league, league);
    s.win = s.ko = s.sub = s.dec = s.loss = 0;
    s.league = league;
  }
  if (won) {
    s.loss = 0;
    ++s.win;
    int ko = s.ko, sub = s.sub, dec = s.dec;
    s.ko = s.sub = s.dec = 0;
    if (method == 3) s.dec = dec + 1;
    if (method == 2) s.sub = sub + 1;
    if (method == 1 || method == 4 || method == 5) s.ko = ko + 1;
  } else if (lost) {
    s.win = s.ko = s.sub = s.dec = 0;
    ++s.loss;
  } else {
    s.win = s.ko = s.sub = s.dec = s.loss = 0;
  }
  ++s.fights;
  ++s.since;
  if (opp >= 0 && opp != kPlayerIdx && (won || lost)) {
    OppRec& o = s.opp[opp];
    (won ? o.w : o.l) += 1;
    o.last_no = s.fights;
    if (lost) s.last_loss_entry = opp;
  }
  REXLOG_INFO("[director] result: byte {} ({}) method {} finish {} round {} vs entry {} (id {}); org {} league {} cls {} "
              "rank {} W{} L{}; streak w{} ko{} sub{} dec{} l{}",
              rb, won ? "win" : (lost ? "loss" : "draw/nc"), int32_t(L32(base, rec + 8)), int32_t(L32(base, rec + 12)),
              base[rec + 7], opp, EntryId(base, opp), int16_t(L32(base, ev + 32)), league, L16(base, player + 56),
              int8_t(base[player + 70]), base[player + 108], base[player + 109], s.win, s.ko, s.sub, s.dec, s.loss);
  RefreshRules();
  if (s.armed && s.armed->entry >= 0 && opp == s.armed->entry) {
    // The encounter fight itself.
    const Rule* r = FindRule(s.armed->rule);
    std::string name = s.armed->rule;
    int tries = ++s.tries[name];
    bool again = lost && r && tries <= r->retries;
    if (won || !again) s.done.insert(name);
    if (won && r && r->kind == "legend") ++s.legends_beaten;
    s.since = 0;
    s.ko = s.sub = s.dec = 0;  // one encounter never chains straight into the next
    s.armed.reset();
    g.callout_pending = false;
    // Retry: a lost encounter is not gone. The result stays; the same man goes back on the offer list.
    if (again && r->retry_after > 0) s.retry_wait[name] = r->retry_after;
    if (again && r->retry_after <= 0 && EntryLive(base, opp)) Arm(base, *r, opp, true);
    REXLOG_INFO("[director] encounter '{}' {}: {}", name, won ? "WON" : (lost ? "lost" : "no result"),
                again ? "one more try later" : "done");
    if (r && Enabled()) {
      ufc3_reveal::Card card;
      card.layout = ufc3_reveal::kFull;
      card.style = StyleOf(*r);
      card.title = r->title.empty() ? FightLabel(*r) : r->title;
      card.tagline = r->tagline;  // the same name line as the call-out ("THE ICEMAN"); the band fits to what is there
      card.seconds = won ? 7.5f : 6.5f;
      bool legend = r->kind == "legend";
      if (legend && r->fighter > 0) card.portrait = r->fighter;
      if (won) {
        // The result under the story line: how and when, and the player's record now.
        static const char* kHow[] = {"", "KNOCKOUT", "SUBMISSION", "DECISION", "TKO", "STOPPAGE"};
        std::string how = method >= 1 && method <= 5 ? kHow[method] : "WIN";
        int round = base[rec + 7];
        card.stat_head = legend ? "LEGACY EARNED" : "";
        card.stat_line = how + (method == 3 ? fmt::format("  -  {} ROUNDS", round) : fmt::format("  -  ROUND {}", round)) +
                         fmt::format("  -  RECORD {}-{}", base[player + 108], base[player + 109]);
        card.kicker = legend ? "LEGEND DEFEATED" : (r->kind == "comeback" ? "BACK IN THE FIGHT" : "SETTLED");
        card.body = !r->win_text.empty() ? r->win_text
                                         : (legend ? "You beat a legend. They will talk about this one for years."
                                                   : "That one is answered.");
      } else {
        card.kicker = legend ? "THE LEGEND STANDS" : "NOT THIS TIME";
        card.body = again ? "It is not over. He will give you another night.\nWatch your matchups."
                          : (!r->loss_text.empty() ? r->loss_text : "Some doors only open once.");
      }
      g.aftermath = card;
    }
    return;
  }
  if (s.armed) {
    const Rule* r = FindRule(s.armed->rule);
    if (++s.armed->passed >= (r ? r->expires : 2)) {
      REXLOG_INFO("[director] encounter '{}' withdrawn (offer passed over {} times); it can come back", s.armed->rule,
                  s.armed->passed);
      if (s.armed->retry) s.retry_wait[s.armed->rule] = 1;  // a retry is owed: back after the next fight
      s.armed.reset();
      g.callout_pending = false;
      ufc3_reveal::ClearRibbon();
    }
    return;
  }
  Roll(ctx, base, opp);
}

// The rule's first installed venue is a PRIDE ring: the encounter rides on the stock one-off PRIDE offer.
inline bool RingRule(const Rule& r) {
  for (int id : r.venues) {
    int vi = ufc3_venues::VenueIndex(id);
    if (vi >= 0) return ufc3_venues::Venues()[vi].pride;
  }
  return false;
}

// CAREER-RING-LEGENDS: turns a regular offer into the stock one-off PRIDE offer (type 11, org 3) as sub_82307F08 and
// the sub_82308468 post-pass write it: +16 PRIDE class (sub_82ECF2B0 of the opponent's class), +8 event number (PRIDE
// counter matchObj+20, base 35, +1), +20 venue 20 (the ring). The stock accept (sub_82305240) does the rest from
// org 3: SetPRIDE(1), PRIDE card, bout type 7 -> rule preset 4, ring stage, history org 3; the next UFC accept puts
// SetPRIDE(0) back (FINDINGS-career-pride-invite.md sections 4-6). The purse stays the regular offer's.
inline void ToPrideOffer(PPCContext& ctx, uint8_t* base, uint32_t match, uint32_t o, int entry) {
  uint32_t e = EntryAt(base, entry);
  if (!e) return;
  PPCContext c = ctx;
  c.r3.u64 = L16(base, e + 56);
  sub_82ECF2B0(c, base);
  ufc3_career::S32(base, o, 11);
  ufc3_career::S32(base, o + 4, 3);
  ufc3_career::S32(base, o + 8, L32(base, match + 20) + 36);
  ufc3_career::S32(base, o + 16, c.r3.u32);
  ufc3_career::S32(base, o + 20, 20);
}

// From the sub_82308608 wrapper, after the stock build (and the force-opponent test cvar).
inline void OnOffers(PPCContext& ctx, uint8_t* base, uint32_t match) {
  Runtime& g = G();
  State& s = g.st;
  RefreshRules();
  uint32_t player = PlayerEntry(base);
  if (!match || !player) return;
  std::string test = REXCVAR_GET(ufc3_career_encounter_test);
  if (!test.empty() && !g.test_used && !s.armed) {
    g.test_used = true;
    const Rule* r = FindRule(test);
    int entry = r ? RuleEntry(ctx, base, *r, -1, true) : -1;
    if (r && (entry >= 0 || entry == kAnyEntry)) {
      s.done.erase(r->name);
      Arm(base, *r, entry, false);
    } else {
      REXLOG_WARN("[director] test: rule '{}' {}", test, r ? "has no usable opponent in this career" : "not found");
    }
  }
  uint32_t offers = L32(base, match + 44), count = L32(base, match + 48);
  if (Trace()) {
    for (uint32_t k = 0; offers && k < count && k < 5; ++k) {
      uint32_t o = offers + k * 60;
      int e = int16_t(L16(base, o + 12));
      REXLOG_INFO("[director] offer {}: type {} kind {} opponent entry {} (id {})", k, L32(base, o), L32(base, o + 4),
                  e, EntryId(base, e));
    }
  }
  if (!s.armed || !Enabled() || g.fight_live) return;
  const Rule* r = FindRule(s.armed->rule);
  bool bound = s.armed->entry >= 0;
  if (!r || (bound && (!EntryLive(base, s.armed->entry) || EntryId(base, s.armed->entry) != s.armed->id))) {
    REXLOG_WARN("[director] armed '{}' can no longer be offered; disarmed", s.armed->rule);
    s.armed.reset();
    return;
  }
  if (!offers || count == 0 || count > 5) return;
  // Regular fight offers only (offer +0 = the builder's type, written by the sub_82308608 builders):
  //   4  = regular UFC fight (sub_823073E0); 3 = regular WFA fight (sub_82307250, 14 for the WFA champion);
  //   12 = what a new WFA career's list holds in game (runs a3, c1, career-venue2; builder not traced yet).
  // Never: 5 = UFC call-up (sub_82307570, accepting promotes), 6 = division up/down (sub_82307700 / sub_82307988),
  // 7 / 8 / 11 (sub_82307C10 / D98 / F08: title and special bouts), 14 (WFA champion), 1 / 2 (sub_82306078 / 6128).
  // (Before 2026-11-13 the UFC case took type 6, which is the division-change offer.)
  // Test cvar: every regular offer, so a scripted cursor can't miss him (as the force-opponent cvar does).
  bool placed = false, all = !test.empty() && test == r->name;
  for (uint32_t k = 0; k < count; ++k) {
    uint32_t o = offers + k * 60;
    uint32_t type = L32(base, o);
    if (type != 3 && type != 4 && type != 12) continue;
    int was = int16_t(L16(base, o + 12));
    if (!bound) {  // comeback: the directive attaches to the opponent the game picked
      if (!EntryLive(base, was)) continue;
      s.armed->entry = was;
      s.armed->id = EntryId(base, was);
    }
    // A first-360 slot that was empty in an older save and is filled by a newer career_ranking.bin (Sakuraba 335 at
    // 242) has no history object (+128 = 0); the offer list's fight-information page reads it (crash run crl-pride
    // 12-02, RB on the list). Same fix as ufc3_career::EnsureHistory, for the armed fighter only: a sweep of the first
    // 360 at the list refresh runs before the stock table rebuild and save load, which drop those objects again.
    if (uint32_t e = EntryAt(base, s.armed->entry); e && !L32(base, e + 128)) {
      ufc3_career::CallGuest(ctx, base, 0x822F44D0, e);
      REXLOG_INFO("[director] entry {} had no history object; made one ({:08X})", s.armed->entry, L32(base, e + 128));
    }
    ufc3_career::S16(base, o + 12, uint16_t(s.armed->entry));
    // The game's pick marked the replaced opponent "offered" (+40 |= 4, sub_82306330); nothing clears it once he
    // is out of the list, so he stayed unpickable for good. A stock build then found too few free fighters and
    // its opponent search widened forever (v1.1.10 on a career-roster save, b1-cmp3-booked38-v1110).
    if (was != s.armed->entry && EntryLive(base, was)) {
      uint32_t e = EntryAt(base, was);
      ufc3_career::S32(base, e + 40, L32(base, e + 40) & ~4u);
    }
    bool ring = RingRule(*r);
    if (ring) ToPrideOffer(ctx, base, match, o, s.armed->entry);
    REXLOG_INFO("[director] offer {} (type {}) opponent entry {} -> {} (id {}): encounter '{}'{}", k, type, was,
                s.armed->entry, s.armed->id, r->name, ring ? " as a PRIDE offer (type 11, org 3)" : "");
    if (!s.armed->revealed) g.callout_pending = true;
    placed = true;
    if (!all) break;
  }
  if (!placed) REXLOG_INFO("[director] '{}' stays armed: no regular offer in this list", r->name);
}

// The armed opponent is in the player's bout of the current event (the offer was accepted).
inline bool Booked(PPCContext& ctx, uint8_t* base, int entry) {
  uint32_t mgr = Mgr(base);
  uint32_t sched = mgr ? L32(base, mgr + 24) : 0;
  if (!sched || entry < 0) return false;
  PPCContext c = ctx;
  c.r3.u64 = sched;
  sub_82302E28(c, base);
  uint32_t bouts = c.r3.u32 ? L32(base, c.r3.u32 + 4) : 0;
  for (uint32_t k = 0; bouts && k < 7; ++k) {
    int c0 = int16_t(L16(base, bouts + k * 16 + 2)), c1 = int16_t(L16(base, bouts + k * 16 + 4));
    if ((c0 == kPlayerIdx && c1 == entry) || (c1 == kPlayerIdx && c0 == entry)) return true;
  }
  return false;
}

// From the sub_82A3FA88 wrapper: a career scene is being set up. The matchup list is part of CAR_ACTION
// (CAR_EVENT_DLG is the "upcoming event: watch / simulate" box), so the reminder ribbon shows there, 10 s.
inline void OnScene(PPCContext& ctx, uint8_t* base, uint32_t id) {
  ufc3_career_drive::OnScene(id);  // TEST ONLY (--ufc3_career_test_drive)
  Runtime& g = G();
  State& s = g.st;
  if (!Enabled()) return;
  if (id == kScenePlayerRslt || id == kSceneAction) {
    if (g.aftermath) {
      ufc3_reveal::Show(*g.aftermath);
      g.aftermath.reset();
    }
  }
  const Rule* r = s.armed ? FindRule(s.armed->rule) : nullptr;
  if (id == kSceneAction && g.callout_pending && r) {
    g.callout_pending = false;
    s.armed->revealed = true;
    ufc3_reveal::Show(CalloutCard(*r, s.armed->retry));
    REXLOG_INFO("[director] call-out card for '{}'", r->name);
  } else if (id == kSceneAction && r && s.armed->revealed && !g.fight_live) {
    bool booked = Booked(ctx, base, s.armed->entry);
    if (!ufc3_reveal::RibbonUp()) ufc3_reveal::Show(RibbonCard(*r, booked));
    REXLOG_INFO("[director] ribbon for '{}' ({})", r->name, booked ? "booked" : "on offer");
  } else {
    ufc3_reveal::ClearRibbon();
  }
}

}  // namespace ufc3_director

extern "C" REX_FUNC(sub_822F8918) {
  uint32_t player = ctx.r3.u32, bout = ctx.r4.u32, corner = ctx.r5.u32;
  __imp__sub_822F8918(ctx, base);
  ufc3_director::OnResult(ctx, base, player, bout, corner);
  ufc3_rules::PopFightRules(base, "after the career fight");
}

extern "C" REX_FUNC(sub_82309F10) {
  using namespace ufc3_director;
  Runtime& g = G();
  uint32_t ev = ctx.r4.u32, bout = ctx.r5.u32;
  g.in_setup = g.fight_live = false;
  g.boss_profile[0] = g.boss_profile[1] = 0;
  int c0 = int16_t(L16(base, bout + 2)), c1 = int16_t(L16(base, bout + 4));
  const Rule* r = nullptr;
  if (Enabled() && g.st.armed && g.st.armed->entry >= 0 && (c0 == kPlayerIdx || c1 == kPlayerIdx) &&
      (c0 == g.st.armed->entry || c1 == g.st.armed->entry)) {
    RefreshRules();
    r = FindRule(g.st.armed->rule);
    g.in_setup = g.fight_live = r != nullptr;
  }
  if (Trace() || r) {
    REXLOG_INFO("[director] fight setup: corners {} / {}, bout type {}, org {}, venue {}{}", c0, c1, L16(base, bout + 6),
                int16_t(L32(base, ev + 32)), int32_t(L32(base, ev + 44)),
                r ? ": ENCOUNTER '" + r->name + "'" : std::string());
  }
  // Era venue for the encounter: the game's SetStage(ev+44) inside this call gets the venue's base stage, and
  // venues.h activates the venue for it. Every other career fight drops a venue left from the last one. ev+44 is
  // put back afterwards so the booked event keeps its own stage. The event's org picks the kind: a PRIDE event
  // (org 3, a ring rule's offer from ToPrideOffer) takes the rule's first ring venue, any other its first cage venue.
  uint32_t ev_stage = L32(base, ev + 44);
  bool stage_swapped = false;
  ufc3_venues::g_career_pick = ufc3_venues::kCareerNone;
  if (r) {
    bool ring = int16_t(L32(base, ev + 32)) == 3;
    for (int id : r->venues) {
      int vi = ufc3_venues::VenueIndex(id);
      if (vi < 0 || ufc3_venues::Venues()[vi].pride != ring) continue;
      ufc3_venues::g_career_pick = vi;
      ufc3_legacy_roster::Store32(base, ev + 44, uint32_t(ufc3_venues::Venues()[vi].base));
      stage_swapped = true;
      REXLOG_INFO("[director] '{}' staged in venue {} ({}, base stage {}; event stage was {})", r->name, id,
                  ufc3_venues::Venues()[vi].name, ufc3_venues::Venues()[vi].base, int32_t(ev_stage));
      break;
    }
    if (!stage_swapped && !r->venues.empty())
      REXLOG_INFO("[director] '{}': none of its venues is installed; the event's own stage", r->name);
  }
  // Rules for the player's career fight only (rules.h; read at fight load, after this setup; popped after its result
  // and on the main menu): the stock set (StockFightRules: the career event's own rules, never the player's saved
  // exhibition preset, TOUR-RULES-LEAK) with an encounter's own rules / rounds on top.
  if (r && (!r->rules.empty() || r->rounds > 0 || r->round_minutes > 0)) {
    ufc3_rules::RuleSet set;
    if (!r->rules.empty()) set.emplace_back("ufc3_rules", r->rules);
    if (r->rounds > 0 || r->round_minutes > 0) {
      set.emplace_back("ufc3_rule_round_format", "custom");
      set.emplace_back("ufc3_rule_rounds", std::to_string(r->rounds > 0 ? r->rounds : -1));
      set.emplace_back("ufc3_rule_round_minutes", std::to_string(r->round_minutes > 0 ? r->round_minutes : -1));
    }
    ufc3_rules::PushFightRules(ufc3_rules::StockFightRules(set), "encounter '" + r->name + "'");
  } else if (c0 == kPlayerIdx || c1 == kPlayerIdx) {
    ufc3_rules::PushFightRules(ufc3_rules::StockFightRules(), "career fight (stock rules)");
  }
  if (!r && (c0 == kPlayerIdx || c1 == kPlayerIdx) && REXCVAR_GET(ufc3_debug_force_title_bout)) {
    base[bout + 6] = 0, base[bout + 7] = 1;  // bout type 1 (title), big-endian u16
    ufc3_legacy_roster::Store32(base, ev + 32, 1);
    REXLOG_INFO("[director] DEBUG: bout forced to type 1 (title) on org 1");
  }
  __imp__sub_82309F10(ctx, base);
  // A title bout (type 1-4) of the player's on a UFN event (org 1 = preset 13, always 3 rounds) gets the UFC title
  // preset (15, 5 rounds + title flags) like org 2 does (CAREER-TITLE-3-ROUNDS). Class / PRIDE bytes stay as copied.
  if (!r && (c0 == kPlayerIdx || c1 == kPlayerIdx) && L16(base, bout + 6) >= 1 && L16(base, bout + 6) <= 4 &&
      int16_t(L32(base, ev + 32)) == 1) {
    uint8_t* rules = base + ufc3_rules::kSettings + 0x32920;
    if (rules[4] != 5) {
      uint8_t pride = rules[2], cls = rules[3];
      std::memcpy(rules, base + 0x8333BB20 + 14 * 15, 14);
      rules[2] = pride, rules[3] = cls;
      REXLOG_INFO("[director] title bout on org 1: rule block set to the UFC title preset (rounds 5)");
    }
  }
  if (Trace() && (c0 == kPlayerIdx || c1 == kPlayerIdx))
    REXLOG_INFO("[director] career fight rule block: rounds {} (bout type {}, org {})", base[ufc3_rules::kSettings + 0x32924],
                L16(base, bout + 6), int16_t(L32(base, ev + 32)));
  if (stage_swapped) ufc3_legacy_roster::Store32(base, ev + 44, ev_stage);
  ufc3_venues::g_career_pick = ufc3_venues::kCareerUntouched;
  g.in_setup = false;
  static std::chrono::steady_clock::time_point last_lower{};
  auto now = std::chrono::steady_clock::now();
  if (r && now - last_lower > std::chrono::seconds(60)) {  // the game sets the fight up twice
    last_lower = now;
    ufc3_reveal::CutShort();
    ufc3_reveal::ClearRibbon();
    ufc3_reveal::Card c;
    c.layout = ufc3_reveal::kLower;
    c.style = StyleOf(*r);
    c.kicker = FightLabel(*r);
    c.title = r->title.empty() ? "TONIGHT" : r->title;
    c.tagline = r->tagline;
    c.seconds = 6.5f;
    ufc3_reveal::Show(c);
  }
}

extern "C" REX_FUNC(sub_82309B50) {
  using namespace ufc3_director;
  uint32_t corner = ctx.r4.u32;
  int entry = ctx.r5.s32;
  __imp__sub_82309B50(ctx, base);
  if (corner > 1) return;
  Runtime& g = G();
  uint32_t cb = kCornerBase + corner * kCornerSize, rec = cb + 40;
  int stock = int32_t(L32(base, cb + 32));
  bool ours = g.in_setup && g.st.armed && entry == g.st.armed->entry && entry != kPlayerIdx;
  const int test_win_mode = REXCVAR_GET(ufc3_career_encounter_test_win);
  const bool test_win = g.in_setup && g.st.armed &&
                        (test_win_mode == 1 || (test_win_mode == 2 && g.st.armed->retry));
  if (REXCVAR_GET(ufc3_test_career_quickwin)) {  // TEST ONLY: player maxed, opponent idle (pad 1, no input)
    if (entry == kPlayerIdx) {
      for (uint32_t k = 156; k < 178; ++k) base[rec + k] = 100;
    } else {
      ufc3_career::S32(base, cb + 4, 1);
    }
    REXLOG_INFO("[career] test quickwin: player maxed, opponent idle (corner {} entry {})", corner, entry);
  }
  if (entry == kPlayerIdx) {
    if (g.pad_saved && !(g.in_setup && test_win)) {  // after an autopilot fight: the pad plays this corner again
      ufc3_career::S32(base, cb + 4, g.pad_value);
      g.pad_saved = false;
      REXLOG_INFO("[director] test_win: corner {} pad restored to {}", corner, int32_t(g.pad_value));
    }
    if (g.in_setup && test_win && Enabled()) {
      if (!g.pad_saved) {
        g.pad_value = L32(base, cb + 4);
        g.pad_saved = true;
      }
      ufc3_career::S32(base, cb + 4, 0xFFFFFFFFu);
      ufc3_career::S32(base, cb + 32, uint32_t(kAiBase + 9));
      REXLOG_INFO("[director] test_win: player corner {} CPU-driven (pad {} -> -1), AI level -> {}", corner,
                  int32_t(g.pad_value), kAiBase + 9);
    }
  }
  if (Trace() || ours) {
    if (!g.table_logged && Mgr(base)) {
      g.table_logged = true;
      for (int d = 0; d < 5; ++d) {
        REXLOG_INFO("[director] AI table difficulty {}: {} {} {} {} {} {} {} {}", d, AiTable(base, d, 0),
                    AiTable(base, d, 1), AiTable(base, d, 2), AiTable(base, d, 3), AiTable(base, d, 4),
                    AiTable(base, d, 5), AiTable(base, d, 6), AiTable(base, d, 7));
      }
    }
    REXLOG_INFO("[director] corner {} entry {} (id {}): AI level {}, stats {}/{}/{}/{} (career difficulty {})", corner,
                entry, entry == kPlayerIdx ? -1 : EntryId(base, entry), stock, base[rec + 156], base[rec + 157],
                base[rec + 158], base[rec + 159], Difficulty(base));
  }
  if (!ours) return;
  const Rule* r = FindRule(g.st.armed->rule);
  if (!r) return;
  // AI level for this fight only (the match settings are rebuilt for every fight).
  int want = stock >= kAiBase && stock <= kAiBase + 20 ? ResolveAi(base, r->ai, stock) : 0;
  if (test_win) want = kAiBase;  // TEST ONLY: the lowest career level
  if (want && want != stock) {
    ufc3_career::S32(base, cb + 32, uint32_t(want));
    REXLOG_INFO("[director] '{}': corner {} AI level {} -> {} (rule ai '{}')", r->name, corner, stock, want, r->ai);
  } else {
    REXLOG_INFO("[director] '{}': corner {} AI level stays {} (rule ai '{}')", r->name, corner, stock, r->ai);
  }
  // Stat change on the per-fight copy of his record: 4 main stats and 18 sub stats.
  const int stat_delta = test_win ? -40 : r->stats;
  if (stat_delta) {
    uint8_t before[4] = {base[rec + 156], base[rec + 157], base[rec + 158], base[rec + 159]};
    for (uint32_t k = 156; k < 178; ++k) {
      int v = base[rec + k];
      int nv = stat_delta > 0 ? (v >= r->stat_cap ? v : std::min(v + stat_delta, r->stat_cap)) : std::max(v + stat_delta, 1);
      base[rec + k] = uint8_t(nv);
    }
    REXLOG_INFO("[director] '{}': stats {}/{}/{}/{} -> {}/{}/{}/{} ({:+d}, cap {})", r->name, before[0], before[1],
                before[2], before[3], base[rec + 156], base[rec + 157], base[rec + 158], base[rec + 159], stat_delta,
                r->stat_cap);
  }
  // Boss AI profile: THE call site for PLAN-ai.md's per-fight, per-corner profile (rule key boss_profile).
  SetBossProfile(int(corner), r->boss_profile);
}
