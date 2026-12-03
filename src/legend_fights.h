// ufc3 - LEGEND FIGHTS (exhibition): a career legend encounter fought from the menus, staged the way career stages it.
//
// User 11-23 (QUEUE LEGEND-FIGHTS-MENU): pick a legend row from career_rules.toml, pick your fighter, fight him the
// way career has him set up; no career save writes, the player's own settings back after. This file is the staging
// (step 2a); the LEGEND FIGHTS screen (step 2b) arms a row with Arm(). Until then --ufc3_legend_fight=<rule name> arms
// one row for the exhibition fights of a session (tests: quick fight with the legend in either corner).
//
// An armed row stages an exhibition fight (game mode 3) in which one corner is the row's fighter:
//   venue         the venue/referee screen's cursor is held on the row's first installed venue that the screen lists
//                 (venues.h confirm callbacks, chained after quick_fight.h's), so the confirm's own SetStage and the
//                 cage/ring swap run as for a picked venue. No venue key / none installed = the player's pick.
//   match start   (titles.h g_on_match_start, before the stock code and the title decision):
//                 - rules: the row's rules / rounds / round_minutes (as career, rules.h PushFightRules); a row without
//                   them = championship length, non-title (user 11-23): UFC rules 5 x 5 min, PRIDE rules 10-5-5.
//                 - no belt on the line: titles.h's per-fight TITLE FIGHT override = NO (game_menus.h puts it back to
//                   AUTO after the fight).
//                 - the legend's corner: AI level +32 and the stat boost on his per-fight record copy (+40: main stats
//                   +156..+159, sub stats +160..+177), as career_director.h's corner hook. Career AI words ("champ",
//                   "champ+N", "max") have no career table here: the top career level (20 + 9) unless the stock
//                   value is higher; "stock+N" / "stock-N" move the stock value. A stock value outside 20..40 is left
//                   alone (logged).
//                 - the "LEGEND FIGHT" name strip (career_reveal.h kLower).
//   result        (bare_knuckle.h's match tick): once the end type and winner have held 1.5 s in an end phase, the
//                 win / loss card (row win_text / loss_text) is queued and shown on the results menu (match phase
//                 400-499), or at the next scene change if that comes first.
//   disarm        SELECT FIGHTER, MATCH OPTIONS or the main menu after a fight (a REMATCH keeps the staging: it
//                 re-enters with the whole match setup and no match start), and the main menu always. The rules go
//                 back there too (PopFightRules). The test cvar arms once per session.
// Nothing is written to disk.

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>

#include "bare_knuckle.h"     // ufc3_bk::g_on_pad
#include "career_roster.h"    // ufc3_director (rules file, cards)
#include "career_reveal.h"
#include "game_menus.h"       // ufc3_menus scene vtables
#include "quick_fight.h"      // ufc3_quick::CallVt / venue screen constants
#include "rules.h"
#include "titles.h"
#include "ufc3_paths.h"
#include "unlock_all.h"       // ufc3_unlock::g_force_id (a locked legend stays selectable)
#include "venues.h"

REXCVAR_DEFINE_BOOL(ufc3_legend_fights_menu, false, "ufc3",
                    "LEGEND FIGHTS main-menu row (hidden by default for the alpha; true = show the board)");
REXCVAR_DEFINE_STRING(ufc3_legend_fight, "", "ufc3",
                      "Test: stage this session's exhibition fights against a career_rules.toml legend row (its name, "
                      "e.g. iceman) as LEGEND FIGHTS does: venue, rules, AI, stats, cards (src/legend_fights.h)");

