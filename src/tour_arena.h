// ufc3 - Tournament Mode: one ARENA and one REFEREE for the whole bracket (QUEUE TOURNAMENT-ARENA-REF-PICK, owner
// 12-05 option A; FINDINGS-tournament-arena-ref.md).
//
// Stock: every played bout's setup sub_82321CD8 (called by the bout start sub_8294FE20 right after the rule-block
// setup sub_8231FFB0) asks the tournament's per-round table for a stage (UFC: one of two stock arenas per round tier,
// rolled when the tournament is made; PRIDE: stage 20) and calls SetStage; the referee field (settings +0xA1D0) is
// 9999 * 100 = "Any", resolved at fight load (UFC 500-506, PRIDE 507).
//
// Here, only inside that bout setup:
// - ARENA picked: venues.h asks g_stage_retarget before SetStage (the stage becomes the pick's: a stock stage or an
//   extra venue's base) and g_stage_pick after (the extra venue becomes the active one). The explicit pick wins over
//   tour_ow.h's PRIDE OPEN WEIGHT default (PRIDE GP venue 56 / 57), which still applies when ARENA = RANDOM.
//   PRIDE tournaments take PRIDE venues (venues.txt 'pride') and stage 20 only, UFC tournaments the other ones.
// - ARENA RANDOM: the stock per-round arena; a venue left active from an earlier fight is dropped.
// - REFEREE picked (UFC tournaments): settings +0xA1D0 = id * 100 after the setup (502 only with his pack files).
//   REFEREE RANDOM at an era venue with a default_ref (venues.txt): that referee, as on the exhibition screen.
//   PRIDE tournaments keep the PRIDE referee.
// - RULES VALE TUDO (TOUR-VALETUDO-RULES, owner 12-06): every played bout (UFC or PRIDE: the arena / ring / referee
//   stay) gets the Legend Fights UFC 1993 rows' rule set (legend_fights.h StageRules: ufc3_rules=valetudo, one 30-minute
//   round, custom format), pushed with rules.h PushFightRules in this bout setup (read at fight load, after it) and
//   popped at the bracket screen after the bout (tour_ow.h g_on_bracket) and on the main menu (game_menus.h), so
//   exhibition / career afterwards are the player's again. STANDARD = stock rules, pushed the same way so the player's
//   saved exhibition preset (ufc3_rules in game_settings.txt) stays out of the bracket (TOUR-RULES-LEAK, owner 12-06).
// The picks: the TOURNAMENT OPTIONS rows ARENA / REFEREE / RULES (below), or --ufc3_tour_arena / --ufc3_tour_ref /
// --ufc3_tour_rules (the rows start on the cvars' pick; once SetStatus has read the rows, they win).

#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "referee_mod.h"   // ufc3_ref::Active, kId (502)
#include "rules.h"         // ufc3_rules::PushFightRules / PopFightRules
#include "titles_screen.h" // ufc3_tscreen: script list calls, GuestW; ufc3_titles::g_text_override
#include "tour_ow.h"       // its StagePick is chained (include order = hook order)
#include "venues.h"

REXCVAR_DEFINE_STRING(ufc3_tour_arena, "", "ufc3",
                      "Tournament Mode arena for every bout: empty / random = stock, stage:<n> = stock arena n "
                      "(0-19 UFC, 20 PRIDE ring), venue:<id> = venues.txt venue");
REXCVAR_DEFINE_INT32(ufc3_tour_ref, 0, "ufc3",
                     "Tournament Mode referee for every UFC bout: 0 = random (era venue: its default_ref), 500-506 "
                     "or 502 (with his pack files)");
REXCVAR_DEFINE_STRING(ufc3_tour_rules, "", "ufc3",
                      "Tournament Mode rules for every bout: empty / standard = stock, valetudo = vale tudo, one "
                      "30-minute round");

REX_EXTERN(__imp__sub_82321CD8);  // tournament: played bout setup (stage + rule block)

