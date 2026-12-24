#include "vt_gp_mode.h"
// ufc3 - open weight in Tournament Mode (QUEUE TOU-OW-ROW, FINDINGS-open-weight.md 'OPEN-WEIGHT-TOURNAMENTS').
//
// TOURNAMENT OPTIONS (script TOU_OPTION) is script-driven. Its row init sub_82A94790(scene, ?, id, control) fills each
// row control from the tournament object [0x8335D5B8] (+20 PRIDE flag, +24 u16 class); SetStatus sub_82A94960 reads
// the rows back (control +20 = value) and stores them: row id 1 = WEIGHT CLASS, its index goes to sub_82A94620 with
// the PRIDE flag from the object (UFC 0..6 = BW..HW, 7 RANDOM; PRIDE 0..3 = LW WW MW HW, 4 RANDOM; class 0 HW .. 6 BW).
// The scene builds a runtime copy of the stt's WEIGHT_LIST per rule set (UFC 8 items, PRIDE 5: items +8 = stt item
// 2 3 4 6 7, cell 1 = the PRIDE label) and the row control's count (+28) follows it (8 / 5).
//
// OPEN WEIGHT = one more item after RANDOM: at the weight row's init a new item is appended to the runtime list (cells
// from RANDOM's, text "OPEN WEIGHT" / "PRIDE OPEN WEIGHT" in cell 0, which the row draws under both rule sets, written
// as titles_screen.h's Relabel writes list labels) and the row's count goes up by one, so LEFT / RIGHT step onto it
// and wrap as for any value. The pip strip under the value was made with the control (8 / 5 pips): none lights on
// OPEN WEIGHT. (The stock list build does not go through sub_82AD8B28, so the item cannot be added before that.)
// SetStatus with that index turns g_on on and stores HW as the tournament's class (the bracket fill = TOU-OW-FIELD);
// any other value turns it off. A return to the screen (tournament object kept) puts the row back on OPEN WEIGHT.
// g_on goes off on RULE_SELECT / the main menu (a fresh TOURNAMENT OPTIONS starts without it).
//
// ufc3_tour_ow_trace logs the row control and the runtime list ([tourow] lines).

#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "bare_knuckle.h"   // ufc3_bk::g_on_pad (pad listener chain = once per frame)
#include "quick_fight.h"    // ufc3_quick::SceneName (flow scene names)
#include "open_weight.h"    // ufc3_ow::FillAllPortraits (portrait manager with every class)
#include "titles_screen.h"  // ufc3_tscreen: script list calls (list by name, item, cell text), GuestA / GuestW

REXCVAR_DEFINE_BOOL(ufc3_tour_open_weight, true, "ufc3",
                    "Tournament Mode: OPEN WEIGHT (UFC) / PRIDE OPEN WEIGHT as a value of TOURNAMENT OPTIONS' WEIGHT "
                    "CLASS row");
REXCVAR_DEFINE_BOOL(ufc3_tour_ow_test_random, false, "ufc3",
                    "Test only: every Tournament SELECT FIGHTER pick is RANDOM (as the list's last '?' entry)");
REXCVAR_DEFINE_BOOL(ufc3_tour_ow_trace, false, "ufc3",
                    "Tournament open weight: log TOURNAMENT OPTIONS' WEIGHT CLASS row control and runtime list");

REX_EXTERN(__imp__sub_82A94790);  // TOURNAMENT OPTIONS: row init (scene, ?, id, control)
REX_EXTERN(__imp__sub_82A94960);  // TOURNAMENT OPTIONS: SetStatus (rows -> tournament object)
REX_EXTERN(__imp__sub_82926D10);  // row control: set value (ctl, value, flag): the pip strip follows it
REX_EXTERN(sub_8295C228);  // screen: loaded layout by name
REX_EXTERN(sub_82B31250);  // layout: widget index by name
REX_EXTERN(sub_82921A28);  // screen: play a named layout animation
REX_EXTERN(__imp__sub_82A94620);  // weight index -> class (scene, index, pride)

namespace ufc3_tour_ow {

constexpr uint32_t kTourPtr = 0x8335D5B8;   // tournament object: +20 PRIDE flag, +24 u16 class
constexpr uint32_t kFlowPtr = 0x834458F8;   // flow / mode object; +16 = current scene
constexpr uint32_t kRowCtlVt = 0x820FBFDC;  // script list control: value +20, count +28
constexpr int kRandomItem = 7;              // stt WEIGHT_LIST item RANDOM (its cells are the new item's template)

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
inline void S32(uint8_t* base, uint32_t a, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + a, &v, 4);
}
inline uint16_t L16(uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, base + a, 2);
  return _byteswap_ushort(v);
}
inline bool Trace() { return REXCVAR_GET(ufc3_tour_ow_trace); }
inline bool Guest(uint32_t a) { return a >= 0x40000000 && a < 0xC0000000; }

// OPEN WEIGHT picked (SetStatus stored it); read by the bracket fill / select / bouts (TOU-OW-FIELD on).
inline std::atomic<bool>& g_on = ufc3_ow::g_tour_on;  // open_weight.h's select screen reads it too (TOU-OW-MANUAL)
inline int g_ow_index = -1;   // the row value that is OPEN WEIGHT on the current screen (8 UFC / 5 PRIDE), -1 = none
inline uint32_t g_ctl = 0;
inline uint32_t g_scene = 0;        // the scene the weight row was built for (pip clips play on it)
inline bool g_pip_laid = false;     // OPEN WEIGHT's extra pip has been laid out / switched on for this screen
inline int g_pip_lit = -1;          // the row value whose pip we lit last (-1 = none yet)
inline uint32_t g_last[48] = {};