namespace ufc3_legend {

using ufc3_quick::L32;
using ufc3_quick::S32;

constexpr uint32_t kSettings = 0x83541FE0, kCorner = 20712;
constexpr uint32_t kMatchPtr = 0x83574A08;
constexpr uint32_t kEndType = 14920, kWinner = 14928, kPhase = 15632;
constexpr int kAiBase = 20, kAiTop = kAiBase + 9;

struct Live {
  std::string rule;         // armed row
  bool from_cvar = false;
  bool callout_shown = false;
  int corner = -1;          // the legend's corner at match start (-1 = not staged yet)
  uint8_t boosted[4] = {};  // his main stats as we left them (a second match start must not boost again)
  bool committed = false;
  uint32_t last_type = 0, last_winner = 0;
  uint64_t stable_since = 0;
  bool fought = false;
  bool screen_pick = false; // armed on the LEGEND FIGHTS screen: the main menu right after keeps it (step 2b-2 walks on)
  int walk = 0;             // the exhibition walk after a screen pick (Walk below)
  uint64_t scene_at = 0, press_at = 0;
  int tries = 0;
  int ups = -1;             // UP presses still due on the main menu (-1 = not counted yet)
  int rights = 0;           // RIGHT presses still due on RULE_SELECT (PRIDE rows: 1)
  bool rule_fixed = false;  // one B back from MATCH OPTIONS when the ruleset came out wrong
  uint32_t select_m = 0;    // SELECT FIGHTER's screen object (the walk's own select init)
  int lock_logged = -1;
  uint64_t picked_at = 0;   // the screen pick (the player's B ends the walk only after it)
  bool held_logged = false; // the player's pad was held during the walk (logged once)
};

// The walk (step 2b-2): the game's own path from the main menu to SELECT FIGHTER, one scene at a time.
enum Walk { kWalkOff, kWalkMain, kWalkRules, kWalkOptions, kWalkSelect };

inline std::mutex g_mu;
inline Live g;
inline bool g_cvar_used = false;
inline std::optional<ufc3_reveal::Card> g_aftermath;

inline const ufc3_director::Rule* RuleOf(const std::string& name) {
  if (name.empty()) return nullptr;
  ufc3_director::RefreshRules();
  const ufc3_director::Rule* r = ufc3_director::FindRule(name);
  return r && r->kind == "legend" && r->fighter > 0 ? r : nullptr;
}

// The LEGEND FIGHTS screen's pick (step 2b) and the test cvar.
inline bool Arm(const std::string& name, bool from_cvar = false) {
  const ufc3_director::Rule* r = RuleOf(name);
  if (!r) {
    REXLOG_WARN("[legend] '{}' is not a legend row of career_rules.toml: nothing armed", name);
    return false;
  }
  std::lock_guard<std::mutex> lk(g_mu);
  g = Live{};
  g.rule = name;
  g.from_cvar = from_cvar;
  REXLOG_INFO("[legend] armed '{}' (fighter {}){}", name, r->fighter, from_cvar ? " from --ufc3_legend_fight" : "");
  return true;
}

inline void Disarm(uint8_t* base, const char* why) {
  {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g.rule.empty()) return;
    REXLOG_INFO("[legend] '{}' done ({})", g.rule, why);
    g = Live{};
  }
  ufc3_unlock::g_force_id = 0;
  ufc3_rules::PopFightRules(base, "after the legend fight");
}

inline std::string Armed() {
  std::lock_guard<std::mutex> lk(g_mu);
  return g.rule;
}

inline void ArmFromCvar() {
  if (g_cvar_used) return;
  const std::string& name = REXCVAR_GET(ufc3_legend_fight);
  if (name.empty()) return;
  g_cvar_used = true;
  Arm(name, true);
}

inline void ShowCallout(const ufc3_director::Rule& r) {
  ufc3_reveal::Card c = ufc3_director::CalloutCard(r, false);
  c.footer = "LEGEND FIGHTS";
  ufc3_reveal::Show(c);
}

// ---- LEGEND FIGHTS screen (titles_screen.h legend mode): the rows and A ------------------------------------------
// Rows = the legend rows of career_rules.toml (test_* rows left out) whose fighter is in the pack (the game builds his
// info), heaviest class first, file order within a class; a row without classes comes last. Cells as the TITLE DEFENSE
// board: 1 LEGEND, 2 CLASS badge, 3 VENUE, 4 RULES, 5 BEATEN (step 2c).

inline std::vector<std::string> g_screen_rules;  // shown row -> rule name
inline std::atomic<bool> g_open_weight{false};   // the screen's OPEN WEIGHT at the pick (SELECT FIGHTER class, step 2b-2)

// BEATEN column: <user_data_root>/legend_beaten.txt, one row name per line, added on a legend-fight win.
inline std::filesystem::path BeatenFile() { return ufc3_paths::UserDataRoot() / "legend_beaten.txt"; }

inline std::vector<std::string> LoadBeaten() {
  std::vector<std::string> v;
  std::ifstream f(BeatenFile());
  for (std::string line; std::getline(f, line);) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (!line.empty()) v.push_back(line);
  }
  return v;
}

