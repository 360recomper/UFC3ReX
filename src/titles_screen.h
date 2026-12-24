// ufc3 - in-game Titles screen on the stock leaderboard screen LDB_BOARD, TITLE DEFENSE board (FINDINGS-titles-screen.md).
//
// The dead SHOP row of the main menu opens LDB_BOARD on board 11 (TITLE DEFENSE) with a titles-mode flag on. While the
// flag is on, the board shows our belts from titles.json (src/titles.h API) instead of THQ's online leaderboard:
//   - filter row (LT / RT, d-pad left / right) = UFC / PRIDE / WEC / STRIKEFORCE tabs (filter value 4 is clamped back);
//   - rows: CLASS (HW ..) | CHAMPION (name / VACANT) | division | DEFENSES | SINCE (date won);
//   - A on a class = fighter picker (EligibleFighters), A on a fighter = SetChampion, back to the classes;
//   - X / Y (script triggers 128 / 129, HistoryDetailDispHide / DispGamerCard) = back from the picker / Vacate;
//   - B leaves to MAIN_MENU (post-hook on sub_829D80E8, the owner's "scene change by name").
// Everything is gated on the flag, so the stock leaderboard (Xbox LIVE -> LDB_CHANNEL) is untouched when it is off.
//
// Hooks (none on the menus session's list: sub_82936DF8, sub_82976C88, sub_829383A8, sub_82A474E0, sub_82A45420,
// sub_82A45160):
//   sub_82939868  main-menu script call (accept): TEST-ONLY route, see the marked block below
//   sub_829D80E8  LDB owner: scene change by name -> MAIN_MENU instead of LDB_CHANNEL
//   sub_8294A8E0  board controller script-call dispatcher (name in r7): offline stubs + actions
//   sub_82949420  TITLE DEFENSE row fill: our rows
//   sub_82A88B78  leaderboard data: row count of a view (TITLE views 46-50 / 97-101 -> our count)
//   text: titles.h's sub_82B29CB0 hook calls TitlesScreenText (header / tab / filter labels while the flag is on)
//
// Cvars: ufc3_titles_screen_test (test-only SHOP route), ufc3_titles_screen_trace (log script calls and text lookups).
// Needs ufc3_titles (names and the table come from titles.h).

#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>

#include "titles.h"

REXCVAR_DEFINE_BOOL(ufc3_titles_screen_test, false, "ufc3",
                    "Test only (needs ufc3_titles): the main menu's SHOP row opens the Titles screen (stock "
                    "leaderboard LDB_BOARD, TITLE DEFENSE board). Stand-in until the menus' row->scene table exists");
REXCVAR_DEFINE_BOOL(ufc3_titles_screen_trace, false, "ufc3",
                    "Titles screen: log the board's script calls and the text lookups while it is open");

REX_EXTERN(__imp__sub_82939868);  // MAIN_MENU script call (this, name): accept -> sub_82936DF8 picks the scene
REX_EXTERN(__imp__sub_829D80E8);
REX_EXTERN(__imp__sub_828F0A18);  // flow object SetPRIDE(this, bool) = vtable +0x54  // LDB owner: scene change by name (owner+256 = next scene id)
REX_EXTERN(__imp__sub_8294A8E0);  // LDB board controller: script-call dispatcher
REX_EXTERN(__imp__sub_82949420);  // TITLE DEFENSE row fill
REX_EXTERN(__imp__sub_82944070);  // LDB board controller ctor (reads [0x8335E078]+0x98F0)
REX_EXTERN(__imp__sub_82A88B78);  // leaderboard data: row count (data, view)

REX_EXTERN(sub_82921838);  // (ctl, name) -> list id
REX_EXTERN(sub_829218C0);  // (ctl, id) -> list
REX_EXTERN(sub_823D2260);  // list reset (list, x)
REX_EXTERN(sub_82969568);  // list name
REX_EXTERN(sub_82969578);  // list (, 0)
REX_EXTERN(sub_8296A918);  // list clear
REX_EXTERN(sub_82AD8B28);  // (ctl, item, template, 0): item cells
REX_EXTERN(sub_82969448);  // cell text (cell, be16*)
REX_EXTERN(sub_82945200);  // (ctl, count): list_on for the visible rows
REX_EXTERN(sub_829216A8);  // (ctl, name) -> container id
REX_EXTERN(sub_82921780);  // (ctl, id) -> container
REX_EXTERN(sub_82921030);  // (container, idx) -> control
REX_EXTERN(sub_829741B0);  // (control) -> value
REX_EXTERN(sub_82926D10);  // (control, value, 1): set value
REX_EXTERN(sub_828F03E0);  // (hud, wstr): top bar text
REX_EXTERN(sub_82969588);  // (list, idx) -> item
REX_EXTERN(sub_82ED16F0);  // (id, out): fighter info (records the name through titles.h's hook)
REX_EXTERN(sub_828F0440);  // (hud, id): help line
REX_EXTERN(sub_82938CD8);
REX_EXTERN(sub_8294A8E0);  // our own dispatcher wrapper below (UpdateSel after a refill)  // creates the online settings block [0x8335E078] (0x9908 bytes; Xbox LIVE menu does it)

