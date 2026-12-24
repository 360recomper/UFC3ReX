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
//                   "champ+N", "max") have no career table here: the top career code (20 + 9 = CPU level 4, upper
//                   step) always; "stock+N" / "stock-N" move the stock code on the career scale (CareerCode). Plus the
//                   boss AI profile for his corner (ai_sliders.h BossValue).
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

#include "ai_sliders.h"       // ufc3_ai::SetProfile (the legend's boss AI profile)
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

REXCVAR_DEFINE_BOOL(ufc3_legend_fights_menu, true, "ufc3",
                    "LEGEND FIGHTS main-menu row (shown by default since the 12-06 redesign; false = hide the board)");
REXCVAR_DEFINE_STRING(ufc3_legend_fight, "", "ufc3",
                      "Test: stage this session's exhibition fights against a career_rules.toml legend row (its name, "
                      "e.g. iceman) as LEGEND FIGHTS does: venue, rules, AI, stats, cards (src/legend_fights.h)");
REXCVAR_DEFINE_BOOL(ufc3_legend_direct, true, "ufc3",
                    "LEGEND FIGHTS: a board pick jumps straight to SELECT FIGHTER (false = the old walk through the "
                    "main menu, RULE_SELECT and MATCH OPTIONS behind the call-out)");
REXCVAR_DEFINE_STRING(ufc3_legend_pick_test, "", "ufc3",
                      "Test: A on any LEGEND FIGHTS board row picks this career_rules.toml row instead (self-test "
                      "scripts can't count on the scrolling rows)");
REXCVAR_DEFINE_BOOL(ufc3_legend_hard, false, "ufc3",
                    "LEGEND FIGHTS difficulty (GAMEPLAY SETTINGS row LEGENDARY ENCOUNTERS): false = NORMAL (boss AI "
                    "profile 1), true = HARD (profile 2: faster reactions, more aggression, reversals, sub speed). "
                    "Career call-outs do not use it");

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
  uint64_t to_board_at = 0; // B on SELECT FIGHTER (red browsing): the board's legend mode is armed, the scene change follows
  bool direct = false;      // the board's B jumps straight to SELECT FIGHTER (DirectBack); the walk is the fallback
  int block = 1;            // the legend's select block / corner (UFC rows: 0 = red, shown left as PRIDE shows blue)
  int auto_a = 0;           // A presses sent for the legend's block (once per SELECT FIGHTER visit)
  uint64_t auto_at = 0;
  bool venue_auto = false;  // the venue screen after this SELECT FIGHTER is confirmed for the player (row's venue)
  uint64_t venue_at = 0;
  int venue_presses = 0;
};

// The walk (step 2b-2): the game's own path from the main menu to SELECT FIGHTER, one scene at a time.
enum Walk { kWalkOff, kWalkMain, kWalkRules, kWalkOptions, kWalkSelect };

inline std::mutex g_mu;
inline Live g;
inline bool g_cvar_used = false;
inline std::optional<ufc3_reveal::Card> g_aftermath;
// The aftermath card's pad hold (owner 12-06: "you can already move around the SELECT FIGHTER / REMATCH / EXIT buttons
// behind it"): from the card going up until it has closed, the results menu gets no input (AftermathHold).
inline uint64_t g_aftermath_at = 0;  // GetTickCount64 when it went up; 0 = no hold
inline float g_aftermath_secs = 0;

inline void ShowAftermath() {  // under g_mu
  g_aftermath_at = GetTickCount64();
  g_aftermath_secs = g_aftermath->seconds;
  ufc3_reveal::Show(*g_aftermath);
  g_aftermath.reset();
  REXLOG_INFO("[legend] aftermath card up: results menu held until it closes");
}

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

// The held call-out fades out (SELECT FIGHTER is up, or the walk ended / was cancelled).
inline void ReleaseCallout() { ufc3_reveal::CutShort(3.0f); }  // stays up >= 3 s in total so it can be read

