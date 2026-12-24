// ufc3 - in-game GAMEPLAY SETTINGS screen: the gameplay / CPU sliders as a stock-looking Options page.
// Plan: FINDINGS-menus-ui.md, FINDINGS-sliders.md. Data side + row table: tools/menus/game_settings.py (one table makes
// both the menu/Structure.mpc edit and src/game_menus_table.h).
//
// Data (in the pack's <mods>/DAT/menu/Structure.mpc): the main menu's dead THQube row reads GAMEPLAY SETTINGS; the
// Options script OFFLINE_OPTION gets tab containers OPT_GS1.. (clones of GAME OPTIONS, 8 "label < value >" rows each),
// a tab bar OPT_GTAB (clone of the stock one: LB / RB), and a boot jump in OPT_TOP.
// Code (this file):
//   - main menu: the THQube row (top index 8) opens the Options scene with a boot flag (sub_82936DF8 stores the next
//     scene id at menu+0x190; OFFLINE_OPTION's id is 0xBA11CB15). The flag makes OPT_TOP jump straight to our tab 1
//     (script condition IsGameSettingsBoot());
//   - Options script calls (dispatcher sub_82A474E0, call string in r7): StoreGameSettings() = rows -> cvars -> save
//     file (A), ResetGameSettings() = rows -> stock (X); SetParam() (sub_82A45420, also B = cancel) fills our rows
//     from the cvars after the stock rows;
//   - the save file <user_data_root>/game_settings.txt ("cvar = value" lines) is applied at the first scene change.
//     A cvar given on the command line wins over the file (tests, launcher overrides).
//   - rows are YOUR / CPU only (SLIDERS-MENU-SIMPLIFY 12-05: the Y switch to RED / BLUE rows is gone). The per-corner
//     cvars (kCornerCvars) stay as settings-file lines for tinkerers; a save from before the change gets them reset to
//     1 once (Migrate, marker kVersionKey), so no hidden corner value keeps acting.
// Row access (Options class): sub_82921780(screen, n) = container n; sub_82921030(cont, row 1..) = row;
// sub_82926D10(row, index, 1) sets the value (0-based index into the row's value list; 1 = also the committed copies at
// +16 / +24, 0 = the shown value only); sub_829741B0(row) reads it.
//
// Gate: everything above runs only when the mods folder's DAT/menu/Structure.mpc carries our screen (OPT_GTAB). Without
// it (stock exe, stock pack, mods off) the THQube row is dropped offline as in stock and no saved value is applied, so
// the game is stock. ufc3_game_menus=false switches it off too.

#pragma once
namespace ufc3_vt { inline bool Active(); inline int SavedHands(); inline bool Preparing(); }

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>

#include <unordered_map>
#include <initializer_list>
#include <utility>
#include <vector>

#include "game_menus_table.h"
#include "titles.h"         // ufc3_titles::g_text_override (the text lookup hook, chained)
#include "bare_knuckle.h"   // ufc3_bk::g_on_pad (pad listener chain)
#include "titles_screen.h"  // ufc3_tscreen::GuestW
#include "ufc3_paths.h"

REXCVAR_DEFINE_BOOL(ufc3_game_menus, true, "ufc3",
                    "Main menu: the THQube row opens GAMEPLAY SETTINGS (needs the pack's menu/Structure.mpc)");
REXCVAR_DEFINE_STRING(ufc3_game_settings_file, "", "ufc3",
                      "GAMEPLAY SETTINGS save file; empty = <user_data_root>/game_settings.txt (tests point it elsewhere)");
REXCVAR_DEFINE_BOOL(ufc3_menus_trace, false, "ufc3", "Log menu scene changes and Options script calls ([menus] lines)");

REX_EXTERN(__imp__sub_82936DF8);  // main menu: pick the next scene from the cursor (id -> this+0x190)
REX_EXTERN(__imp__sub_82976C88);  // scene object: set its script name from a scene id (r4)
REX_EXTERN(__imp__sub_82A474E0);  // Options: script call dispatcher (r7 = "Name(args)")
REX_EXTERN(__imp__sub_82A45420);  // Options: SetParam (settings -> rows)
REX_EXTERN(sub_827A0878);          // guest snprintf(buf, size, fmt, ...) (MATCH OPTIONS pip names)
REX_EXTERN(__imp__sub_82A45160);  // Options: scene event (r4 = "PREV_SCENE", "TO_CREDIT", ...)
REX_EXTERN(__imp__sub_829383A8);  // main menu: list setup (drops THQube when offline)
REX_EXTERN(__imp__sub_82921780);  // screen: container by index
REX_EXTERN(__imp__sub_82921030);  // container: row by index (1-based)
REX_EXTERN(__imp__sub_82926D10);  // row: set value (r4 value, r5 0)
REX_EXTERN(__imp__sub_829741B0);  // row: get value
REX_EXTERN(sub_8295C228);          // screen: loaded layout by name
REX_EXTERN(sub_82B31250);          // layout: widget index by name
REX_EXTERN(sub_82921A28);          // screen: play or set a named layout animation
REX_EXTERN(sub_8279F778);          // pad state by index (+220 = this frame's presses)

namespace udb_wall { inline void tick(uint8_t*,uint32_t,uint64_t); }
namespace ufc3_menus {

constexpr uint32_t kFlowPtr = 0x834458F8;      // [ ] -> menu flow object; cursor bytes at +0x74+key
constexpr uint32_t kMainTopKey = 0x34;         // main-menu top cursor (0 Exhibition .. 8 THQube)
constexpr uint32_t kThqubeIndex = 8;
constexpr uint32_t kShopIndex = 4;             // main-menu row 4: SHOP on the disc, TITLES with our screen
constexpr uint32_t kOptionsIndex = 7;
constexpr uint32_t kLegendIndex = 2;           // main-menu row 2: Xbox LIVE on the disc, LEGEND FIGHTS with our screen
constexpr uint32_t kNextSceneOff = 0x190;      // main menu object: next scene id
constexpr uint32_t kOptionsScene = 0xBA11CB15; // scene id of OFFLINE_OPTION
constexpr uint32_t kOptionsVt = 0x8211DD10;    // the OFFLINE_OPTION constructor sub_82A45FD0
// Exhibition MATCH OPTIONS (script-less scene, child of RULE_SELECT 0xC45702A0 in the flow table; gs-exh2/3)
constexpr uint32_t kMatchOptsScene = 0xA02086F2, kMatchOptsVt = 0x8210D6D0, kMainMenuVt = 0x820FC5D8;
constexpr uint32_t kSelectFighterVt = 0x8210D798;

inline std::atomic<bool> g_boot{false};  // our row opened the Options scene: OPT_TOP jumps to our screen
inline std::unordered_map<std::string, int> g_pending;   // cvar -> value index shown
inline std::atomic<int> g_boot_tab{1};     // ... on this tab (1-based; the TITLES row with titles off: RULES, the last)
// Opening on another tab than 1 (MATCH RULES, the TITLES row with titles off -> RULES, the last tab): the opening
// label's tab rows ask IsGameSettingsOpenTab(n) and CornerTick puts the tab bar on that tab.
// An older pack script (no such call) always opens on tab 1: then the pad listener presses LB once and the tab bar
// wraps to the last tab with the stock slide, tab 1 seen first (PT-CUSTOM-RULES-FLASH). 0 idle, 1 armed (first
// SetParam), 2 waiting for CornerTick to set the bar, 3 queued or opened in place.
inline std::atomic<int> g_lb_state{0};
inline std::atomic<uint64_t> g_lb_at{0};
inline std::atomic<bool> g_open_tab_rows{false};   // this opening's script asked IsGameSettingsOpenTab(n)

// MATCH RULES (exhibition, per fight): Y on MATCH OPTIONS opens our screen on RULES. The way in and out is the game's
// own "back": MATCH OPTIONS' flow node gets the Options scene as its parent and the Options node MATCH OPTIONS, then a
// B press. A there sets the cvars for this fight only; the saved defaults come back on the main menu. Exception: the
// rules rows (RulesCvar) are the last rules used (owner 11-29): they stay set and go into the save file.
inline std::atomic<bool> g_fight_mode{false};      // our screen was opened from MATCH OPTIONS
inline std::atomic<bool> g_fight_active{false};    // per-fight values are in the cvars
inline std::atomic<bool> g_fought{false};          // ... and a match ran with them: cleared on SELECT FIGHTER / MATCH OPTIONS / main menu
inline std::atomic<uint32_t> g_scene_vt{0};        // current flow scene object's vtable (MATCH OPTIONS help line)
inline std::vector<std::pair<std::string, std::string>> g_defaults;   // cvar values before the per-fight ones
inline uint32_t g_saved_parent_mo = 0, g_saved_parent_opt = 0;
// MATCH OPTIONS comes back re-created (gs-mr1). Its rows live in a child widget (scene vtable +84 = sub_82768E50:
// child = [[scene+24]]); the child's init sub_8299E0B8 rebuilds them on a return from the game's own stores:
// difficulty, game rules, energy and the two corners from the flow cursor bytes (sub_828EFCD0: flow+0x74+key, keys 3..7)
// into child +244..+260, and the two values behind the pointers child+220 / child+224 (weight class / rounds; PRIDE
// swaps the targets, sub_8299DC80) from rule-block words 0x83541FE4 and 0x83541FE0+0x50EC, plus 1. Our Options screen
// uses the same cursor bytes (the 255 rows of gs-mr4), so: copy at Y, keep them seeded until MATCH OPTIONS is back.
// (Advisor read 2026-11-15; the earlier LEFT/RIGHT press replay got ROUNDS wrong, gs-mr7.)
constexpr uint32_t kMoKeys = 3, kRuleWeight = 0x83541FE4, kRuleRounds = 0x83541FE0 + 0x50EC;
inline uint8_t g_mo_keys[5] = {};
inline int32_t g_mo_weight = 0, g_mo_rounds = 0;
inline std::atomic<bool> g_mo_seed{false};
inline std::atomic<uint64_t> g_mo_check_at{0};
// The pad listener owns the request until Options is current. Re-point the parents just before the first B.
constexpr uint64_t kMatchRulesWait = 1500;
constexpr int kMatchRulesPresses = 3;   // first B and at most two retries
inline uint32_t g_match_rules_from = 0;
inline uint64_t g_match_rules_at = 0;
inline int g_match_rules_presses = 0;
// Pad press queue (pad listener): each press held >= 3 polls and 250 ms, then released >= 3 polls and 250 ms.
inline std::mutex g_q_mutex;
inline std::vector<uint16_t> g_queue;
inline int g_q_polls = 0;
inline bool g_q_down = false;
inline uint64_t g_q_at = 0;
inline void Queue(std::initializer_list<uint16_t> bs) {
  std::lock_guard<std::mutex> lk(g_q_mutex);
  g_queue.insert(g_queue.end(), bs.begin(), bs.end());
}
inline void QueueN(uint16_t b, int n) {
  std::lock_guard<std::mutex> lk(g_q_mutex);
  for (int i = 0; i < n; ++i) g_queue.push_back(b);
}
inline void ClearPressQueue() {
  std::lock_guard<std::mutex> lk(g_q_mutex);
  g_queue.clear();
  g_q_polls = 0;
  g_q_down = false;
  g_q_at = 0;
}
inline std::atomic<uint32_t> g_from_row{kThqubeIndex};  // main-menu row to put the cursor back on
inline std::mutex g_mutex;
inline bool Trace() { return REXCVAR_GET(ufc3_menus_trace); }

// ---- gate: the mods folder's Structure.mpc carries our screen
inline bool g_gp1_route = false;
inline bool Active() {
  static const bool on = [] {
    std::string why;
    bool ok = false;
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    if (rex::cvar::GetFlagByName("mods_enabled") == "false" || mods.empty()) {
      why = "no mods folder";
    } else {
      std::filesystem::path p = pt6::input(rex::to_path(mods) / "DAT" / "menu" / "Structure.mpc");
      std::ifstream f(p, std::ios::binary);
      std::string d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      ok = d.find(std::string("OPT_GTAB\0", 9)) != std::string::npos;
      g_gp1_route = ok && d.find("GP1_DIRECT_GP_EVENT_MANAGER_V3") != std::string::npos;
      ufc3_tscreen::ordered_main = g_gp1_route && d.find("UDB_MAIN_ORDER_4") != std::string::npos;
      why = f ? (ok ? "menu/Structure.mpc has the screen" : "menu/Structure.mpc without the screen") : "no menu/Structure.mpc";
    }
    REXLOG_INFO("[menus] GAMEPLAY SETTINGS screen {} ({})", ok ? "on" : "off", why);
    return ok;
  }();
  return on && REXCVAR_GET(ufc3_game_menus);
}

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}
inline void S32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + a, &v, 4);
}
inline std::string GuestStr(uint8_t* base, uint32_t a, size_t max = 96) {
  std::string s;
  if (!a) return s;
  for (size_t i = 0; i < max && base[a + i]; ++i) s += char(base[a + i]);
  return s;
}