namespace ufc3_tscreen {
inline bool ordered_main = false;

using ufc3_titles::L32;
using ufc3_titles::S32;

constexpr uint32_t kSceneLdbBoard = 0x5795F5D0, kSceneLdbChannel = 0x24A94F98, kSceneMainMenu = 0xFAF0CA5B,
                   kSceneShopTop = 0x2229B9F0;
constexpr uint32_t kSettingsPtr = 0x8335E078;  // [ ] + 0x98F4 board / channel, + 0x98F0 ALL TIME (0) / MONTHLY (1)
constexpr uint32_t kBoardTitle = 11;
constexpr uint32_t kHudPtr = 0x834458F8;       // [ ] -> top bar / help owner (sub_828F03E0 / sub_828F0440)
constexpr uint32_t kMainMenuNext = 400;        // MAIN_MENU object: next scene id (written by sub_82936DF8)
constexpr uint32_t kOwnerNext = 256;           // LDB owner: next scene id (sub_829D80E8)
// Board controller fields.
constexpr uint32_t kCtlMgr = 436, kCtlTabName = 1208, kCtlBoardName = 440 + kBoardTitle * 64, kCtlListName = 6968,
                   kCtlRemake = 9216, kCtlTemplates = 8;
constexpr int kCellBytes = 116;

inline std::atomic<bool> g_on{false};  // titles mode: set by the route, read by every hook below
inline bool (*g_menu_route)() = nullptr;  // game_menus.h: the main menu's TITLES row (pack screen data) routes too
struct RowText {
  std::string cell[7] = {" ", " ", " ", " ", " ", " ", " "};  // "" shows the layout's placeholder (R12G1 ...)
};
// LEGEND FIGHTS (QUEUE LEGEND-FIGHTS-SCREEN): the same board in legend mode, from the main menu's row 2 (the dead Xbox
// LIVE row, tools/menus/game_settings.py). The filter is OPEN WEIGHT off / on, Y only (owner 12-06; no tab dashes).
// src/legend_fights.h fills these: the rows (cells as the TITLE DEFENSE board's) and A on a row.
// LEGEND FIGHTS main-menu row (owner 12-03: hidden for the alpha, redesign later): off = row 2 stays locked as on the
// disc, the board and the routing never run. Career encounters don't use it.
inline bool LegendMenuOn() { return rex::cvar::GetFlagByName("ufc3_legend_fights_menu") == "true"; }
inline std::vector<RowText> (*g_legend_rows)(bool open_weight, const std::function<std::string(int)>& name_of) = nullptr;
inline void (*g_legend_pick)(int row, bool open_weight) = nullptr;
// B on the board after a legend pick: the scene to go to instead of MAIN_MENU (0 = the main menu as usual).
inline uint32_t (*g_legend_back)(uint8_t* base) = nullptr;
inline uint32_t g_legend_pride = 0;  // set by g_legend_back: the picked row's PRIDE flag for the guest SetPRIDE
inline bool g_legend_pride_set = false;  // a PRIDE row set the guest flag: the next main menu puts SetPRIDE(0) (footer logo) back
struct Screen {
  bool legends = false;  // legend mode (else titles)
  std::vector<RowText> lrows;
  int mode = 0;          // 0 = belts, 1 = picker
  int promo = 0;         // shown promotion (filter 0 UFC / 1 PRIDE / 2 WEC / 3 STRIKEFORCE)
  int pick_cls = 0;      // picker: the belt's class
  int cursor = 0;        // UpdateSel puts the cursor here after a refill
  std::vector<ufc3_titles::BeltRow> belts;
  std::vector<ufc3_titles::FighterPick> picks;
  int count = 0;         // rows of the current list
  uint32_t scratch = 0;  // guest buffer for texts (kScratch bytes)
  uint64_t last_action = 0;
  bool relabeled = false;
  uint64_t last_move_at = 0;
  uint64_t resync_at = 0;  // a second UpdateSel after a move (a move during the list's scroll animation does not show)
};
inline std::atomic<int> g_pending_move{0};     // d-pad UP / DOWN (the board's own row cursor does not move here)
inline std::atomic<int> g_pending_promo{0};   // d-pad LEFT / RIGHT steps (pad listener) -> applied in the dispatcher
inline std::atomic<bool> g_leaving{false};     // B redirected: the next main-menu script call ends titles mode
inline Screen g;
constexpr uint32_t kScratch = 0x1000;

inline bool Trace() { return REXCVAR_GET(ufc3_titles_screen_trace); }

// ---- route (the menus' table will call RegisterRoute(4, kSceneLdbBoard, TitlesRouteBefore, TitlesRouteEnabled)) ----
inline bool TitlesRouteEnabled() { return REXCVAR_GET(ufc3_titles); }
inline void TitlesRouteBefore(uint8_t* base) {
  uint32_t s = L32(base, kSettingsPtr);
  if (s >= 0x10000) {
    S32(base, s + 0x98F4, kBoardTitle);
    S32(base, s + 0x98F0, 0);
  }
  uint32_t keep = g.scratch;
  g = Screen{};
  g.scratch = keep;
  g_on = true;
  REXLOG_INFO("[tscreen] open: LDB_BOARD on TITLE DEFENSE, titles mode on");
}
inline void LegendRouteBefore(uint8_t* base) {
  TitlesRouteBefore(base);
  g.legends = true;
  REXLOG_INFO("[tscreen] legend mode (LEGEND FIGHTS)");
}

// ---- guest calls ----
inline uint32_t Sp(const PPCContext& ctx) { return (ctx.r1.u32 - 0x1000) & ~0xFu; }
inline uint32_t Call(PPCFunc* fn, const PPCContext& parent, uint8_t* base, uint32_t r3, uint32_t r4 = 0,
                     uint32_t r5 = 0, uint32_t r6 = 0) {
  PPCContext c = parent;
  c.r1.u64 = Sp(parent);
  c.r3.u64 = r3;
  c.r4.u64 = r4;
  c.r5.u64 = r5;
  c.r6.u64 = r6;
  fn(c, base);
  return c.r3.u32;
}
inline uint32_t CallVt(const PPCContext& parent, uint8_t* base, uint32_t obj, uint32_t off) {
  PPCContext c = parent;
  c.r1.u64 = Sp(parent);
  c.r3.u64 = obj;
  c.ctr.u64 = L32(base, L32(base, obj) + off);
  PPCContext& ctx = c;
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  return c.r3.u32;
}
// Control `idx` of the board container (0 = row cursor, 1 = filter).
inline uint32_t Control(const PPCContext& ctx, uint8_t* base, uint32_t self, int idx) {
  uint32_t id = Call(sub_829216A8, ctx, base, self, self + kCtlBoardName);
  uint32_t cont = Call(sub_82921780, ctx, base, self, id);
  return cont ? Call(sub_82921030, ctx, base, cont, uint32_t(idx)) : 0;
}
inline int Value(const PPCContext& ctx, uint8_t* base, uint32_t control) {
  return control ? int(Call(sub_829741B0, ctx, base, control)) : 0;
}
inline uint32_t Scratch() {
  if (!g.scratch) g.scratch = REX_KERNEL_MEMORY()->SystemHeapAlloc(kScratch);
  return g.scratch;
}
inline void PutW(uint8_t* base, uint32_t a, const std::string& s, size_t max);
// A UTF-16BE copy of s in guest memory, kept for the session (one per distinct text).
inline uint32_t GuestW(uint8_t* base, const std::string& s) {
  static std::unordered_map<std::string, uint32_t> pool;
  auto it = pool.find(s);
  if (it != pool.end()) return it->second;
  uint32_t a = REX_KERNEL_MEMORY()->SystemHeapAlloc(uint32_t(2 * (s.size() + 1) + 16));
  if (a) PutW(base, a, s, s.size() + 1);
  pool[s] = a;
  return a;
}
inline uint32_t GuestA(uint8_t* base, const std::string& s) {  // ASCII copy (list names for sub_82921838)
  static std::unordered_map<std::string, uint32_t> pool;
  auto it = pool.find(s);
  if (it != pool.end()) return it->second;
  uint32_t a = REX_KERNEL_MEMORY()->SystemHeapAlloc(uint32_t(s.size() + 16));
  if (a) std::memcpy(base + a, s.c_str(), s.size() + 1);
  pool[s] = a;
  return a;
}
// UTF-16BE copy of an ASCII/latin-1 string at guest address a (max chars incl. the terminator).
inline void PutW(uint8_t* base, uint32_t a, const std::string& s, size_t max) {
  size_t n = std::min(s.size(), max - 1);
  for (size_t i = 0; i < n; ++i) {
    uint16_t ch = uint8_t(s[i]);
    base[a + 2 * i] = uint8_t(ch >> 8);
    base[a + 2 * i + 1] = uint8_t(ch);
  }
  base[a + 2 * n] = base[a + 2 * n + 1] = 0;
}
inline std::string Upper(std::string s) {
  for (char& c : s) c = char(std::toupper(uint8_t(c)));
  return s;
}

// ---- rows ----
constexpr const char* kShort[ufc3_titles::kClasses] = {"HW", "LHW", "MW", "WW", "LW", "FW", "BW"};
inline std::string SinceText(const std::string& s) {
  if (s.empty()) return " ";
  if (s == "disc") return "-";
  return s;  // YYYY-MM-DD
}
inline void BuildRowsRaw(uint8_t* base) {
  using namespace ufc3_titles;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    EnsureLoadedLocked(base);
  }
  if (g.mode == 1) {
    g.picks = EligibleFighters(g.promo, g.pick_cls);
    g.count = std::max<int>(1, int(g.picks.size()));
  } else {
    g.belts = ListBelts(g.promo);
    g.count = std::max<int>(1, int(g.belts.size()));
  }
}
inline std::vector<RowText> RowTexts() {
  using namespace ufc3_titles;
  std::vector<RowText> out;
  if (g.legends) {
    out = g.lrows;
    if (out.empty()) {
      RowText r;
      r.cell[1] = "NO LEGENDS IN THE PACK";
      out.push_back(r);
    }
    return out;
  }
  if (g.mode == 1) {
    BeltView v = GetBelt(g.promo, g.pick_cls);
    for (const FighterPick& p : g.picks) {
      RowText r;
      bool champ = v.valid && (p.id == v.champion_id ||
                               std::find(v.also_ids.begin(), v.also_ids.end(), p.id) != v.also_ids.end());
      r.cell[2] = champ ? "C" : kShort[g.pick_cls];
      r.cell[1] = (p.name.empty() ? fmt::format("FIGHTER {}", p.id) : Upper(p.name)) +
                  (p.dlc ? " (DLC)" : p.pride_record ? " (PRIDE)" : p.alt ? " (ALT)" : "");
      out.push_back(r);
    }
    if (out.empty()) {
      RowText r;
      r.cell[1] = "NO FIGHTERS";
      out.push_back(r);
    }
    return out;
  }
  for (const BeltRow& b : g.belts) {
    RowText r;
    r.cell[2] = kShort[b.cls];  // the small badge (stock: FP grade); the rank column stays empty
    if (b.champion_id == 0) {
      r.cell[1] = "VACANT";
    } else {
      r.cell[1] = b.champion_name.empty() ? fmt::format("FIGHTER {}", b.champion_id) : Upper(b.champion_name);
      r.cell[3] = std::to_string(b.defenses);
      r.cell[4] = SinceText(b.since);
    }
    out.push_back(r);
  }
  if (out.empty()) {
    RowText r;
    r.cell[1] = "NO TITLES (ufc3_titles off?)";
    out.push_back(r);
  }
  return out;
}