inline std::string Words(uint8_t* base, uint32_t a, int n) {
  std::string s;
  for (int i = 0; i < n; ++i) s += fmt::format("{}{:08X}", i % 8 ? " " : (i ? " | " : ""), L32(base, a + 4 * i));
  return s;
}
inline void DumpCtl(uint8_t* base, const char* tag) {
  if (!g_ctl) return;
  uint32_t tour = L32(base, kTourPtr);
  REXLOG_INFO("[tourow] {} ctl {:08X} value {} count {} | tour {:08X} pride {} class {} | {}", tag, g_ctl,
              int32_t(L32(base, g_ctl + 20)), int32_t(L32(base, g_ctl + 28)), tour,
              tour ? int32_t(L32(base, tour + 20)) : -9, tour ? int32_t(L16(base, tour + 24)) : -9,
              Words(base, g_ctl, 32));
}
inline bool CtlAlive(uint8_t* base) { return g_ctl && L32(base, g_ctl) == kRowCtlVt && L32(base, g_ctl + 28) < 64; }

// Other rows of TOURNAMENT OPTIONS (tour_arena.h: ARENA / REFEREE, ids 11 / 12): called after the stock row init of
// every row and after the stock SetStatus.
inline void (*g_row_init)(PPCContext& ctx, uint8_t* base, uint32_t scene, uint32_t id, uint32_t ctl) = nullptr;
inline void (*g_set_status)(PPCContext& ctx, uint8_t* base, uint32_t scene) = nullptr;
// The TOURNAMENT BRACKET screen's init (sub_829976C8, below; each time the bracket shows): tour_arena.h drops a bout's
// RULES push there.
inline void (*g_on_bracket)(uint8_t* base) = nullptr;

inline std::string ItemText(uint8_t* base, uint32_t item, int cell) {
  uint32_t arr = L32(base, item + 36);
  if (cell >= int(L32(base, item + 32)) || arr < 0x10000) return {};
  return ufc3_tscreen::ReadW(base, arr + cell * ufc3_tscreen::kCellBytes + 24);
}

// The weight row's init (after the stock one): append OPEN WEIGHT to the scene's runtime WEIGHT_LIST (cells from
// RANDOM's stt item through sub_82AD8B28, as titles_screen.h's Fill makes items) and give the row one more value.
// The row's pip strip was made with the control (8 / 5 pips) and stays so: no pip lights on OPEN WEIGHT.
inline void AddOpenWeight(PPCContext& ctx, uint8_t* base, uint32_t scene, uint32_t ctl) {
  using ufc3_tscreen::Call;
  using ufc3_tscreen::CallVt;
  g_ow_index = -1;
  uint32_t lid = Call(sub_82921838, ctx, base, scene, ufc3_tscreen::GuestA(base, "WEIGHT_LIST"));
  uint32_t list = Call(sub_829218C0, ctx, base, scene, lid);
  if (!list) {
    REXLOG_WARN("[tourow] no runtime WEIGHT_LIST (id {}): no OPEN WEIGHT", int32_t(lid));
    return;
  }
  int n = 0;
  uint32_t last = 0;
  for (uint32_t item; (item = Call(sub_82969588, ctx, base, list, uint32_t(n))) >= 0x10000 && n < 16; ++n) last = item;
  const int count = int(L32(base, ctl + 28));
  if (n != count || (n != 8 && n != 5) || !last || L32(base, last + 8) != uint32_t(kRandomItem)) {
    REXLOG_WARN("[tourow] WEIGHT_LIST has {} items, row count {}, last item source {}: no OPEN WEIGHT", n, count,
                last ? int32_t(L32(base, last + 8)) : -1);
    return;
  }
  // The stt list record = the cells' template ([scene + 8] script, +40 lists, 16 bytes each; titles_screen.h Fill).
  uint32_t tmpl = L32(base, L32(base, scene + ufc3_tscreen::kCtlTemplates) + 40) + lid * 16;
  uint32_t name = L32(base, tmpl);
  if (!Guest(name) || std::strncmp(reinterpret_cast<const char*>(base + name), "WEIGHT_LIST", 12) != 0) {
    REXLOG_WARN("[tourow] WEIGHT_LIST template not found ({:08X}): no OPEN WEIGHT", tmpl);
    return;
  }
  uint32_t item = CallVt(ctx, base, list, 4);
  if (item < 0x10000) {
    REXLOG_WARN("[tourow] WEIGHT_LIST: no new item: no OPEN WEIGHT");
    return;
  }
  Call(sub_82AD8B28, ctx, base, scene, item, tmpl, uint32_t(kRandomItem));
  // The row draws cell 0 under both rule sets (the PRIDE list's cell 0 already holds the PRIDE names).
  const char* text = n == 5 && !ufc3_vt_gp::Active() ? "PRIDE OPEN WEIGHT" : "OPEN WEIGHT";
  const int cells = int(L32(base, item + 32));
  uint32_t arr = L32(base, item + 36);
  for (int c = 0; c < cells && c < 2 && arr >= 0x10000; ++c) {
    uint32_t cell = arr + c * ufc3_tscreen::kCellBytes, w = ufc3_tscreen::GuestW(base, text);
    Call(sub_82969448, ctx, base, cell, w);
    S32(base, cell + 4, w);
  }
  S32(base, item + 12, 1);
  S32(base, ctl + 28, uint32_t(n + 1));
  g_ow_index = n;
  REXLOG_INFO("[tourow] TOURNAMENT OPTIONS: '{}' added to WEIGHT_LIST as value {} (item {:08X}, {} cells)",
              ItemText(base, item, 0), n, item, cells);
  if (Trace()) {
    for (int i = 0; i <= n; ++i) {
      uint32_t it = Call(sub_82969588, ctx, base, list, uint32_t(i));
      if (it >= 0x10000)
        REXLOG_INFO("[tourow]   item {} source {} '{}' / '{}' | {}", i, int32_t(L32(base, it + 8)), ItemText(base, it, 0),
                    ItemText(base, it, 1), Words(base, it, 12));
    }
  }
}