// The direct jump (LEGEND-FIGHTS-DIRECT 12-06). The board's B goes to the scene id its owner names (titles_screen.h
// sub_829D80E8, flow request 3 = explicit jump), so a pick names exhibition SELECT FIGHTER there instead of MAIN_MENU.
// The flow sets the game mode from the target scene id on every change (sub_828EF838 <- sub_828EB930), so exhibition
// comes with it; RULE_SELECT's only output, the rule byte, is set here. SELECT FIGHTER's flow node gets MAIN_MENU as
// its parent while it is up (the game's back = the node's parent, sub_828F3058), so B there leaves the legend fight
// for the LEGEND FIGHTS board (OnPad arms the board's legend mode first, OnScene disarms) instead of an exhibition MATCH OPTIONS it never went through.
constexpr uint32_t kSelectScene = 0x7D274DC4, kMainMenuScene = 0xFAF0CA5B, kRuleSelectScene = 0xC45702A0;
inline uint32_t g_select_parent = 0;  // SELECT FIGHTER node's own parent while re-pointed (0 = not re-pointed)

inline void RestoreSelectParent(uint8_t* base) {
  if (!g_select_parent) return;
  const uint32_t nd = ufc3_menus::FlowNode(base, kSelectScene);
  if (!nd) return;  // flow table not there now: keep the value for the next try
  S32(base, nd + 4, g_select_parent);
  REXLOG_INFO("[legend] SELECT FIGHTER flow parent back to {:08X}", g_select_parent);
  g_select_parent = 0;
}

// Glove default per row (owner 12-07): GLOVES for UFC / PRIDE rows, bare only for VALE TUDO rows; R3 on SELECT FIGHTER still flips
// it. The exhibition setting is kept here and put back (and re-saved) at Disarm.
inline int g_saved_hands = -1;

inline void SetRowHands(const ufc3_director::Rule& r) {
  if (!ufc3_pack::Active()) return;
  if (g_saved_hands < 0) g_saved_hands = ufc3_bk::Hands();
  const int want = r.rules == "valetudo" ? ufc3_bk::kBare : ufc3_bk::kGloves;
  ufc3_bk::HandsRef().store(want, std::memory_order_relaxed);
  REXLOG_INFO("[legend] '{}': hands {} (exhibition setting {} kept)", r.name, want == ufc3_bk::kBare ? "bare" : "gloves",
              g_saved_hands == ufc3_bk::kBare ? "bare" : "gloves");
}

inline void RestoreHands() {
  const int saved = std::exchange(g_saved_hands, -1);
  if (saved < 0) return;
  ufc3_bk::HandsRef().store(saved, std::memory_order_relaxed);
  if (ufc3_bk::g_on_hands) ufc3_bk::g_on_hands(saved);  // an R3 flip during the legend fight saved the file: rewrite it
  REXLOG_INFO("[legend] hands back to the exhibition setting ({})", saved == ufc3_bk::kBare ? "bare" : "gloves");
}

inline bool g_ow_ours = false;  // OnSelectInit turned open weight on (Disarm turns it off again)

inline void Disarm(uint8_t* base, const char* why) {
  {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g.rule.empty()) return;
    REXLOG_INFO("[legend] '{}' done ({})", g.rule, why);
    g = Live{};
  }
  if (std::exchange(g_ow_ours, false)) ufc3_ow::g_menu_on = false;
  ufc3_ai::ClearProfiles();
  RestoreHands();
  ReleaseCallout();
  ufc3_reveal::ClearRibbon();
  RestoreSelectParent(base);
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