// Names come from the fighter info the game builds (titles.h records them in its sub_82EDBBD8 hook). A record the
// game has not built this session (tscreen3-a: every champion showed as FIGHTER <id>) is built here once.
inline std::string NameOf(const PPCContext& ctx, uint8_t* base, int id) {
  std::string n = ufc3_titles::FighterName(id);
  if (!n.empty() || id <= 0) return n;
  uint32_t buf = Scratch();
  if (!buf) return n;
  uint32_t out = buf + 0x400;  // 416-byte fighter info
  std::memset(base + out, 0, 416);
  uint32_t ok = Call(sub_82ED16F0, ctx, base, uint32_t(id), out);
  n = ufc3_titles::FighterName(id);
  if (n.empty() && ok) {  // titles off or the hook skipped it: read the info's name fields (+12 first, +62 last)
    auto str = [&](uint32_t a) {
      return std::string(reinterpret_cast<char*>(base + a), strnlen(reinterpret_cast<char*>(base + a), 25));
    };
    std::string f = str(out + 12), l = str(out + 62);
    n = f + (f.empty() || l.empty() ? "" : " ") + l;
  }
  return n;
}
inline void EnsureNames(const PPCContext& ctx, uint8_t* base) {
  for (auto& b : g.belts)
    if (b.champion_id && b.champion_name.empty()) b.champion_name = NameOf(ctx, base, b.champion_id);
  for (auto& p : g.picks)
    if (p.name.empty()) p.name = NameOf(ctx, base, p.id);
}

inline void BuildRows(const PPCContext& ctx, uint8_t* base) {
  if (g.legends) {
    g.lrows = g_legend_rows ? g_legend_rows(g.promo != 0, [&](int id) { return NameOf(ctx, base, id); })
                            : std::vector<RowText>{};
    g.count = std::max<int>(1, int(g.lrows.size()));
    return;
  }
  BuildRowsRaw(base);
  EnsureNames(ctx, base);
  auto lower = [](std::string x) {
    for (char& ch : x) ch = char(std::tolower(uint8_t(ch)));
    return x;
  };
  std::stable_sort(g.picks.begin(), g.picks.end(), [&](const ufc3_titles::FighterPick& a, const ufc3_titles::FighterPick& b) {
    std::string x = lower(a.name), y = lower(b.name);
    if (x.empty() != y.empty()) return y.empty();
    return x != y ? x < y : a.id < b.id;
  });
}

// Cell order in the stock fill (sub_82949420): rank, name, FP grade, FP number (cell 6), defenses, avg time, points.
constexpr int kCellOrder[7] = {0, 1, 2, 6, 3, 4, 5};

// The TITLE DEFENSE list (RANK12_LIST) rebuilt from our rows: sub_82949420's steps with our text.
inline void Fill(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  uint32_t buf = Scratch();
  if (!buf) return;
  uint32_t id = Call(sub_82921838, ctx, base, self, self + kCtlListName);
  uint32_t list = Call(sub_829218C0, ctx, base, self, id);
  if (!list) return;
  Call(sub_823D2260, ctx, base, list, L32(base, self + 24));
  Call(sub_82969568, ctx, base, list, self + kCtlListName);
  Call(sub_82969578, ctx, base, list, 0);
  Call(sub_8296A918, ctx, base, list);
  std::vector<RowText> rows = RowTexts();
  uint32_t tmpl = L32(base, L32(base, self + kCtlTemplates) + 40) + id * 16;
  for (const RowText& r : rows) {
    uint32_t item = CallVt(ctx, base, list, 4);
    if (!item) break;
    Call(sub_82AD8B28, ctx, base, self, item, tmpl, 0);
    int cells = int(L32(base, item + 32));
    uint32_t arr = L32(base, item + 36);
    for (int k = 0; k < 7; ++k) {
      int c = kCellOrder[k];
      if (c >= cells || !arr) continue;
      PutW(base, buf, r.cell[c], 32);
      Call(sub_82969448, ctx, base, arr + c * kCellBytes, buf);
    }
    S32(base, item + 12, 1);
  }
  if (Trace())
    REXLOG_INFO("[tscreen] fill: mode {} promo {} cls {} rows {} (count {})", g.mode, g.promo, g.pick_cls, rows.size(),
                g.count);
}

inline void RunUpdateSel(const PPCContext& ctx, uint8_t* base, uint32_t self);
// A container animation of the board (as the script's action 0 with no widget): vt+160 = sub_8295E950(this, anim,
// container name, widget, 0, f1, f2, .., 1); the board container's name is at this+8216+board*32 (sub_82945200).
// widget = a widget name in the container (sub_8295C288 resolves it; null = the container root). Another container by
// name crashed (lbrb-5: LDB_TOP + SelectCtrl_0050 -> read of guest 0x10), so it stays the board's.
inline void PlayAnim(const PPCContext& ctx, uint8_t* base, uint32_t self, const char* anim,
                     const char* widget = nullptr) {
  PPCContext c = ctx;
  c.r1.u64 = Sp(ctx);
  c.r3.u64 = self;
  c.r4.u64 = GuestA(base, anim);
  c.r5.u64 = self + 8216 + kBoardTitle * 32;
  c.r6.u64 = widget ? GuestA(base, widget) : 0;
  c.r7.u64 = 0;
  c.r10.u64 = 1;
  c.f1.f64 = 0.0;
  c.f2.f64 = 0.0;
  c.ctr.u64 = L32(base, L32(base, self) + 160);
  PPCContext& ctx2 = c;
  {
    PPCContext& ctx = ctx2;
    REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  }
  if (Trace()) REXLOG_INFO("[tscreen] anim {} -> {}", anim, c.r3.s32);
}
inline void CtlDump(const PPCContext& ctx, uint8_t* base, uint32_t self, const char* when);
inline void Relabel(const PPCContext& ctx, uint8_t* base, uint32_t self);

