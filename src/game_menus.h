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
//   - CORNERS (Y on the screen): every YOUR / CPU pair row re-binds to its RED / BLUE corner cvars (Row alt_*) and is
//     relabelled; Y again goes back. The rows show one layer at a time, the values of both layers are kept in g_pending
//     until A (store both) / B (drop both) / X (both to stock). The pad listener flags the press, the tab bar's
//     every-frame CornerTick() condition runs it with the screen in r3.
// Row access (Options class): sub_82921780(screen, n) = container n; sub_82921030(cont, row 1..) = row;
// sub_82926D10(row, index, 1) sets the value (0-based index into the row's value list; 1 = also the committed copies at
// +16 / +24, 0 = the shown value only); sub_829741B0(row) reads it.
//
// Gate: everything above runs only when the mods folder's DAT/menu/Structure.mpc carries our screen (OPT_GTAB). Without
// it (stock exe, stock pack, mods off) the THQube row is dropped offline as in stock and no saved value is applied, so
// the game is stock. ufc3_game_menus=false switches it off too.

#pragma once

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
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

namespace ufc3_menus {

constexpr uint32_t kFlowPtr = 0x834458F8;      // [ ] -> menu flow object; cursor bytes at +0x74+key
constexpr uint32_t kMainTopKey = 0x34;         // main-menu top cursor (0 Exhibition .. 8 THQube)
constexpr uint32_t kThqubeIndex = 8;
constexpr uint32_t kShopIndex = 4;             // main-menu row 4: SHOP on the disc, TITLES with our screen
constexpr uint32_t kOptionsIndex = 7;
constexpr uint32_t kLegendIndex = 2;           // main-menu row 2: Xbox LIVE on the disc, LEGEND FIGHTS with our screen
constexpr uint32_t kNextSceneOff = 0x190;      // main menu object: next scene id
constexpr uint32_t kOptionsScene = 0xBA11CB15; // scene id of OFFLINE_OPTION
// Exhibition MATCH OPTIONS (script-less scene, child of RULE_SELECT 0xC45702A0 in the flow table; gs-exh2/3)
constexpr uint32_t kMatchOptsScene = 0xA02086F2, kMatchOptsVt = 0x8210D6D0, kMainMenuVt = 0x820FC5D8;
constexpr uint32_t kSelectFighterVt = 0x8210D798;

inline std::atomic<bool> g_boot{false};  // our row opened the Options scene: OPT_TOP jumps to our screen
inline std::atomic<int> g_corner{0};       // 0 = YOUR / CPU rows (stock screen), 1 = RED / BLUE rows
inline std::atomic<bool> g_corner_req{false};   // Y pressed on our screen: CornerTick() switches
inline std::unordered_map<std::string, int> g_pending;   // cvar -> value index shown / kept for both layers
inline std::atomic<int> g_boot_tab{1};     // ... on this tab (1-based; the TITLES row with titles off: RULES, the last)
// Opening on another tab than 1 (MATCH RULES, the TITLES row with titles off -> RULES, the last tab): the opening
// label's tab rows ask IsGameSettingsOpenTab(n) and SetParam puts the tab bar on that tab, so the window opens on it.
// An older pack script (no such call) always opens on tab 1: then the pad listener presses LB once and the tab bar
// wraps to the last tab with the stock slide, tab 1 seen first (PT-CUSTOM-RULES-FLASH). 0 idle, 1 armed (first
// SetParam), 3 queued or opened in place.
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
// Pad press queue (pad listener): each press held >= 3 polls and 250 ms, then released >= 3 polls and 250 ms.
inline std::mutex g_q_mutex;
inline std::vector<uint16_t> g_queue;
inline void Queue(std::initializer_list<uint16_t> bs) {
  std::lock_guard<std::mutex> lk(g_q_mutex);
  g_queue.insert(g_queue.end(), bs.begin(), bs.end());
}
inline void QueueN(uint16_t b, int n) {
  std::lock_guard<std::mutex> lk(g_q_mutex);
  for (int i = 0; i < n; ++i) g_queue.push_back(b);
}
inline std::atomic<uint32_t> g_from_row{kThqubeIndex};  // main-menu row to put the cursor back on
inline std::mutex g_mutex;
inline bool Trace() { return REXCVAR_GET(ufc3_menus_trace); }

// ---- gate: the mods folder's Structure.mpc carries our screen
inline bool Active() {
  static const bool on = [] {
    std::string why;
    bool ok = false;
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    if (rex::cvar::GetFlagByName("mods_enabled") == "false" || mods.empty()) {
      why = "no mods folder";
    } else {
      std::filesystem::path p = rex::to_path(mods) / "DAT" / "menu" / "Structure.mpc";
      std::ifstream f(p, std::ios::binary);
      std::string d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      ok = d.find(std::string("OPT_GTAB\0", 9)) != std::string::npos;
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
// The cvar a row edits in the current corner mode.
inline const char* Bound(const Row& r) { return g_corner && r.alt_cvar ? r.alt_cvar : r.cvar; }
// Every cvar of the screen: the row's own, then its RED / BLUE one.
template <typename F>
inline void ForEachCvar(F f) {
  for (const Row& r : kRows) {
    f(r, r.cvar);
    if (r.alt_cvar) f(r, r.alt_cvar);
  }
}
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
inline bool RulesCvar(const char* c) { return std::strncmp(c, "ufc3_rule", 9) == 0; }

inline void LoadOnce() {
  static std::once_flag once;
  std::call_once(once, [] {
    if (!Active()) return;
    std::ifstream in(FilePath());
    if (!in) {
      REXLOG_INFO("[menus] {}: none yet (stock values)", rex::path_to_utf8(FilePath()));
      return;
    }
    int n = 0, kept = 0;
    for (std::string line; std::getline(in, line);) {
      auto eq = line.find('=');
      if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
      auto trim = [](std::string s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.pop_back();
        size_t i = s.find_first_not_of(' ');
        return i == std::string::npos ? std::string() : s.substr(i);
      };
      std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
      if (k == kHandsCvar) {   // the last R3 / preset hands (bare_knuckle.h)
        if (OnCommandLine(kHandsCvar)) ++kept;
        else if (ufc3_pack::Active() && rex::cvar::SetFlagByName(k, v)) {
          ufc3_bk::HandsRef().store(v == "bare" || v == "wraps" ? ufc3_bk::kBare : ufc3_bk::kGloves);
          ++n;
        }
        continue;
      }
      ForEachCvar([&](const Row&, const char* c) {
        if (k != c) return;
        if (OnCommandLine(c)) ++kept;
        else if (rex::cvar::SetFlagByName(k, v)) ++n;
      });
    }
    REXLOG_INFO("[menus] {}: {} settings applied ({} kept from the command line)", rex::path_to_utf8(FilePath()), n, kept);
  });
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

inline void Save() {
  std::filesystem::path p = FilePath(), tmp = p;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::trunc);
    out << "# GAMEPLAY SETTINGS (main menu). cvar = value; 1 = stock. Written by the game.\n";
    ForEachCvar([&](const Row&, const char* c) { out << c << " = " << SavedValue(c) << "\n"; });
    if (ufc3_pack::Active()) out << kHandsCvar << " = " << (ufc3_bk::Hands() == ufc3_bk::kBare ? "bare" : "off") << "\n";
  }
  std::error_code ec;
  std::filesystem::rename(tmp, p, ec);
  REXLOG_INFO("[menus] saved {} ({})", rex::path_to_utf8(p), ec ? ec.message() : "ok");
}

// ---- rows
inline uint32_t RowObj(PPCContext& ctx, uint8_t* base, uint32_t screen, const Row& r) {
  uint32_t cont = Call(ctx, base, __imp__sub_82921780, screen, uint32_t(kFirstCont + r.tab));
  return cont ? Call(ctx, base, __imp__sub_82921030, cont, uint32_t(r.row)) : 0;
}

// Pair rows' labels for the corner mode: the row label is the STR cell of item row-1 in the tab's list LIST_GS<tab>
// (cell+4 = text pointer, titles_screen.h's Relabel pattern).
inline int Relabel(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  namespace ts = ufc3_tscreen;
  int n = 0;
  for (const Row& r : kRows) {
    if (!r.alt_label) continue;
    uint32_t id = ts::Call(sub_82921838, ctx, base, screen, ts::GuestA(base, "LIST_GS" + std::to_string(r.tab + 1)));
    uint32_t list = ts::Call(sub_829218C0, ctx, base, screen, id);
    if (list < 0x10000) continue;
    uint32_t item = ts::Call(sub_82969588, ctx, base, list, uint32_t(r.row - 1));
    if (item < 0x10000 || int(L32(base, item + 32)) < 1) continue;
    uint32_t cell = L32(base, item + 36);
    if (cell < 0x10000) continue;
    const char* want = g_corner ? r.alt_label : r.label;
    if (Trace()) REXLOG_INFO("[menus] label {}.{}: '{}' -> '{}'", r.tab + 1, r.row, ts::ReadW(base, L32(base, cell + 4)), want);
    uint32_t w = ts::GuestW(base, want);
    ts::Call(sub_82969448, ctx, base, cell, w);
    S32(base, cell + 4, w);
    ++n;
  }
  return n;
}

// Rows <- g_pending (the bound cvar of each row).
inline void ShowRows(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  for (const Row& r : kRows) {
    uint32_t row = RowObj(ctx, base, screen, r);
    if (!row) continue;
    const char* c = Bound(r);
    auto it = g_pending.find(c);
    int idx = it != g_pending.end() ? it->second : CurrentIndex(r, c);
    Call(ctx, base, __imp__sub_82926D10, row, uint32_t(idx), 1);
    if (Trace()) REXLOG_INFO("[menus] row {}.{} {} = {} -> index {}", r.tab + 1, r.row, c, rex::cvar::GetFlagByName(c), idx);
  }
}
// g_pending <- the rows (the bound cvar of each row).
inline void CaptureRows(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  for (const Row& r : kRows)
    if (uint32_t row = RowObj(ctx, base, screen, r)) g_pending[Bound(r)] = int(Call(ctx, base, __imp__sub_829741B0, row));
}

inline void FillRows(PPCContext& ctx, uint8_t* base, uint32_t screen, bool stock) {
  g_pending.clear();
  ForEachCvar([&](const Row& r, const char* c) { g_pending[c] = stock ? kScales[r.scale].stock : CurrentIndex(r, c); });
  ShowRows(ctx, base, screen);
}

// Y: the pair rows switch between YOUR / CPU and RED / BLUE; the shown values go into g_pending first.
inline void SwitchCorner(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  CaptureRows(ctx, base, screen);
  g_corner = g_corner ? 0 : 1;
  int n = Relabel(ctx, base, screen);
  ShowRows(ctx, base, screen);
  REXLOG_INFO("[menus] CORNERS: {} rows ({} labels)", g_corner ? "RED / BLUE" : "YOUR / CPU", n);
}

inline void StoreRows(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  int changed = 0;
  if (g_fight_mode && !g_fight_active) {   // keep the saved defaults to put back after the fight
    std::lock_guard<std::mutex> lk(g_mutex);
    g_defaults.clear();
    ForEachCvar([](const Row&, const char* c) { g_defaults.emplace_back(c, rex::cvar::GetFlagByName(c)); });
  }
  CaptureRows(ctx, base, screen);
  std::string preset, old_preset;   // a newly picked rules preset and the one it replaced
  ForEachCvar([&](const Row& r, const char* c) {
    auto it = g_pending.find(c);
    if (it == g_pending.end()) return;
    int idx = it->second;
    std::string v = CvarText(r, idx), old = rex::cvar::GetFlagByName(c);
    if (CurrentIndex(r, c) != idx) {
      rex::cvar::SetFlagByName(c, v);
      ++changed;
      if (std::strcmp(c, "ufc3_rules") == 0) preset = v, old_preset = old;
      REXLOG_INFO("[menus] store {} ({}): {} -> {}", c, c == r.cvar ? r.label : r.alt_label, old, v);
    }
  });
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
  if (uint32_t n = FlowNode(base, kMatchOptsScene)) S32(base, n + 4, g_saved_parent_mo);
  if (uint32_t n = FlowNode(base, kOptionsScene)) S32(base, n + 4, g_saved_parent_opt);
  g_saved_parent_mo = g_saved_parent_opt = 0;
  REXLOG_INFO("[menus] MATCH RULES: flow parents restored");
}
// Y on MATCH OPTIONS: re-parent and let the injector press B.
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
  g_boot = true;
  g_boot_tab = kNumTabs;   // RULES
  g_lb_state = 0;
  Queue({0x2000});   // B: the game's own "back", now to our screen
  REXLOG_INFO("[menus] MATCH OPTIONS: Y -> MATCH RULES (parents {:08X} / {:08X} re-pointed)", g_saved_parent_mo,
              g_saved_parent_opt);
  return true;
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
  // THQube row: our screen, tab 1. TITLES row (SHOP): always the title manager (titles_screen.h turns the SHOP scene
  // into it); picking the row switches ufc3_titles on, the RULES tab's TITLES switch can turn it off again.
  if (top == kShopIndex && flow_ok && rex::cvar::GetFlagByName("ufc3_titles") != "true")
    rex::cvar::SetFlagByName("ufc3_titles", "true");
  const bool ours = top == kThqubeIndex && flow_ok;
  if (ours) {
    base[flow + 0x74 + kMainTopKey] = kOptionsIndex;
    g_boot_tab = 1;
    g_lb_state = 0;
    g_from_row = top;
  }
  // LEGEND FIGHTS row (2, the old Xbox LIVE row): the SHOP row's path (its scene and flow node; LIVE's node read null,
  // lf-screen-7), cursor back on 2 after, so titles_screen.h's route tells the rows apart and opens legend mode.
  const bool legends = top == kLegendIndex && flow_ok && ufc3_tscreen::g_legend_rows && ufc3_tscreen::LegendMenuOn();
  if (legends) base[flow + 0x74 + kMainTopKey] = kShopIndex;
  __imp__sub_82936DF8(ctx, base);
  if (legends) {
    base[flow + 0x74 + kMainTopKey] = kLegendIndex;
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
  __imp__sub_82976C88(ctx, base);
  if (Trace()) REXLOG_INFO("[menus] scene {:08X} -> '{}'", id, GuestStr(base, obj + 0x88, 64));
}

// Last-tab opening: the tab bar (container after the tabs) to the last tab's value. Its row may not exist yet at the
// opening SetParam (crf-flash2: row 0, the bar stayed on tab 1's name and LB went wrong), so CornerTick retries.
inline bool SetTabBar(PPCContext& ctx, uint8_t* base, uint32_t screen, const char* from) {
  static int tries = 0;
  const uint32_t bar = Call(ctx, base, __imp__sub_82921780, screen, uint32_t(kFirstCont + kNumTabs));
  uint32_t row = bar ? Call(ctx, base, __imp__sub_82921030, bar, 0u) : 0;   // a list's control 0 = its cursor
  if (row) Call(ctx, base, __imp__sub_82926D10, row, uint32_t(kNumTabs - 1), 1);
  if (row || tries++ % 60 == 0)
    REXLOG_INFO("[menus] opened on tab {}: {} tab bar {:08X} row {:08X}", kNumTabs, from, bar, row);
  return row != 0;
}

// Options: SetParam (stock rows from the settings), then ours from the cvars while booted. B (cancel) runs it too.
extern "C" REX_FUNC(sub_82A45420) {
  uint32_t screen = ctx.r3.u32;
  __imp__sub_82A45420(ctx, base);
  if (g_boot) {
    FillRows(ctx, base, screen, false);
    Relabel(ctx, base, screen);   // the list cells may outlive the scene: labels of the current mode
    if (g_boot_tab == kNumTabs && (g_lb_state == 0 || g_lb_state == 2)) {
      if (g_open_tab_rows || g_lb_state == 2) {   // opened on the last tab: the tab bar follows (here or CornerTick)
        g_lb_state = SetTabBar(ctx, base, screen, "SetParam") ? 3 : 2;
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
  if (call.rfind("CornerTick", 0) == 0) {   // every frame (tab bar label 0): a pending Y
    if (g_boot && g_lb_state == 2 && SetTabBar(ctx, base, ctx.r3.u32, "CornerTick")) g_lb_state = 3;
    if (g_boot && g_corner_req.exchange(false)) SwitchCorner(ctx, base, ctx.r3.u32);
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
    g_corner_req = false;
    g_corner = 0;   // the next opening starts on YOUR / CPU (its SetParam relabels)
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
  // MATCH OPTIONS row help lines (exhibition.ytx group 5D770F19: corner, weight, rounds, difficulty, rules, energy):
  // the Y hint in front. The scene has no button-bar room or script for a fourth button.
  if (g_scene_vt == kMatchOptsVt && ctx.r3.u32 && Active()) {
    static const uint32_t kMoHelp[] = {0x1319B405, 0x1319B402, 0x1319B403, 0x1319B400, 0x1319B401, 0x1319B40E};
    if (Trace()) REXLOG_INFO("[menus] MATCH OPTIONS text hash {:08X}", hash);
    if (std::find(std::begin(kMoHelp), std::end(kMoHelp), hash) != std::end(kMoHelp)) {
      std::string t;
      if (REXCVAR_GET(ufc3_titles))
        t = std::string("(X) TITLE FIGHT: ") + ufc3_titles::kOverrideName[ufc3_titles::g_override.load()] + "   ";
      t += "(Y) CUSTOM RULES   ";
      for (uint32_t a = ctx.r3.u32; t.size() < 400; a += 2) {
        uint16_t ch = uint16_t(base[a] << 8 | base[a + 1]);
        if (!ch) break;
        t += ch < 0x100 ? char(ch) : '?';
      }
      if (uint32_t g = ufc3_tscreen::GuestW(base, t)) ctx.r3.u64 = g;
      return;
    }
  }
  auto it = table.find(hash);
  // RED / BLUE rows: the pairs' help lines (the window header is read once when the screen opens, gsc-screen1: the
  // relabelled rows show the mode)
  if (g_boot && g_corner && Active())
    for (const Row& r : kRows)
      if (r.alt_help && r.help_hash == hash) {
        if (uint32_t g = ufc3_tscreen::GuestW(base, r.alt_help)) ctx.r3.u64 = g;
        return;
      }
  if (g_fight_mode && it != table.end() && Active()) {   // MATCH RULES: own header and tab-bar help
    const std::string t = it->second;
    const char* f = t == "GAMEPLAY SETTINGS" ? "CUSTOM MATCH RULES"
                  : t.rfind("LB / RB", 0) == 0 ? "Y: YOU-CPU / RED-BLUE rows. A: use for this fight. B: no change. X: stock. Saved defaults: GAMEPLAY SETTINGS."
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
inline void WatchScenes(uint8_t* base, uint32_t state) {
  static uint32_t last_vt = 0;
  static uint16_t last_b = 0;
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t sc = flow ? L32(base, flow + 16) : 0;
  uint32_t vt = sc >= 0x10000 ? L32(base, sc) : 0;
  const uint16_t b = uint16_t(base[state + 4] << 8 | base[state + 5]);
  g_scene_vt = vt;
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
      REXLOG_INFO("[menus] TITLE FIGHT back to AUTO (after the fight)");
    if (vt == kMainMenuVt && ufc3_titles::g_override.exchange(0))
      REXLOG_INFO("[menus] TITLE FIGHT back to AUTO (main menu)");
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
  if (g_mo_seed && vt != kMatchOptsVt) SeedMatchOptions(base);   // away on our screen
  if (g_mo_check_at && vt == kMatchOptsVt && GetTickCount64() >= g_mo_check_at) {
    g_mo_check_at = 0;
    uint32_t c = MoChild(base, sc);
    if (c) REXLOG_INFO("[menus] MATCH OPTIONS back: weight {} rounds {} keys {} {} {} {} {} (saved {} {} / {} {} {} {} {})",
                       int32_t(L32(base, L32(base, c + 220))), int32_t(L32(base, L32(base, c + 224))),
                       int32_t(L32(base, c + 244)), int32_t(L32(base, c + 248)), int32_t(L32(base, c + 252)),
                       int32_t(L32(base, c + 256)), int32_t(L32(base, c + 260)), g_mo_weight, g_mo_rounds, g_mo_keys[0],
                       g_mo_keys[1], g_mo_keys[2], g_mo_keys[3], g_mo_keys[4]);
  }
  const bool y_down = (b & 0x8000) && !(last_b & 0x8000);
  const bool x_down = (b & 0x4000) && !(last_b & 0x4000);
  last_b = b;
  bool idle;
  {
    std::lock_guard<std::mutex> lk(g_q_mutex);
    idle = g_queue.empty();
  }
  // Y on our screen: the CORNERS switch (run by the next CornerTick() with the screen); the Y itself stays ours.
  if (y_down && g_boot && Active()) {
    g_corner_req = true;
    base[state + 4] &= 0x7F;
  }
  uint32_t child = vt == kMatchOptsVt ? MoChild(base, sc) : 0;
  if (y_down && child && !g_boot && idle && Active()) {
    for (uint32_t k = 0; k < 5; ++k) g_mo_keys[k] = uint8_t(L32(base, child + 244 + 4 * k));
    g_mo_weight = int32_t(L32(base, L32(base, child + 220)));
    g_mo_rounds = int32_t(L32(base, L32(base, child + 224)));
    g_mo_seed = true;
    REXLOG_INFO("[menus] MATCH OPTIONS at Y: child scene+{:X}, weight {} rounds {} keys {} {} {} {} {}", child - sc,
                g_mo_weight, g_mo_rounds, g_mo_keys[0], g_mo_keys[1], g_mo_keys[2], g_mo_keys[3], g_mo_keys[4]);
    if (OpenMatchRules(base)) {   // the Y itself must not reach the game
      base[state + 4] &= 0x7F;
    }
  }
  // X on MATCH OPTIONS (titles on): this fight's TITLE FIGHT, AUTO -> YES -> NO (titles.h g_override). The help line
  // names the choice (OnText); the venue screen header reads "<CLASS> CHAMPIONSHIP" for a title fight.
  if (x_down && child && !g_boot && idle && Active() && REXCVAR_GET(ufc3_titles)) {
    const int v = (ufc3_titles::g_override.load() + 1) % 3;
    ufc3_titles::g_override = v;
    ufc3_titles::g_override_used = false;
    base[state + 4] &= uint8_t(~0x40);   // the X itself must not reach the game
    REXLOG_INFO("[menus] MATCH OPTIONS X: TITLE FIGHT {}", ufc3_titles::kOverrideName[v]);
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
  static int polls = 0;
  static bool down = false;
  static uint64_t t0 = 0;
  uint16_t cur = 0;
  {
    std::lock_guard<std::mutex> lk(g_q_mutex);
    if (g_queue.empty()) return;
    cur = g_queue.front();
  }
  const uint64_t now = GetTickCount64();
  if (!down && polls == 0) {
    down = true;
    t0 = now;
  }
  ++polls;
  if (down) {
    uint16_t b = uint16_t(base[state + 4] << 8 | base[state + 5]) | cur;
    base[state + 4] = uint8_t(b >> 8);
    base[state + 5] = uint8_t(b);
    S32(base, state, L32(base, state) + 1);   // a new packet number: the game sees a change
    if (polls >= 3 && now - t0 >= 250) {
      down = false;
      polls = 1;
      t0 = now;
    }
    return;
  }
  S32(base, state, L32(base, state) + 1);
  if (polls >= 4 && now - t0 >= 250) {   // released long enough: next press
    polls = 0;
    std::lock_guard<std::mutex> lk(g_q_mutex);
    if (!g_queue.empty()) g_queue.erase(g_queue.begin());
    if (Trace()) REXLOG_INFO("[menus] injected {:04X}", cur);
  }
}
// Match start (titles.h hook, before the stock code): a match ran on the per-fight rules.
inline void OnMatchStart(uint8_t*) {
  if (g_fight_active && !g_fought.exchange(true)) REXLOG_INFO("[menus] MATCH RULES: match start on the per-fight rules");
}
inline const bool kMenusMatchHook = (ufc3_titles::g_on_match_start = &OnMatchStart, true);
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
constexpr uint32_t kMoRowsVt = 0x82107F88, kMoWeight = 248, kMoWeightText = 1672;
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
inline void PipAnim(PPCContext& ctx, uint8_t* base, uint32_t child, uint32_t fmt, int32_t value) {
  static uint32_t buf = 0;
  if (!buf) buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(64);
  if (!buf || value < 0 || value > 9) return;
  PPCContext saved = ctx;
  ctx.r3.u64 = buf;
  ctx.r4.u64 = 32;
  ctx.r5.u64 = fmt;
  ctx.r6.u64 = 0;   // strip row 0 = WEIGHT CLASS
  ctx.r7.u64 = uint64_t(int64_t(value));
  sub_827A0878(ctx, base);
  uint32_t bits = L32(base, kPipSpeed);
  float speed;
  std::memcpy(&speed, &bits, 4);
  ctx.r3.u64 = child;
  ctx.r4.u64 = buf;
  ctx.r5.u64 = L32(base, child);
  ctx.r6.u64 = 1;
  ctx.r7.u64 = 0;
  ctx.f1.f64 = double(speed);
  ctx.ctr.u64 = L32(base, L32(base, child) + 120);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  ctx = saved;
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
  __imp__sub_8299E0B8(ctx, base);
}
extern "C" REX_FUNC(sub_8299E2A8) {
  using namespace ufc3_menus;
  uint32_t child = ctx.r3.u32;
  __imp__sub_8299E2A8(ctx, base);
  if (L32(base, child) == kMoRowsVt && ufc3_ow::g_menu_on && int32_t(L32(base, child + kMoWeight)) == g_ow_count - 2)
    ShowOpenWeight(ctx, base, child);
}
// Screen enter: the stock strip build (see WeightPip) is done; add OPEN WEIGHT's bar after RANDOM, laid out as one
// more bar. A return that keeps OPEN WEIGHT stores HW, so the stock build lit HW: move the light to OPEN WEIGHT's bar.
extern "C" REX_FUNC(sub_8299EAB0) {
  using namespace ufc3_menus;
  uint32_t child = ctx.r3.u32;
  __imp__sub_8299EAB0(ctx, base);
  if (L32(base, child) != kMoRowsVt) return;
  const int n = WeightCount(ctx, base);
  if (!n) return;
  PipAnim(ctx, base, child, kPipLayoutFmt, n);   // layout for n + 1 bars
  PipAnim(ctx, base, child, kPipOnFmt, n);
  const bool ow = ufc3_ow::g_menu_on && g_ow_count == n && int32_t(L32(base, child + kMoWeight)) == n - 2;
  if (ow) WeightPip(ctx, base, child, n - 2, false);
  WeightPip(ctx, base, child, n, ow);
  REXLOG_INFO("[menus] MATCH OPTIONS: screen enter, OPEN WEIGHT bar {} shown ({})", n, ow ? "lit, kept" : "off");
}
extern "C" REX_FUNC(sub_8299FA90) {
  uint32_t child = ctx.r3.u32;
  int32_t before = int32_t(ufc3_menus::L32(base, child + ufc3_menus::kMoWeight));
  __imp__sub_8299FA90(ctx, base);
  ufc3_menus::AfterWeightStep(ctx, base, child, before);
}