using GuestFn = void (*)(PPCContext&, uint8_t*);
inline uint32_t Call(PPCContext& ctx, uint8_t* base, GuestFn fn, uint32_t r3, uint32_t r4 = 0, uint32_t r5 = 0) {
  PPCContext saved = ctx;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  fn(ctx, base);
  uint32_t r = ctx.r3.u32;
  ctx = saved;
  return r;
}

// ---- value mapping (index into the row's value list <-> cvar text)
inline int IndexOf(const Row& r, const std::string& v) {
  const Scale& s = kScales[r.scale];
  if (s.text) {
    std::string t = v == "1" ? "true" : v == "0" ? "false" : v;
    for (int i = 0; i < s.n; ++i)
      if (t == s.values[i]) return i;
    return s.stock;
  }
  if (v.empty()) return s.stock;
  double x = std::atof(v.c_str());
  int best = s.stock;
  double bd = 1e18;
  for (int i = 0; i < s.n; ++i) {
    double d = std::fabs(std::atof(s.values[i]) - x);
    if (d < bd - 1e-9) bd = d, best = i;
  }
  return best;
}
inline int CurrentIndex(const Row& r, const char* cvar) { return IndexOf(r, rex::cvar::GetFlagByName(cvar)); }
inline int CurrentIndex(const Row& r) { return CurrentIndex(r, r.cvar); }
inline std::string CvarText(const Row& r, int idx) {
  const Scale& s = kScales[r.scale];
  return s.values[idx < 0 ? 0 : idx >= s.n ? s.n - 1 : idx];
}

// ---- persistence: <user_data_root>/game_settings.txt
inline std::filesystem::path FilePath() {
  const std::string& f = REXCVAR_GET(ufc3_game_settings_file);
  return f.empty() ? ufc3_paths::UserDataRoot() / "game_settings.txt" : rex::to_path(f);
}

inline bool OnCommandLine(const char* cvar) {
  std::wstring cl = GetCommandLineW();
  std::wstring key = L"--";
  for (const char* c = cvar; *c; ++c) key += wchar_t(*c);
  key += L'=';
  return cl.find(key) != std::wstring::npos;
}

// Saved next to the rows: the hands (R3 on SELECT FIGHTER or the VALE TUDO preset), remembered like the rules.
constexpr const char* kHandsCvar = "ufc3_bare_knuckle";
// Rules rows (ufc3_rules, ufc3_rule_*): MATCH RULES keeps them after the fight and saves them (the last rules used);
// its other rows stay for one fight.
inline bool RulesCvar(const char* c) {
  return std::strncmp(c, "ufc3_rule", 9) == 0 || std::strcmp(c, "ufc3_ref_standups") == 0 ||
         std::strcmp(c, "ufc3_judging") == 0;   // REF STAND-UPS (rules.h), JUDGING (judging.h)
}

// The player's own value of a cvar: never a MATCH RULES one-fight value (g_defaults) or a career encounter's
// per-fight rules (rules.h).
inline std::string SavedValue(const char* c) {
  {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_fight_active)
      for (const auto& [k, v] : g_defaults)
        if (k == c) return v;
  }
  return ufc3_rules::FightRulesOriginal(c);
}

// Settings-file only (no row; tinkerers edit the file): the per-corner factors, x the YOUR / CPU value of the fighter
// in that corner (gameplay_sliders.h, ai_sliders.h). The cut rows' corner cvars (stamina_max, td_defense) are not read.
constexpr const char* kCornerCvars[] = {
    "ufc3_dmg_red",          "ufc3_dmg_blue",          "ufc3_toughness_red",        "ufc3_toughness_blue",
    "ufc3_stamina_drain_red", "ufc3_stamina_drain_blue", "ufc3_stamina_recovery_red", "ufc3_stamina_recovery_blue",
    "ufc3_hit_stamina_red",  "ufc3_hit_stamina_blue",  "ufc3_td_offense_red",       "ufc3_td_offense_blue",
    "ufc3_ai_reaction_red",  "ufc3_ai_reaction_blue",  "ufc3_ai_reversal_red",      "ufc3_ai_reversal_blue",
    "ufc3_ai_aggression_red", "ufc3_ai_aggression_blue"};
// Every cvar the file holds: the rows', then the corner ones.
template <typename F>
inline void ForEachFileCvar(F f) {
  for (const Row& r : kRows) f(r.cvar);
  for (const char* c : kCornerCvars) f(c);
}
// File format version (a line of its own). Missing = 1 (before 12-05); 2 = no RED / BLUE rows, takedown rows merged.
constexpr const char* kVersionKey = "settings_version";
constexpr int kVersion = 2;

// keep: the file's values, written back for cvars set on the command line (a migration save must not store them).
inline void Save(const std::unordered_map<std::string, std::string>* keep = nullptr) {
  std::filesystem::path p = FilePath(), tmp = p;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::trunc);
    out << "# GAMEPLAY SETTINGS (main menu). cvar = value; 1 = normal. Written by the game.\n";
    out << "# The _red / _blue lines have no menu row: x the YOUR / CPU value of the fighter in that corner.\n";
    ForEachFileCvar([&](const char* c) {
      const std::string* file = nullptr;
      if (keep && OnCommandLine(c))
        if (auto it = keep->find(c); it != keep->end()) file = &it->second;
      out << c << " = " << (file ? *file : SavedValue(c)) << "\n";
    });
    if (ufc3_pack::Active()) out << kHandsCvar << " = " << (ufc3_vt::SavedHands() == ufc3_bk::kBare ? "bare" : "off") << "\n";
    out << kVersionKey << " = " << kVersion << "\n";
  }
  std::error_code ec;
  std::filesystem::rename(tmp, p, ec);
  REXLOG_INFO("[menus] saved {} ({})", rex::path_to_utf8(p), ec ? ec.message() : "ok");
}

// A file from before version 2 (SLIDERS-MENU-SIMPLIFY 12-05). The Y switch that showed the RED / BLUE rows is gone, so
// every _red / _blue value goes back to 1 (nothing hidden keeps acting). The TAKEDOWN DEFENCE rows left: each one folds
// into the other side's TAKEDOWN SUCCESS (a takedown lands when attack x offence >= defence x defence, so offence /
// defence gives the same lands / stuffed answer). CPU SKILL and STAMINA POOL are no longer read (back to normal).
inline void Migrate(std::unordered_map<std::string, std::string>& kv) {
  auto num = [&](const char* k, double dflt) {
    auto it = kv.find(k);
    return it == kv.end() || it->second.empty() ? dflt : std::atof(it->second.c_str());
  };
  auto ends = [](const std::string& s, const char* t) {
    size_t n = std::strlen(t);
    return s.size() > n && s.compare(s.size() - n, n, t) == 0;
  };
  int reset = 0;
  for (auto& [k, v] : kv)
    if (k.rfind("ufc3_", 0) == 0 && (ends(k, "_red") || ends(k, "_blue"))) {
      if (std::fabs(std::atof(v.c_str()) - 1.0) > 1e-9) {
        REXLOG_INFO("[menus] migrate: {} {} -> 1 (RED / BLUE rows removed)", k, v);
        ++reset;
      }
      v = "1";
    }
  for (auto [off, def] : {std::pair{"ufc3_td_offense_user", "ufc3_td_defense_cpu"},
                          std::pair{"ufc3_td_offense_cpu", "ufc3_td_defense_user"}}) {
    const double d = num(def, 1.0), o = num(off, 1.0);
    if (d <= 0 || std::fabs(d - 1.0) < 1e-9) continue;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", std::clamp(o / d, 0.25, 4.0));
    REXLOG_INFO("[menus] migrate: {} {} / {} {} -> {}", off, o, def, d, buf);
    kv[off] = buf;
  }
  for (const char* cut : {"ufc3_ai_skill", "ufc3_stamina_max_user", "ufc3_stamina_max_cpu", "ufc3_td_defense_user",
                          "ufc3_td_defense_cpu"})
    if (kv.count(cut)) REXLOG_INFO("[menus] migrate: {} = {} no longer read (row cut)", cut, kv[cut]);
  REXLOG_INFO("[menus] migrate: settings file v1 -> v{}: {} red / blue values reset to 1", kVersion, reset);
}

inline void LoadOnce() {
  static std::once_flag once;
  std::call_once(once, [] {
    if (!Active()) return;
    std::ifstream in(FilePath());
    if (!in) {
      REXLOG_INFO("[menus] {}: none yet (stock values)", rex::path_to_utf8(FilePath()));
      return;
    }
    std::vector<std::string> order;
    std::unordered_map<std::string, std::string> kv;
    for (std::string line; std::getline(in, line);) {
      auto eq = line.find('=');
      if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
      auto trim = [](std::string s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.pop_back();
        size_t i = s.find_first_not_of(' ');
        return i == std::string::npos ? std::string() : s.substr(i);
      };
      std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
      if (!kv.count(k)) order.push_back(k);
      kv[k] = v;
    }
    in.close();
    const bool migrate = !kv.count(kVersionKey) || std::atoi(kv[kVersionKey].c_str()) < kVersion;
    if (migrate) {
      Migrate(kv);
      for (const auto& [k, v] : kv)   // a folded value whose line was missing
        if (std::find(order.begin(), order.end(), k) == order.end()) order.push_back(k);
    }
    int n = 0, kept = 0;
    for (const std::string& k : order) {
      const std::string& v = kv[k];
      if (k == kHandsCvar) {   // the last R3 / preset hands (bare_knuckle.h)
        if (OnCommandLine(kHandsCvar)) ++kept;
        else if (ufc3_pack::Active() && rex::cvar::SetFlagByName(k, v)) {
          ufc3_bk::HandsRef().store(v == "bare" || v == "wraps" ? ufc3_bk::kBare : ufc3_bk::kGloves);
          ++n;
        }
        continue;
      }
      ForEachFileCvar([&](const char* c) {
        if (k != c) return;
        if (OnCommandLine(c)) ++kept;
        else if (rex::cvar::SetFlagByName(k, v)) ++n;
      });
    }
    REXLOG_INFO("[menus] {}: {} settings applied ({} kept from the command line)", rex::path_to_utf8(FilePath()), n, kept);
    if (migrate) Save(&kv);   // the version line: later hand edits of the _red / _blue lines are kept
  });
}