// The filter strip is 5 dashes (PLAYER / FRIEND / CAMP / HISTORY / TOP 100); UFC / PRIDE / WEC / STRIKEFORCE use 4:
// switch the last one off.
// The board strip above it (wc00_, 12 dashes = the 12 boards, LB / RB icons; widget SelectCtrl_0050, as LDB_TOP's
// wc00_11gra) has no use here: dashes off (lbrb-4/6). tab_to_title (EVE_FCS state 1010 plays it after its dashes) is
// in LDB_TITLE.mad (FNV-1 hashes; a missing anim still returns 1) but with no widget it hides the filter strip
// (lbrb-2), and on SelectCtrl_0050 it shows no change. The LB / RB icons are blanked in the pack's LDB_TITLE.pac
// instead (tools/menus/titles_layout.py, lbrb-icons1).
inline void HideSpareDashes(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  PlayAnim(ctx, base, self, "04gra_off");
  if (g.legends)  // one OPEN WEIGHT: ON / OFF toggle, no tabs: every filter dash off
    for (const char* a : {"00gra_off", "01gra_off", "02gra_off", "03gra_off"}) PlayAnim(ctx, base, self, a);
  static const char* const kBoardDashes[] = {
      "wc00_00gra_off", "wc00_01gra_off", "wc00_02gra_off", "wc00_03gra_off", "wc00_04gra_off", "wc00_05gra_off",
      "wc00_06gra_off", "wc00_07gra_off", "wc00_08gra_off", "wc00_09gra_off", "wc00_10gra_off", "wc00_11gra_off"};
  for (const char* a : kBoardDashes) PlayAnim(ctx, base, self, a);
  PlayAnim(ctx, base, self, "tab_to_title", "SelectCtrl_0050");
}

// Rebuild now (after an action): rows, list, list_on, IsRemakeList (the script then runs UpdateSel).
inline void Refill(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  BuildRows(ctx, base);
  Fill(ctx, base, self);
  Call(sub_82945200, ctx, base, self, uint32_t(g.count));
  S32(base, self + kCtlRemake, 1);
  // A refill out of the script's own order skips its UpdateSel: put the cursor where we want it here too.
  uint32_t row = Control(ctx, base, self, 0);
  if (row) Call(sub_82926D10, ctx, base, row, uint32_t(std::clamp(g.cursor, 0, g.count - 1)), 1);
  RunUpdateSel(ctx, base, self);
  // The script shows / hides the scroll bar only after a filter change (subrow states 300-330): do it here too.
  if (g.count < 10) {
    PlayAnim(ctx, base, self, "hide_scr_bar");
  } else {
    PlayAnim(ctx, base, self, "disp_scr_bar");
    PlayAnim(ctx, base, self, "arw_up_on");
    PlayAnim(ctx, base, self, "arw_dwn_on");
  }
  HideSpareDashes(ctx, base, self);
  CtlDump(ctx, base, self, "refill");
}

// The red top bar is the shared screen header (sub_82940588): it looks its text up again only when its stored hash
// (+136) changes, so a mode change clears that hash and the next lookup (titles.h hook -> TitlesScreenText) answers
// with the mode's line. sub_828F03E0 (SetTopBar's call) is not that bar: it never showed (tscreen4-8).
inline std::atomic<bool> g_header_dirty{false};
constexpr uint32_t kTipLookupLr = 0x8290EC88;  // sub_8290EC08's sub_82B29CB0 call (the help bar's tip ticker)
constexpr uint32_t kBoardDescHash = 0x905A15C5; // "This leaderboard showcases the best Title Defense Mode players."
// Help line set (static_x.mpc 'navi' records {u16 id, u8 page, 0, buttons[8], ytx hash}): 107 = A SELECT / B BACK / Y
// (8E619B56) / LT or RT (1655A5BB), then START / BACK; 215 and 119 also have the LB or RB CHANGE CATEGORY page.
constexpr uint32_t kHelpId = 107;
inline void TopBar(const PPCContext&, uint8_t*) { g_header_dirty = true; }
inline std::string TopBarText() {
  if (g.legends) return "LEGENDARY ENCOUNTERS";
  if (g.mode == 1)
    return fmt::format("{} {}: PICK CHAMPION", ufc3_titles::kPromoName[g.promo], ufc3_titles::kClassName[g.pick_cls]);
  return "TITLES";
}
// Bottom ticker (the screen's description line, then the stock gameplay tips): our button help instead.
inline std::string TickerText() {
  if (g.legends)
    // the ticker is not looked up again after a toggle (lf-screen-8): one line for both states
    return "A: pick your fighter (the legend's class; OPEN WEIGHT: any class).     Y: open weight.     "
           "B: main menu.";
  if (g.mode == 1) return "A: set champion.     X: back.     B: main menu.";
  return "A: pick a champion.     Y: vacate.     LT / RT or LEFT / RIGHT: UFC, PRIDE, WEC or STRIKEFORCE.     B: main menu.";
}

// The filter value (UFC / PRIDE / WEC / STRIKEFORCE); the fifth dash (4) is clamped back: right from STRIKEFORCE stays
// there, and LT from UFC (the filter wraps to 4) stays on UFC.
inline int ReadPromo(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  uint32_t f = Control(ctx, base, self, 1);
  int v = Value(ctx, base, f);
  const int n = g.legends ? 2 : ufc3_titles::kPromos;  // legends: OPEN WEIGHT off / on only
  if (g.legends && v != g.promo) {  // only Y moves it (ApplyPending): anything else goes back
    if (f) Call(sub_82926D10, ctx, base, f, uint32_t(g.promo), 1);
    if (Trace()) REXLOG_INFO("[tscreen] legends filter {} put back to {}", v, g.promo);
    v = g.promo;
  } else if (v >= n) {
    int nv = g.promo == 0 ? 0 : n - 1;
    if (f) Call(sub_82926D10, ctx, base, f, uint32_t(nv), 1);
    if (Trace()) REXLOG_INFO("[tscreen] filter {} clamped to {}", v, nv);
    v = nv;
  }
  return v < 0 ? 0 : v;
}

// A on a row.
inline void OnAccept(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  uint64_t now = GetTickCount64();
  if (now - g.last_action < 250) return;  // IsCampUser and IsNoCampUser of one press
  g.last_action = now;
  int row = Value(ctx, base, Control(ctx, base, self, 0));
  if (g.legends) {
    if (row < 0 || row >= int(g.lrows.size()) || !g_legend_pick) return;
    REXLOG_INFO("[tscreen] A on legend row {} (open weight {})", row, g.promo ? "on" : "off");
    g_legend_pick(row, g.promo != 0);
    return;
  }
  if (g.mode == 0) {
    if (row < 0 || row >= int(g.belts.size())) return;
    g.pick_cls = g.belts[row].cls;
    g.mode = 1;
    g.cursor = 0;
    BuildRows(ctx, base);
    for (size_t i = 0; i < g.picks.size(); ++i)
      if (g.picks[i].id == g.belts[row].champion_id) g.cursor = int(i);
    REXLOG_INFO("[tscreen] A on {} {}: picker, {} fighters", ufc3_titles::kPromoKey[g.promo],
                ufc3_titles::kClassKey[g.pick_cls], g.picks.size());
  } else {
    if (row < 0 || row >= int(g.picks.size())) return;
    int id = g.picks[row].id;
    bool ok = ufc3_titles::SetChampion(g.promo, g.pick_cls, id);
    REXLOG_INFO("[tscreen] A on fighter {} '{}': SetChampion {} {} -> {}", id, g.picks[row].name,
                ufc3_titles::kPromoKey[g.promo], ufc3_titles::kClassKey[g.pick_cls], ok ? "ok" : "FAILED");
    g.mode = 0;
    g.cursor = 0;
    BuildRows(ctx, base);
    for (size_t i = 0; i < g.belts.size(); ++i)
      if (g.belts[i].cls == g.pick_cls) g.cursor = int(i);
  }
  Refill(ctx, base, self);
  TopBar(ctx, base);
}
// Y (DispGamerCard): vacate the class under the cursor.
inline void OnVacate(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  if (g.legends) {  // Y: open weight on / off
    g_pending_promo = g.promo ? -1 : 1;
    return;
  }
  if (g.mode != 0) return;
  int row = Value(ctx, base, Control(ctx, base, self, 0));
  if (row < 0 || row >= int(g.belts.size())) return;
  int cls = g.belts[row].cls;
  bool ok = ufc3_titles::Vacate(g.promo, cls);
  REXLOG_INFO("[tscreen] vacate {} {}: {}", ufc3_titles::kPromoKey[g.promo], ufc3_titles::kClassKey[cls],
              ok ? "ok" : "FAILED");
  g.cursor = row;
  Refill(ctx, base, self);
}
// X (HistoryDetailDispHide): back from the picker.
inline void OnBack(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  if (g.legends || g.mode != 1) return;
  g.mode = 0;
  BuildRows(ctx, base);
  g.cursor = 0;
  for (size_t i = 0; i < g.belts.size(); ++i)
    if (g.belts[i].cls == g.pick_cls) g.cursor = int(i);
  REXLOG_INFO("[tscreen] back from the picker");
  Refill(ctx, base, self);
  TopBar(ctx, base);
}