// The row's pip strip was laid out for 8 / 5 bars: lay it out for one more (clip wc00_<n>gra = layout for n + 1 bars,
// wc00_<n>gra_on = that bar shown) and light / unlight OPEN WEIGHT's own bar as the row's value moves onto / off it.
// Clips play on the scene's TOU_opt layout, widget SelectCtrl_0001 (as game_menus.h SetTabPips does for OPT_ta1).
inline bool PlayPip(const PPCContext& parent, uint8_t* base, uint32_t scene, const std::string& clip) {
  namespace ts = ufc3_tscreen;
  const uint32_t layout = ts::Call(sub_8295C228, parent, base, scene, ts::GuestA(base, "TOU_opt"));
  if (!layout) return false;
  const uint32_t widget = ts::Call(sub_82B31250, parent, base, layout, 0, ts::GuestA(base, "SelectCtrl_0001"));
  const uint32_t name = ts::GuestA(base, clip);
  if (widget == UINT32_MAX || !name) return false;
  const uint32_t bits = L32(base, 0x8217AB68);   // stock action 6's frame, in f1 and f2
  float frame;
  std::memcpy(&frame, &bits, sizeof frame);
  PPCContext ctx = parent;
  ctx.r1.u64 = ts::Sp(parent);
  ctx.r3.u64 = scene;
  ctx.r4.u64 = name;
  ctx.r5.u64 = layout;
  ctx.r6.u64 = widget;
  ctx.r9.u64 = 0;
  ctx.f1.f64 = ctx.f2.f64 = frame;
  sub_82921A28(ctx, base);
  if (Trace()) REXLOG_INFO("[tourow] pip clip {} -> {}", clip, ctx.r3.s32);
  return ctx.r3.u32 != 0;
}
inline void PipFrame(const PPCContext& parent, uint8_t* base) {
  if (g_ow_index < 0 || !g_scene || !CtlAlive(base)) return;
  const int ow = g_ow_index;   // 8 UFC / 5 PRIDE: the new bar's index
  const int val = int(L32(base, g_ctl + 20));
  if (!g_pip_laid) {
    bool ok = PlayPip(parent, base, g_scene, fmt::format("wc00_{:02d}gra", ow));
    ok &= PlayPip(parent, base, g_scene, fmt::format("wc00_{:02d}gra_on", ow));
    if (!ok) return;   // the layout is not up yet: try next frame
    g_pip_laid = true;
    g_pip_lit = -1;
    REXLOG_INFO("[tourow] pip strip laid out for {} bars", ow + 1);
  }
  if (val == g_pip_lit) return;
  if (g_pip_lit == ow) PlayPip(parent, base, g_scene, fmt::format("wc00_{:02d}gra_notsel", ow));
  if (val == ow) PlayPip(parent, base, g_scene, fmt::format("wc00_{:02d}gra_sel", ow));
  g_pip_lit = val;
}

// Once per frame (pad poll): a fresh TOURNAMENT OPTIONS starts without OPEN WEIGHT (RULE_SELECT / main menu clear
// it); the trace logs every change of the row control.
inline void (*g_prev_pad)(uint8_t*, uint32_t, uint32_t) = nullptr;
inline uint32_t bracketScreen=0, bracketVt=0;
inline uint16_t bracketHeld=0;
inline void OnPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (g_prev_pad) g_prev_pad(base, user, state);
  if (user != 0) return;
  if (ufc3_bk::g_pad_ctx) {
    PPCContext c = *ufc3_bk::g_pad_ctx;
    PipFrame(c, base);
  }
  static uint32_t last_scene = 0;
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t scene = flow ? L32(base, flow + 16) : 0;
  if (scene && scene==bracketScreen && L32(base,scene)==bracketVt && state) {
    const uint16_t keys=L16(base,state+4)&0xF31F;
    if (keys!=bracketHeld) {
      REXLOG_INFO("[gp-pad] slot={} keys={:04X} pressed={:04X}",int32_t(L32(base,scene+6220)),keys,keys & ~bracketHeld);
      bracketHeld=keys;
    }
  } else bracketHeld=0;
  if (scene != last_scene) {
    last_scene = scene;
    std::string nm = scene ? ufc3_quick::SceneName(base, scene) : std::string();
    if ((nm.rfind("RULE_SEL", 0) == 0 || nm.rfind("MAIN_MENU", 0) == 0) && g_on.exchange(false))
      REXLOG_INFO("[tourow] OPEN WEIGHT off ({})", nm);
  }
  static bool seen = false;   // the rows are built before the flow switches to the scene
  if (g_ctl && !CtlAlive(base)) {   // screen gone (also with the trace off: the pip strip must not run on a dead scene)
    if (seen) REXLOG_INFO("[tourow] TOURNAMENT OPTIONS gone");
    g_ctl = 0;
    g_scene = 0;
    g_pip_laid = false;
    seen = false;
    return;
  }
  if (!Trace() || !g_ctl) return;
  if (!seen) {
    seen = true;
    DumpCtl(base, "on screen");
  }
  std::string diff;
  for (int i = 0; i < 48; ++i) {
    uint32_t v = L32(base, g_ctl + 4 * i);
    if (v != g_last[i]) diff += fmt::format(" +{:X} {:08X}->{:08X}", 4 * i, g_last[i], v);
    g_last[i] = v;
  }
  if (!diff.empty()) REXLOG_INFO("[tourow] ctl change:{}", diff);
}
inline const bool kPadHook = (g_prev_pad = ufc3_bk::g_on_pad, ufc3_bk::g_on_pad = &OnPad, true);