// ---- rows
inline uint32_t RowObj(PPCContext& ctx, uint8_t* base, uint32_t screen, const Row& r) {
  uint32_t cont = Call(ctx, base, __imp__sub_82921780, screen, uint32_t(kFirstCont + r.tab));
  return cont ? Call(ctx, base, __imp__sub_82921030, cont, uint32_t(r.row)) : 0;
}

// Rows <- g_pending.
inline void ShowRows(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  for (const Row& r : kRows) {
    uint32_t row = RowObj(ctx, base, screen, r);
    if (!row) continue;
    auto it = g_pending.find(r.cvar);
    int idx = it != g_pending.end() ? it->second : CurrentIndex(r);
    Call(ctx, base, __imp__sub_82926D10, row, uint32_t(idx), 1);
    if (Trace()) REXLOG_INFO("[menus] row {}.{} {} = {} -> index {}", r.tab + 1, r.row, r.cvar, rex::cvar::GetFlagByName(r.cvar), idx);
  }
}
// g_pending <- the rows.
inline void CaptureRows(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  for (const Row& r : kRows)
    if (uint32_t row = RowObj(ctx, base, screen, r)) g_pending[r.cvar] = int(Call(ctx, base, __imp__sub_829741B0, row));
}

inline void FillRows(PPCContext& ctx, uint8_t* base, uint32_t screen, bool stock) {
  g_pending.clear();
  for (const Row& r : kRows) g_pending[r.cvar] = stock ? kScales[r.scale].stock : CurrentIndex(r);
  ShowRows(ctx, base, screen);
}

inline void StoreRows(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  int changed = 0;
  if (g_fight_mode && !g_fight_active) {   // keep the saved defaults to put back after the fight
    std::lock_guard<std::mutex> lk(g_mutex);
    g_defaults.clear();
    for (const Row& r : kRows) g_defaults.emplace_back(r.cvar, rex::cvar::GetFlagByName(r.cvar));
  }
  CaptureRows(ctx, base, screen);
  std::string preset, old_preset;   // a newly picked rules preset and the one it replaced
  for (const Row& r : kRows) {
    const char* c = r.cvar;
    auto it = g_pending.find(c);
    if (it == g_pending.end()) continue;
    int idx = it->second;
    std::string v = CvarText(r, idx), old = rex::cvar::GetFlagByName(c);
    if (CurrentIndex(r, c) != idx) {
      rex::cvar::SetFlagByName(c, v);
      ++changed;
      if (std::strcmp(c, "ufc3_rules") == 0) preset = v, old_preset = old;
      REXLOG_INFO("[menus] store {} ({}): {} -> {}", c, r.label, old, v);
    }
  }
  // VALE TUDO picks bare hands too, and leaving it puts the gloves back (R3 still changes them afterwards).
  int hands = preset.empty() ? -1 : ufc3_rules::PresetHands(preset, old_preset);
  if (hands >= 0 && ufc3_pack::Active() && hands != ufc3_bk::Hands()) {
    ufc3_bk::HandsRef().store(hands);
    int redone = ufc3_bk::RedoHands(ctx, base);
    REXLOG_INFO("[menus] rules preset {}: hands -> {} ({} fighters redone)", preset, hands ? "bare" : "gloves", redone);
  }
  if (g_fight_mode) {
    // The rules rows are the last rules used: kept after the fight and saved. The other rows: this fight only.
    {
      std::lock_guard<std::mutex> lk(g_mutex);
      std::erase_if(g_defaults, [](const auto& d) { return RulesCvar(d.first.c_str()); });
    }
    g_fight_active = true;
    REXLOG_INFO("[menus] MATCH RULES: {} changed (rules saved, other rows for this fight only)", changed);
    Save();
    return;
  }
  REXLOG_INFO("[menus] StoreGameSettings: {} changed", changed);
  Save();
}

inline void RestoreDefaults(uint8_t* base, const char* why) {
  g_fought = false;
  if (!g_fight_active.exchange(false)) return;
  {
    std::lock_guard<std::mutex> lk(g_mutex);
    for (auto& [k, v] : g_defaults) rex::cvar::SetFlagByName(k, v);
    g_defaults.clear();
  }
  // rules.h writes ufc3_rule_rounds into the rule block and nothing writes it back while the cvar is MENU CHOICE: the
  // count from before the override goes back (a new MATCH OPTIONS pass rewrites it anyway)
  const int32_t n = REXCVAR_GET(ufc3_rule_rounds);
  if (ufc3_rules::g_rounds_before >= 0 && (n < 1 || n > 5)) {
    base[ufc3_rules::kSettings + 0x32924] = uint8_t(ufc3_rules::g_rounds_before);
    REXLOG_INFO("[menus] MATCH RULES: round count {} back", ufc3_rules::g_rounds_before);
  }
  ufc3_rules::g_rounds_before = -1;
  REXLOG_INFO("[menus] MATCH RULES: saved defaults back ({})", why);
}

// ---- flow table: room for our extra layouts (OPT_playo1-4, one per tab, and OPT_ta1, our tab bar)
// The menu flow object ([0x834458F8]+96 -> header) has nodes (+0 ptr / +4 count, 80 bytes: scene id, ..., +8 key of
// the scene's record), scene records (+8 / +12, 68 bytes: key, then 16 layout-id slots in the order of the script's
// layouts table) and layout records (+16 / +20, 24 bytes: u32 id, u16, char name[14] at +6 = the layout's index as
// text, "0".."6" for OFFLINE_OPTION, then a u32). The scene load (sub_82977C10) reads the record of slot i for script
// layout i: a script with more layouts than its record has slots filled read null+6 (gs-12, the 2026-11-14 crash read
// key 0x31EB227A = this scene's record). Once per run: copy slot 6's layout record for slots 7.. (new ids, names "7"..)
// into a bigger layout table and fill the slots.
constexpr uint32_t kExtraLayouts = 5;  // OPT_playo1-4 + OPT_ta1 (tools/menus/game_settings.py EXTRA_LAYOUTS)
inline bool PatchFlow(uint8_t* base) {
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t g = flow ? L32(base, flow + 96) : 0;
  uint32_t h = g ? L32(base, g) : 0;
  if (!h) return false;
  uint32_t nodes = L32(base, h), nnodes = L32(base, h + 4), sc = L32(base, h + 8), nsc = L32(base, h + 12);
  uint32_t lay = L32(base, h + 16), nlay = L32(base, h + 20);
  uint32_t key = 0, rec = 0, tmpl = 0;
  for (uint32_t i = 0; i < nnodes && !key; ++i)
    if (L32(base, nodes + 80 * i) == kOptionsScene) key = L32(base, nodes + 80 * i + 8);
  for (uint32_t i = 0; i < nsc && key && !rec; ++i)
    if (L32(base, sc + 68 * i) == key) rec = sc + 68 * i;
  uint32_t id6 = rec ? L32(base, rec + 4 + 4 * 6) : 0, maxid = 0;
  for (uint32_t i = 0; i < nlay; ++i) {
    maxid = std::max(maxid, L32(base, lay + 24 * i));
    if (id6 && L32(base, lay + 24 * i) == id6) tmpl = lay + 24 * i;
  }
  if (rec && L32(base, rec + 4 + 4 * 7) != 0) {   // already patched (the flow table lives for the whole run)
    uint32_t id7 = L32(base, rec + 4 + 4 * 7);
    for (uint32_t i = 0; i < nlay; ++i)
      if (L32(base, lay + 24 * i) == id7 && base[lay + 24 * i + 6] == '7') return true;
  }
  if (!rec || !tmpl || L32(base, rec + 4 + 4 * 7) != 0) {
    REXLOG_WARN("[menus] flow: OFFLINE_OPTION record {:08X} (key {:08X}) / slot 6 layout {:08X}: not as expected, "
                "screen off", rec, key, tmpl);
    return false;
  }
  uint32_t nt = REX_KERNEL_MEMORY()->SystemHeapAlloc((nlay + kExtraLayouts) * 24);
  if (!nt) return false;
  std::memcpy(base + nt, base + lay, nlay * 24);
  for (uint32_t k = 0; k < kExtraLayouts; ++k) {
    uint32_t r = nt + 24 * (nlay + k), id = maxid + 1 + k;
    std::memcpy(base + r, base + tmpl, 24);
    S32(base, r, id);
    std::memset(base + r + 6, 0, 14);
    base[r + 6] = char('7' + k);
    S32(base, rec + 4 + 4 * (7 + k), id);
  }
  S32(base, h + 16, nt);
  S32(base, h + 20, nlay + kExtraLayouts);
  REXLOG_INFO("[menus] flow: OFFLINE_OPTION layout slots 7-{} added (ids {:08X}..; layout records {} -> {})",
              6 + kExtraLayouts, maxid + 1, nlay, nlay + kExtraLayouts);
  return true;
}

inline uint32_t FlowNode(uint8_t* base, uint32_t scene) {   // the flow-table node of a scene id (+4 = its parent)
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t g = flow ? L32(base, flow + 96) : 0, h = g ? L32(base, g) : 0;
  if (!h) return 0;
  uint32_t nodes = L32(base, h), n = L32(base, h + 4);
  for (uint32_t i = 0; i < n; ++i)
    if (L32(base, nodes + 80 * i) == scene) return nodes + 80 * i;
  return 0;
}
inline uint32_t MoChild(uint8_t* base, uint32_t sc) {
  uint32_t t = sc ? L32(base, sc + 24) : 0;
  return t ? L32(base, t) : 0;
}
inline void SeedMatchOptions(uint8_t* base) {
  uint32_t flow = L32(base, kFlowPtr);
  if (!flow) return;
  for (uint32_t k = 0; k < 5; ++k) base[flow + 0x74 + kMoKeys + k] = g_mo_keys[k];
  if (g_mo_weight >= 1) S32(base, kRuleWeight, uint32_t(g_mo_weight - 1));
  if (g_mo_rounds >= 1) S32(base, kRuleRounds, uint32_t(g_mo_rounds - 1));
}
inline void RestoreParents(uint8_t* base) {
  if (!g_saved_parent_mo) return;
  const uint32_t mo = FlowNode(base, kMatchOptsScene), op = FlowNode(base, kOptionsScene);
  if (!mo || !op) return;   // if the flow went away mid-open, put its parents back when it is available
  S32(base, mo + 4, g_saved_parent_mo);
  S32(base, op + 4, g_saved_parent_opt);
  g_saved_parent_mo = g_saved_parent_opt = 0;
  REXLOG_INFO("[menus] MATCH RULES: flow parents restored");
}
// Re-parent just before the first B. Keep both parents until the Options screen's own back has run.
inline bool OpenMatchRules(uint8_t* base) {
  uint32_t mo = FlowNode(base, kMatchOptsScene), op = FlowNode(base, kOptionsScene);
  if (!mo || !op || !PatchFlow(base)) return false;
  if (!g_saved_parent_mo) {
    g_saved_parent_mo = L32(base, mo + 4);
    g_saved_parent_opt = L32(base, op + 4);
  }
  S32(base, mo + 4, kOptionsScene);
  S32(base, op + 4, kMatchOptsScene);
  g_fight_mode = true;
  g_boot_tab = kNumTabs;   // RULES
  g_lb_state = 0;
  g_open_tab_rows = false;
  g_boot = true;
  REXLOG_INFO("[menus] MATCH OPTIONS: Y -> MATCH RULES (parents {:08X} / {:08X} re-pointed)", g_saved_parent_mo,
              g_saved_parent_opt);
  return true;
}