// hold = the card stays over the walk (main menu -> RULE_SELECT -> MATCH OPTIONS, redesign 12-06) until ReleaseCallout.
inline void ShowCallout(const ufc3_director::Rule& r, bool hold = false) {
  ufc3_reveal::Card c = ufc3_director::CalloutCard(r, false);
  c.footer = hold ? "LEGENDARY ENCOUNTER  -  PICK YOUR FIGHTER" : "LEGENDARY ENCOUNTERS";
  if (hold) c.seconds = 90.0f;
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

// A on a row: arm it, show the call-out, B out of the board: straight to SELECT FIGHTER / RULE_SELECT (DirectBack), or
// with ufc3_legend_direct=false back to the main menu and the walk (OnPad) on from there into exhibition.
inline void ScreenPick(int row, bool open_weight) {
  if (row < 0 || row >= int(g_screen_rules.size())) return;
  const std::string& test = REXCVAR_GET(ufc3_legend_pick_test);
  const std::string name = test.empty() ? g_screen_rules[row] : test;
  if (!Arm(name)) return;
  g_open_weight = open_weight;
  if (const ufc3_director::Rule* r = RuleOf(name)) {
    std::lock_guard<std::mutex> lk(g_mu);
    g.screen_pick = true;
    g.direct = REXCVAR_GET(ufc3_legend_direct);
    g.walk = g.direct ? kWalkOptions : kWalkMain;  // direct: SELECT FIGHTER's init stages as after MATCH OPTIONS
    g.picked_at = GetTickCount64();
    g.rights = r->rules == "pride" ? 1 : 0;
    g.callout_shown = true;
    ShowCallout(*r, true);
    SetRowHands(*r);
  }
  REXLOG_INFO("[legend] screen pick '{}' (open weight {})", name, open_weight ? "on" : "off");
  ufc3_menus::Queue({0x2000});  // B: the board's own way out (DirectBack: to SELECT FIGHTER; else the main menu)
}

// What RULE_SELECT and MATCH OPTIONS leave behind, which the jump skips (settings dumped at SELECT FIGHTER's init,
// walk vs jump, lfd-d2-*): the rule byte, the MATCH OPTIONS cursor keys (flow +0x74 + 3..7: ruleset, class, ...),
// both corners' AI level (corner +32), +0x32921 = 1, rounds +0x32924, round seconds +0x3292A (u16), +0x3292C 0xF8 and
// +0x3292D 0x80 under PRIDE. Values the player already set in an earlier exhibition stay; unset ones get the walk's.
inline void SeedMatchOptions(uint8_t* base, bool pride) {
  const uint32_t flow = L32(base, ufc3_menus::kFlowPtr);
  uint8_t* s = base + kSettings;
  s[0x32922] = pride ? 1 : 0;
  if (flow) {
    uint8_t* key = base + flow + 0x74 + ufc3_menus::kMoKeys;
    key[0] = pride ? 1 : 0;
    if (key[1] == 0xFF) key[1] = s[0x32923];
    for (int k = 2; k < 5; ++k)
      if (key[k] == 0xFF) key[k] = 0;
  }
  for (uint32_t c = 0; c < 2; ++c) {
    const int32_t ai = int32_t(L32(base, kSettings + c * kCorner + 32));
    if (ai < kAiBase || ai > kAiBase + 20) S32(base, kSettings + c * kCorner + 32, 39);
  }
  s[0x32921] = 1;
  if (!s[0x32924]) s[0x32924] = 3;
  if (!s[0x3292A] && !s[0x3292B]) s[0x3292A] = 0x01, s[0x3292B] = 0x2C;  // 300 s
  if (!s[0x3292C]) s[0x3292C] = 0xF8;
  s[0x3292D] = pride ? uint8_t(s[0x3292D] | 0x80) : uint8_t(s[0x3292D] & 0x7F);
}

// The board's B after a pick (titles_screen.h): SELECT FIGHTER's scene id, or 0 = the main menu and the walk.
inline uint32_t DirectBack(uint8_t* base) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g.rule.empty() || !g.direct || g.walk != kWalkOptions) return 0;
  const ufc3_director::Rule* r = ufc3_director::FindRule(g.rule);
  const uint32_t nd = ufc3_menus::FlowNode(base, kSelectScene);
  if (!r || !nd) {
    REXLOG_WARN("[legend] '{}': no SELECT FIGHTER flow node: the walk instead", g.rule);
    g.direct = false;
    g.walk = kWalkMain;
    return 0;
  }
  // PRIDE rows take the same SELECT FIGHTER path; titles_screen.h calls the guest SetPRIDE with g_legend_pride.
  ufc3_tscreen::g_legend_pride = r->rules == "pride" ? 1 : 0;
  SeedMatchOptions(base, r->rules == "pride");
  if (!g_select_parent) g_select_parent = L32(base, nd + 4);
  S32(base, nd + 4, ufc3_tscreen::kSceneLdbBoard);  // owner 12-07: B on SELECT FIGHTER = back to the legend board
  REXLOG_INFO("[legend] '{}': board -> SELECT FIGHTER directly ({} rules; its back parent {:08X} -> main menu)", g.rule,
              r->rules == "pride" ? "PRIDE" : "UFC", g_select_parent);
  return kSelectScene;
}