inline void MarkBeaten(const std::string& rule) {
  std::vector<std::string> v = LoadBeaten();
  if (std::find(v.begin(), v.end(), rule) != v.end()) return;
  std::ofstream f(BeatenFile(), std::ios::app);
  f << rule << "\n";
  REXLOG_INFO("[legend] '{}' marked beaten", rule);
}

inline std::string RulesText(const ufc3_director::Rule& r) {
  if (r.rules.empty() && r.rounds <= 0 && r.round_minutes <= 0) return "UFC 5x5";
  std::string t = r.rules == "valetudo" ? "VALE TUDO" : r.rules == "pride" ? "PRIDE" : r.rules == "ufc" ? "UFC"
                  : r.rules.empty() || r.rules == "game" ? "YOUR RULES" : r.rules;
  if (r.rounds > 0 && r.round_minutes > 0) t += " " + std::to_string(r.rounds) + "x" + std::to_string(r.round_minutes);
  else if (r.rounds > 0) t += " " + std::to_string(r.rounds) + (r.rounds == 1 ? " RND" : " RNDS");
  return t;
}

inline std::string VenueText(const ufc3_director::Rule& r) {
  for (int id : r.venues) {
    int vi = ufc3_venues::VenueIndex(id);
    if (vi < 0) continue;
    std::string n = ufc3_venues::Venues()[vi].name;
    for (char& ch : n) ch = char(std::toupper(uint8_t(ch)));
    return n.size() > 16 ? n.substr(0, 16) : n;
  }
  return "-";
}

inline std::vector<ufc3_tscreen::RowText> ScreenRows(bool open_weight, const std::function<std::string(int)>& name_of) {
  ufc3_director::RefreshRules();
  std::vector<std::pair<int, const ufc3_director::Rule*>> rows;
  for (const ufc3_director::Rule& r : ufc3_director::R().list) {
    if (r.kind != "legend" || r.fighter <= 0 || r.name.rfind("test_", 0) == 0) continue;
    if (name_of(r.fighter).empty()) continue;  // not in the pack
    rows.emplace_back(r.classes.empty() ? 99 : r.classes[0], &r);
  }
  std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  std::vector<ufc3_tscreen::RowText> out;
  g_screen_rules.clear();
  const std::vector<std::string> beaten = LoadBeaten();
  for (auto& [cls, r] : rows) {
    ufc3_tscreen::RowText t;
    std::string name = r->title.empty() ? name_of(r->fighter) : r->title;
    for (char& ch : name) ch = char(std::toupper(uint8_t(ch)));
    t.cell[1] = name;
    t.cell[2] = cls < ufc3_titles::kClasses ? ufc3_tscreen::kShort[cls] : "ANY";
    t.cell[3] = VenueText(*r);
    t.cell[4] = RulesText(*r);
    if (std::find(beaten.begin(), beaten.end(), r->name) != beaten.end()) t.cell[5] = "BEATEN";
    out.push_back(t);
    g_screen_rules.push_back(r->name);
  }
  static int logged = -1;
  if (logged != int(out.size())) {
    logged = int(out.size());
    REXLOG_INFO("[legend] screen: {} legend rows (open weight {})", out.size(), open_weight ? "on" : "off");
  }
  return out;
}

// A on a row: arm it, show the call-out, back to the main menu; the walk (OnPad) goes on from there into exhibition.
inline void ScreenPick(int row, bool open_weight) {
  if (row < 0 || row >= int(g_screen_rules.size())) return;
  const std::string name = g_screen_rules[row];
  if (!Arm(name)) return;
  g_open_weight = open_weight;
  if (const ufc3_director::Rule* r = RuleOf(name)) {
    std::lock_guard<std::mutex> lk(g_mu);
    g.screen_pick = true;
    g.walk = kWalkMain;
    g.picked_at = GetTickCount64();
    g.rights = r->rules == "pride" ? 1 : 0;
    g.callout_shown = true;
    ShowCallout(*r);
  }
  REXLOG_INFO("[legend] screen pick '{}' (open weight {})", name, open_weight ? "on" : "off");
  ufc3_menus::Queue({0x2000});  // B: the board's own way back to the main menu
}

inline const bool kScreenHooks = (ufc3_tscreen::g_legend_rows = &ScreenRows, ufc3_tscreen::g_legend_pick = &ScreenPick,
                                  true);

// ---- venue screen: the row's venue ------------------------------------------------------------------------------