inline void FinishMatchRulesOpen(uint8_t* base, const char* reason) {
  g_match_rules_from = 0;
  g_match_rules_at = 0;
  if (g_match_rules_presses) ClearPressQueue();   // no queued B should reach the next scene
  g_match_rules_presses = 0;
  if (!reason) return;   // Options is up: it still needs its return parent and MATCH OPTIONS stores
  RestoreParents(base);
  g_boot = false;
  g_fight_mode = false;
  g_boot_tab = 1;
  g_lb_state = 0;
  g_open_tab_rows = false;
  // Options never took over, so there are no cursor bytes to put back.
  g_mo_seed = false;
  REXLOG_WARN("[menus] MATCH RULES: opening canceled ({})", reason);
}

inline void WatchMatchRulesOpen(uint8_t* base, uint32_t flow, uint32_t sc, uint32_t vt, uint32_t child, bool idle,
                                uint16_t buttons, uint64_t now) {
  if (!g_match_rules_from) return;
  if (vt == kOptionsVt && g_match_rules_presses) {
    FinishMatchRulesOpen(base, nullptr);
    return;
  }
  if (sc && (sc != g_match_rules_from || vt != kMatchOptsVt)) {
    FinishMatchRulesOpen(base, "left MATCH OPTIONS");
    return;
  }
  // sub_828F2FE8 queues a back (halfword +76, source +80). sub_828F3058 resolves its parent into +92
  // and sets the transition at +64. Stop injecting B as soon as the game has taken it.
  const uint16_t request = flow ? uint16_t(base[flow + 76] << 8 | base[flow + 77]) : 0;
  const bool changing = flow && L32(base, flow + 64);
  const bool to_options = (request == 2 && L32(base, flow + 80) == kMatchOptsScene) ||
                          (changing && L32(base, flow + 92) == kOptionsScene);
  if (g_match_rules_presses && (to_options || !sc)) {
    if (!idle) ClearPressQueue();
    // A slow transition or a null current scene gets time to finish, but can't leave the boot armed.
    if (now >= g_match_rules_at + 2 * kMatchRulesWait) FinishMatchRulesOpen(base, "Options transition timed out");
    return;
  }
  if (g_match_rules_presses && now < g_match_rules_at) return;
  // sub_829C2938 skips A and B while the rows child's +136 is zero (sub_828F72C0). The child offset in the log
  // is just where the rows were allocated. Wait for the actual input gate, and for a physical A/B to be released.
  const bool ready = child >= 0x10000 && L32(base, child + 136) && idle &&
                     !(buttons & 0x3000) && !request && !changing;
  if ((!g_match_rules_presses && now >= g_match_rules_at) ||
      (g_match_rules_presses && (!ready || g_match_rules_presses >= kMatchRulesPresses))) {
    FinishMatchRulesOpen(base, g_match_rules_presses ? "Options did not open" : "MATCH OPTIONS never became ready");
    return;
  }
  if (!ready) return;
  if (!g_match_rules_presses) {
    const uint32_t weight = L32(base, child + 220), rounds = L32(base, child + 224);
    if (weight < 0x10000 || rounds < 0x10000) return;
    for (uint32_t k = 0; k < 5; ++k) g_mo_keys[k] = uint8_t(L32(base, child + 244 + 4 * k));
    g_mo_weight = int32_t(L32(base, weight));
    g_mo_rounds = int32_t(L32(base, rounds));
    REXLOG_INFO("[menus] MATCH OPTIONS at Y: child scene+{:X}, weight {} rounds {} keys {} {} {} {} {}", child - sc,
                g_mo_weight, g_mo_rounds, g_mo_keys[0], g_mo_keys[1], g_mo_keys[2], g_mo_keys[3], g_mo_keys[4]);
    if (!OpenMatchRules(base)) {
      FinishMatchRulesOpen(base, "could not re-point flow parents");
      return;
    }
    g_mo_seed = true;
  } else {
    REXLOG_INFO("[menus] MATCH RULES: retrying B ({}/{})", g_match_rules_presses, kMatchRulesPresses - 1);
  }
  ++g_match_rules_presses;
  g_match_rules_at = now + kMatchRulesWait;
  Queue({0x2000});   // B: the game's own "back", now to our screen
}

// ---- hooks

// Main menu: next scene. THQube (top index 8) -> run the stock OPTIONS row (7) path, with the boot flag set. The stock
// handler also picks the scene's flow node from the row; storing only the Options scene id left THQube's node
// (0x31EB227A), which the Options scene does not have (null read in sub_82977C10, gm-cycle-4 / gs-2 / gs-4).
extern "C" REX_FUNC(sub_82936DF8) {
  uint32_t self = ctx.r3.u32;
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t top = flow ? base[flow + 0x74 + kMainTopKey] : 0xFF;
  // Every way into the Options scene (our row, the stock OPTIONS row) loads the edited script: the flow table
  // needs its extra layout slots first. Without them the scene would crash, so the screen goes off (stock route).
  const bool flow_ok = Active() && PatchFlow(base);
  const auto visible = top;
  constexpr uint8_t routes[] = {0,5,7,4,2,8,3,6,1};
  const bool ordered = ufc3_tscreen::ordered_main && visible < 9;
  if (ordered) {
    top = routes[visible];
    base[flow + 0x74 + kMainTopKey] = uint8_t(top);
    REXLOG_INFO("[order] visible {} route {}", visible, top);
  }
  // GP1: paired MAIN_MENU events carry the destination's flow node. Let the original
  // dispatcher see that destination's coordinates and restore the visible cursor for Back.
  // 0x34/35 are read by sub_82936DF8 via sub_828EFCD0. Never write the mode or a scene id.
  if (flow && g_gp1_route) {
    auto* cursor = base + flow + 0x74 + kMainTopKey;
    const uint8_t sub = cursor[1];
    struct Link { uint8_t main, child; };
    constexpr Link links[] = {{5, 3}, {7, 5}};
    for (const auto& link : links) {
      if (top != link.main && !(top == 1 && sub == link.child)) continue;
      cursor[0] = top == 1 ? link.main : 1;
      cursor[1] = link.child;
      __imp__sub_82936DF8(ctx, base);
      cursor[0] = static_cast<uint8_t>(visible);
      cursor[1] = sub;
      REXLOG_INFO("[GP1] menu {}/{} -> scene {:08X}", top, uint32_t(sub), L32(base, self + kNextSceneOff));
      return;
    }
  }
  // THQube row: our screen, tab 1. TITLES row (SHOP): always the title manager (titles_screen.h turns the SHOP scene
  // into it); picking the row switches ufc3_titles on (default on since 12-05; off only from the command line).
  if (top == kShopIndex && flow_ok && rex::cvar::GetFlagByName("ufc3_titles") != "true")
    rex::cvar::SetFlagByName("ufc3_titles", "true");
  const bool ours = top == kThqubeIndex && flow_ok;
  if (ours) {
    base[flow + 0x74 + kMainTopKey] = kOptionsIndex;
    g_boot_tab = 1;
    g_lb_state = 0;
    g_from_row = visible;
  }
  // LEGEND FIGHTS row (2, the old Xbox LIVE row): the SHOP row's path (its scene and flow node; LIVE's node read null,
  // lf-screen-7), cursor back on 2 after, so titles_screen.h's route tells the rows apart and opens legend mode.
  const bool legends = top == kLegendIndex && flow_ok && ufc3_tscreen::g_legend_rows && ufc3_tscreen::LegendMenuOn();
  if (legends) base[flow + 0x74 + kMainTopKey] = kShopIndex;
  __imp__sub_82936DF8(ctx, base);
  if (ordered && !ours) base[flow + 0x74 + kMainTopKey] = uint8_t(visible);
  if (legends) {
    base[flow + 0x74 + kMainTopKey] = uint8_t(visible);
    REXLOG_INFO("[menus] main menu row {} -> LEGEND FIGHTS (SHOP path, scene {:08X})", top,
                L32(base, self + kNextSceneOff));
  }
  if (ours) {
    g_boot = true;
    REXLOG_INFO("[menus] main menu row {} -> GAMEPLAY SETTINGS tab {} (stock OPTIONS path, scene {:08X})", top,
                g_boot_tab.load(), L32(base, self + kNextSceneOff));
  } else if (Trace()) {
    REXLOG_INFO("[menus] main menu: top {} -> scene {:08X}", top, L32(base, self + kNextSceneOff));
  }
}

// Scene object: script name from a scene id. First call = boot: apply the saved settings.
extern "C" REX_FUNC(sub_82976C88) {
  LoadOnce();
  uint32_t obj = ctx.r3.u32, id = ctx.r4.u32;
  // Returning from More Modes: IsBootTopMenu needs empty child cursors.
  // More Modes now occupies row 8, which has no native IsBootMenu match.
  if (id == 0xFAF0CA5B && ufc3_tscreen::ordered_main) {
    const auto flow = L32(base, kFlowPtr);
    if (flow && base[flow + 0x74 + kMainTopKey] == 8 && base[flow + 0x75 + kMainTopKey] != 255) {
      std::memset(base + flow + 0x75 + kMainTopKey, 0xff, 3);
      REXLOG_INFO("[order] return from More Modes to top");
    }
  }
  __imp__sub_82976C88(ctx, base);
  if (Trace()) REXLOG_INFO("[menus] scene {:08X} -> '{}'", id, GuestStr(base, obj + 0x88, 64));
}

// OPT_GTAB's label 0 uses action 6 to set the opening pip clips on selecttab_1. The cursor setter commits both
// indices, so the LB/RB change conditions (15/16) do not play those clips. Set them the same way action 6 does
// (sub_8295AF80 at 0x8295B1E4), on our loaded OPT_ta1 layout.
inline bool SetTabPips(const PPCContext& parent, uint8_t* base, uint32_t screen) {
  namespace ts = ufc3_tscreen;
  const uint32_t layout = ts::Call(sub_8295C228, parent, base, screen, ts::GuestA(base, "OPT_ta1"));
  if (!layout) return false;
  const uint32_t widget = ts::Call(sub_82B31250, parent, base, layout, 0, ts::GuestA(base, "selecttab_1"));
  if (widget == UINT32_MAX) return false;
  constexpr const char* clips[] = {"wc00_00gra_notsel", "wc00_01gra_notsel", "wc00_02gra_notsel", "wc00_03gra_sel"};
  static_assert(std::size(clips) == kNumTabs);
  constexpr uint32_t kAction6Frame = 0x8217AB68;   // stock action 6 passes this float in both f1 and f2
  const uint32_t bits = L32(base, kAction6Frame);
  float frame;
  std::memcpy(&frame, &bits, sizeof(frame));
  bool ok = true;
  for (const char* name : clips) {
    const uint32_t clip = ts::GuestA(base, name);
    if (!clip) return false;
    PPCContext ctx = parent;
    ctx.r1.u64 = ts::Sp(parent);
    ctx.r3.u64 = screen;
    ctx.r4.u64 = clip;
    ctx.r5.u64 = layout;
    ctx.r6.u64 = widget;
    ctx.r9.u64 = 0;
    ctx.f1.f64 = ctx.f2.f64 = frame;
    sub_82921A28(ctx, base);
    ok &= ctx.r3.u32 != 0;
  }
  return ok;
}