// Script list labels (LDB_BOARD's LAYOUT_LIST headers, FILTER_LIST, BOARD_LIST tab): a STR cell's text pointer is at
// cell+4 (SetTopBar reads it there); point it at our text and set the cell's own buffer too.
struct Label {
  const char* list;
  int item;
  const char* text;
};
constexpr Label kLabels[] = {
    {"LAYOUT_LIST", 0, " "},   {"LAYOUT_LIST", 1, "CHAMPION"}, {"LAYOUT_LIST", 17, "CLASS"},
    {"LAYOUT_LIST", 23, "DEFENSES"}, {"LAYOUT_LIST", 24, "SINCE"},  {"LAYOUT_LIST", 25, " "},
    {"FILTER_LIST", 0, "UFC"},     {"FILTER_LIST", 1, "PRIDE"},    {"FILTER_LIST", 2, "WEC"},
    {"FILTER_LIST", 3, "STRIKEFORCE"}, {"FILTER_LIST", 4, " "},    {"BOARD_LIST", 11, "TITLES"},
};
constexpr Label kLegendLabels[] = {
    {"LAYOUT_LIST", 0, " "},   {"LAYOUT_LIST", 1, "LEGEND"}, {"LAYOUT_LIST", 17, "CLASS"},
    {"LAYOUT_LIST", 23, "VENUE"}, {"LAYOUT_LIST", 24, "RULES"},  {"LAYOUT_LIST", 25, "BEATEN"},
    {"FILTER_LIST", 0, "OPEN WEIGHT: OFF"}, {"FILTER_LIST", 1, "OPEN WEIGHT: ON"}, {"FILTER_LIST", 2, " "},
    {"FILTER_LIST", 3, " "},       {"FILTER_LIST", 4, " "},        {"BOARD_LIST", 11, "LEGENDARY ENCOUNTERS"},
};
inline std::string ReadW(uint8_t* base, uint32_t p, int max = 40) {
  std::string out;
  for (int i = 0; p >= 0x10000 && i < max; ++i) {
    uint16_t ch = uint16_t(base[p + 2 * i] << 8 | base[p + 2 * i + 1]);
    if (!ch) break;
    out += ch < 0x80 ? char(ch) : '?';
  }
  return out;
}
inline void Relabel(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  const Label* first = g.legends ? std::begin(kLegendLabels) : std::begin(kLabels);
  const Label* last = g.legends ? std::end(kLegendLabels) : std::end(kLabels);
  for (const Label* lp = first; lp != last; ++lp) {
    const Label& l = *lp;
    uint32_t id = Call(sub_82921838, ctx, base, self, GuestA(base, l.list));
    uint32_t list = Call(sub_829218C0, ctx, base, self, id);
    if (!list) continue;
    uint32_t item = Call(sub_82969588, ctx, base, list, uint32_t(l.item));
    if (item < 0x10000 || int(L32(base, item + 32)) < 1) continue;
    uint32_t cell = L32(base, item + 36);
    if (cell < 0x10000) continue;
    uint32_t w = GuestW(base, l.text);
    if (Trace() && !g.relabeled)
      REXLOG_INFO("[tscreen] label {} {}: '{}' -> '{}'", l.list, l.item, ReadW(base, L32(base, cell + 4)), l.text);
    Call(sub_82969448, ctx, base, cell, w);
    S32(base, cell + 4, w);
    S32(base, item + 12, 1);
  }
  g.relabeled = true;
}

// Stock UpdateSel after our refill: it puts the cursor on the "own row" (our g.cursor, see the dispatcher).
inline void RunUpdateSel(const PPCContext& ctx, uint8_t* base, uint32_t self) {
  PPCContext c = ctx;
  c.r1.u64 = Sp(ctx);
  c.r3.u64 = self;
  c.r4.u64 = c.r5.u64 = c.r6.u64 = 0;
  c.r7.u64 = GuestA(base, "UpdateSel");
  sub_8294A8E0(c, base);
}
inline void CtlDump(const PPCContext& ctx, uint8_t* base, uint32_t self, const char* when) {
  if (!Trace()) return;
  uint32_t r = Control(ctx, base, self, 0);
  if (!r) return;
  REXLOG_INFO("[tscreen] {}: row ctl {:08X} +16 {} +20 {} +24 {} +44 {} +52 {} +56 {} +76 {}", when, r,
              int32_t(L32(base, r + 16)), int32_t(L32(base, r + 20)), int32_t(L32(base, r + 24)),
              int32_t(L32(base, r + 44)), int32_t(L32(base, r + 52)), int32_t(L32(base, r + 56)),
              int32_t(L32(base, r + 76)));
}

// ---- text overrides (ytx fnv1 hash -> our text) ----
constexpr uint32_t Fnv1(const char* s) {
  uint32_t h = 0x811C9DC5u;
  for (; *s; ++s) h = (h * 0x01000193u) ^ uint8_t(*s);
  return h;
}
// Lookups through titles.h's sub_82B29CB0 hook (top bar, help line, the board's description line). The list labels
// (headers, tab, filter) do not come through there: Relabel() writes them into the lists.
struct TextOverride {
  uint32_t hash;
  const char* text;
};
inline const TextOverride kTexts[] = {
    {0xF4E0D6D3, "SELECT"},                                              // help 119/215: VIEW FIGHT CAMP (A)
    {0x1A57EA5E, "VACATE"},                                              // help 119: GAMER CARD (Y)
    {0x06E57057, "PROMOTION"},                                           // help 119/215: LT or RT CHANGE FILTER
    {0x8D5D1C95, "SELECT"},                                              // help 107: ACCEPT (A)
    {0x8E619B56, "VACATE"},                                              // help 107: Y
    {0x1655A5BB, "PROMOTION"},                                           // help 107: LT or RT
};
inline const TextOverride kLegendTexts[] = {
    {0xF4E0D6D3, "SELECT"},      {0x1A57EA5E, "OPEN WEIGHT"}, {0x06E57057, "OPEN WEIGHT"},
    {0x8D5D1C95, "SELECT"},      {0x8E619B56, "OPEN WEIGHT"}, {0x1655A5BB, " "},  // LT / RT do nothing here
};
inline std::unordered_map<uint32_t, uint32_t>& TextTable(uint8_t* base) {
  static std::unordered_map<uint32_t, uint32_t> table, legends;
  if (table.empty()) {
    for (const auto& t : kTexts) table[t.hash] = GuestW(base, t.text);
    for (const auto& t : kLegendTexts) legends[t.hash] = GuestW(base, t.text);
  }
  return g.legends ? legends : table;
}