// TOU-OW-CHAMP-TEXT: the bracket header / result screens look up "<CLASS> TOURNAMENT CHAMPION" for the stored class (HW).
// While OPEN WEIGHT is on, the lookup's answer swaps HEAVYWEIGHT for OPEN WEIGHT ("PRIDE " prefixes stay): the text
// manager's answer is read back and replaced only when it holds HEAVYWEIGHT + TOURNAMENT (everything else untouched).
inline void (*g_prev_text)(PPCContext& ctx, uint8_t* base, uint32_t hash) = nullptr;
inline void OnText(PPCContext& ctx, uint8_t* base, uint32_t hash) {
  if (g_prev_text) g_prev_text(ctx, base, hash);
  if (!Guest(ctx.r3.u32)) return;
  std::string t = ufc3_tscreen::ReadW(base, ctx.r3.u32, 63), up = t;
  for (char& c : up) c = char(std::toupper(uint8_t(c)));
  if (Trace() && up.find("CHAMPION") != std::string::npos) {   // which lookup answers the champion header
    static std::atomic<int> m{0};
    if (m.fetch_add(1) < 30) REXLOG_INFO("[tourow] text? {:08X} lr {:08X} on {}: '{}'", hash, uint32_t(ctx.lr), g_on.load(), t);
  }
  if (!g_on) return;
  size_t at = up.find("HEAVYWEIGHT");
  if (at == std::string::npos || up.find("TOURNAMENT") == std::string::npos || up.find("LIGHT") != std::string::npos)
    return;
  std::string out = t.substr(0, at) + "OPEN WEIGHT" + t.substr(at + 11);
  if (uint32_t g = ufc3_tscreen::GuestW(base, out)) {
    ctx.r3.u64 = g;
    static std::atomic<int> n{0};
    if (n.fetch_add(1) < 20) REXLOG_INFO("[tourow] text {:08X}: '{}' -> '{}'", hash, t, out);
  }
}
inline const bool kTextHook = (g_prev_text = ufc3_titles::g_text_override, ufc3_titles::g_text_override = &OnText, true);

// TOU-OW-CHAMP-BANNER: the bracket's gold "<CLASS> TOURNAMENT CHAMPION" banner is texture art, not text: the class
// word is a cell of TOU_main.tex/wgtcls.dds in menu/mad/TOU_main.pac (PRIDE TOU_main_pr.pac), and an OPEN WEIGHT
// tournament is stored as HW. While OPEN WEIGHT is on, the menu layer's pac load (venues.h sub_828F9028) takes
// <mods>/DAT/menu/mad/ow/<same name> instead, a copy whose HEAVYWEIGHT cell reads OPEN WEIGHT (mods_src/tour_ow).
// The trace logs every TOU_ pac load (which ones load per tournament).
inline uint32_t PacRedirect(uint8_t* base, const std::string& path) {
  if (Trace() && path.find("/TOU_") != std::string::npos)
    REXLOG_INFO("[tourow] pac load '{}' (open weight {})", path, g_on.load());
  constexpr const char kDir[] = "menu/mad/";
  // LEGENDARY ENCOUNTERS board: the TITLES board's pac (LT / RT tab icons) minus those icons: the OPEN WEIGHT bar has
  // no tabs (owner 12-07, LEGEND-BOARD-LTRT; tools/menus/titles_layout.py writes menu/mad/lg/LDB_TITLE.pac).
  if (ufc3_tscreen::g.legends && path == "menu/mad/LDB_TITLE.pac" &&
      pt6::exists(std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "menu" / "mad" /
                              "lg" / "LDB_TITLE.pac")) {
    REXLOG_INFO("[tscreen] legends board: LDB_TITLE.pac -> menu/mad/lg/LDB_TITLE.pac (no LT / RT icons)");
    return ufc3_tscreen::GuestA(base, "menu/mad/lg/LDB_TITLE.pac");
  }
  if (!g_on || !REXCVAR_GET(ufc3_tour_open_weight)) return 0;
  if (path != "menu/mad/TOU_main.pac" && path != "menu/mad/TOU_main_pr.pac") return 0;
  const std::string file = path.substr(sizeof kDir - 1);
  if (!pt6::exists(std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "menu" / "mad" /
                               "ow" / file))
    return 0;
  uint32_t to = ufc3_tscreen::GuestA(base, std::string(kDir) + "ow/" + file);
  if (to) REXLOG_INFO("[tourow] banner: {} -> menu/mad/ow/{}", path, file);
  return to;
}
inline const bool kPacHook = (ufc3_venues::g_pac_redirect = &PacRedirect, true);