// The bar's control 0 may not exist at SetParam (crf-flash2). CornerTick runs after label 0's own pip setup.
inline bool SetTabBar(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  static int tries = 0;
  const uint32_t bar = Call(ctx, base, __imp__sub_82921780, screen, uint32_t(kFirstCont + kNumTabs));
  uint32_t row = bar ? Call(ctx, base, __imp__sub_82921030, bar, 0u) : 0;   // a list's control 0 = its cursor
  if (!row) {   // (a row +56 == kNumTabs gate never passed with the real pack: menus1204-a)
    if (Trace() && tries++ % 60 == 0)
      REXLOG_INFO("[menus] waiting for tab bar {:08X} row {:08X}", bar, row);
    return false;
  }
  Call(ctx, base, __imp__sub_82926D10, row, uint32_t(kNumTabs - 1), 1);
  if (!SetTabPips(ctx, base, screen)) REXLOG_WARN("[menus] MATCH RULES: could not set OPT_GTAB opening pips");
  REXLOG_INFO("[menus] opened on tab {}: CornerTick tab bar {:08X} row {:08X}", kNumTabs, bar, row);
  return true;
}

// Options: SetParam (stock rows from the settings), then ours from the cvars while booted. B (cancel) runs it too.
extern "C" REX_FUNC(sub_82A45420) {
  uint32_t screen = ctx.r3.u32;
  __imp__sub_82A45420(ctx, base);
  if (g_boot) {
    FillRows(ctx, base, screen, false);
    if (g_boot_tab == kNumTabs && (g_lb_state == 0 || g_lb_state == 2)) {
      if (g_open_tab_rows || g_lb_state == 2) {   // opened on the last tab: CornerTick sets the bar and pips
        g_lb_state = 2;
      } else {
        g_lb_at = GetTickCount64() + 900;   // after the window's start animation
        g_lb_state = 1;
      }
    }
    g_open_tab_rows = false;
  }
}

// Options: script calls. Ours are answered here; everything else goes to the game.
extern "C" REX_FUNC(sub_82A474E0) {
  std::string call = GuestStr(base, ctx.r7.u32);
  if (Trace() && call.rfind("IsPauseJumpRequest", 0) != 0 && call.rfind("IsChangeTheme", 0) != 0)
    REXLOG_INFO("[menus] options call '{}' (boot {})", call, g_boot.load());
  if (call.rfind("IsGameSettingsBoot", 0) == 0) {
    ctx.r3.u64 = g_boot ? 1 : 0;
    return;
  }
  if (call.rfind("IsGameSettingsOpenTab(", 0) == 0) {   // the opening label's tab rows: 1 or the last tab
    const int t = std::atoi(call.c_str() + 22), open = g_boot_tab == kNumTabs ? kNumTabs : 1;
    if (g_boot) g_open_tab_rows = true;
    // The RULES rows are the label's tail, after SetParam (which queued the old LB press, state 1): drop that LB, the
    // tab bar's CornerTick sets the bar instead.
    if (g_boot && t == kNumTabs && open == kNumTabs && (g_lb_state == 0 || g_lb_state == 1)) g_lb_state = 2;
    ctx.r3.u64 = g_boot && t == open ? 1 : 0;
    return;
  }
  if (call.rfind("IsNotGameSettingsBoot", 0) == 0) {  // the stock enter row (top list intro), only when not booted
    ctx.r3.u64 = g_boot ? 0 : 1;
    return;
  }
  if (g_boot && call.rfind("UpdateSound", 0) == 0) {  // our 3-row TITLES tab is a copy of the SOUND OPTIONS rows
    ctx.r3.u64 = 1;
    return;
  }
  if (call.rfind("StoreGameSettings", 0) == 0) {
    if (g_boot) StoreRows(ctx, base, ctx.r3.u32);
    ctx.r3.u64 = 1;
    return;
  }
  // Every frame (tab bar label 0; the name is from the removed Y switch, packs keep calling it): a last-tab opening.
  if (call.rfind("CornerTick", 0) == 0) {
    if (g_boot && g_lb_state == 2 && SetTabBar(ctx, base, ctx.r3.u32)) g_lb_state = 3;
    ctx.r3.u64 = 0;
    return;
  }
  if (call.rfind("ResetGameSettings", 0) == 0) {
    if (g_boot) {
      FillRows(ctx, base, ctx.r3.u32, true);
      REXLOG_INFO("[menus] ResetGameSettings: rows to stock (saved on A)");
    }
    ctx.r3.u64 = 1;
    return;
  }
  __imp__sub_82A474E0(ctx, base);
}

// Main menu list setup: with THQube offline (menu+0x1A8 == 0) it drops item 8 from MAIN_TOP_LIST
// (sub_8296AC98(list, 8)). Keep the row while our screen owns it.
extern "C" REX_FUNC(sub_829383A8) {
  if (Active() && GuestStr(base, ctx.r4.u32) == "MAIN_TOP_LIST") {
    if (Trace()) REXLOG_INFO("[menus] main menu: keeping row 8 (GAMEPLAY SETTINGS)");
    return;
  }
  __imp__sub_829383A8(ctx, base);
}

// Options: scene events. Leaving the scene ends the boot; the main-menu cursor goes back to our row.
extern "C" REX_FUNC(sub_82A45160) {
  std::string ev = GuestStr(base, ctx.r4.u32);
  if (Trace()) REXLOG_INFO("[menus] options event '{}' (boot {})", ev, g_boot.load());
  if (ev == "PREV_SCENE" && g_boot) {
    g_boot = false;
    uint32_t flow = L32(base, kFlowPtr);
    if (flow && !g_fight_mode) base[flow + 0x74 + kMainTopKey] = uint8_t(g_from_row.load());
  }
  __imp__sub_82A45160(ctx, base);
  if (g_mo_seed) SeedMatchOptions(base);   // after our screen's own exit writes, before MATCH OPTIONS is built
}

// Text lookup (titles.h's sub_82B29CB0 hook, chained like venue_text.h): our labels' keys (GSm<nnnn>, only in our
// script edit) -> our text. The Options screen shows list text only through this lookup.
inline void (*g_prev_text)(PPCContext& ctx, uint8_t* base, uint32_t hash) = nullptr;
inline uint32_t Fnv1Key(const char* k) {  // ytx key hash (FNV-1)
  uint32_t h = 0x811C9DC5;
  for (; *k; ++k) h = (h * 0x01000193u) ^ uint8_t(*k);
  return h;
}
inline void OnText(PPCContext& ctx, uint8_t* base, uint32_t hash) {
  if (g_prev_text) g_prev_text(ctx, base, hash);

  static const std::unordered_map<uint32_t, const char*> table = [] {
    std::unordered_map<uint32_t, const char*> t;
    for (const Text& x : kTexts) t[x.hash] = x.text;
    return t;
  }();
  // MATCH OPTIONS: the Y (and X) prompts are in the button legend (LegendExtra below); the help ticker stays stock.
  auto it = table.find(hash);
  if (g_fight_mode && it != table.end() && Active()) {   // MATCH RULES: own header and tab-bar help
    const std::string t = it->second;
    const char* f = t == "GAMEPLAY SETTINGS" ? "CUSTOM MATCH RULES"
                  : t.rfind("LB / RB", 0) == 0 ? "A: use for this fight (rules are kept). B: no change. X: all back to normal. Saved defaults: GAMEPLAY SETTINGS."
                                                : nullptr;
    if (f) {
      if (uint32_t g = ufc3_tscreen::GuestW(base, f)) ctx.r3.u64 = g;
      return;
    }
  }
  // main-menu help lines of our two rows (the dead SHOP / THQube texts)
  static const uint32_t kShopHelp = Fnv1Key("THmm006"), kThqubeHelp = Fnv1Key("THmm010"),
                        kLiveHelp = Fnv1Key("THmm003"), kLiveHelp2 = Fnv1Key("THmm004");
  if ((hash == kShopHelp || hash == kThqubeHelp || hash == kLiveHelp || hash == kLiveHelp2) && Active()) {
    const char* t = hash == kShopHelp     ? "Champions, belts and title defenses for UFC and PRIDE."
                    : hash == kThqubeHelp ? "Gameplay sliders, CPU, custom rules and title settings."
                                          : "Fight the career legends, staged the way career mode has them.";
    if (uint32_t g = ufc3_tscreen::GuestW(base, t)) ctx.r3.u64 = g;
    return;
  }
  if (Trace() && g_boot) {
    static std::atomic<int> n{0};
    if (n.fetch_add(1) < 300)
      REXLOG_INFO("[menus] text {:08X} from {:08X}{}", hash, uint32_t(ctx.lr), it != table.end() ? " (ours)" : "");
  }
  if (it == table.end() || !Active()) return;
  if (uint32_t g = ufc3_tscreen::GuestW(base, it->second)) ctx.r3.u64 = g;
}
inline const bool kMenusTextHook = (g_prev_text = ufc3_titles::g_text_override, ufc3_titles::g_text_override = &OnText,
                                    true);
// The title manager's SHOP route (titles_screen.h) also runs when our screen data is in (no test switch needed).
inline const bool kTitlesRoute = (ufc3_tscreen::g_menu_route = &Active, true);