inline void (*g_prev_before_confirm)(PPCContext&, uint8_t*) = nullptr;

inline void BeforeConfirm(PPCContext& ctx, uint8_t* base) {
  if (g_prev_before_confirm) g_prev_before_confirm(ctx, base);
  ArmFromCvar();
  const ufc3_director::Rule* r = RuleOf(Armed());
  if (!r) return;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g.callout_shown) {
      g.callout_shown = true;
      if (g.from_cvar) ShowCallout(*r);  // the screen shows it at the pick
    }
  }
  if (r->venues.empty()) return;
  uint32_t m = ufc3_quick::CallVt(ctx, base, ctx.r3.u32, 84, 0);
  if (!m || !ufc3_quick::Readable(base, m, 1600) || L32(base, m) != ufc3_quick::kVenueVt || !ufc3_venues::Ours(m))
    return;
  auto& sc = ufc3_venues::g_screen;
  for (int id : r->venues) {
    int vi = ufc3_venues::VenueIndex(id);
    if (vi < 0) continue;
    for (int k = 0; k < int(sc.list.size()); ++k) {
      if (sc.list[k].venue != vi) continue;
      if (sc.v != k) {
        sc.v = sc.v_in = k;
        sc.g_in = sc.list[k].slot;
        S32(base, m + ufc3_quick::kVenueSel, uint32_t(sc.list[k].slot));
        static std::string logged;
        if (logged != r->name) {
          logged = r->name;
          REXLOG_INFO("[legend] '{}': venue {} ({}) held on the venue screen", r->name, id,
                      ufc3_venues::Venues()[vi].name);
        }
      }
      return;
    }
  }
}

// ---- match start ------------------------------------------------------------------------------------------------

inline void (*g_prev_match_start)(uint8_t*) = nullptr;

inline int ExhibitionAi(const std::string& ai, int stock) {
  if (stock < kAiBase || stock > kAiBase + 20) return 0;
  if (ai.empty()) return stock;
  if (ai == "max" || ai.rfind("champ", 0) == 0) return std::max(stock, kAiTop);
  if (ai.rfind("stock", 0) == 0) {
    int d = ai.size() > 5 ? std::atoi(ai.c_str() + 5) : 0;
    return std::clamp(stock + d, kAiBase, std::max(stock, kAiTop));
  }
  int raw = std::atoi(ai.c_str());
  return raw > 0 ? std::clamp(raw, kAiBase, std::max(stock, kAiTop)) : stock;
}

inline void StageRules(const ufc3_director::Rule& r, bool pride) {
  std::vector<std::pair<std::string, std::string>> set;
  std::string what;
  if (!r.rules.empty() || r.rounds > 0 || r.round_minutes > 0) {  // the row's own (career_director.h's form)
    if (!r.rules.empty()) set = {{"ufc3_rules", r.rules}, {"ufc3_rule_ground_strikes", "-1"}, {"ufc3_rule_elbows", "-1"}};
    if (r.rounds > 0 || r.round_minutes > 0) {
      set.emplace_back("ufc3_rule_round_format", "custom");
      set.emplace_back("ufc3_rule_rounds", std::to_string(r.rounds > 0 ? r.rounds : -1));
      set.emplace_back("ufc3_rule_round_minutes", std::to_string(r.round_minutes > 0 ? r.round_minutes : -1));
      set.emplace_back("ufc3_rule_first_round_minutes", "-1");
    }
    what = "row rules";
  } else if (pride) {  // PRIDE title format, no belt
    set = {{"ufc3_rule_round_format", "custom"}, {"ufc3_rule_rounds", "3"}, {"ufc3_rule_first_round_minutes", "10"},
           {"ufc3_rule_round_minutes", "5"}};
    what = "PRIDE 10-5-5";
  } else {  // UFC championship length, no belt
    set = {{"ufc3_rule_round_format", "custom"}, {"ufc3_rule_rounds", "5"}, {"ufc3_rule_first_round_minutes", "-1"},
           {"ufc3_rule_round_minutes", "5"}};
    what = "UFC 5x5";
  }
  ufc3_rules::PushFightRules(set, "legend fight '" + r.name + "' (" + what + ")");
}