inline const bool kScreenHooks = (ufc3_tscreen::g_legend_rows = &ScreenRows, ufc3_tscreen::g_legend_pick = &ScreenPick,
                                  ufc3_tscreen::g_legend_back = &DirectBack, true);

// ---- venue screen: the row's venue ------------------------------------------------------------------------------

inline void (*g_prev_before_confirm)(PPCContext&, uint8_t*) = nullptr;

// A board pick never asks for an arena (owner 12-06: "it still asked me to select an arena"): once the row's venue is
// held, A for the player (0.7 s after the screen came up, again every 3 s while it stays, 3 at most). The PRIDE list has
// one entry, so Fedor's screen only looked skipped; the UFC one lists every arena.
inline void AutoConfirmVenue(const std::string& name) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (!g.venue_auto || g.rule != name) return;
  const uint64_t now = GetTickCount64();
  if (!g.venue_at) g.venue_at = now;
  if (g.venue_presses >= 3 || now - g.venue_at < 700 + uint64_t(g.venue_presses) * 3000) return;
  {
    std::lock_guard<std::mutex> q(ufc3_menus::g_q_mutex);
    if (!ufc3_menus::g_queue.empty()) return;
  }
  ++g.venue_presses;
  ufc3_menus::Queue({0x1000});
  REXLOG_INFO("[legend] '{}': venue screen confirmed for the player (A {})", name, g.venue_presses);
}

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
      AutoConfirmVenue(r->name);
      return;
    }
  }
}

// ---- match start ------------------------------------------------------------------------------------------------

inline void (*g_prev_match_start)(uint8_t*) = nullptr;

// The +32 code is not one scale (sub_82BBDB00, LEGEND-HARDER 12-06): 20-29 = career, CPU level (code - 20) / 2 (odd =
// the upper step, brain+13668 75, even 35); 34-38 and 39-43 = exhibition, level code - 34 / code - 39 (13668 50);
// 0-9 / 10-19 the same in fives; -1 = the menu's level. So the old max(stock, 29) kept an exhibition 39 = BEGINNER
// (every legend fought at level 0: no takedowns, no clinch hunting). The same code on the career scale, -1 = unknown.
inline int CareerCode(int code) {
  auto step = [](int lv, bool hi) { return kAiBase + 2 * lv + (hi ? 1 : 0); };
  if (code >= 0 && code <= 9) return step(code % 5, code >= 5);
  if (code >= 10 && code <= 19) return step((code - 10) % 5, code >= 15);
  if (code >= kAiBase && code <= kAiTop) return code;
  if (code >= 34 && code <= 38) return step(code - 34, false);
  if (code >= 39 && code <= 43) return step(code - 39, false);
  return -1;
}

// Rule "ai" -> the legend corner's +32 code (career scale), 0 = leave it. "max" / "champ..." = the top (29 = level 4).
inline int ExhibitionAi(const std::string& ai, int stock) {
  if (ai == "max" || ai.rfind("champ", 0) == 0) return kAiTop;
  const int s = CareerCode(stock);
  if (ai.rfind("stock", 0) == 0) {
    int d = ai.size() > 5 ? std::atoi(ai.c_str() + 5) : 0;
    return s < 0 ? 0 : std::clamp(s + d, kAiBase, kAiTop);
  }
  int raw = std::atoi(ai.c_str());
  return raw > 0 ? std::clamp(raw, kAiBase, kAiTop) : 0;
}