namespace ufc3_tour_arena {

using ufc3_venues::Venues;

struct Arena {
  int stage = -1;   // -1 = RANDOM (stock per-round arenas)
  int venue = -1;   // index into Venues(), -1 = a stock stage
};
inline Arena g_arena;
inline int g_ref = 0;            // 0 = RANDOM
inline bool g_vale_tudo = false; // RULES: false = STANDARD
inline bool g_pushed = false;    // the vale tudo rules are pushed for a bout (ours to pop)
inline bool g_from_cvars = false;
inline bool g_in_setup = false;

inline bool PrideTour(uint8_t* base) {
  uint32_t tour = ufc3_venues::Load32(base, ufc3_tour_ow::kTourPtr);
  return tour && ufc3_venues::Load32(base, tour + 20) == 1;
}
inline std::string Name(const Arena& a) {
  if (a.venue >= 0) return Venues()[a.venue].name;
  return a.stage < 0 ? "RANDOM" : "stock stage " + std::to_string(a.stage);
}
// Does the arena fit the tournament's rule set? (PRIDE: PRIDE venues and the PRIDE ring; UFC: the rest.)
inline bool Fits(const Arena& a, bool pride) {
  if (a.stage < 0) return true;
  if (a.venue >= 0) return Venues()[a.venue].pride == pride;
  return pride ? a.stage == 20 : (a.stage >= 0 && a.stage < 20) || a.stage == 30;
}
inline void FromCvars() {
  if (g_from_cvars) return;
  g_from_cvars = true;
  const std::string s = REXCVAR_GET(ufc3_tour_arena);
  if (s.rfind("stage:", 0) == 0) {
    g_arena = {std::atoi(s.c_str() + 6), -1};
  } else if (s.rfind("venue:", 0) == 0) {
    const int vi = ufc3_venues::VenueIndex(std::atoi(s.c_str() + 6));
    if (vi >= 0) g_arena = {Venues()[vi].base, vi};
    else REXLOG_WARN("[tourarena] {}: no such venue in venues.txt, arena RANDOM", s);
  } else if (!s.empty() && s != "random") {
    REXLOG_WARN("[tourarena] ufc3_tour_arena '{}' not understood, arena RANDOM", s);
  }
  g_ref = REXCVAR_GET(ufc3_tour_ref);
  const std::string r = REXCVAR_GET(ufc3_tour_rules);
  g_vale_tudo = ufc3_rules::IsValeTudo(r);
  if (!g_vale_tudo && !r.empty() && r != "standard")
    REXLOG_WARN("[tourarena] ufc3_tour_rules '{}' not understood, rules STANDARD", r);
  if (g_arena.stage >= 0 || g_ref || g_vale_tudo)
    REXLOG_INFO("[tourarena] picks: arena {} referee {} rules {}", Name(g_arena), g_ref,
                g_vale_tudo ? "VALE TUDO" : "STANDARD");
}

// Every played bout gets its rules pushed in the bout setup and popped at the bracket after it: STANDARD = the stock
// set (rules.h StockFightRules: the tournament's own UFC / PRIDE rules, never the player's saved exhibition preset,
// TOUR-RULES-LEAK), VALE TUDO = the Legend Fights UFC 1993 rows' set (legend_fights.h StageRules for rules = valetudo,
// rounds = 1, round_minutes = 30) on top of it.
inline void BoutRules(uint8_t* base) {
  const std::string tour = PrideTour(base) ? "PRIDE" : "UFC";
  if (ufc3_vt_gp::Active()) {
    ufc3_rules::PushFightRules(ufc3_rules::StockFightRules({
        {"ufc3_rules","valetudo"}, {"ufc3_rule_round_format","custom"}, {"ufc3_rule_rounds","1"},
        {"ufc3_rule_round_minutes","30"}, {"ufc3_rule_first_round_minutes","30"}}), "Vale Tudo Grand Prix");
  } else if (!g_vale_tudo) {
    ufc3_rules::PushFightRules(ufc3_rules::StockFightRules(), "tournament bout (STANDARD, " + tour + " tournament)");
  } else {
    ufc3_rules::PushFightRules(ufc3_rules::StockFightRules({{"ufc3_rules", "valetudo"},
                                                            {"ufc3_rule_round_format", "custom"},
                                                            {"ufc3_rule_rounds", "1"},
                                                            {"ufc3_rule_round_minutes", "30"}}),
                               "tournament bout (VALE TUDO 1 x 30, " + tour + " tournament)");
  }
  g_pushed = true;
}
inline void OnBracket(uint8_t* base) {
  if (std::exchange(g_pushed, false)) ufc3_rules::PopFightRules(base, "tournament bracket after the bout");
}
inline const bool kBracketHook = (ufc3_tour_ow::g_on_bracket = &OnBracket, true);

// SetStage inside the bout setup: the picked arena's stage.
inline int Retarget(uint8_t* base, int stage) {
  if (g_in_setup && ufc3_vt_gp::Active()) return 20;
  if (!g_in_setup || g_arena.stage < 0) return -1;
  if (!Fits(g_arena, PrideTour(base))) {
    static bool told = false;
    if (!told) REXLOG_WARN("[tourarena] {} does not fit a {} tournament: stock arena", Name(g_arena),
                           PrideTour(base) ? "PRIDE" : "UFC");
    told = true;
    return -1;
  }
  if (stage != g_arena.stage) REXLOG_INFO("[tourarena] bout: SetStage({}) -> {} ({})", stage, g_arena.stage, Name(g_arena));
  return g_arena.stage;
}
inline int (*g_prev_pick)(uint8_t* base, int stage) = nullptr;
inline int StagePick(uint8_t* base, int stage) {
  if (!g_in_setup) return g_prev_pick ? g_prev_pick(base, stage) : -1;
  int vi = -1;
  if (ufc3_vt_gp::Active()) vi = ufc3_tour_ow::VtStage(stage);
  else if (g_arena.stage >= 0 && Fits(g_arena, PrideTour(base))) vi = g_arena.venue;   // explicit pick (stock = -1)
  else if (g_prev_pick) vi = g_prev_pick(base, stage);                           // RANDOM: open weight's default
  if (vi < 0 && ufc3_venues::g_active >= 0) {   // no venue for this bout: drop one left from an earlier fight
    ufc3_venues::g_active = -1;
    ufc3_venues::g_career_active = false;
  }
  return vi;
}
inline const bool kHooks = (g_prev_pick = ufc3_venues::g_stage_pick, ufc3_venues::g_stage_pick = &StagePick,
                            ufc3_venues::g_stage_retarget = &Retarget, true);

// After the bout setup: the referee field.
inline void Referee(uint8_t* base) {
  using ufc3_venues::kSettings;
  if (ufc3_vt_gp::Active()) {
    // The exhibition venue-confirm hook doesn't run in a tournament.
    const int vi = ufc3_venues::g_active;
    int ref = 507;
    if (vi >= 0 && vi == ufc3_tour_ow::VtStage(20)) {
      const int chosen = Venues()[vi].default_ref;
      if (chosen >= 500 && chosen <= 507) ref = chosen;
      if (ref == ufc3_ref::kId && !ufc3_ref::Active()) ref = 500;
    }
    ufc3_venues::Store32(base, kSettings + 0xA1D0, uint32_t(ref) * 100);
    REXLOG_INFO("[vt-gp] venue request {} index {} ref {} hands {} 1x30", ufc3_vt_gp::Venue(), vi, ref, ufc3_bk::Hands());
    return;
  }
  if (PrideTour(base)) return;   // PRIDE referee stays
  const uint32_t old = ufc3_venues::Load32(base, kSettings + 0xA1D0);
  int ref = g_ref;
  const char* why = "picked";
  if (ref == ufc3_ref::kId && !ufc3_ref::Active()) {
    REXLOG_INFO("[tourarena] referee {} not available (no referee 502 files): random", ref);
    ref = 0;
  }
  if (ref && (ref < 500 || ref > 506)) {
    REXLOG_WARN("[tourarena] referee {} is not a UFC referee: random", ref);
    ref = 0;
  }
  if (!ref && ufc3_venues::g_active >= 0) {
    const auto& v = Venues()[ufc3_venues::g_active];
    if (v.default_ref && !v.pride && (v.default_ref != ufc3_ref::kId || ufc3_ref::Active())) {
      ref = v.default_ref;
      why = "venue default";
    }
  }
  if (!ref) return;
  ufc3_venues::Store32(base, kSettings + 0xA1D0, uint32_t(ref) * 100);
  REXLOG_INFO("[tourarena] bout: referee {} ({}; field was {})", ref, why, old / 100);
}

// ---- the TOURNAMENT OPTIONS rows (tools/menus/tour_rows.py + tour_layout.py) ----
// Rows id 11 ARENA / 12 REFEREE / 13 RULES carry one stt value each (RANDOM / RANDOM / STANDARD; RULES gets VALE TUDO,
// both rule sets). Their init (after the stock one, which gives them
// value 0) appends the arenas / referees to the scene's runtime TOU_ARENA_LIST / TOU_REF_LIST as tour_ow.h's
// AddOpenWeight appends OPEN WEIGHT (cells from the stt RANDOM item, text in cells 0-1) and raises the row's count; the
// row then starts on the current pick (an earlier visit, or the cvars). SetStatus reads both rows (control = row id,
// sub_82921030) into g_arena / g_ref. PRIDE tournaments: RANDOM + the PRIDE ring + PRIDE venues, and one referee value
// (the PRIDE referee). Help lines: keys TARm0001 / TARm0002 through the text hook.
// Stock arenas = the exhibition venue screen's UFC list (0x82107C54) with its exhibition.ytx names.
struct StockStage { int stage; const char* name; };
inline constexpr StockStage kStockUfc[] = {{3, "MANDALAY BAY EVENTS CENTER"}, {7, "MGM GRAND"}, {0, "MADISON SQUARE GARDEN"},
                                           {6, "BELL CENTRE"}, {5, "O2 ARENA"}, {2, "PEARL AT THE PALMS"},
                                           {1, "RED ROCK CASINO RESORT & SPA"}, {30, "UFC GYM"}};
struct RefName { int id; const char* name; };
inline constexpr RefName kRefs[] = {{500, "MARIO YAMASAKI"}, {501, "HERB DEAN"},       {502, "BIG JOHN McCARTHY"},
                                    {503, "YVES LAVIGNE"},   {504, "DAN MIRAGLIOTTA"}, {505, "JOSH ROSENTHAL"},
                                    {506, "KEVIN MULHALL"}};
constexpr uint32_t kArenaRow = 11, kRefRow = 12, kRulesRow = 13;
constexpr uint32_t kContName = 0x8332B900;   // [ ] -> "TOU_OPT" (SetStatus's container name)

struct Value { std::string text; Arena arena; int ref = 0; bool vale_tudo = false; };
inline std::vector<Value> g_arena_values, g_ref_values;   // row value index -> pick (index 0 = RANDOM)
inline const std::vector<Value> g_rules_values{{"STANDARD", {}, 0, false}, {"VALE TUDO", {}, 0, true}};
inline uint32_t g_arena_ctl = 0, g_ref_ctl = 0, g_rules_ctl = 0;

inline std::vector<Value> ArenaValues(bool pride) {
  if (ufc3_vt_gp::Active()) {
    std::vector<Value> choices;
    const auto& venues = Venues();
    for (int id : {77, 78, 79, 80, 75, 76}) {
      int i = ufc3_venues::VenueIndex(id);
      if (i < 0 || i >= int(venues.size())) continue;
      const auto& v = venues[i];
      if (v.pride && v.arena && v.base == 20 && (id == 77 || ufc3_vt::ExtraRing(i)))
        choices.push_back({v.name, {20, i}, 0});
    }
    if (choices.empty()) choices.push_back({"UNAVAILABLE", {}, 0});
    return choices;
  }
  std::vector<Value> v{{"RANDOM", {}, 0}};
  if (pride) v.push_back({"SAITAMA SUPER ARENA", {20, -1}, 0});
  else
    for (const auto& s : kStockUfc) v.push_back({s.name, {s.stage, -1}, 0});
  const auto& vs = Venues();
  for (int i = 0; i < int(vs.size()); ++i)
    if (vs[i].pride == pride && !(vs[i].id >= 75 && vs[i].id <= 80)) v.push_back({vs[i].name, {vs[i].base, i}, 0});
  return v;
}
inline const std::vector<Value>& RulesValues() {
  static const std::vector<Value> bare{{"BARE KNUCKLE", {}, 0, true}};
  return ufc3_vt_gp::Active() ? bare : g_rules_values;
}
inline std::vector<Value> RefValues(bool pride) {
  if (ufc3_vt_gp::Active()) return {{"VENUE REFEREE", {}, 0}};
  if (pride) return {{"PRIDE REFEREE", {}, 0}};
  std::vector<Value> v{{"RANDOM", {}, 0}};
  for (const auto& r : kRefs)
    if (r.id != ufc3_ref::kId || ufc3_ref::Active()) v.push_back({r.name, {}, r.id});
  return v;
}

// Item k of the runtime list gets `text` in cells 0-1 (the row draws cell 0).
inline void SetItemText(PPCContext& ctx, uint8_t* base, uint32_t item, const std::string& text) {
  const int cells = int(ufc3_venues::Load32(base, item + 32));
  const uint32_t arr = ufc3_venues::Load32(base, item + 36);
  for (int c = 0; c < cells && c < 2 && arr >= 0x10000; ++c) {
    uint32_t cell = arr + c * ufc3_tscreen::kCellBytes, w = ufc3_tscreen::GuestW(base, text);
    ufc3_tscreen::Call(sub_82969448, ctx, base, cell, w);
    ufc3_venues::Store32(base, cell + 4, w);
  }
}
// The row's runtime list -> `values` (item 0 = the stt RANDOM item, relabelled; the others appended); false = left stock.
inline bool FillRow(PPCContext& ctx, uint8_t* base, uint32_t scene, uint32_t ctl, const char* list_name,
                    const std::vector<Value>& values) {
  using ufc3_tscreen::Call;
  using ufc3_venues::Load32;
  const uint32_t lid = Call(sub_82921838, ctx, base, scene, ufc3_tscreen::GuestA(base, list_name));
  const uint32_t list = Call(sub_829218C0, ctx, base, scene, lid);
  const uint32_t first = list ? Call(sub_82969588, ctx, base, list, 0) : 0;
  if (first < 0x10000 || Call(sub_82969588, ctx, base, list, 1) >= 0x10000 || Load32(base, ctl + 28) != 1) {
    REXLOG_WARN("[tourarena] {}: runtime list {:08X} not the one-item stt list (row count {}): row left stock", list_name,
                list, int32_t(Load32(base, ctl + 28)));
    return false;
  }
  const uint32_t tmpl = Load32(base, Load32(base, scene + ufc3_tscreen::kCtlTemplates) + 40) + lid * 16;
  const uint32_t name = Load32(base, tmpl);
  if (!ufc3_tour_ow::Guest(name) || std::strcmp(reinterpret_cast<const char*>(base + name), list_name) != 0) {
    REXLOG_WARN("[tourarena] {}: list template not found ({:08X}): row left stock", list_name, tmpl);
    return false;
  }
  SetItemText(ctx, base, first, values[0].text);
  int n = 1;
  for (; n < int(values.size()); ++n) {
    const uint32_t item = ufc3_tscreen::CallVt(ctx, base, list, 4);
    if (item < 0x10000) break;
    Call(sub_82AD8B28, ctx, base, scene, item, tmpl, 0);
    SetItemText(ctx, base, item, values[n].text);
    ufc3_venues::Store32(base, item + 12, 1);
  }
  ufc3_venues::Store32(base, ctl + 28, uint32_t(n));
  REXLOG_INFO("[tourarena] TOURNAMENT OPTIONS: {} has {} values ({} ... {})", list_name, n, values[0].text,
              values[n - 1].text);
  return n == int(values.size());
}
inline void ShowValue(PPCContext& ctx, uint8_t* base, uint32_t ctl, int idx) {
  if (idx <= 0) return;
  PPCContext c = ctx;
  c.r3.u64 = ctl;
  c.r4.u64 = uint32_t(idx);
  c.r5.u64 = 0;
  sub_82926D10(c, base);
}

inline void RowInit(PPCContext& ctx, uint8_t* base, uint32_t scene, uint32_t id, uint32_t ctl) {
  if (id != kArenaRow && id != kRefRow && id != kRulesRow) return;
  if (!ctl || ufc3_venues::Load32(base, ctl) != ufc3_tour_ow::kRowCtlVt) {
    REXLOG_WARN("[tourarena] row {}: control {:08X} is not a list row: left stock", id, ctl);
    return;
  }
  FromCvars();
  const bool pride = PrideTour(base);
  if (id == kArenaRow) {
    g_arena_ctl = 0;
    g_arena_values = ArenaValues(pride);
    if (!FillRow(ctx, base, scene, ctl, "TOU_ARENA_LIST", g_arena_values)) return;
    g_arena_ctl = ctl;
    for (int i = 1; i < int(g_arena_values.size()); ++i)
      if (ufc3_vt_gp::Active() ? Venues()[g_arena_values[i].arena.venue].id == ufc3_vt_gp::Venue()
                                : g_arena_values[i].arena.stage == g_arena.stage && g_arena_values[i].arena.venue == g_arena.venue)
        ShowValue(ctx, base, ctl, i);
  } else if (id == kRulesRow) {
    g_rules_ctl = 0;
    if (!FillRow(ctx, base, scene, ctl, "TOU_RULES_LIST", RulesValues())) return;
    g_rules_ctl = ctl;
    if (!ufc3_vt_gp::Active() && g_vale_tudo) ShowValue(ctx, base, ctl, 1);
  } else {
    g_ref_ctl = 0;
    g_ref_values = RefValues(pride);
    if (!FillRow(ctx, base, scene, ctl, "TOU_REF_LIST", g_ref_values)) return;
    g_ref_ctl = ctl;
    for (int i = 1; i < int(g_ref_values.size()); ++i)
      if (g_ref_values[i].ref == g_ref) ShowValue(ctx, base, ctl, i);
  }
}
inline void SetStatus(PPCContext& ctx, uint8_t* base, uint32_t scene) {
  using ufc3_tscreen::Call;
  const uint32_t cname = ufc3_venues::Load32(base, kContName);
  const uint32_t cont = cname ? Call(sub_82921780, ctx, base, scene, Call(sub_829216A8, ctx, base, scene, cname)) : 0;
  for (uint32_t id : {kArenaRow, kRefRow, kRulesRow}) {
    const uint32_t ctl = cont ? Call(sub_82921030, ctx, base, cont, id) : 0;
    const uint32_t want = id == kArenaRow ? g_arena_ctl : id == kRefRow ? g_ref_ctl : g_rules_ctl;
    if (!want) continue;   // no such row in this pack's TOU_OPTION (or left stock): the cvars stay
    if (ctl != want) {
      REXLOG_WARN("[tourarena] SetStatus: control {} = {:08X}, row init had {:08X}: pick not read", id, ctl, want);
      continue;
    }
    const auto& vals = id == kArenaRow ? g_arena_values : id == kRefRow ? g_ref_values : RulesValues();
    const int idx = int32_t(Call(sub_829741B0, ctx, base, ctl));
    if (idx < 0 || idx >= int(vals.size())) continue;
    if (ufc3_vt_gp::Active()) {
      if (id == kArenaRow && vals[idx].arena.venue >= 0)
        ufc3_vt_gp::SetVenue(Venues()[vals[idx].arena.venue].id);
      continue;
    }
    g_from_cvars = true;   // the rows win over the cvars from here on
    if (id == kArenaRow) g_arena = vals[idx].arena;
    else if (id == kRefRow) g_ref = vals[idx].ref;
    else g_vale_tudo = vals[idx].vale_tudo;
  }
  if (ufc3_vt_gp::Active()) {
    REXLOG_INFO("[vt-gp] options venue {} bare knuckle", ufc3_vt_gp::Venue());
    return;
  }
  REXLOG_INFO("[tourarena] SetStatus: arena {} | referee {} | rules {}", Name(g_arena),
              g_ref ? std::to_string(g_ref) : "RANDOM", g_vale_tudo ? "VALE TUDO" : "STANDARD");
}
inline const bool kRowHooks = (ufc3_tour_ow::g_row_init = &RowInit, ufc3_tour_ow::g_set_status = &SetStatus, true);

// Help lines of the two rows (keys only in our TOU_OPTION edit).
inline void (*g_prev_text)(PPCContext& ctx, uint8_t* base, uint32_t hash) = nullptr;
inline uint32_t KeyHash(const char* k) {   // ytx key hash (FNV-1)
  uint32_t h = 0x811C9DC5;
  for (; *k; ++k) h = (h * 0x01000193u) ^ uint8_t(*k);
  return h;
}
inline void OnText(PPCContext& ctx, uint8_t* base, uint32_t hash) {
  if (g_prev_text) g_prev_text(ctx, base, hash);
  static const uint32_t kArenaHelp = KeyHash("TARm0001"), kRefHelp = KeyHash("TARm0002"),
                        kRulesHelp = KeyHash("TARm0003");
  if (hash != kArenaHelp && hash != kRefHelp && hash != kRulesHelp) return;
  const char* t = hash == kArenaHelp ? "Arena for every fight of the tournament. RANDOM: a different arena each round."
                  : hash == kRefHelp ? "Referee for every fight of the tournament. RANDOM: any referee."
                                     : "Rules for every fight of the tournament. VALE TUDO: anything goes, one 30-minute round.";
  if (ufc3_vt_gp::Active())
    t = hash == kArenaHelp ? "Choose the arena for this Grand Prix."
        : hash == kRefHelp ? "The venue determines the referee." : "Bare knuckle. One 30-minute round.";
  if (uint32_t g = ufc3_tscreen::GuestW(base, t)) ctx.r3.u64 = g;
}
inline const bool kTextHook = (g_prev_text = ufc3_titles::g_text_override, ufc3_titles::g_text_override = &OnText, true);

#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
// Venue list index -> may it show the opening ceremony? Shared with event_card.h.
inline bool OpeningVenue(int i) {
  const auto& vs = Venues();
  if (i < 0 || i >= int(vs.size())) return false;
  const auto& v = vs[i];
  return gp_open::venue({v.id, v.pride, v.base, v.octagon, v.cage_entrance, ufc3_venues::VenueOct(v)});
}
#endif

}  // namespace ufc3_tour_arena