// D-pad LEFT / RIGHT on the board also step through the promotions (the stock filter keys are LT / RT). The pad
// listener only notes the press (+-1 per press); the board applies it on its next script call (guest context).
inline void (*g_prev_pad)(uint8_t*, uint32_t, uint32_t) = nullptr;
inline void OnPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (g_prev_pad) g_prev_pad(base, user, state);
  static uint16_t last = 0;
  if (user != 0 || !g_on) return;
  uint16_t b = uint16_t(base[state + 4] << 8 | base[state + 5]);
  uint16_t down = uint16_t(b & ~last);
  last = b;
  if (down & 0x1) --g_pending_move;     // UP
  if (down & 0x2) ++g_pending_move;     // DOWN
  if (g.legends) {  // OPEN WEIGHT is Y only (OnVacate; owner 12-06 "just make it Triangle"): the triggers never reach
    base[state + 6] = base[state + 7] = 0;  // the stock filter (its LT / RT tab steps lit two dashes at once)
    return;
  }
  if (down & 0x4) --g_pending_promo;    // LEFT = previous promotion
  if (down & 0x8) ++g_pending_promo;    // RIGHT = next
}
inline const bool kPadHook = (g_prev_pad = ufc3_bk::g_on_pad, ufc3_bk::g_on_pad = &OnPad, true);

}  // namespace ufc3_tscreen

// ======== TEST-ONLY ROUTE (swap for ufc3_menus::RegisterRoute(4, 0x5795F5D0, TitlesRouteBefore, TitlesRouteEnabled)
// once the menus session's row->scene table exists; delete this whole hook then) ========
extern "C" REX_FUNC(sub_82939868) {
  using namespace ufc3_tscreen;
  uint32_t self = ctx.r3.u32;
  __imp__sub_82939868(ctx, base);
  if (g_leaving.exchange(false)) {  // back on the main menu after B: titles mode ends
    g_on = false;
    REXLOG_INFO("[tscreen] main menu again: titles mode off");
  }
  if (!(REXCVAR_GET(ufc3_titles_screen_test) || (g_menu_route && g_menu_route())) || self < 0x10000) return;
  uint32_t next = L32(base, self + kMainMenuNext);
  static uint32_t last = 0;
  if (next == last) return;  // every script call of the menu comes through here: act once per accept
  last = next;
  // Row 2 (LEGEND FIGHTS, the script's accept 2505) sends the SHOP scene too: the top cursor tells the rows apart.
  uint32_t flow = L32(base, kHudPtr);
  const bool legend_row = flow >= 0x10000 && base[flow + 0x74 + 0x34] == (ordered_main ? 4 : 2);
  if (next == kSceneShopTop && legend_row && g_legend_rows && LegendMenuOn() && g_menu_route && g_menu_route()) {
    LegendRouteBefore(base);
    S32(base, self + kMainMenuNext, kSceneLdbBoard);
    last = kSceneLdbBoard;
    REXLOG_INFO("[tscreen] main menu LEGEND FIGHTS -> LDB_BOARD");
    return;
  }
  if (next == kSceneShopTop && !TitlesRouteEnabled() && g_menu_route && g_menu_route())  // the row always opens the manager
    rex::cvar::SetFlagByName("ufc3_titles", "true");
  if (next == kSceneShopTop && TitlesRouteEnabled()) {
    TitlesRouteBefore(base);
    S32(base, self + kMainMenuNext, kSceneLdbBoard);
    last = kSceneLdbBoard;
    REXLOG_INFO("[tscreen] main menu SHOP/TITLES -> LDB_BOARD");
  } else if (next != kSceneLdbBoard && g_on) {
    g_on = false;
    if (Trace()) REXLOG_INFO("[tscreen] main menu -> {:08X}: titles mode off", next);
  }
}
// ======== end of the test-only route ========

// Main menu item states (sub_829391B0: list 0's items +12 enabled, +72 locked; lf-screen-1/2: the Xbox LIVE row, our
// LEGEND FIGHTS row 2, came out locked and the cursor skipped it). Afterwards: row 2 enabled and unlocked.
REX_EXTERN(__imp__sub_829391B0);
REX_EXTERN(__imp__sub_828F3A20);  // pac name resolver (suffix by flow+312 = PRIDE flag)
extern "C" REX_FUNC(sub_829391B0) {
  using namespace ufc3_tscreen;
  uint32_t self = ctx.r3.u32;
  PPCContext keep = ctx;
  if (g_legend_pride_set) {  // owner 12-07: the PRIDE GRAND PRIX footer logo stayed on the main menu after a PRIDE legend row
    g_legend_pride_set = false;
    if (const uint32_t flow = L32(base, 0x834458F8)) {
      ctx.r3.u64 = flow;
      ctx.r4.u64 = 0;
      __imp__sub_828F0A18(ctx, base);
      ctx = keep;
      REXLOG_INFO("[tscreen] main menu: SetPRIDE(0) after a PRIDE legend row (stock footer logo)");
    }
  }
  __imp__sub_829391B0(ctx, base);
  if (!g_legend_rows || !LegendMenuOn() || !g_menu_route || !g_menu_route() || self < 0x10000) return;
  uint32_t list = Call(sub_829218C0, keep, base, self, 0);
  uint32_t item = list >= 0x10000 ? Call(sub_82969588, keep, base, list, 2) : 0;
  if (item >= 0x10000 && (L32(base, item + 12) != 1 || L32(base, item + 72) != 0)) {
    S32(base, item + 12, 1);
    S32(base, item + 72, 0);
    static bool logged = false;
    if (!logged) {
      logged = true;
      REXLOG_INFO("[tscreen] main menu row 2 (LEGEND FIGHTS) unlocked");
    }
  }
}

// LEGEND-PRIDE-FOOTER (owner 12-07): the main menu scene resolves its pacs (MainMenu.pac -> the _pr footer) while the guest
// PRIDE flag from a PRIDE legend row is still 1; SetPRIDE(0) in the menu update (sub_829391B0) comes after. Clear it here,
// right before MainMenu.pac is resolved (proof run 12-12: 'menu/mad/MainMenu.pac' resolved with pride=1 after the fight).
extern "C" REX_FUNC(sub_828F3A20) {
  using namespace ufc3_tscreen;
  uint32_t flow = ctx.r3.u32, name = ctx.r4.u32;
  if (flow >= 0x10000 && name >= 0x10000 && L32(base, flow + 312) != 0) {
    char b[64] = {};
    for (int i = 0; i < 63; ++i) { b[i] = (char)*(base + name + i); if (!b[i]) break; }
    if (strstr(b, "MainMenu")) {
      g_legend_pride_set = false;
      PPCContext keep = ctx;
      ctx.r3.u64 = flow;
      ctx.r4.u64 = 0;
      __imp__sub_828F0A18(ctx, base);
      ctx = keep;
      REXLOG_INFO("[tscreen] '{}' resolving: SetPRIDE(0) after a PRIDE legend row (stock UFC footer)", b);
    }
  }
  __imp__sub_828F3A20(ctx, base);
}