inline void StageRules(const ufc3_director::Rule& r, bool pride) {
  std::vector<std::pair<std::string, std::string>> set;
  std::string what;
  if (!r.rules.empty() || r.rounds > 0 || r.round_minutes > 0) {  // the row's own (career_director.h's form)
    // No rules= on the row: the screen's ruleset (LEGEND-ROW-RULES-LEAK: a leftover vale tudo / the player's preset stayed on)
    set = {{"ufc3_rules", !r.rules.empty() ? r.rules : pride ? "pride" : "ufc"},
           {"ufc3_rule_ground_strikes", "-1"}, {"ufc3_rule_elbows", "-1"}};
    if (r.rounds > 0 || r.round_minutes > 0) {
      set.emplace_back("ufc3_rule_round_format", "custom");
      set.emplace_back("ufc3_rule_rounds", std::to_string(r.rounds > 0 ? r.rounds : -1));
      set.emplace_back("ufc3_rule_round_minutes", std::to_string(r.round_minutes > 0 ? r.round_minutes : -1));
      set.emplace_back("ufc3_rule_first_round_minutes", "-1");
    }
    what = "row rules";
  } else if (pride) {  // PRIDE title format, no belt
    set = {{"ufc3_rules", "pride"}, {"ufc3_rule_ground_strikes", "-1"}, {"ufc3_rule_elbows", "-1"},
           {"ufc3_rule_round_format", "custom"}, {"ufc3_rule_rounds", "3"}, {"ufc3_rule_first_round_minutes", "10"},
           {"ufc3_rule_round_minutes", "5"}};
    what = "PRIDE 10-5-5";
  } else {  // UFC championship length, no belt
    set = {{"ufc3_rules", "ufc"}, {"ufc3_rule_ground_strikes", "-1"}, {"ufc3_rule_elbows", "-1"},
           {"ufc3_rule_round_format", "custom"}, {"ufc3_rule_rounds", "5"}, {"ufc3_rule_first_round_minutes", "-1"},
           {"ufc3_rule_round_minutes", "5"}};
    what = "UFC 5x5";
  }
  ufc3_rules::PushFightRules(set, "legend fight '" + r.name + "' (" + what + ")");
}