// TOU-OW-FIGHTS: a PRIDE OPEN WEIGHT bout (the PRIDE ring, stage 20) is staged in a PRIDE GP arena when the pack has
// one (venues.txt 56 PRIDE GP 2003, else 57 PRIDE TOKYO DOME), like the real 2006 Openweight GP.
// The VT branch uses PRIDE's guest stage, never its default GP venue.
inline int VtStage(int stage) {
  if (stage != 20) return -1;
  const auto& venues = ufc3_venues::Venues();
  for (int id : {ufc3_vt_gp::Venue(), 77}) {
    if (id < 75 || id > 80) continue;
    const int i = ufc3_venues::VenueIndex(id);
    if (i < 0 || i >= int(venues.size())) continue;
    const auto& v = venues[i];
    if (v.pride && v.base == stage && v.arena &&
        ((id == 77 && v.name == "VALE TUDO BRASIL") || ufc3_vt::ExtraRing(i))) return i;
  }
  return -1;
}
inline int StagePick(uint8_t* base, int stage) {
  if (ufc3_vt_gp::Active() && ufc3_ow::Tournament(base)) return VtStage(stage);
  uint32_t tour = L32(base, kTourPtr);
  if (!g_on || stage != 20 || !ufc3_ow::Tournament(base) || !tour || L32(base, tour + 20) != 1) return -1;
  for (int id : {56, 57}) {
    int vi = ufc3_venues::VenueIndex(id);
    if (vi < 0 || ufc3_venues::Venues()[vi].base != stage) continue;
    if (ufc3_venues::g_active != vi)
      REXLOG_INFO("[tourfight] PRIDE OPEN WEIGHT bout: venue {} ({})", id, ufc3_venues::Venues()[vi].name);
    return vi;
  }
  static bool told = false;
  if (!told) REXLOG_INFO("[tourfight] PRIDE OPEN WEIGHT bout: no PRIDE GP venue (56 / 57) installed: stock PRIDE ring");
  told = true;
  return -1;
}
inline const bool kStageHook = (ufc3_venues::g_stage_pick = &StagePick, true);

}  // namespace ufc3_tour_ow

extern "C" REX_FUNC(sub_82A94790) {
  using namespace ufc3_tour_ow;
  const uint32_t scene = ctx.r3.u32, id = ctx.r5.u32, ctl = ctx.r6.u32;
  __imp__sub_82A94790(ctx, base);
  if (g_row_init) g_row_init(ctx, base, scene, id, ctl);
  if (id != 1 || !ctl || L32(base, ctl) != kRowCtlVt) return;
  g_ctl = ctl;
  g_scene = scene;
  g_pip_laid = false;
  g_pip_lit = -1;
  for (int i = 0; i < 48; ++i) g_last[i] = L32(base, ctl + 4 * i);
  if (Trace()) DumpCtl(base, "weight row init");
  g_ow_index = -1;
  if (!REXCVAR_GET(ufc3_tour_open_weight)) return;
  AddOpenWeight(ctx, base, scene, ctl);
  if ((g_on || ufc3_vt_gp::Active()) && g_ow_index >= 0) {   // back from the next screens: the row shows OPEN WEIGHT again
    PPCContext c = ctx;
    c.r3.u64 = ctl;
    c.r4.u64 = uint32_t(g_ow_index);
    c.r5.u64 = 0;
    sub_82926D10(c, base);
    REXLOG_INFO("[tourow] TOURNAMENT OPTIONS again: WEIGHT CLASS on OPEN WEIGHT");
  }
  for (int i = 0; i < 48; ++i) g_last[i] = L32(base, ctl + 4 * i);
}
extern "C" REX_FUNC(sub_82926D10) {
  using namespace ufc3_tour_ow;
  const uint32_t ctl = ctx.r3.u32;
  __imp__sub_82926D10(ctx, base);
  if (ctl && ctl == g_ctl) {
    PPCContext saved = ctx;
    PipFrame(ctx, base);
    ctx = saved;
  }
}
extern "C" REX_FUNC(sub_82A94960) {
  using namespace ufc3_tour_ow;
  if (Trace()) DumpCtl(base, "SetStatus before");
  const uint32_t scene = ctx.r3.u32;
  __imp__sub_82A94960(ctx, base);
  ufc3_attire::BeginBracket(base, L32(base, kTourPtr));
  if (g_set_status) g_set_status(ctx, base, scene);
  uint32_t tour = L32(base, kTourPtr);
  REXLOG_INFO("[tourow] SetStatus: OPEN WEIGHT {} | tour pride {} class {}", g_on ? "on" : "off",
              tour ? int32_t(L32(base, tour + 20)) : -9, tour ? int32_t(L16(base, tour + 24)) : -9);
}
// SetStatus's weight index -> class: OPEN WEIGHT's index sets the switch and stores HW; every other index clears it.
extern "C" REX_FUNC(sub_82A94620) {
  using namespace ufc3_tour_ow;
  const int32_t idx = ctx.r4.s32;
  const uint32_t pride = ctx.r5.u32;
  if (g_ow_index >= 0 && idx == g_ow_index && REXCVAR_GET(ufc3_tour_open_weight)) {
    if (!g_on.exchange(true)) REXLOG_INFO("[tourow] OPEN WEIGHT on ({})", pride ? "PRIDE" : "UFC");
    ctx.r3.u64 = 0;   // HW
    return;
  }
  if (g_on.exchange(false)) REXLOG_INFO("[tourow] OPEN WEIGHT off (weight index {})", idx);
  __imp__sub_82A94620(ctx, base);
  if (Trace()) REXLOG_INFO("[tourow] weight index {} pride {} -> class {}", idx, pride, int32_t(ctx.r3.u32));
}