// B on the board: the owner turns "LDB_CHANNEL" into its scene id; titles mode goes back to the main menu.
extern "C" REX_FUNC(sub_829D80E8) {
  using namespace ufc3_tscreen;
  uint32_t self = ctx.r3.u32;
  __imp__sub_829D80E8(ctx, base);
  if (!g_on || self < 0x10000) return;
  if (L32(base, self + kOwnerNext) == kSceneLdbChannel) {
    // A legend pick: straight to its scene (exhibition SELECT FIGHTER; the owner's next id is an explicit jump, flow
    // request 3), titles mode off here since no main menu comes.
    if (const uint32_t to = g.legends && g_legend_back ? g_legend_back(base) : 0) {
      S32(base, self + kOwnerNext, to);
      if (const uint32_t flow = L32(base, 0x834458F8)) {  // SetPRIDE: UFC rows clear a leftover PRIDE flag
        PPCContext keep = ctx;
        ctx.r3.u64 = flow;
        ctx.r4.u64 = g_legend_pride;
        __imp__sub_828F0A18(ctx, base);
        ctx = keep;
        g_legend_pride_set = g_legend_pride != 0;
      }
      g_on = false;
      REXLOG_INFO("[tscreen] B after a legend pick: -> scene {:08X}, titles mode off", to);
      return;
    }
    S32(base, self + kOwnerNext, kSceneMainMenu);
    g_leaving = true;
    REXLOG_INFO("[tscreen] B: back to MAIN_MENU");
  }
}

// Board controller ctor: it reads the settings block [0x8335E078] (+0x98F0), which only the Xbox LIVE menu creates
// (sub_82938CD8; offline it is null: tscreen2-a crashed reading 0x98F0). Titles mode creates it the game's way, then
// puts the board / ALL TIME values in (the main menu's scene init frees it again, sub_82939900).
extern "C" REX_FUNC(sub_82944070) {
  using namespace ufc3_tscreen;
  if (g_on) {
    if (L32(base, kSettingsPtr) < 0x10000) {
      PPCContext c = ctx;
      c.r1.u64 = Sp(ctx);
      sub_82938CD8(c, base);
      REXLOG_INFO("[tscreen] settings block created: {:08X}", L32(base, kSettingsPtr));
    }
    uint32_t s = L32(base, kSettingsPtr);
    if (s >= 0x10000) {
      S32(base, s + 0x98F4, kBoardTitle);
      S32(base, s + 0x98F0, 0);
    }
  }
  uint32_t self = ctx.r3.u32;
  __imp__sub_82944070(ctx, base);
  if (g_on && self >= 0x10000) Relabel(ctx, base, self);
}

// Row count of a leaderboard view: the TITLE board's views (46 + filter, monthly 97 + filter) = our row count.
extern "C" REX_FUNC(sub_82A88B78) {
  using namespace ufc3_tscreen;
  uint32_t view = ctx.r4.u32;
  if (g_on && ((view >= 46 && view <= 50) || (view >= 97 && view <= 101))) {
    ctx.r3.u64 = uint32_t(g.count);
    return;
  }
  __imp__sub_82A88B78(ctx, base);
}

// TITLE DEFENSE fill: ours while titles mode is on.
extern "C" REX_FUNC(sub_82949420) {
  using namespace ufc3_tscreen;
  if (!g_on) {
    __imp__sub_82949420(ctx, base);
    return;
  }
  Fill(ctx, base, ctx.r3.u32);
}

// Text lookups: our labels while titles mode is on (served by titles.h's sub_82B29CB0 hook, one hook for that function).
namespace ufc3_tscreen {
// EMm0200-001. Refresh only the native Event Settings caption, never other screens.
inline constexpr uint32_t kEventCaption = Fnv1("EMm0200-001");
static_assert(kEventCaption == 0xdae3c424);
inline std::atomic<uint32_t> eventCaption{0};
inline std::atomic<bool> eventCaptionDirty{false};
inline void SetEventCaption(uint32_t ptr) {
  if (eventCaption.exchange(ptr) != ptr) eventCaptionDirty = true;
}
}  // namespace ufc3_tscreen
inline void TitlesScreenText(PPCContext& ctx, uint8_t* base, uint32_t hash) {
  using namespace ufc3_tscreen;
  if (hash == kEventCaption && uint32_t(ctx.lr) == 0x8294114C) {
    if (auto caption = eventCaption.load()) ctx.r3.u64 = caption;
    return;
  }
  if (!g_on) return;
  auto& t = TextTable(base);
  auto it = t.find(hash);
  if (Trace()) {
    static std::unordered_map<uint32_t, int> seen;
    if (seen.size() < 400 && !seen.count(hash)) {
      seen[hash] = 1;
      std::string s;
      uint32_t p = ctx.r3.u32;
      for (int i = 0; p >= 0x10000 && i < 80; ++i) {
        uint16_t ch = uint16_t(base[p + 2 * i] << 8 | base[p + 2 * i + 1]);
        if (!ch) break;
        s += ch < 0x80 ? char(ch) : '?';
      }
      REXLOG_INFO("[tscreen] text {:08X} '{}' from {:08X}{}", hash, s, uint32_t(ctx.lr), it != t.end() ? " (ours)" : "");
    }
  }
  if (it != t.end()) ctx.r3.u64 = it->second;
  if (hash == Fnv1("OLLm0300-001") || hash == Fnv1("OLLm0300-002"))   // top bar (header object, ALL TIME / MONTHLY)
    ctx.r3.u64 = GuestW(base, TopBarText());
  else if (hash == kBoardDescHash ||
           // sub_8290EC08 also serves the help bar's short words (' or ' between LB / RB): only the tip sentences
           (uint32_t(ctx.lr) == kTipLookupLr && it == t.end() && ReadW(base, ctx.r3.u32, 32).size() >= 24))
    ctx.r3.u64 = GuestW(base, TickerText());
}
inline const bool kTitlesScreenTextHook = (ufc3_titles::g_text_override = &TitlesScreenText, true);

// Pad input noted by OnPad, applied with the guest context (every board update and script call).
inline void ApplyPending(PPCContext& ctx, uint8_t* base, uint32_t self) {
  using namespace ufc3_tscreen;
  if (int step = g_pending_promo.exchange(0), p = std::clamp(g.promo + step, 0, g.legends ? 1 : ufc3_titles::kPromos - 1);
      step && p != g.promo) {
    uint32_t f = Control(ctx, base, self, 1);
    if (f) Call(sub_82926D10, ctx, base, f, uint32_t(p), 1);
    g.promo = p;
    g.mode = 0;
    // legends: the same rows either way, the cursor stays on its legend (lf-screen-8 went back to row 0)
    g.cursor = g.legends ? Value(ctx, base, Control(ctx, base, self, 0)) : 0;
    REXLOG_INFO("[tscreen] d-pad: {}", g.legends ? (p ? "OPEN WEIGHT on" : "OPEN WEIGHT off") : ufc3_titles::kPromoName[p]);
    Refill(ctx, base, self);
    TopBar(ctx, base);
  }
  if (int mv = g_pending_move.exchange(0); mv != 0) {
    int cur = Value(ctx, base, Control(ctx, base, self, 0));
    g.cursor = std::clamp(cur + mv, 0, std::max(0, g.count - 1));
    RunUpdateSel(ctx, base, self);
    // resync only when this move came during the previous move's scroll animation; a lone move needs none and the
    // second UpdateSel on the same row made the red highlight blink 0.7 s after each landing
    uint64_t now = GetTickCount64();
    g.resync_at = now < g.last_move_at + 700 ? now + 700 : 0;
    g.last_move_at = now;
    if (Trace()) REXLOG_INFO("[tscreen] cursor {} -> {}", cur, g.cursor);
    CtlDump(ctx, base, self, "move");
  } else if (g.resync_at && GetTickCount64() >= g.resync_at) {
    g.resync_at = 0;
    RunUpdateSel(ctx, base, self);
    CtlDump(ctx, base, self, "resync");
  }
}