inline void OnMatchStart(uint8_t* base) {
  if (g_prev_match_start) g_prev_match_start(base);
  ArmFromCvar();
  if (!Armed().empty()) ufc3_reveal::ClearRibbon();  // the SELECT FIGHTER strip must not outlive the walk (owner 12-06: stayed up in the fight)
  if (ufc3_titles::GameMode(base) != ufc3_titles::kModeExhibition) return;
  const std::string name = Armed();
  const ufc3_director::Rule* r = RuleOf(name);
  if (!r) {
    ufc3_ai::ClearProfiles();  // a plain exhibition after a legend fight: no boss left behind
    return;
  }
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
  // Boss profile for his corner (ai_sliders.h kProfileBoss: sharper reactions, full defence, no menu slider weakens
  // him; no stat or rate cheats beyond the row's boost). Cleared at the next match start without a legend and at disarm.
  // HARD (ufc3_legend_hard, GAMEPLAY SETTINGS row LEGENDARY ENCOUNTERS) = profile 2 (ai_sliders.h BossValue).
  const bool hard = REXCVAR_GET(ufc3_legend_hard);
  ufc3_ai::ClearProfiles();
  ufc3_ai::SetProfile(c, hard ? ufc3_ai::kProfileBossHard : ufc3_ai::kProfileBoss);
  REXLOG_INFO("[legend] '{}': fighter {} in corner {} (player corner {} pad {}), AI level {} -> {} (rule ai '{}'{}), "
              "boss AI profile {} ({})",
              name, r->fighter, c, 1 - c, int32_t(L32(base, kSettings + uint32_t(1 - c) * kCorner + 4)), stock,
              want ? want : stock, r->ai, want ? "" : ": stock code not on a known scale, left",
              hard ? ufc3_ai::kProfileBossHard : ufc3_ai::kProfileBoss, hard ? "HARD" : "NORMAL");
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
  lower.kicker = "LEGENDARY ENCOUNTER";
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
    if (g_aftermath && ph >= 400 && ph < 500) ShowAftermath();  // the results menu (the replay and announcement are over)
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
  card.title = r->title.empty() ? "LEGENDARY ENCOUNTER" : r->title;
  card.tagline = r->tagline;
  card.portrait = r->fighter;
  card.seconds = won ? 5.5f : 4.5f;  // was 7.5 / 6.5 (owner 12-06: "stays a little too long"); A/B skips after 2 s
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
// legend (blocks select +224 + b*1612: +16 picked id or -1, +20 cursor, +24 state 2 -> 3 = READY; lf-flow-3). UFC rows
// put the legend in red instead (12-06, OnSelectInit). OPEN WEIGHT (screen toggle / row open_weight) = open_weight.h's
// switch for this SELECT FIGHTER.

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
  if (ufc3_titles::GameMode(base) != ufc3_titles::kModeExhibition) {
    if (g.direct && !after)
      REXLOG_WARN("[legend] '{}': SELECT FIGHTER after the jump in game mode {}, not exhibition: not staged", g.rule,
                  ufc3_titles::GameMode(base));
    return;
  }
  const ufc3_director::Rule* r = ufc3_director::FindRule(g.rule);
  if (!r) return;
  if (after) {
    g.walk = kWalkSelect;
    g.screen_pick = false;  // the direct jump never passes the main menu that ends it
    ReleaseCallout();
    ufc3_reveal::Card strip;  // over SELECT FIGHTER until it closes (Walk / Disarm clear it)
    strip.layout = ufc3_reveal::kRibbon;
    strip.style = ufc3_reveal::kLegend;
    strip.kicker = "LEGENDARY ENCOUNTER";
    strip.title = VenueText(*r) == "-" ? "YOUR VENUE" : VenueText(*r);
    const bool ow = g_open_weight || r->open_weight;
    strip.tagline = RulesText(*r) + "  -  NON-TITLE" + (ow ? "  -  OPEN WEIGHT: LB / RB" : "");
    strip.seconds = 0;
    ufc3_reveal::Show(strip);
    g.select_m = m;
    g.lock_logged = -1;
    g.auto_a = 0;
    g.auto_at = GetTickCount64();
    g.venue_auto = true;
    g.venue_at = 0;
    g.venue_presses = 0;
    REXLOG_INFO("[legend] '{}': SELECT FIGHTER class {}, red cursor on {}, blue cursor on {} (wanted {} in {}){}", g.rule,
                int(ufc3_quick::L16(base, m + 3484)), CursorId(base, m, 0), CursorId(base, m, 1), r->fighter,
                g.block ? "blue" : "red", ufc3_ow::On(base, m) ? ", open weight on" : "");
    return;
  }
  ufc3_unlock::g_force_id = r->fighter;
  if (g.direct) SeedMatchOptions(base, r->rules == "pride");  // as DirectBack (in case the jump reset any of it)
  const bool pride = base[kSettings + 0x32922] == 1;
  int cls = r->classes.empty() ? -1 : r->classes[0];
  if (pride && (cls == 1 || cls == 5 || cls == 6)) cls = -1;  // no such PRIDE class (quick_fight.h: froze the screen)
  if (cls < 0) {  // owner 12-07: Sakuraba (LHW in UFC, no PRIDE LHW) loaded another fighter: use his own class on this page
    const int rc = ufc3_titles::RecordClass(base, r->fighter, pride ? ufc3_titles::kPride : ufc3_titles::kUfc);
    if (rc >= 0 && !(pride && (rc == 1 || rc == 5 || rc == 6))) {
      cls = rc;
      REXLOG_INFO("[legend] '{}': the legend's own class {} on the {} page", g.rule, rc, pride ? "PRIDE" : "UFC");
    }
  }
  if (cls >= 0) base[kSettings + 0x32923] = uint8_t(cls);
  if (pride) {  // the jump skips MATCH OPTIONS: a class left by a UFC exhibition (LHW/FW/BW) must not reach a PRIDE select
    uint8_t& c = base[kSettings + 0x32923];
    if (c == 1 || c == 5 || c == 6) c = 0;  // HW (PRIDE classes: 0/2/3/4)
  }
  // The legend's corner (owner 12-06 ~20:50: every row the way Fedor's PRIDE row plays). PRIDE swaps the select blocks on
  // screen (open_weight.h SideSlot: block 1 drawn left), so blue = the legend shows on the left, picked after the
  // player. UFC draws block 0 left: the legend goes red (CPU) and pad 0 plays blue (quick_fight.h's pad 1 setup), and
  // Walk picks him at once, so the player only picks his own fighter on the right.
  const int lb = pride ? 1 : 0, pb = 1 - lb;
  g.block = lb;
  ufc3_ow::g_legend_block = lb;
  S32(base, kSettings + uint32_t(lb) * kCorner, uint32_t(r->fighter) * 100);
  S32(base, kSettings + uint32_t(pb) * kCorner + 4, 0);           // the player: pad 0
  S32(base, kSettings + uint32_t(lb) * kCorner + 4, 0xFFFFFFFF);  // the legend: CPU
  // OPEN WEIGHT (screen toggle or row open_weight): open_weight.h's switch, so each side flips its class with LB / RB
  // from the legend's class (each fighter keeps his own class in the fight). Off again at Disarm.
  const bool ow = g_open_weight || r->open_weight;
  if (ow && !ufc3_ow::g_menu_on.exchange(true)) g_ow_ours = true;
  REXLOG_INFO("[legend] '{}': select init: class {} ({}), {} = {} (CPU), {} = pad 0{}", g.rule,
              int(base[kSettings + 0x32923]), cls >= 0 ? "the legend's" : "the player's", lb ? "blue" : "red",
              r->fighter, pb ? "blue" : "red", ow ? "; OPEN WEIGHT on (LB / RB flip the class)" : "");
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
        ufc3_ow::g_legend_block = -1;
        ufc3_reveal::ClearRibbon();
        RestoreSelectParent(base);  // its B has been resolved by now (to the main menu)
      }
      return;
    }
    const uint32_t m = g.select_m;
    if (!m || !ufc3_quick::Readable(base, m + 224 + 1612, 32)) return;
    const uint32_t st0 = L32(base, m + 224 + 24), st1 = L32(base, m + 224 + 1612 + 24);
    // The pad drives the PLAYER's block first (pad 0 = the other record) and the legend's after his READY: the legend is
    // up (cursor held, A pressed for the player) only when the player is READY and the legend is not. Until then the
    // player moves his own cursor freely (owner 12-07: with the legend red the old test locked the player's d-pad
    // and the injected A readied his own default fighter instead).
    const int lb = g.block;
    const uint32_t stp = lb == 0 ? st1 : st0, stl = lb == 0 ? st0 : st1;
    const int lock = stp == 3 && stl != 3;
    const int on = CursorId(base, m, lb);
    if (lock != g.lock_logged) {
      g.lock_logged = lock;
      REXLOG_INFO("[legend] '{}': red {} / blue {} ({} cursor on {}): {} {}", g.rule, st0 == 3 ? "READY" : "browsing",
                  st1 == 3 ? "READY" : "browsing", lb ? "blue" : "red", on, lb ? "blue" : "red",
                  lock ? "locked" : "not locked");
    }
    if (lock) {
      base[state + 5] &= 0xF0;              // d-pad
      std::memset(base + state + 8, 0, 8);  // sticks
      // Picked for the player, once per visit (a B back to him after that is the player's: he presses A himself or B
      // again to leave). 0.8 s after the screen / his own READY so the screen takes it.
      const ufc3_director::Rule* r = ufc3_director::FindRule(g.rule);
      if (g.auto_a == 0 && r && on == r->fighter && now - g.auto_at > 800) {
        std::lock_guard<std::mutex> q(ufc3_menus::g_q_mutex);
        if (ufc3_menus::g_queue.empty()) {
          g.auto_a = 1;
          ufc3_menus::g_queue.push_back(0x1000);
          REXLOG_INFO("[legend] '{}': A on the legend for the player ({} block)", g.rule, lb ? "blue" : "red");
        }
      }
    } else {
      g.auto_at = now;
    }
    return;
  }
  if (g.direct) return;  // no presses: the board's B jumps (DirectBack); a main menu instead turns the walk on (OnScene)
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
    ufc3_ow::g_legend_block = -1;
    ReleaseCallout();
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
    if (g_aftermath && g.committed) ShowAftermath();
  }
  bool fought;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    fought = g.fought;
  }
  bool keep = false;
  bool to_board;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    to_board = g.to_board_at && vt != ufc3_menus::kSelectFighterVt;
  }
  if (to_board) {
    Disarm(base, "B back to the board");
    return;
  }
  if (vt == ufc3_menus::kMainMenuVt) {
    std::lock_guard<std::mutex> lk(g_mu);
    keep = std::exchange(g.screen_pick, false) && !g.fought;
    if (keep) REXLOG_INFO("[legend] '{}': main menu after the screen pick, still armed", g.rule);
    if (keep && g.walk != kWalkMain) {  // the jump did not happen: the walk from here, behind the held call-out
      const ufc3_director::Rule* r = ufc3_director::FindRule(g.rule);
      g.direct = false;
      g.walk = kWalkMain;
      g.ups = -1;
      g.tries = 0;
      g.rights = r && r->rules == "pride" ? 1 : 0;
      RestoreSelectParent(base);
      REXLOG_WARN("[legend] '{}': main menu instead of the direct jump: walking to SELECT FIGHTER", g.rule);
    }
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
// The aftermath card over the results menu: the player's pad is dropped until the card has closed (its fade included),
// so SELECT FIGHTER / REMATCH / EXIT only take input once it is gone. A or B after 2 s ends the card early (that press
// is dropped too). Safety: the hold ends 3 s after the card's own time even if the overlay never drew it.
inline bool AftermathHold(uint8_t* base, uint32_t state) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (!g_aftermath_at) return false;
  const uint64_t up = GetTickCount64() - g_aftermath_at;
  if (!ufc3_reveal::CardUp() || up > uint64_t(g_aftermath_secs * 1000.0f) + 3000) {
    g_aftermath_at = 0;
    REXLOG_INFO("[legend] aftermath card closed after {} ms: results menu live", up);
    return false;
  }
  const uint16_t b = uint16_t(base[state + 4] << 8 | base[state + 5]);
  static uint16_t last_b = 0;
  if ((b & 0x3000) && !(last_b & 0x3000) && up >= 2000) {
    ufc3_reveal::CutShort();
    REXLOG_INFO("[legend] aftermath card skipped by the player after {} ms", up);
  }
  last_b = b;
  std::memset(base + state + 4, 0, 12);  // buttons, triggers, sticks
  return true;
}