// ---- TOU-OW-FIELD: the bracket screen's field (FIGHTER AUTO SELECT ON) ----
// The TOURNAMENT BRACKET screen (init sub_829976C8) builds its own class list at +212 (sub_82EF6038(list, db, class
// +5576, 63); 416-byte entries, +396 id, +400/+404 portrait keys; list +12 = count; with flags 0x20 the last entry is
// the empty-slot placeholder that id 9999 maps to) and fills the shared portrait manager [0x8344A5D0] from it. Names and
// faces on the bracket look an id up in that list (sub_82996528(screen, id) -> index, -1 = not there -> blank box).
// The auto fill sub_829965D8(screen): slot count +5584 (0/1/2 = 4/8/16), slot ids +6356 (16 x, -1 empty) + a copy at
// +6420; stock sub_82EF5D00(list, used pids, n used, n wanted, out) draws distinct entries of that one class list.
// Open weight: at the init the list becomes every class's entries in one array (own class first, the other classes'
// fighters after it, the placeholder last) and the portrait manager gets every class (open_weight.h FillAllPortraits);
// the fill then draws each empty slot uniformly from that pool = a class weighted by its bin size, then a fighter.
REX_EXTERN(__imp__sub_829965D8);
REX_EXTERN(__imp__sub_829976C8);
REX_EXTERN(sub_82EF6038);  // list builder (list, db, class, flags, 0)
REX_EXTERN(sub_827A9DF0);  // alloc (size)
REX_EXTERN(sub_8279DFD0);  // free (p, 2)
namespace ufc3_tour_ow {
constexpr uint32_t kDbPtr = 0x83576FC8, kEntry = 416;
inline const char* kCls[7] = {"HW", "LHW", "MW", "WW", "LW", "FW", "BW"};
inline uint32_t g_merged_list = 0, g_merged_arr = 0, g_merged_count = 0;
inline std::vector<std::pair<int32_t, int>> g_merged_cls;  // id -> class of the merged list's fighters

inline void InvalidateMerge() {
  g_merged_list = g_merged_arr = g_merged_count = 0;
  g_merged_cls.clear();
}
inline bool Pride(uint8_t* base) {
  uint32_t tour = L32(base, kTourPtr);
  return tour && L32(base, tour + 20) == 1;
}
inline int ClassOf(int32_t id) {
  for (auto& [i, c] : g_merged_cls)
    if (i == id) return c;
  return -1;
}
inline void Build(PPCContext& ctx, uint8_t* base, uint32_t list, int cls, uint32_t flags) {
  PPCContext b = ctx;
  b.r3.u64 = list;
  b.r4.u64 = L32(base, kDbPtr);
  b.r5.u64 = uint32_t(cls);
  b.r6.u64 = flags;
  b.r7.u64 = 0;
  sub_82EF6038(b, base);
}
// The bracket list -> every class in one entry array (see above). Returns false if the list is not usable.
inline bool MergeClasses(PPCContext& ctx, uint8_t* base, uint32_t list, uint32_t scr) {
  if (list < 0x40000000 || !L32(base, list)) return false;
  if (list == g_merged_list && L32(base, list) == g_merged_arr &&
      L32(base, list + 12) == g_merged_count) return true;
  InvalidateMerge();  // Build replaces the array even if the final allocation fails.
  const int cls0 = L16(base, list + 4);
  const uint32_t flags0 = L32(base, list + 8);
  const bool pride = Pride(base);
  static const int kUfc[] = {0, 1, 2, 3, 4, 5, 6}, kPride[] = {0, 2, 3, 4};
  std::vector<uint8_t> other;
  std::vector<std::pair<int32_t, int>> other_cls;
  for (int k = 0; k < (pride ? 4 : 7); ++k) {
    const int c = pride ? kPride[k] : kUfc[k];
    if (c == cls0) continue;
    Build(ctx, base, list, c, flags0);
    int cnt = int32_t(L32(base, list + 12));
    if (L32(base, list + 8) & 0x20) --cnt;  // the placeholder
    const uint32_t arr = L32(base, list);
    const ufc3_ow::BarnettRows barnett(base,arr,cnt,c,scr);
    for (int e = 0; arr && e < cnt && e < 1024; ++e) {
      const int32_t id = int32_t(L32(base, arr + e * kEntry + 396));
      bool dup = id <= 0 || id == 9999 || barnett.Target(e) != uint32_t(e);
      for (auto& p : other_cls) dup = dup || p.first == id;
      if (dup) continue;
      other.insert(other.end(), base + arr + e * kEntry, base + arr + (e + 1) * kEntry);
      other_cls.push_back({id, c});
    }
  }
  Build(ctx, base, list, cls0, flags0);  // the list's own class last: its header (+4..+36) stays the stock one
  ufc3_ow::MergeDlc(ctx, base, 0, list, false, scr);  // after all portrait fills
  const uint32_t arr0 = L32(base, list);
  const int n0 = int32_t(L32(base, list + 12));
  if (!arr0 || n0 <= 0) return false;
  const bool tail = (L32(base, list + 8) & 0x20) != 0;
  const int own = tail ? n0 - 1 : n0;
  std::vector<std::pair<int32_t, int>> cls;
  for (int e = 0; e < own; ++e) cls.push_back({int32_t(L32(base, arr0 + e * kEntry + 396)), cls0});
  std::vector<uint8_t> extra;  // drop the other classes' fighters the own class has too
  std::vector<std::pair<int32_t, int>> extra_cls;
  for (size_t j = 0; j < other_cls.size(); ++j) {
    bool dup = false;
    for (auto& p : cls) dup = dup || p.first == other_cls[j].first;
    if (dup) continue;
    extra.insert(extra.end(), other.begin() + j * kEntry, other.begin() + (j + 1) * kEntry);
    extra_cls.push_back(other_cls[j]);
  }
  const uint32_t total = uint32_t(n0) + uint32_t(extra_cls.size());
  PPCContext a = ctx;
  a.r3.u64 = total * kEntry;
  sub_827A9DF0(a, base);
  const uint32_t merged = a.r3.u32;
  if (!merged) {
    REXLOG_WARN("[tourfield] bracket list: alloc of {} entries failed, own class only", total);
    return false;
  }
  std::memcpy(base + merged, base + arr0, size_t(own) * kEntry);
  if (!extra.empty()) std::memcpy(base + merged + own * kEntry, extra.data(), extra.size());
  if (tail) std::memcpy(base + merged + (total - 1) * kEntry, base + arr0 + own * kEntry, kEntry);
  PPCContext f = ctx;
  f.r3.u64 = arr0;
  f.r4.u64 = 2;
  sub_8279DFD0(f, base);
  S32(base, list, merged);
  S32(base, list + 12, total);
  g_merged_cls = cls;
  g_merged_cls.insert(g_merged_cls.end(), extra_cls.begin(), extra_cls.end());
  g_merged_list = list;
  g_merged_arr = merged;
  g_merged_count = total;
  int bins[7] = {};
  for (auto& p : g_merged_cls) ++bins[p.second % 7];
  REXLOG_INFO("[tourfield] bracket list {:08X}: {} classes in one list, {} fighters (HW {} LHW {} MW {} WW {} LW {} FW {} BW {}), "
              "placeholder {}", list, pride ? 4 : 7, g_merged_cls.size(), bins[0], bins[1], bins[2], bins[3], bins[4],
              bins[5], bins[6], tail ? "last" : "none");
  return true;
}

inline bool OpenFill(PPCContext& ctx, uint8_t* base, uint32_t scr) {
  const uint32_t list = L32(base, scr + 212);
  const uint32_t size = L32(base, scr + 5584);
  const int n = size == 0 ? 4 : size == 1 ? 8 : size == 2 ? 16 : 0;
  if (!n || !MergeClasses(ctx, base, list, scr)) return false;
  std::vector<std::pair<int32_t, int>> pool;
  for (auto& p : g_merged_cls) {
    bool used = false;
    for (int i = 0; i < n && !used; ++i) used = int32_t(L32(base, scr + 6356 + 4 * i)) == p.first;
    if (!used) pool.push_back(p);
  }
  static std::mt19937 rng{uint32_t(GetTickCount64())};
  // Test aid (ufc3_tour_ow_test_ids, open_weight.h): the first empty slots take these ids while the pool has them.
  std::vector<int32_t> want;
  {
    const std::string s = REXCVAR_GET(ufc3_tour_ow_test_ids);
    for (const char* p = s.c_str(); *p;) {
      char* end = nullptr;
      const long v = std::strtol(p, &end, 10);
      if (end == p) break;
      if (v > 0) want.push_back(int32_t(v));
      for (p = end; *p == ',' || *p == ' '; ++p) {}
    }
  }
  size_t next_want = 0;
  std::string picks;
  for (int i = 0; i < n; ++i) {
    if (int32_t(L32(base, scr + 6356 + 4 * i)) != -1) continue;
    if (pool.empty()) return false;
    size_t at = std::uniform_int_distribution<size_t>(0, pool.size() - 1)(rng);
    while (next_want < want.size()) {
      const int32_t id = want[next_want++];
      auto it = std::find_if(pool.begin(), pool.end(), [&](const auto& e) { return e.first == id; });
      if (it != pool.end()) {
        at = size_t(it - pool.begin());
        break;
      }
    }
    auto p = pool[at];
    pool.erase(pool.begin() + at);
    S32(base, scr + 6356 + 4 * i, uint32_t(p.first));
    S32(base, scr + 6420 + 4 * i, uint32_t(p.first));
    picks += fmt::format(" {}:{}({})", i, p.first, kCls[p.second % 7]);
  }
  REXLOG_INFO("[tourfield] open fill ({} slots, pool {}):{}", n, g_merged_cls.size(), picks);
  return true;
}
}  // namespace ufc3_tour_ow
// Bracket screen init: with open weight on, its list and the portrait manager get every class.
#include "gp_open.h"
static void SnapshotOpening(uint8_t* base,uint32_t screen) {
  using namespace ufc3_tour_ow;
  if (ufc3_vt_gp::Active()) return;  // No PRIDE ceremony in the Vale Tudo bracket.
  if (rex::cvar::GetFlagByName("ufc3_gp_opening")!="true" || !Pride(base)) return;
  gp_open::Field f{};
  f.count=gp_open::count(L32(base,screen+5584));
  for(uint32_t i=0;i<f.count;++i) f.id[i]=L32(base,screen+6356+4*i);
  gp_open::save(L32(base,kTourPtr),f);
}
extern "C" REX_FUNC(sub_829976C8) {
  using namespace ufc3_tour_ow;
  const uint32_t scr = ctx.r3.u32;
  gp_open::save(0,{});
  // Native init rebuilds a single class. Both guest addresses can be recycled.
  InvalidateMerge();
  __imp__sub_829976C8(ctx, base);
  bracketScreen=scr;
  bracketVt=scr ? L32(base,scr) : 0;
  bracketHeld=0;
  if (g_on_bracket) g_on_bracket(base);
  if (!g_on || !REXCVAR_GET(ufc3_tour_open_weight)) return;
  const uint32_t list = L32(base, scr + 212);
  if (list < 0x40000000 || !L32(base, list)) return;
  PPCContext c = ctx;
  ufc3_ow::FillAllPortraits(c, base, list, L32(base, list + 8), Pride(base) ? 1 : 0);
  // FillAllPortraits leaves the list on its last class: back to the screen's own one before the merge
  Build(c, base, list, L16(base, scr + 5576), 63);
  MergeClasses(c, base, list, scr);
}
extern "C" REX_FUNC(sub_829965D8) {
  using namespace ufc3_tour_ow;
  const uint32_t scr = ctx.r3.u32;
  if (!(g_on && REXCVAR_GET(ufc3_tour_open_weight)))
    ufc3_ow::MergeDlc(ctx, base, 0, L32(base,scr+212), false, scr);
  if (g_on && REXCVAR_GET(ufc3_tour_open_weight)) {
    // the stock reset of the screen's fields first (+6340..+6352, +6420 = -1), as the original does
    for (uint32_t o = 6340; o <= 6352; o += 4) S32(base, scr + o, 0);
    for (int i = 0; i < 16; ++i) S32(base, scr + 6420 + 4 * i, 0xFFFFFFFF);
    if (OpenFill(ctx, base, scr)) { SnapshotOpening(base,scr); return; }
    REXLOG_WARN("[tourfield] open fill failed: stock fill");
  }
  __imp__sub_829965D8(ctx, base);
  SnapshotOpening(base,scr);
  if (Trace()) {
    std::string ids;
    for (int i = 0; i < 16; ++i) ids += fmt::format(" {}", int32_t(L32(base, scr + 6356 + 4 * i)));
    REXLOG_INFO("[tourfield] stock fill: list class {} ids{}", L16(base, L32(base, scr + 212) + 4), ids);
  }
}