// Pad listener (bare_knuckle.h's XamInputGetState hook, chained): the one LB press of a last-tab opening.
inline void (*g_prev_pad)(uint8_t*, uint32_t, uint32_t) = nullptr;
inline void TraceScenes(uint8_t* base) {   // RESEARCH (ufc3_menus_trace): every scene object change + flow nodes
  static uint32_t last = 0;
  static bool dumped = false;
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t sc = flow ? L32(base, flow + 16) : 0;
  if (sc && sc != last) {
    last = sc;
    REXLOG_INFO("[menus] scene obj {:08X} vt {:08X} +4 {:08X} +0x100 {:08X} name '{}'", sc, L32(base, sc), L32(base, sc + 4),
                L32(base, sc + 0x100), GuestStr(base, sc + 0x88, 32));
  }
  if (!dumped && flow) {
    uint32_t g = L32(base, flow + 96), h = g ? L32(base, g) : 0;
    if (h) {
      dumped = true;
      uint32_t nodes = L32(base, h), n = L32(base, h + 4);
      for (uint32_t i = 0; i < n; ++i) {
        uint32_t nd = nodes + 80 * i;
        uint32_t a = L32(base, nd), b = L32(base, nd + 4);
        if (a == 0xC45702A0 || b == 0xC45702A0 || a == kOptionsScene || b == 0xFAF0CA5B)
          REXLOG_INFO("[menus] flow node {}: {:08X} {:08X} {:08X} {:08X} {:08X} {:08X}", i, a, b, L32(base, nd + 8),
                      L32(base, nd + 12), L32(base, nd + 16), L32(base, nd + 20));
      }
    }
  }
}
// The belts X can name on MATCH OPTIONS: those the WEIGHT CLASS row's class has (row index: see OPEN WEIGHT below).
constexpr uint32_t kMoRowsVt = 0x82107F88, kMoWeight = 248;
inline std::atomic<int> g_mo_count{0};   // the row's value count at the last screen enter (8 UFC / 5 PRIDE rules)
inline bool BeltFits(uint8_t* base, uint32_t child, int promo) {
  const int n = g_mo_count;
  if (!n || !child || L32(base, child) != kMoRowsVt) return false;
  static constexpr int kPrideRow[4] = {4, 3, 2, 0};   // LW WW MW HW
  const int i = int32_t(L32(base, child + kMoWeight));
  int cls = -1;                                       // RANDOM / OPEN WEIGHT: known once the fighters are picked
  if (!ufc3_ow::g_menu_on && i >= 0 && i < n - 1) cls = n == 5 ? kPrideRow[i] : 6 - i;
  return ufc3_titles::PromoFits(promo, cls, n == 5);
}
// The X cycle: NO, YES (the venue's belt), then each belt that fits.
inline int NextTitleChoice(uint8_t* base, uint32_t child, int v) {
  using ufc3_titles::kOverrideBelt;
  if (v == 0 || v == 2) return 1;
  for (v = v == 1 ? kOverrideBelt : v + 1; v < kOverrideBelt + ufc3_titles::kPromos; ++v)
    if (BeltFits(base, child, v - kOverrideBelt)) return v;
  return 0;
}
// A class without the named belt: back to NO, never to a belt the player did not name.
inline void CheckBelt(uint8_t* base, uint32_t child) {
  const int promo = ufc3_titles::ExplicitPromo();
  if (promo < 0 || !g_mo_count || L32(base, child) != kMoRowsVt || BeltFits(base, child, promo)) return;
  ufc3_titles::g_override = 0;
  REXLOG_INFO("[menus] MATCH OPTIONS: no {} belt in this weight class, TITLE FIGHT back to NO",
              ufc3_titles::kPromoName[promo]);
}
inline void WatchScenes(uint8_t* base, uint32_t state) {
  static uint32_t last_vt = 0;
  static uint16_t last_b = 0;
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t sc = flow ? L32(base, flow + 16) : 0;
  if (sc < 0x10000) sc = 0;
  uint32_t vt = sc ? L32(base, sc) : 0;
  const uint16_t b = uint16_t(base[state + 4] << 8 | base[state + 5]);
  const uint64_t now = GetTickCount64();
  g_scene_vt = vt;
  udb_wall::tick(base,vt,now);
  if (g_fight_active && ufc3_bk::InMatch()) g_fought = true;
  if (vt != last_vt) {
    last_vt = vt;
    // after the fight: SELECT FIGHTER (results screen) or a new MATCH OPTIONS ends the per-fight rules. A REMATCH goes
    // straight back in with the whole match setup, stock MATCH OPTIONS values included (no fight load, no match
    // start: gs-mr17), so it keeps them too.
    if ((vt == kMatchOptsVt || vt == kSelectFighterVt) && g_fought) {
      RestoreDefaults(base, "after the fight");
    }
    if ((vt == kMatchOptsVt || vt == kSelectFighterVt) && ufc3_titles::g_override_used.exchange(false) &&
        ufc3_titles::g_override.exchange(0))
      REXLOG_INFO("[menus] TITLE FIGHT back to NO (after the fight)");
    if (vt == kMainMenuVt && ufc3_titles::g_override.exchange(0))
      REXLOG_INFO("[menus] TITLE FIGHT back to NO (main menu)");
    if (vt == kMatchOptsVt || vt == kSelectFighterVt || vt == kMainMenuVt) ufc3_titles::g_explicit_belt = -1;
    if (vt == kMatchOptsVt && g_fight_mode && !g_boot) {   // back on MATCH OPTIONS from MATCH RULES
      RestoreParents(base);
      g_fight_mode = false;
      g_mo_seed = false;
      g_mo_check_at = GetTickCount64() + 1000;
    }
    if (vt == kMainMenuVt) {
      RestoreParents(base);
      g_fight_mode = false;
      g_mo_seed = false;
      RestoreDefaults(base, "main menu");
      ufc3_rules::PopFightRules(base, "main menu");   // a career encounter fight left without a result
      if (ufc3_ow::g_menu_on.exchange(false)) REXLOG_INFO("[menus] OPEN WEIGHT off (main menu)");
    }
  }
  if (g_mo_check_at && vt == kMatchOptsVt && GetTickCount64() >= g_mo_check_at) {
    g_mo_check_at = 0;
    uint32_t c = MoChild(base, sc);
    if (c) REXLOG_INFO("[menus] MATCH OPTIONS back: weight {} rounds {} keys {} {} {} {} {} (saved {} {} / {} {} {} {} {})",
                       int32_t(L32(base, L32(base, c + 220))), int32_t(L32(base, L32(base, c + 224))),
                       int32_t(L32(base, c + 244)), int32_t(L32(base, c + 248)), int32_t(L32(base, c + 252)),
                       int32_t(L32(base, c + 256)), int32_t(L32(base, c + 260)), g_mo_weight, g_mo_rounds, g_mo_keys[0],
                       g_mo_keys[1], g_mo_keys[2], g_mo_keys[3], g_mo_keys[4]);
  }
  if (vt == kMatchOptsVt && ufc3_vt::Active()) {
    base[state + 4] &= 0x3F;  // no title or custom rules override in this preset
    if (ufc3_titles::g_override.exchange(0)) REXLOG_INFO("[menus] TITLE FIGHT back to NO (VALE TUDO)");
    uint32_t rows = MoChild(base,sc);
    if (rows && L32(base,rows)==0x82107F88) {
      uint32_t row = L32(base,rows+128);
      if (row==1 || row==2 || row==4) {
        base[state+5] &= 0xF3;
        base[state+8] = base[state+9] = 0;
      }
    }
    last_b = b;
    return;
  }
  const bool y_down = (b & 0x8000) && !(last_b & 0x8000);
  const bool x_down = (b & 0x4000) && !(last_b & 0x4000);
  last_b = b;
  bool idle;
  {
    std::lock_guard<std::mutex> lk(g_q_mutex);
    idle = g_queue.empty();
  }
  // Y on our screen has no job (the RED / BLUE switch is gone); it stays ours as before, so it reaches nothing stock.
  if (y_down && g_boot && vt != kMatchOptsVt && !g_match_rules_from && Active()) base[state + 4] &= 0x7F;
  uint32_t child = vt == kMatchOptsVt ? MoChild(base, sc) : 0;
  if (y_down && vt == kMatchOptsVt && Active()) {
    if (!g_match_rules_from && !g_boot && idle) {
      g_match_rules_from = sc;
      g_match_rules_at = now + kMatchRulesWait;
    }
    base[state + 4] &= 0x7F;   // Y belongs to MATCH RULES, including while its first press is pending
  }
  WatchMatchRulesOpen(base, flow, sc, vt, child, idle, b, now);
  if (flow && !g_fight_mode && g_saved_parent_mo) RestoreParents(base);
  if (g_mo_seed && vt != kMatchOptsVt) SeedMatchOptions(base);   // away on our screen
  // X on MATCH OPTIONS (titles on): this fight's TITLE FIGHT, NO -> YES (the venue's belt) -> UFC / PRIDE / WEC /
  // STRIKEFORCE, those the weight class has (titles.h g_override; owner 12-05: a title fight only when the player asks
  // for one). The legend names the choice (LegendExtra); the venue screen header reads "<CLASS> CHAMPIONSHIP" for a
  // title fight, with the promotion for a named belt.
  if (x_down && child && !g_boot && !g_match_rules_from && idle && Active() && REXCVAR_GET(ufc3_titles)) {
    const int v = NextTitleChoice(base, child, ufc3_titles::g_override.load());
    ufc3_titles::g_override = v;
    ufc3_titles::g_override_used = false;
    base[state + 4] &= uint8_t(~0x40);   // the X itself must not reach the game
    REXLOG_INFO("[menus] MATCH OPTIONS X: TITLE FIGHT {}", ufc3_titles::OverrideLabel(v));
  }
}
inline void OnPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (g_prev_pad) g_prev_pad(base, user, state);
  if (user == 0 && Trace()) TraceScenes(base);
  if (user == 0) WatchScenes(base, state);
  if (user != 0) return;
  if (g_lb_state == 1 && GetTickCount64() >= g_lb_at) {   // last-tab opening: one LB
    g_lb_state = 3;
    Queue({0x100});
  }
  // the press queue
  std::lock_guard<std::mutex> lk(g_q_mutex);
  if (g_queue.empty()) return;
  const uint16_t cur = g_queue.front();
  const uint64_t now = GetTickCount64();
  if (!g_q_down && g_q_polls == 0) {
    g_q_down = true;
    g_q_at = now;
  }
  ++g_q_polls;
  if (g_q_down) {
    uint16_t b = uint16_t(base[state + 4] << 8 | base[state + 5]) | cur;
    base[state + 4] = uint8_t(b >> 8);
    base[state + 5] = uint8_t(b);
    S32(base, state, L32(base, state) + 1);   // a new packet number: the game sees a change
    if (g_q_polls >= 3 && now - g_q_at >= 250) {
      g_q_down = false;
      g_q_polls = 1;
      g_q_at = now;
    }
    return;
  }
  S32(base, state, L32(base, state) + 1);
  if (g_q_polls >= 4 && now - g_q_at >= 250) {   // released long enough: next press
    g_q_polls = 0;
    g_queue.erase(g_queue.begin());
    if (Trace()) REXLOG_INFO("[menus] injected {:04X}", cur);
  }
}
// Match start (titles.h hook, before the stock code): a match ran on the per-fight rules.
inline void OnMatchStart(uint8_t*) {
  if (g_fight_active && !g_fought.exchange(true)) REXLOG_INFO("[menus] MATCH RULES: match start on the per-fight rules");
}
inline const bool kMenusMatchHook = (ufc3_titles::g_on_match_start = &OnMatchStart, true);
// MATCH OPTIONS button legend: "(Y) CUSTOM RULES" and, with titles on, "(X) TITLE FIGHT: <choice>", with the game's
// own button icons (tags as in the SELECT FIGHTER hints, attire_pick.h).
inline const char* LegendExtra(uint32_t) {
  if (g_scene_vt != kMatchOptsVt || g_boot || !Active()) return nullptr;
  static std::string t;
  if (ufc3_vt::Active()) return "VALE TUDO   BARE KNUCKLE  ";
  t = "<&Triangle_Y>CUSTOM RULES  ";
  if (REXCVAR_GET(ufc3_titles))
    t.append("<&Squre_X>TITLE FIGHT: ").append(ufc3_titles::OverrideLabel(ufc3_titles::g_override.load())).append("  ");
  return t.c_str();
}
inline const bool kMenusLegendHook = (ufc3_attire::g_legend_extra = &LegendExtra, true);
inline const bool kMenusPadHook = (g_prev_pad = ufc3_bk::g_on_pad, ufc3_bk::g_on_pad = &OnPad, true);
// R3 (bare_knuckle.h): the hands are remembered in game_settings.txt like the rules.
inline void OnHands(int) {
  if (Active()) Save();
}
inline const bool kMenusHandsHook = (ufc3_bk::g_on_hands = &OnHands, true);