// Screen header (top bar) update: force a new lookup after a mode change (see TopBar).
REX_EXTERN(__imp__sub_82940588);
extern "C" REX_FUNC(sub_82940588) {
  if (ufc3_tscreen::g_on && ufc3_tscreen::g_header_dirty.exchange(false) && ctx.r3.u32 >= 0x10000) {
    ufc3_titles::S32(base, ctx.r3.u32 + 136, 0);
    if (ufc3_tscreen::Trace()) REXLOG_INFO("[tscreen] header: new lookup ('{}')", ufc3_tscreen::TopBarText());
  }
  if (ctx.r3.u32 >= 0x10000 && ufc3_tscreen::eventCaptionDirty.exchange(false) &&
      ufc3_titles::L32(base, ctx.r3.u32 + 136) == ufc3_tscreen::kEventCaption)
    ufc3_titles::S32(base, ctx.r3.u32 + 136, 0);
  if (ctx.r3.u32 >= 0x10000 && ufc3_titles::g_belt_header_dirty &&
      ufc3_titles::L32(base, ctx.r3.u32 + 136) == ufc3_titles::kVenueHeaderHash) {
    ufc3_titles::g_belt_header_dirty = false;
    ufc3_titles::S32(base, ctx.r3.u32 + 136, 0);
  }
  __imp__sub_82940588(ctx, base);
}

// Stock UpdateSel (case 57) picks the row by the filter: 0-2 (PLAYER / FRIEND / CAMP) -> sub_829456B8 (the player's own
// row = our cursor), 3-4 (HISTORY / TOP 100) -> this one, which puts the row cursor back on 0. STRIKEFORCE is filter 3,
// so DOWN there snapped back to the top every time (sfscroll1/4). Titles mode: that UpdateSel call takes the own-row path.
constexpr uint32_t kUpdateSelTopLr = 0x8294BAC0;  // sub_8294A8E0 UpdateSel's sub_82943C18 call
REX_EXTERN(__imp__sub_82943C18);
extern "C" REX_FUNC(sub_82943C18) {
  if (ufc3_tscreen::g_on && uint32_t(ctx.lr) == kUpdateSelTopLr) {
    sub_829456B8(ctx, base);
    return;
  }
  __imp__sub_82943C18(ctx, base);
}

// Board controller update (every frame): pad moves show at once, not at the next script call.
REX_EXTERN(__imp__sub_8294A600);
extern "C" REX_FUNC(sub_8294A600) {
  if (ufc3_tscreen::g_on && ctx.r3.u32 >= 0x10000) {
    PPCContext keep = ctx;
    ApplyPending(keep, base, ctx.r3.u32);
  }
  __imp__sub_8294A600(ctx, base);
}

// Board controller script calls.
extern "C" REX_FUNC(sub_8294A8E0) {
  using namespace ufc3_tscreen;
  if (!g_on) {
    __imp__sub_8294A8E0(ctx, base);
    return;
  }
  uint32_t self = ctx.r3.u32, np = ctx.r7.u32;
  std::string name = np >= 0x10000 ? std::string(reinterpret_cast<const char*>(base + np),
                                                 strnlen(reinterpret_cast<const char*>(base + np), 64))
                                   : std::string();
  auto ret = [&](uint32_t v) {
    ctx.r3.u64 = v;
    if (Trace()) {
      static std::string last;
      static int reps = 0;
      if (name != last || ++reps % 200 == 0) REXLOG_INFO("[tscreen] call {} -> {} (ours)", name, v);
      if (name != last) reps = 0;
      last = name;
    }
  };
  // Offline stubs: no download, no dialogs, no board switching.
  if (name == "DispConnecting" || name == "DL_FriendList" || name == "DL_Leaderboard" ||
      name == "StopDL_Leaderboard" || name == "IsStopEnd" || name == "IsDLComplete" ||
      name == "IsDLCompleteFriendList" || name == "SetChannelType" || name == "UpdateDispMine" ||
      name == "UpdateClassLabel" || name == "IsNotHistoryDetail" || name == "IsNoCampUser" ||
      name == "UpdateHistoryDetail" || name == "HideHistoryDetail")
    return ret(1);
  if (name == "IsNoDLCompleteFriendList" || name == "IsNotDLComplete" || name == "IsDLFailed" ||
      name == "IsNotChangeWait" || name == "IsHistoryDetail" || name == "IsLeftChanged" || name == "IsRightChanged")
    return ret(0);
  ApplyPending(ctx, base, self);
  if (Trace()) {
    uint32_t hud = L32(base, kHudPtr);
    static int last_help = -1;
    int h = hud >= 0x10000 ? base[hud + 224] : -1;
    if (h != last_help) REXLOG_INFO("[tscreen] help id now {} (at {})", h, name);
    last_help = h;
  }
  if (name == "SetLBHelp") {  // our help set instead of 119 (LB or RB CHANGE CATEGORY page)
    uint32_t hud = L32(base, kHudPtr);
    if (hud >= 0x10000) Call(sub_828F0440, ctx, base, hud, kHelpId);
    return ret(1);
  }
  if (name == "IsListNumZero") return ret(g.count == 0);
  if (name == "IsListNumNotZero") return ret(g.count != 0);
  if (name == "IsItemDispNumUnder") return ret(g.count < 10);
  if (name == "IsNoItemDispNumUnder") return ret(g.count >= 10);
  if (name == "ReMakeRankInfList") {
    int promo = ReadPromo(ctx, base, self);
    if (promo != g.promo) {
      g.promo = promo;
      g.mode = 0;
      g.cursor = 0;
    }
    BuildRows(ctx, base);
    PPCContext keep = ctx;
    __imp__sub_8294A8E0(ctx, base);  // stock: count (ours), fill (ours), list_on, IsRemakeList = 1
    Relabel(keep, base, self);
    HideSpareDashes(keep, base, self);
    RunUpdateSel(keep, base, self);
    CtlDump(keep, base, self, "remake");
    if (Trace()) REXLOG_INFO("[tscreen] ReMakeRankInfList: promo {} mode {} rows {}", g.promo, g.mode, g.count);
    return;
  }
  if (name == "UpdateSel") {
    uint32_t mgr = L32(base, self + kCtlMgr);  // sub_82A87838(mgr, board) = the player's own row: our cursor
    if (mgr >= 0x10000) S32(base, mgr + (kBoardTitle + 23) * 4, uint32_t(std::clamp(g.cursor, 0, g.count - 1)));
    __imp__sub_8294A8E0(ctx, base);
    return;
  }
  if (name == "SetTopBar") {  // stock also sets help 119: back to ours
    __imp__sub_8294A8E0(ctx, base);
    uint32_t hud = L32(base, kHudPtr);
    if (hud >= 0x10000) Call(sub_828F0440, ctx, base, hud, kHelpId);
    g_header_dirty = true;
    return;
  }
  if (name == "IsCampUser") {
    OnAccept(ctx, base, self);
    return ret(0);
  }
  if (name == "DispGamerCard") {
    REXLOG_INFO("[tscreen] DispGamerCard (trigger 129)");
    OnVacate(ctx, base, self);
    return ret(1);
  }
  if (name == "HistoryDetailDispHide") {
    REXLOG_INFO("[tscreen] HistoryDetailDispHide (trigger 128)");
    OnBack(ctx, base, self);
    return ret(1);
  }
  __imp__sub_8294A8E0(ctx, base);
  if (Trace()) {
    static std::string last;
    if (name != last) REXLOG_INFO("[tscreen] call {} -> {} (stock)", name, ctx.r3.s32);
    last = name;
  }
}