inline void OnMatchStart(uint8_t* base) {
  if (g_prev_match_start) g_prev_match_start(base);
  ArmFromCvar();
  if (ufc3_titles::GameMode(base) != ufc3_titles::kModeExhibition) return;
  const std::string name = Armed();
  const ufc3_director::Rule* r = RuleOf(name);
  if (!r) return;
  int ids[2] = {ufc3_titles::CornerId(base, 0), ufc3_titles::CornerId(base, 1)};
  int c = ids[1] == r->fighter ? 1 : ids[0] == r->fighter ? 0 : -1;
  if (c < 0) {
    REXLOG_WARN("[legend] '{}': neither corner is fighter {} (red {}, blue {}): not staged", name, r->fighter, ids[0],
                ids[1]);
    return;
  }
  const bool pride = base[kSettings + 0x32922] == 1;
  uint32_t cb = kSettings + uint32_t(c) * kCorner, rec = cb + 40;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    bool again = g.corner == c && std::equal(g.boosted, g.boosted + 4, base + rec + 156);
    g.corner = c;
    g.committed = false;
    g.fought = true;
    g.stable_since = 0;
    if (again) {
      REXLOG_INFO("[legend] '{}': match start again, corner {} already staged", name, c);
      return;
    }
  }
  StageRules(*r, pride);
  ufc3_titles::g_override = 2;  // NO: no belt on the line
  ufc3_titles::g_override_used = true;
  int stock = int(int32_t(L32(base, cb + 32)));
  int want = ExhibitionAi(r->ai, stock);
  if (want && want != stock) S32(base, cb + 32, uint32_t(want));
  REXLOG_INFO("[legend] '{}': fighter {} in corner {} (player corner {} pad {}), AI level {} -> {} (rule ai '{}'{})",
              name, r->fighter, c, 1 - c, int32_t(L32(base, kSettings + uint32_t(1 - c) * kCorner + 4)), stock,
              want ? want : stock, r->ai, want ? "" : ": stock value out of the career range, left");
  if (r->stats) {
    uint8_t before[4] = {base[rec + 156], base[rec + 157], base[rec + 158], base[rec + 159]};
    for (uint32_t k = 156; k < 178; ++k) {
      int v = base[rec + k];
      int nv = r->stats > 0 ? (v >= r->stat_cap ? v : std::min(v + r->stats, r->stat_cap)) : std::max(v + r->stats, 1);
      base[rec + k] = uint8_t(nv);
    }
    REXLOG_INFO("[legend] '{}': stats {}/{}/{}/{} -> {}/{}/{}/{} ({:+d}, cap {})", name, before[0], before[1], before[2],
                before[3], base[rec + 156], base[rec + 157], base[rec + 158], base[rec + 159], r->stats, r->stat_cap);
  }
  {
    std::lock_guard<std::mutex> lk(g_mu);
    std::copy(base + rec + 156, base + rec + 160, g.boosted);
  }
  ufc3_reveal::Card lower;
  lower.layout = ufc3_reveal::kLower;
  lower.style = ufc3_reveal::kLegend;
  lower.kicker = "LEGEND FIGHT";
  lower.title = r->title.empty() ? "TONIGHT" : r->title;
  lower.tagline = r->tagline;
  lower.seconds = 6.5f;
  ufc3_reveal::Show(lower);
}

// ---- result -----------------------------------------------------------------------------------------------------

inline void OnMatchTick(uint8_t* base) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g.rule.empty() || g.corner < 0) return;
  uint32_t m = L32(base, kMatchPtr);
  if (m < 0x10000) return;
  uint32_t type = L32(base, m + kEndType), winner = L32(base, m + kWinner);
  int32_t ph = int32_t(L32(base, m + kPhase));
  if (g.committed) {
    if (g_aftermath && ph >= 400 && ph < 500) {  // the results menu (the replay and announcement are over)
      ufc3_reveal::Show(*g_aftermath);
      g_aftermath.reset();
    }
    if (ph == -1 && type == 0) g.committed = false;  // a REMATCH: the next fight is live
    return;
  }
  uint64_t now = GetTickCount64();
  if (type != g.last_type || winner != g.last_winner || !g.stable_since) {
    g.last_type = type;
    g.last_winner = winner;
    g.stable_since = now;
    return;
  }
  bool over = (ph >= 200 && ph < 400) || (ph >= 500 && ph < 600) || ph >= 10000;
  if (type == 0 || !over || now - g.stable_since < 1500) return;
  g.committed = true;
  const ufc3_director::Rule* r = ufc3_director::FindRule(g.rule);
  if (!r) return;
  const int player = 1 - g.corner;
  const bool won = int(int32_t(winner)) == player, lost = int(int32_t(winner)) == g.corner;
  REXLOG_INFO("[legend] '{}' {} (end type {}, winner corner {})", g.rule, won ? "WON" : lost ? "lost" : "no result",
              int32_t(type), int32_t(winner));
  if (!won && !lost) return;
  ufc3_reveal::Card card;
  card.layout = ufc3_reveal::kFull;
  card.style = ufc3_reveal::kLegend;
  card.title = r->title.empty() ? "LEGEND FIGHT" : r->title;
  card.tagline = r->tagline;
  card.portrait = r->fighter;
  card.seconds = won ? 7.5f : 6.5f;
  if (won) {
    MarkBeaten(g.rule);
    card.kicker = "LEGEND DEFEATED";
    card.stat_head = "LEGACY EARNED";
    card.body = !r->win_text.empty() ? r->win_text : "You beat a legend. They will talk about this one for years.";
  } else {
    card.kicker = "THE LEGEND STANDS";
    card.body = !r->loss_text.empty() ? r->loss_text : "Some doors only open once.";
  }
  g_aftermath = card;
}