// OPEN WEIGHT on MATCH OPTIONS' WEIGHT CLASS row (QUEUE OW-MENU-VALUE; it sets ufc3_ow::g_menu_on). The rows child
// (vtable 0x82107F88) keeps the row at +248 (row +128 == 1) as an index into its texts at +1672 + 128*i: UFC BW FW LW
// WW MW LHW HW RANDOM, PRIDE LW WW MW HW RANDOM (generic.ytx 5A770ADD). Its update sub_8299FA90 steps it with a wrap and
// shows it in text slots 10 / 17 (vtable +124); sub_8299E2A8 sets them when the screen is built. OPEN WEIGHT sits
// between RANDOM and the lightest class: the index then rests on HW (the class SELECT FIGHTER opens on; flow cursor
// key 4) and the two slots show our text.
constexpr uint32_t kMoWeightText = 1672;   // kMoRowsVt, kMoWeight: above WatchScenes
inline std::atomic<int> g_ow_count{0};   // the row's value count when OPEN WEIGHT was picked (8 UFC / 5 PRIDE)
inline void SetWeightText(PPCContext& ctx, uint8_t* base, uint32_t child, uint32_t str) {
  PPCContext saved = ctx;
  for (uint32_t slot : {10u, 17u}) {
    ctx.r3.u64 = child;
    ctx.r4.u64 = slot;
    ctx.r5.u64 = str;
    ctx.ctr.u64 = L32(base, L32(base, child) + 124);
    REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  }
  ctx = saved;
}
inline void ShowOpenWeight(PPCContext& ctx, uint8_t* base, uint32_t child) {
  if (uint32_t g = ufc3_tscreen::GuestW(base, "OPEN WEIGHT")) SetWeightText(ctx, base, child, g);
}
// The row's pip strip (one yellow bar per value). The stock step lights the new value's pip and unlights the old one
// (sub_8299FA90 at 0x8299FFD8: sprintf(buf, 32, fmt, row - 1, value) with fmt 0x821081B8 = light, 0x821081CC = unlight,
// then vtable +120(child, buf, ?, 1, 0, f1 = [0x82139DDC])). Our index rewrite runs after that, so the stock-lit pip
// has to be put right after each rewrite (player report 12-03: several yellow bars after RIGHT past OPEN WEIGHT).
// The screen enter (sub_8299EAB0, 0x8299F028 loop) builds each row's strip: 'wc%02d_%02dgra' with count - 1 (layout
// for that many bars), then '_on' for the first count of 10 bars and '_off' for the rest, then '_sel' on the stored
// value and '_notsel' on the others. OPEN WEIGHT gets its own bar: the spare one after RANDOM (index n = 8 UFC /
// 5 PRIDE), shown at the screen enter with the strip laid out for n + 1 bars, lit while OPEN WEIGHT is picked
// (owner 12-03). WEIGHT CLASS is strip row 0.
constexpr uint32_t kPipLayoutFmt = 0x82108180, kPipOnFmt = 0x82108190, kPipLightFmt = 0x821081B8,
                   kPipUnlightFmt = 0x821081CC, kPipSpeed = 0x82139DDC;
constexpr uint32_t kRulesModePtr = 0x834458F8;   // [ ] mode object; vt+36 != 0 = PRIDE rules (belt_marks.h)
// Plays a named layout animation (guest string) on the rows child.
inline void PlayAnim(PPCContext& ctx, uint8_t* base, uint32_t child, uint32_t name) {
  PPCContext saved = ctx;
  uint32_t bits = L32(base, kPipSpeed);
  float speed;
  std::memcpy(&speed, &bits, 4);
  ctx.r3.u64 = child;
  ctx.r4.u64 = name;
  ctx.r5.u64 = L32(base, child);
  ctx.r6.u64 = 1;
  ctx.r7.u64 = 0;
  ctx.f1.f64 = double(speed);
  ctx.ctr.u64 = L32(base, L32(base, child) + 120);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  ctx = saved;
}
inline void PipAnim(PPCContext& ctx, uint8_t* base, uint32_t child, uint32_t fmt, int32_t value, uint32_t strip = 0) {
  static uint32_t buf = 0;
  if (!buf) buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(64);
  if (!buf || value < 0 || value > 9) return;
  PPCContext saved = ctx;
  ctx.r3.u64 = buf;
  ctx.r4.u64 = 32;
  ctx.r5.u64 = fmt;
  ctx.r6.u64 = strip;   // strip row = row - 1: 0 WEIGHT CLASS, 1 ROUNDS
  ctx.r7.u64 = uint64_t(int64_t(value));
  sub_827A0878(ctx, base);
  ctx = saved;
  PlayAnim(ctx, base, child, buf);
}
inline void WeightPip(PPCContext& ctx, uint8_t* base, uint32_t child, int32_t value, bool light) {
  PipAnim(ctx, base, child, light ? kPipLightFmt : kPipUnlightFmt, value);
}
// The WEIGHT CLASS row's stock value count (classes + RANDOM): 8 UFC, 5 PRIDE; 0 if the mode object is missing.
inline int WeightCount(PPCContext& ctx, uint8_t* base) {
  const uint32_t mode = L32(base, kRulesModePtr);
  if (!mode) return 0;
  PPCContext saved = ctx;
  ctx.r3.u64 = mode;
  ctx.ctr.u64 = L32(base, L32(base, mode) + 36);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  const bool pride = ctx.r3.u32 != 0;
  ctx = saved;
  return pride ? 5 : 8;
}
inline void AfterWeightStep(PPCContext& ctx, uint8_t* base, uint32_t child, int32_t before) {
  if (L32(base, child) != kMoRowsVt || L32(base, child + 128) != 1) return;
  const int32_t after = int32_t(L32(base, child + kMoWeight));
  if (after == before) return;
  if (ufc3_ow::g_menu_on) {   // leaving OPEN WEIGHT (index on HW = n - 2): RIGHT -> the lightest class, LEFT -> RANDOM
    const int n = g_ow_count;
    const int32_t to = after == n - 1 ? 0 : n - 1;
    S32(base, child + kMoWeight, uint32_t(to));
    ufc3_ow::g_menu_on = false;
    WeightPip(ctx, base, child, after, false);   // the stock step lit RANDOM / the class below HW
    WeightPip(ctx, base, child, n, false);       // OPEN WEIGHT's own bar
    WeightPip(ctx, base, child, to, true);
    SetWeightText(ctx, base, child, child + kMoWeightText + 128 * uint32_t(to));
    REXLOG_INFO("[menus] MATCH OPTIONS: WEIGHT CLASS OPEN WEIGHT -> index {}", to);
    return;
  }
  int n = 0;
  if (after == 0 && before > 1) n = before + 1;        // RIGHT past RANDOM
  else if (before == 0 && after > 1) n = after + 1;    // LEFT past the lightest class
  if (!n) return;
  g_ow_count = n;
  ufc3_ow::g_menu_on = true;
  S32(base, child + kMoWeight, uint32_t(n - 2));
  WeightPip(ctx, base, child, after, false);     // the stock step lit the lightest class / RANDOM
  WeightPip(ctx, base, child, n, true);          // OPEN WEIGHT's own bar (after RANDOM)
  ShowOpenWeight(ctx, base, child);
  REXLOG_INFO("[menus] MATCH OPTIONS: WEIGHT CLASS -> OPEN WEIGHT ({}, select opens on HW)", n == 5 ? "PRIDE" : "UFC");
}

// CHAMPIONSHIP on MATCH OPTIONS: this fight's belt (titles.h CycleBelt / BeltLabel), below WEIGHT CLASS. The layout has
// six rows (cursor child+128 = 0..5, wrap 6 in sub_8299FA90), so row 2 (ROUNDS, value +244) scrolls between two rows:
// CHAMPIONSHIP while the cursor is on it or above, ROUNDS from there down. The stock update never sees the presses
// that belong to CHAMPIONSHIP, so the rounds value and the game's stores stay stock.
// Pads: sub_8279F778(0..3) +220 = this frame's presses, 1 / 10000 up, 2 / 20000 right, 4 / 40000 down, 8 / 80000 left.
// Child vtable: +124 text slot, +152 sound (0 cursor, 2 value), +296 nonzero = input blocked.
constexpr uint32_t kMoRounds = 244, kMoRoundsText = 1160, kMoRoundsRow = 2, kMoRoundsStrip = 1;
constexpr uint32_t kRoundsLabelSlot = 7, kRoundsLabelHash = 0x10AB7CA8, kTextManagerPtr = 0x8344A8AC;
constexpr uint32_t kPipOffFmt = 0x821081A4;
constexpr uint32_t kRow2RightAnim = 0x82108340, kRow2LeftAnim = 0x82108330;
constexpr uint32_t kPadPresses = 220, kPadUp = 0x10001, kPadRight = 0x20002, kPadDown = 0x40004, kPadLeft = 0x80008;
constexpr int kBeltNoClass = -2;         // RANDOM: no class to pick a belt for yet
inline bool g_belt_slot = false;         // row 2 shows CHAMPIONSHIP
inline uint32_t g_rounds_label = 0;      // our copy of the stock ROUNDS label
inline std::string g_belt_text;          // value shown
inline uint32_t g_belt_pad[4] = {}, g_belt_presses[4] = {};