inline void HoldPlayer(uint8_t* base, uint32_t state) {
  if (AftermathHold(base, state)) return;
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

// B on SELECT FIGHTER with red still browsing leaves to the board (DirectBack's parent): the board's controller reads
// the titles-mode flag in its ctor, so the legend mode is armed on the press, before the scene changes. Undone when the
// scene stays (8 s: the board loads slowly); OnScene disarms the pick once the board is up.
inline void BackToBoard(uint8_t* base, uint32_t user_state, uint32_t vt) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g.rule.empty() || !g.direct || g.fought || g.walk != kWalkSelect) return;
  if (g.to_board_at) {
    if (vt == ufc3_menus::kSelectFighterVt && GetTickCount64() - g.to_board_at > 8000) {
      g.to_board_at = 0;
      ufc3_tscreen::g_on = false;
      REXLOG_INFO("[legend] '{}': B stayed on SELECT FIGHTER: board mode off again", g.rule);
    }
    return;
  }
  if (vt != ufc3_menus::kSelectFighterVt) return;
  const uint16_t b = uint16_t(base[user_state + 4] << 8 | base[user_state + 5]);
  static uint16_t last_b = 0;
  const bool edge = (b & 0x2000) && !(last_b & 0x2000);
  last_b = b;
  const uint32_t m = g.select_m;
  if (!edge || !m || !ufc3_quick::Readable(base, m + 224, 32) || L32(base, m + 224 + 24) == 3) return;
  g.to_board_at = GetTickCount64();
  ufc3_tscreen::LegendRouteBefore(base);
  REXLOG_INFO("[legend] '{}': B on SELECT FIGHTER: back to the LEGEND FIGHTS board", g.rule);
}

inline void OnPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (user == 0) HoldPlayer(base, state);
  if (user == 0) {
    const uint32_t f = L32(base, ufc3_menus::kFlowPtr), c = f >= 0x10000 ? L32(base, f + 16) : 0;
    BackToBoard(base, state, c >= 0x10000 ? L32(base, c) : 0);
  }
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