// ---- the walk after a screen pick: main menu -> EXHIBITION -> RULE_SELECT -> MATCH OPTIONS -> SELECT FIGHTER -------
// The pad listener presses through the game's own scenes (ufc3_menus::Queue), one step per scene, again every 2.5 s
// while the scene stays (12 presses at most per scene): main menu UP as many times as the top cursor byte (flow
// +0x74+0x34, the row the menu opened on) says, to row 0 = EXHIBITION, then A; RULE_SELECT A (a PRIDE row: RIGHT first); MATCH OPTIONS A, after a check of the ruleset
// (settings +0x32922; wrong = one B back and RIGHT). SELECT FIGHTER's init (quick_fight.h g_on_select_init): bout class
// = the row's class (classes[0]; a row without classes keeps the player's), blue corner = the legend for the CPU, red
// = pad 0, the legend selectable even when the save has him locked (unlock_all.h g_force_id). The pad picks red first,
// then blue: while red is READY and blue still browsing, pad 0's d-pad and sticks are dropped, so blue stays on the
// legend (blocks select +224 + b*1612: +16 picked id or -1, +20 cursor, +24 state 2 -> 3 = READY; lf-flow-3). OPEN WEIGHT
// (screen toggle / row open_weight) needs open_weight.h, which this build does not have: the legend's class, logged.

inline int CursorId(uint8_t* base, uint32_t m, int side) {
  uint32_t list = L32(base, m + (L32(base, m + uint32_t(side) * 1612 + 1816) + 864) * 4);
  int32_t idx = int32_t(L32(base, m + (side ? 1856 : 244)));
  uint32_t arr = list && ufc3_quick::Readable(base, list, 4) ? L32(base, list) : 0;
  uint32_t e = arr + uint32_t(idx) * 416;
  return arr && idx >= 0 && ufc3_quick::Readable(base, e, 416) ? int32_t(L32(base, e + 396)) : -1;
}

inline void OnSelectInit(uint8_t* base, uint32_t m, bool after) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g.rule.empty() || g.fought || g.walk < kWalkOptions) return;
  if (ufc3_titles::GameMode(base) != ufc3_titles::kModeExhibition) return;
  const ufc3_director::Rule* r = ufc3_director::FindRule(g.rule);
  if (!r) return;
  if (after) {
    g.walk = kWalkSelect;
    g.select_m = m;
    g.lock_logged = -1;
    REXLOG_INFO("[legend] '{}': SELECT FIGHTER class {}, red cursor on {}, blue cursor on {} (wanted {})", g.rule,
                int(ufc3_quick::L16(base, m + 3484)), CursorId(base, m, 0), CursorId(base, m, 1), r->fighter);
    return;
  }
  ufc3_unlock::g_force_id = r->fighter;
  const bool pride = base[kSettings + 0x32922] == 1;
  int cls = r->classes.empty() ? -1 : r->classes[0];
  if (pride && (cls == 1 || cls == 5 || cls == 6)) cls = -1;  // no such PRIDE class (quick_fight.h: froze the screen)
  if (cls >= 0) base[kSettings + 0x32923] = uint8_t(cls);
  S32(base, kSettings + kCorner, uint32_t(r->fighter) * 100);
  S32(base, kSettings + 4, 0);                        // red: pad 0
  S32(base, kSettings + kCorner + 4, 0xFFFFFFFF);     // blue: CPU
  REXLOG_INFO("[legend] '{}': select init: class {} ({}), blue = {} (CPU), red = pad 0{}", g.rule,
              int(base[kSettings + 0x32923]), cls >= 0 ? "the legend's" : "the player's", r->fighter,
              g_open_weight || r->open_weight ? "; OPEN WEIGHT asked, needs open_weight.h: legend's class" : "");
}