inline uint32_t CallVt(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t off, uint32_t r4 = 0, uint32_t r5 = 0) {
  PPCContext saved = ctx;
  ctx.r3.u64 = obj;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  ctx.ctr.u64 = L32(base, L32(base, obj) + off);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  const uint32_t r = ctx.r3.u32;
  ctx = saved;
  return r;
}
inline bool BeltRowOn(uint8_t* base, uint32_t child) {
  return L32(base, child) == kMoRowsVt && g_rounds_label && Active() && REXCVAR_GET(ufc3_titles) &&
         !ufc3_vt::Active() && !ufc3_vt::Preparing();
}
// After the stock texts (sub_8299E2A8 leaves the labels' text page selected): keep the ROUNDS label to put it back.
inline void CaptureRoundsLabel(PPCContext& ctx, uint8_t* base, uint32_t child) {
  if (L32(base, child) != kMoRowsVt) return;
  const uint32_t mgr = L32(base, kTextManagerPtr);
  const uint32_t src = mgr ? Call(ctx, base, sub_82B29CB0, mgr, kRoundsLabelHash, 0) : 0;
  if (src < 0x10000) return;
  static uint32_t copy = 0;
  if (!copy) copy = REX_KERNEL_MEMORY()->SystemHeapAlloc(128);
  if (!copy) return;
  std::string text;
  uint32_t i = 0;
  for (; i < 63 && (base[src + 2 * i] || base[src + 2 * i + 1]); ++i) {
    base[copy + 2 * i] = base[src + 2 * i];
    base[copy + 2 * i + 1] = base[src + 2 * i + 1];
    text += base[src + 2 * i] ? '?' : char(base[src + 2 * i + 1]);
  }
  base[copy + 2 * i] = base[copy + 2 * i + 1] = 0;
  if (!g_rounds_label) REXLOG_INFO("[menus] MATCH OPTIONS: row 2 stock label '{}'", text);
  g_rounds_label = i ? copy : 0;
}
// Title class of the WEIGHT CLASS row: 0 HW .. 6 BW, -1 OPEN WEIGHT, kBeltNoClass RANDOM.
inline int BeltClass(PPCContext& ctx, uint8_t* base, uint32_t child) {
  if (ufc3_ow::g_menu_on) return -1;
  const int32_t i = int32_t(L32(base, child + kMoWeight));
  const int n = WeightCount(ctx, base);
  if (i < 0 || i >= n - 1) return kBeltNoClass;
  static constexpr int kPride[4] = {4, 3, 2, 0};   // LW WW MW HW
  return n == 5 ? kPride[i] : 6 - i;               // UFC: BW FW LW WW MW LHW HW
}
inline void SetRow2Value(PPCContext& ctx, uint8_t* base, uint32_t child, uint32_t str) {
  for (uint32_t slot : {8u, 18u}) CallVt(ctx, base, child, 124, slot, str);
}
inline void RefreshBelt(PPCContext& ctx, uint8_t* base, uint32_t child, bool force) {
  const int cls = BeltClass(ctx, base, child);
  const std::string text = cls == kBeltNoClass ? std::string("NON-TITLE") : ufc3_titles::BeltLabel(cls,ctx,base);
  if (!force && text == g_belt_text) return;
  g_belt_text = text;
  if (uint32_t g = ufc3_tscreen::GuestW(base, text)) SetRow2Value(ctx, base, child, g);
}
inline int RoundsCount(PPCContext& ctx, uint8_t* base) { return WeightCount(ctx, base) == 5 ? 4 : 3; }
inline void ShowBelt(PPCContext& ctx, uint8_t* base, uint32_t child) {
  g_belt_slot = true;
  if (uint32_t g = ufc3_tscreen::GuestW(base, "CHAMPIONSHIP")) CallVt(ctx, base, child, 124, kRoundsLabelSlot, g);
  RefreshBelt(ctx, base, child, true);
  const int n = RoundsCount(ctx, base);   // the bars are the rounds' own
  for (int i = 0; i < n; ++i) PipAnim(ctx, base, child, kPipOffFmt, i, kMoRoundsStrip);
}
inline void ShowRounds(PPCContext& ctx, uint8_t* base, uint32_t child) {
  g_belt_slot = false;
  const int32_t v = int32_t(L32(base, child + kMoRounds));
  CallVt(ctx, base, child, 124, kRoundsLabelSlot, g_rounds_label);
  SetRow2Value(ctx, base, child, child + kMoRoundsText + 128 * uint32_t(v));
  const int n = RoundsCount(ctx, base);
  for (int i = 0; i < n; ++i) {
    PipAnim(ctx, base, child, kPipOnFmt, i, kMoRoundsStrip);
    PipAnim(ctx, base, child, i == v ? kPipLightFmt : kPipUnlightFmt, i, kMoRoundsStrip);
  }
}
// Before the stock update, cursor on row 2: the presses for CHAMPIONSHIP. true = handled, and taken off the pads until
// BeltReleasePads.
inline bool BeltInput(PPCContext& ctx, uint8_t* base, uint32_t child) {
  if (!BeltRowOn(base, child) || L32(base, child + 128) != kMoRoundsRow) return false;
  uint32_t keys = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    g_belt_pad[i] = Call(ctx, base, sub_8279F778, i);
    g_belt_presses[i] = L32(base, g_belt_pad[i] + kPadPresses);
    keys |= g_belt_presses[i];
  }
  // the stock order: down before up, left before right
  const bool down = keys & kPadDown, up = !down && (keys & kPadUp);
  const bool left = keys & kPadLeft, right = !left && (keys & kPadRight);
  if (g_belt_slot ? (up || !(down || left || right)) : !up) return false;   // the stock update's
  if (CallVt(ctx, base, child, 296)) return false;
  if (!g_belt_slot) {
    CallVt(ctx, base, child, 152, 0);
    ShowBelt(ctx, base, child);
  } else if (down) {
    CallVt(ctx, base, child, 152, 0);
    ShowRounds(ctx, base, child);
  } else {
    const int cls = BeltClass(ctx, base, child);
    if (cls != kBeltNoClass) {
      CallVt(ctx, base, child, 152, 2);
      ufc3_titles::CycleBelt(cls, right ? 1 : -1);
      PlayAnim(ctx, base, child, right ? kRow2RightAnim : kRow2LeftAnim);
      RefreshBelt(ctx, base, child, true);
      REXLOG_INFO("[menus] MATCH OPTIONS: CHAMPIONSHIP -> {} (class {})", g_belt_text, cls);
    }
  }
  for (uint32_t i = 0; i < 4; ++i)
    S32(base, g_belt_pad[i] + kPadPresses, g_belt_presses[i] & ~(kPadUp | kPadRight | kPadDown | kPadLeft));
  return true;
}
inline void BeltReleasePads(uint8_t* base) {
  for (uint32_t i = 0; i < 4; ++i) S32(base, g_belt_pad[i] + kPadPresses, g_belt_presses[i]);
}
// After the stock update (and at the screen enter): what row 2 shows follows the cursor.
inline void AfterBelt(PPCContext& ctx, uint8_t* base, uint32_t child, uint32_t rounds) {
  if (L32(base, child) != kMoRowsVt) return;
  if (!BeltRowOn(base, child)) {
    if (g_belt_slot && !ufc3_vt::Active() && !ufc3_vt::Preparing()) ShowRounds(ctx, base, child);
    g_belt_slot = false;
    return;
  }
  const uint32_t row = L32(base, child + 128);
  if (row < kMoRoundsRow && !g_belt_slot) {
    ShowBelt(ctx, base, child);
  } else if (row > kMoRoundsRow && g_belt_slot) {
    ShowRounds(ctx, base, child);
  } else if (g_belt_slot && L32(base, child + kMoRounds) != rounds) {
    // DOWN from WEIGHT CLASS with LEFT / RIGHT in the same frame: the stock update stepped the hidden rounds
    S32(base, child + kMoRounds, rounds);
    ShowBelt(ctx, base, child);
  } else if (g_belt_slot) {
    RefreshBelt(ctx, base, child, false);   // another weight class
  }
}

}  // namespace ufc3_menus

REX_EXTERN(__imp__sub_8299E0B8);  // MATCH OPTIONS rows: init (fresh, or rebuilt from the game's stores on a return)
REX_EXTERN(__imp__sub_8299E2A8);  // MATCH OPTIONS rows: texts
REX_EXTERN(__imp__sub_8299FA90);  // MATCH OPTIONS rows: update (pad, value steps)
REX_EXTERN(__imp__sub_8299EAB0);  // MATCH OPTIONS rows: screen enter (cursor + every row's pip strip from the stores)

extern "C" REX_FUNC(sub_8299E0B8) {
  using namespace ufc3_menus;
  uint32_t child = ctx.r3.u32, owner = L32(base, child + 16);
  // [owner + 40] == 3: a fresh screen (from RULE_SELECT): no OPEN WEIGHT. Else a return (SELECT FIGHTER's B, MATCH
  // RULES) keeps it.
  if (L32(base, child) == kMoRowsVt && owner && L32(base, owner + 40) == 3 && ufc3_ow::g_menu_on.exchange(false))
    REXLOG_INFO("[menus] MATCH OPTIONS: fresh screen, OPEN WEIGHT off");
  g_belt_slot = false;
  __imp__sub_8299E0B8(ctx, base);
}
extern "C" REX_FUNC(sub_8299E2A8) {
  using namespace ufc3_menus;
  uint32_t child = ctx.r3.u32;
  __imp__sub_8299E2A8(ctx, base);
  CaptureRoundsLabel(ctx, base, child);
  if (g_belt_slot && BeltRowOn(base, child)) ShowBelt(ctx, base, child);
  if (L32(base, child) == kMoRowsVt && ufc3_ow::g_menu_on && int32_t(L32(base, child + kMoWeight)) == g_ow_count - 2)
    ShowOpenWeight(ctx, base, child);
}
// Screen enter: the stock strip build (see WeightPip) is done; add OPEN WEIGHT's bar after RANDOM, laid out as one
// more bar. A return that keeps OPEN WEIGHT stores HW, so the stock build lit HW: move the light to OPEN WEIGHT's bar.
extern "C" REX_FUNC(sub_8299EAB0) {
  using namespace ufc3_menus;
  uint32_t child = ctx.r3.u32;
  g_belt_slot = false;
  __imp__sub_8299EAB0(ctx, base);
  if (ufc3_vt::Preparing() && L32(base,child)==kMoRowsVt) {
    if (Trace()) REXLOG_INFO("[vt] setting fixed round and rules labels");
    PPCContext saved = ctx;
    for (uint32_t slot : {8u,18u,14u,20u}) {
      ctx.r3.u64 = child;
      ctx.r4.u64 = slot;
      ctx.r5.u64 = ufc3_tscreen::GuestW(base,slot==8 || slot==18 ? "1 X 30 MIN" : "VALE TUDO");
      ctx.ctr.u64 = L32(base,L32(base,child)+124);
      REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
    }
    ctx = saved;
  }
  if (L32(base, child) != kMoRowsVt) return;
  const int n = WeightCount(ctx, base);
  g_mo_count = n;
  if (!n) return;
  if (ufc3_vt::Preparing()) {
    g_ow_count=n;
    ufc3_ow::g_menu_on=true;
    S32(base,child+kMoWeight,uint32_t(n-2));
    ShowOpenWeight(ctx,base,child);
    REXLOG_INFO("[vt] Open Weight fixed on Match Options, count {}",n);
    return;
  }
  PipAnim(ctx, base, child, kPipLayoutFmt, n);   // layout for n + 1 bars
  PipAnim(ctx, base, child, kPipOnFmt, n);
  const bool ow = ufc3_ow::g_menu_on && g_ow_count == n && int32_t(L32(base, child + kMoWeight)) == n - 2;
  if (ow) WeightPip(ctx, base, child, n - 2, false);
  WeightPip(ctx, base, child, n, ow);
  REXLOG_INFO("[menus] MATCH OPTIONS: screen enter, OPEN WEIGHT bar {} shown ({})", n, ow ? "lit, kept" : "off");
  AfterBelt(ctx, base, child, L32(base, child + kMoRounds));
  CheckBelt(base, child);   // the rule set may have changed since X
}
extern "C" REX_FUNC(sub_8299FA90) {
  uint32_t child = ctx.r3.u32;
  int32_t before = int32_t(ufc3_menus::L32(base, child + ufc3_menus::kMoWeight));
  const uint32_t rounds = ufc3_menus::L32(base, child + ufc3_menus::kMoRounds);
  const bool taken = ufc3_menus::BeltInput(ctx, base, child);
  __imp__sub_8299FA90(ctx, base);
  if (taken) ufc3_menus::BeltReleasePads(base);
  ufc3_menus::AfterWeightStep(ctx, base, child, before);
  ufc3_menus::AfterBelt(ctx, base, child, rounds);
  ufc3_menus::CheckBelt(base, child);
}