// ---- TOU-OW-FIELD trace (ufc3_tour_ow_trace) ----
REX_EXTERN(__imp__sub_8294D5D8);  // fighter setting: the pick -> bracket slot (sub_8231F370(tour, match, slot, id))
REX_EXTERN(__imp__sub_829A0F38);  // select: side's pick (select, side) -> id (9999 = random from the shared list)
REX_EXTERN(__imp__sub_8294D700);  // tournament fighter setting: select screen driver (scene)
extern "C" REX_FUNC(sub_8294D5D8) {
  using namespace ufc3_tour_ow;
  const uint32_t scene = ctx.r3.u32;
  int32_t st = int32_t(L32(base, scene + 144));
  __imp__sub_8294D5D8(ctx, base);
  if (Trace() && st == 2 && int32_t(L32(base, scene + 144)) != 2) {  // the pick was made this frame
    uint32_t tour = L32(base, kTourPtr);
    std::string ids;
    for (int m = 0; tour && m < 15; ++m)
      ids += fmt::format(" {}:{}/{}", m, int32_t(L32(base, tour + 1924 + m * 264)), int32_t(L32(base, tour + 2040 + m * 264)));
    REXLOG_INFO("[tourfield] pick step scene {:08X} -> state {} +148 {} | bracket{}", scene,
                int32_t(L32(base, scene + 144)), int32_t(L32(base, scene + 148)), ids);
  }
}
extern "C" REX_FUNC(sub_829A0F38) {
  using namespace ufc3_tour_ow;
  const uint32_t select = ctx.r3.u32, side = ctx.r4.u32, lr = uint32_t(ctx.lr);
  uint32_t obj = L32(base, select + (side ? 3452 : 3448));
  int32_t before = obj ? int32_t(L32(base, obj + 16)) : -9;
  if (obj && REXCVAR_GET(ufc3_tour_ow_test_random) && ufc3_ow::Tournament(base)) S32(base, obj + 16, 9999);
  if (int32_t id = ufc3_ow::TourRandom(base, select, side); id >= 0) {  // open weight: random from every class
    ctx.r3.u64 = uint32_t(id);
    return;
  }
  __imp__sub_829A0F38(ctx, base);
  // Manual GP confirmation immediately before sub_8231F370 stores only the fighter ID.
  if (lr == 0x8294D6A8 && before > 0 && before != 9999 && ctx.r3.s32 == before &&
      ufc3_attire::GrandPrix(base) && !ufc3_attire::OnlineMode(base, select))
    ufc3_attire::ConfirmGp(L32(base, kTourPtr), side, uint32_t(before));
  if (Trace())
    REXLOG_INFO("[tourfield] select {:08X} side {} pick {} -> id {} (+208 {} mode {} from {:08X})", select, side, before,
                ctx.r3.s32, int32_t(L32(base, select + 208)), L32(base, select + 3504), lr);
}
extern "C" REX_FUNC(sub_8294D700) {
  using namespace ufc3_tour_ow;
  const uint32_t scene = ctx.r3.u32;
  static int32_t last = -99;
  int32_t st = int32_t(L32(base, scene + 144));
  if (Trace() && st != last) {
    uint32_t tour = L32(base, kTourPtr), m = L32(base, 0x83574A00);
    REXLOG_INFO("[tourfield] fighter setting scene {:08X} state {} | game mode {} | tour size {} class {} | setup {}",
                scene, st, m ? int32_t(base[m + 12]) : -1, tour ? int32_t(L32(base, tour + 32)) : -1,
                tour ? int32_t(L16(base, tour + 24)) : -1, tour ? Words(base, tour + 20, 12) : std::string());
  }
  last = st;
  __imp__sub_8294D700(ctx, base);
}

// Semi Auto still follows the bracket cursor, but each bout needs a choice.
// 8299A170 issues command 9 from a click (20) OR after the automatic cursor
// move (21). The latter bypassed the old click-only guard and could simulate
// every remaining COM pair. Use the native controller route (7/26) before
// 82950118 consumes the command. Full Auto, confirmed sim and result returns
// do not take this branch.
REX_EXTERN(__imp__sub_8299B428);
extern "C" REX_FUNC(sub_8299B428) {
  using namespace ufc3_tour_ow;
  const uint32_t s = ctx.r3.u32;
  __imp__sub_8299B428(ctx, base);
  if (s && s == bracketScreen && L32(base, s) == bracketVt &&
      L32(base, s + 6200) == 25 && L32(base, s + 6724) == 9 &&
      L32(base, s + 5608) == 1 && ufc3_pack::Active()) {
    REX_STORE_U32(s + 6724, 7);
    REX_STORE_U32(s + 6200, 26);
  }
}