inline const bool kSelectHook = (ufc3_quick::g_on_select_init = &OnSelectInit, true);

inline void Walk(uint8_t* base, uint32_t flow, uint32_t sc, uint32_t vt, uint32_t state) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g.rule.empty() || !g.walk) return;
  const uint64_t now = GetTickCount64();
  if (g.walk == kWalkSelect) {
    if (vt != ufc3_menus::kSelectFighterVt) {
      if (vt) {
        g.walk = kWalkOff;
        REXLOG_INFO("[legend] '{}': SELECT FIGHTER done, the walk ends", g.rule);
      }
      return;
    }
    const uint32_t m = g.select_m;
    if (!m || !ufc3_quick::Readable(base, m + 224 + 1612, 32)) return;
    const uint32_t st0 = L32(base, m + 224 + 24), st1 = L32(base, m + 224 + 1612 + 24);
    const int lock = st0 == 3 && st1 != 3;
    if (lock != g.lock_logged) {
      g.lock_logged = lock;
      REXLOG_INFO("[legend] '{}': red {} / blue {} (blue cursor on {}): blue {}", g.rule, st0 == 3 ? "READY" : "browsing",
                  st1 == 3 ? "READY" : "browsing", CursorId(base, m, 1), lock ? "locked" : "not locked");
    }
    if (lock) {
      base[state + 5] &= 0xF0;              // d-pad
      std::memset(base + state + 8, 0, 8);  // sticks
    }
    return;
  }
  const std::string name = ufc3_quick::SceneName(base, sc);
  auto stage = [&](int s, const char* what) {
    g.walk = s;
    g.tries = 0;
    g.scene_at = now;
    REXLOG_INFO("[legend] '{}': walk on {}", g.rule, what);
  };
  if (g.walk == kWalkMain && name.rfind("RULE_SELECT", 0) == 0) stage(kWalkRules, "RULE_SELECT");
  if (g.walk == kWalkRules && vt == ufc3_menus::kMatchOptsVt) stage(kWalkOptions, "MATCH OPTIONS");
  if (g.walk == kWalkOptions && name.rfind("RULE_SELECT", 0) == 0) stage(kWalkRules, "RULE_SELECT (again)");
  {
    std::lock_guard<std::mutex> q(ufc3_menus::g_q_mutex);
    if (!ufc3_menus::g_queue.empty()) return;
  }
  if (now - g.scene_at < 1500 || now - g.press_at < 2500) return;
  uint16_t press = 0;
  if (g.walk == kWalkMain && vt == ufc3_menus::kMainMenuVt && flow) {
    // The cursor byte is where the menu opens, not live (UP moves the cursor, not the byte: lf-flow-1, 2 -> 0 -> 8):
    // that many UPs to EXHIBITION, then A.
    if (g.ups < 0) g.ups = base[flow + 0x74 + ufc3_menus::kMainTopKey];
    press = g.ups > 0 ? 0x0001 : 0x1000;
    if (g.ups > 0) --g.ups;
  } else if (g.walk == kWalkRules && name.rfind("RULE_SELECT", 0) == 0) {
    press = g.rights > 0 ? 0x0008 : 0x1000;
    if (g.rights > 0) --g.rights;
  } else if (g.walk == kWalkOptions && vt == ufc3_menus::kMatchOptsVt) {
    const ufc3_director::Rule* r = ufc3_director::FindRule(g.rule);
    const bool want = r && r->rules == "pride", is = base[kSettings + 0x32922] == 1;
    if (want != is && !g.rule_fixed) {
      g.rule_fixed = true;
      g.rights = 1;
      press = 0x2000;  // B: back to RULE_SELECT, the other ruleset
      REXLOG_WARN("[legend] '{}': MATCH OPTIONS under {} rules, wanted {}: back to RULE_SELECT", g.rule,
                  is ? "PRIDE" : "UFC", want ? "PRIDE" : "UFC");
    } else {
      press = 0x1000;
    }
  }
  if (!press) return;
  if (++g.tries > 12) {
    REXLOG_WARN("[legend] '{}': walk stuck on '{}' (stage {}): the player goes on by hand", g.rule, name, g.walk);
    g.walk = kWalkOff;
    return;
  }
  g.press_at = now;
  ufc3_menus::Queue({press});
  REXLOG_INFO("[legend] '{}': walk press {:04X} on '{}'", g.rule, press, name);
}