extern "C" REX_FUNC(sub_82321CD8) {
  using namespace ufc3_tour_arena;
  FromCvars();
  ufc3_jukebox::StopForMatchup();
  BoutRules(base);   // before the stock setup, as the career encounter rules (read at fight load)
  g_in_setup = true;
  __imp__sub_82321CD8(ctx, base);
  ufc3_attire::ApplyGp(base, ufc3_venues::Load32(base, ufc3_tour_ow::kTourPtr));
  g_in_setup = false;
  const auto& vs = Venues();
  const int a = ufc3_venues::g_active;
  if (!ufc3_vt_gp::Active()) REXLOG_INFO("[tourarena] bout setup: {} tournament, stage {}, venue {}, arena pick {}, referee pick {}, rules {}",
              PrideTour(base) ? "PRIDE" : "UFC", int32_t(ufc3_venues::Load32(base, ufc3_venues::kStage)),
              a >= 0 && a < int(vs.size()) ? vs[a].name : "-", Name(g_arena), g_ref ? std::to_string(g_ref) : "RANDOM",
              g_vale_tudo ? "VALE TUDO" : "STANDARD");
  Referee(base);
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  // g_active indexes the venue list. Only venues in gp_open::venue share the stock ceremony here.
  gp_open::onBout(base, !ufc3_vt_gp::Active() && (a==-1 || OpeningVenue(a)) && PrideTour(base) && ufc3_venues::Load32(base,ufc3_venues::kStage)==20 ?
      ufc3_venues::Load32(base,ufc3_tour_ow::kTourPtr):0);
#endif
}