// ---- scenes (pad listener): the aftermath card, disarm, the walk ---------------------------------------------------

inline void (*g_prev_pad)(uint8_t*, uint32_t, uint32_t) = nullptr;

inline void OnScene(uint8_t* base, uint32_t vt) {
  {
    std::lock_guard<std::mutex> lk(g_mu);
    g.scene_at = GetTickCount64();
    if (g_aftermath && g.committed) {
      ufc3_reveal::Show(*g_aftermath);
      g_aftermath.reset();
    }
  }
  bool fought;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    fought = g.fought;
  }
  bool keep = false;
  if (vt == ufc3_menus::kMainMenuVt) {
    std::lock_guard<std::mutex> lk(g_mu);
    keep = std::exchange(g.screen_pick, false) && !g.fought;
    if (keep) REXLOG_INFO("[legend] '{}': main menu after the screen pick, still armed", g.rule);
  }
  if (vt == ufc3_menus::kMainMenuVt && !keep) {
    Disarm(base, "main menu");
  } else if (fought && (vt == ufc3_menus::kSelectFighterVt || vt == ufc3_menus::kMatchOptsVt)) {
    Disarm(base, "after the fight");
  }
}

// The player's own pad during the walk (owner 12-03, v1.2.0: "you click a fight, get the opponent, then ... you can't
// really advance"): the call-out card is up for 7 s over the main menu, the player presses A to get past it, and that A
// lands on the main menu's LEGEND FIGHTS row (the cursor is still there) and opens the board again, under the walk's
// feet. So from the pick to SELECT FIGHTER the player's buttons, triggers and sticks are dropped before the menus'
// press queue (game_menus.h, earlier in the chain) adds the walk's own press; B ends the walk (and the arm) instead.
inline void HoldPlayer(uint8_t* base, uint32_t state) {
  bool cancel = false;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g.rule.empty() || g.walk < kWalkMain || g.walk > kWalkOptions) return;
    const uint16_t b = uint16_t(base[state + 4] << 8 | base[state + 5]);
    static uint16_t last_b = 0;
    cancel = (b & 0x2000) && !(last_b & 0x2000) && GetTickCount64() - g.picked_at > 1500;
    last_b = b;
    if (b && !g.held_logged) {
      g.held_logged = true;
      REXLOG_INFO("[legend] '{}': player's pad held during the walk (pressed {:04X}; B ends the walk)", g.rule, b);
    }
  }
  if (cancel) {
    REXLOG_INFO("[legend] player's B during the walk: walk off");
    Disarm(base, "B during the walk");
    return;
  }
  std::memset(base + state + 4, 0, 12);  // buttons, triggers, sticks
}

inline void OnPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (user == 0) HoldPlayer(base, state);
  if (g_prev_pad) g_prev_pad(base, user, state);
  if (user != 0) return;
  static uint32_t last_vt = 0;
  uint32_t flow = L32(base, ufc3_menus::kFlowPtr);
  uint32_t sc = flow >= 0x10000 ? L32(base, flow + 16) : 0;
  uint32_t vt = sc >= 0x10000 ? L32(base, sc) : 0;
  if (vt != last_vt) {
    last_vt = vt;
    OnScene(base, vt);
  }
  Walk(base, flow, sc, vt, state);
}

inline const bool kHooks = (g_prev_before_confirm = ufc3_venues::g_before_confirm,
                            ufc3_venues::g_before_confirm = &BeforeConfirm,
                            g_prev_match_start = ufc3_titles::g_on_match_start,
                            ufc3_titles::g_on_match_start = &OnMatchStart, g_prev_pad = ufc3_bk::g_on_pad,
                            ufc3_bk::g_on_pad = &OnPad, true);

}  // namespace ufc3_legend

void ufc3_legend_OnMatchTick(uint8_t* base) { ufc3_legend::OnMatchTick(base); }
