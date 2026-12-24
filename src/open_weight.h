// ufc3 - open weight on SELECT FIGHTER (QUEUE OPEN-WEIGHT-EXHIBITION, FINDINGS-open-weight.md).
//
// Each player flips through the weight classes with LB / RB, one class list at a time, and keeps his own cursor.
// No merged bins: the select screen already has one list slot per side. The side's list index is
// [select + side*1612 + 1816] into the list slots at select + 3456 + 4*i (sub_829A80C8: online modes 3/4/5 build
// list 0 for side 0 and list 1 for side 1; offline both sides share list [+208]). A list (sub_82EF6038 builds it:
// list, db [0x83576FC8], class, flags 63) has +0 the 416-byte entries (id at +396), +4 its class (u16), +8 flags,
// +12..+36 counts, +40 the rule set (PRIDE). The builder clears +4..+36 and refills, so a list can be rebuilt in place.
//
// Open weight on (exhibition, offline): at the select init side 1 gets the other list slot, built for the same class;
// LB / RB rebuild that side's list for the previous / next class (UFC: HW..BW, PRIDE: HW MW WW LW), put its cursor on
// the first entry of the category it was in, and re-run the cursor landing (sub_829A8EE8(select, &slot, side): entries =
// [[r4]]) so the 3D preview and 2D render follow. The side object (select +224 / +1836) +1592 is its slot index. Each fighter keeps his own class in the fight (sub_822F4B60 copies each fighter's class).
//
// The switch: OPEN WEIGHT on MATCH OPTIONS' WEIGHT CLASS row (g_menu_on, game_menus.h); ufc3_open_weight forces it on
// for every exhibition (test switch). ufc3_open_weight_trace logs the screen's list slots and side fields ([openweight]
// lines).

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "ow_plate.h"

REXCVAR_DEFINE_BOOL(ufc3_exhibition_unified_dlc, false, "ufc3",
                    "Append eligible DLC to the UFC tab in offline Exhibition and Grand Prix, including open weight");
REXCVAR_DEFINE_BOOL(ufc3_open_weight, false, "ufc3",
                    "Exhibition SELECT FIGHTER: LB / RB flip each player's weight class list in every exhibition (test "
                    "switch; players pick OPEN WEIGHT on MATCH OPTIONS' WEIGHT CLASS row)");
REXCVAR_DEFINE_BOOL(ufc3_open_weight_trace, false, "ufc3", "Open weight: log the select screen's lists and side fields");
REXCVAR_DEFINE_BOOL(ufc3_tour_ow_trace_sel, false, "ufc3", "Tournament open weight: log the select setup calls only");
REXCVAR_DEFINE_STRING(ufc3_tour_ow_test_ids, "", "ufc3",
                      "Test only: fighter ids (comma list) the tournament's random picks take in order, while free "
                      "(e.g. 8,146 = a HW vs BW first bout); empty = random");

REX_EXTERN(sub_82EF6038);  // list builder (list, db, class, flags)
REX_EXTERN(sub_82EF5488);  // list: entry count of a category
REX_EXTERN(sub_82EF54E8);  // list: first index of a category
REX_EXTERN(__imp__sub_829A8EE8);  // cursor landing (select, &slot, side): 3D preview + 2D render
REX_EXTERN(sub_829AADF0);  // side's portrait column redraw (select, side, 0)
REX_EXTERN(sub_829A19D8);  // side's category tabs (select, side)
REX_EXTERN(sub_829A7B18);  // side's name bar / rating / text at a list index (select, side, index)
REX_EXTERN(sub_829A13C8);  // side's category (+40) from its cursor (select, side)
REX_EXTERN(sub_829A1268);  // list slot flag (select, slot, 1), as the stock class refresh sub_8298C0A0
REX_EXTERN(__imp__sub_829A0EA8);  // address of list slot x (select, x; -1 = the shared slot [+208])
REX_EXTERN(__imp__sub_829ABC00);  // tournament setup: a block's fighter (select, block, id)
REX_EXTERN(sub_82AA5180);  // portrait manager fill (mgr, entries, list + 4)
REX_EXTERN(sub_827A9DF0);  // alloc (size)
REX_EXTERN(sub_8279DFD0);  // free (p, 2)

namespace ufc3_ow {

constexpr uint32_t kDbPtr = 0x83576FC8;
constexpr uint32_t kModePtr = 0x83574A00;  // [ ] +12 = game mode (3 = exhibition)
constexpr uint32_t kSettings = 0x83541FE0, kCorner = 20712, kPrideByte = 0x32922, kClassByte = 0x32923;
constexpr uint32_t kSideList = 1816, kSideStride = 1612;  // side's list index
constexpr uint32_t kSlots = 3456, kClass = 3484, kMode = 3504;
constexpr uint32_t kSideObj[2] = {3448, 3452};  // +20 = cursor (list index), +28 = 0 browsing / 3 READY, +1592 = slot
constexpr int kMaxSlots = 7;                     // 3456..3480
constexpr int kCats = 5;
constexpr const char* kClassName[7] = {"HW", "LHW", "MW", "WW", "LW", "FW", "BW"};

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
inline bool Trace() { return REXCVAR_GET(ufc3_open_weight_trace); }

// Heavyweight picker only. Index whole native rows, never rewrite a fighter ID.
// Missing partners remain selectable. A GP opponent already locked under an
// older ID keeps that row in its list, including its original portrait and kit.
struct BarnettRows {
  uint32_t classicUfc=UINT32_MAX, classicPride=UINT32_MAX;
  uint32_t modernPride=UINT32_MAX, modernUfc=UINT32_MAX;
  bool keep280=false, keep341=false;
  BarnettRows(uint8_t* base, uint32_t arr, uint32_t count, int cls, uint32_t bracket=0) {
    if (cls || !arr || count>150 || arr>UINT32_MAX-count*416) return;
    for (uint32_t i=0; i<count; ++i) {
      switch (L32(base,arr+i*416+396)) {
        case 280: classicUfc=i; break;
        case 340: classicPride=i; break;
        case 341: modernPride=i; break;
        case 281: modernUfc=i; break;
      }
    }
    // A resumed bracket needs its exact IDs for lookup and auto-fill exclusion.
    if (bracket) {
      const auto size=L32(base,bracket+5584);
      if (size<=2) for (uint32_t i=0;i<(4u<<size);++i)
        KeepLocked(L32(base,bracket+6356+4*i));
    }
  }
  void KeepLocked(uint32_t id) {
    if (id==280) keep280=true;
    if (id==341) keep341=true;
  }
  uint32_t Target(uint32_t i) const {
    if (classicUfc!=UINT32_MAX && classicPride!=UINT32_MAX && i==(keep280?classicPride:classicUfc))
      return keep280?classicUfc:classicPride;
    if (modernPride!=UINT32_MAX && modernUfc!=UINT32_MAX && i==(keep341?modernUfc:modernPride))
      return keep341?modernPride:modernUfc;
    return i;
  }
};

inline bool Exhibition(uint8_t* base) {
  uint32_t m = L32(base, kModePtr);
  return m && base[m + 12] == 3;
}
inline bool Online(uint8_t* base, uint32_t select) {
  uint32_t m = L32(base, select + kMode);
  return m == 3 || m == 4 || m == 5;
}
// OPEN WEIGHT picked on MATCH OPTIONS' WEIGHT CLASS row (game_menus.h; cleared on a fresh MATCH OPTIONS and the main
// menu). That screen is exhibition only, so career / title modes never see it.
inline std::atomic<bool> g_menu_on{false};
// Tournament Mode (game mode 8): OPEN WEIGHT picked on TOURNAMENT OPTIONS (tour_ow.h's g_on is this flag). Its SELECT
// FIGHTER (FIGHTER AUTO SELECT OFF) is driven by sub_8294D700: one side picks (its side object +0 = the pad), the other
// shows the slot's opponent.
constexpr uint32_t kTourPtr = 0x8335D5B8;  // tournament object: +20 PRIDE flag
inline std::atomic<bool> g_tour_on{false};
inline bool Tournament(uint8_t* base) {
  uint32_t m = L32(base, kModePtr);
  return m && base[m + 12] == 8;
}
inline bool On(uint8_t* base, uint32_t select) {
  return (((g_menu_on || REXCVAR_GET(ufc3_open_weight)) && Exhibition(base)) || (g_tour_on && Tournament(base))) &&
         !Online(base, select);
}
// The rule set: exhibition = the match settings' byte; a tournament sets that byte only at match start, so its select
// screen reads the tournament object's flag.
inline bool Pride(uint8_t* base) {
  if (Tournament(base)) {
    uint32_t tour = L32(base, kTourPtr);
    return tour && L32(base, tour + 20) == 1;
  }
  return base[kSettings + kPrideByte] != 0;
}

// "Side" here = screen position: side object [select + 3448 + 4*side], as the column / tabs / landing / name bar take it.
// The objects are the two blocks select + 224 + b*1612 (+1588 = b, +1592 = b's list slot = select + 1816 + b*1612), but
// PRIDE rules swap them on screen ([+3448] = block 1): only sub_829A13C8 takes the block index b.
inline uint32_t SideSlot(uint8_t* base, uint32_t select, int side) {
  uint32_t obj = L32(base, select + kSideObj[side & 1]);
  return obj ? L32(base, obj + 1592) : L32(base, select + side * kSideStride + kSideList);
}
inline uint32_t SideBlock(uint8_t* base, uint32_t select, int side) {
  uint32_t obj = L32(base, select + kSideObj[side & 1]);
  return obj ? L32(base, obj + 1588) & 1 : uint32_t(side);
}
inline uint32_t SlotList(uint8_t* base, uint32_t select, uint32_t slot) {
  return slot < kMaxSlots ? L32(base, select + kSlots + slot * 4) : 0;
}
inline int32_t CatCall(PPCContext& ctx, uint8_t* base, uint32_t list, uint32_t cat, bool first) {
  PPCContext c = ctx;
  c.r3.u64 = list;
  c.r4.u64 = cat;
  if (first) sub_82EF54E8(c, base); else sub_82EF5488(c, base);
  return c.r3.s32;
}

inline void Dump(PPCContext& ctx, uint8_t* base, uint32_t select, const char* tag) {
  if (!Trace()) return;
  std::string slots;
  for (uint32_t i = 0; i < kMaxSlots; ++i) {
    uint32_t list = SlotList(base, select, i);
    slots += fmt::format(" [{}]{:08X}", i, list);
    if (list < 0x40000000) continue;
    slots += fmt::format(" cls {} fl {} rs {} n", L16(base, list + 4), L32(base, list + 8), L32(base, list + 40));
    for (uint32_t cat = 0; cat < kCats; ++cat)
      slots += fmt::format("{}{}@{}", cat ? "/" : "", CatCall(ctx, base, list, cat, false), CatCall(ctx, base, list, cat, true));
  }
  std::string sides;
  for (int sd = 0; sd < 2; ++sd) {
    uint32_t obj = L32(base, select + kSideObj[sd]);
    sides += fmt::format(" | side {} slot {} landing {:08X} blk+36 {} obj {:08X} idx {} +28 {} +32 {} +64 {} +24 {} +1588 {} +1592 {} ctl {}", sd,
                         int32_t(SideSlot(base, select, sd)), ufc3_attire::g_landing[sd].entry, int32_t(L32(base, select + sd * kSideStride + 244)), obj,
                         obj ? int32_t(L32(base, obj + 20)) : -9, obj ? int32_t(L32(base, obj + 28)) : -9,
                         obj ? int32_t(L32(base, obj + 32)) : -9, obj ? int32_t(L32(base, obj + 64)) : -9, obj ? int32_t(L32(base, obj + 24)) : -9,
                         obj ? int32_t(L32(base, obj + 1588)) : -9, obj ? int32_t(L32(base, obj + 1592)) : -9,
                         int32_t(L32(base, kSettings + sd * kCorner + 4)));
  }
  REXLOG_INFO("[openweight] {} sel {:08X} +208 {} class {} mode {} pride {}{}{}", tag, select,
              int32_t(L32(base, select + 208)), L16(base, select + kClass), L32(base, select + kMode), Pride(base), slots,
              sides);
}

// Per side: the class its list holds (-1 = not split yet / screen gone).
inline int g_class[2] = {-1, -1};
inline uint32_t g_select = 0;
inline std::atomic<int> g_legend_block{-1};  // legend_fights.h: the block the locked legend holds (LB / RB never flip it)
inline std::atomic<int> g_flip[2] = {};    // queued LB (-1) / RB (+1) steps per side
inline std::atomic<uint64_t> g_select_tick{0};

// The last SELECT FIGHTER ran split (open weight): the class each side's pick came from, kept through the fight and a
// rematch; the next select init clears it. -1 = not an open-weight bout.
inline bool CrossClass() { return g_class[0] >= 0 && g_class[1] >= 0 && g_class[0] != g_class[1]; }
inline int SameClass() { return g_class[0] >= 0 && g_class[0] == g_class[1] ? g_class[0] : -1; }
// Match start (titles.h, before the stock code): an open-weight exhibition bout is billed at the heavier pick's class
// (class byte 0 HW .. 6 BW: the lower one), so the tale of the tape / announcer say LIGHT HEAVYWEIGHT BOUT for Liddell vs
// Royce, not the HW the OPEN WEIGHT row leaves in the byte. Each fighter still fights at his own class.
inline void BillBout(uint8_t* base) {
  if (g_class[0] < 0 || g_class[1] < 0 || !Exhibition(base)) return;
  const uint8_t c = uint8_t(g_class[0] < g_class[1] ? g_class[0] : g_class[1]);
  if (base[kSettings + kClassByte] == c) return;
  REXLOG_INFO("[openweight] bout billed at {} (picks {} / {}, class byte was {})", kClassName[c % 7],
              kClassName[g_class[0] % 7], kClassName[g_class[1] % 7], base[kSettings + kClassByte]);
  base[kSettings + kClassByte] = c;
}
// Test aid (quick fight): the fighter id a flip lands on per block (= corner) when the new class list has him, else the
// category's first entry as for a player. -1 = none.
inline int g_land_id[2] = {-1, -1};

// The select screen's portraits come from one portrait manager ([0x8344A5D0], made by sub_82997090). The init fills it
// once from the shared list (sub_82AA5180: ids from entry +404 into per-category arrays, allocated on that first fill,
// counts never reset); its per-frame update (sub_82AA6AA0: +4 state, +8 load step) then loads every id's portrait.
// Re-creating it mid-screen crashed (FINDINGS 'OW-SELECT-PATHS'), so with open weight on the init fill gets every class
// the player can reach instead: arrays sized for all of them, one stock fill per class written at the running count,
// duplicates dropped (the DLC category's load handles live in a fixed 80-slot block at +52, one per distinct id).
constexpr uint32_t kPortraitMgr = 0x8344A5D0;
constexpr uint32_t kMgrCount[4] = {16, 20, 40, 372}, kMgrIds[4] = {24, 28, 44, 380};
constexpr uint32_t kListCount[4] = {16, 20, 24, 32};  // the fill's header (list + 4) +12 / +16 / +20 / +28

// pride: -1 = the match settings' rule byte (exhibition); tournaments pass their own flag (tour_ow.h).
inline void FillAllPortraits(PPCContext& ctx, uint8_t* base, uint32_t scratch, uint32_t flags, int pride_in = -1) {
  uint32_t mgr = L32(base, kPortraitMgr);
  if (!mgr) return;
  uint32_t st = L32(base, mgr + 4), step = L32(base, mgr + 8);
  if (!(st == 0 || (st == 1 && step == 0))) {
    REXLOG_INFO("[openweight] portrait manager already loading (state {} step {}): portraits stay init-class only", st, step);
    return;
  }
  static const int kUfc[] = {0, 1, 2, 3, 4, 5, 6}, kPride[] = {0, 2, 3, 4};
  const bool pride = pride_in < 0 ? Pride(base) : pride_in != 0;
  const int* order = pride ? kPride : kUfc;
  const int n = pride ? 4 : 7;
  auto build = [&](int cls) {
    PPCContext c = ctx;
    c.r3.u64 = scratch;
    c.r4.u64 = L32(base, kDbPtr);
    c.r5.u64 = uint32_t(cls);
    c.r6.u64 = flags;
    c.r7.u64 = 0;
    sub_82EF6038(c, base);
  };
  uint32_t total[4] = {};
  for (int i = 0; i < n; ++i) {
    build(order[i]);
    for (int k = 0; k < 4; ++k) total[k] += L32(base, scratch + kListCount[k]);
  }
  uint32_t arr[4] = {};
  for (int k = 0; k < 4; ++k) {
    if (total[k]) {
      PPCContext c = ctx;
      c.r3.u64 = total[k] * 4;
      sub_827A9DF0(c, base);
      arr[k] = c.r3.u32;
      if (!arr[k]) {
        REXLOG_INFO("[openweight] portrait ids: alloc of {} failed, portraits stay init-class only", total[k] * 4);
        for (int j = 0; j < k; ++j)
          if (arr[j]) {
            PPCContext f = ctx;
            f.r3.u64 = arr[j];
            f.r4.u64 = 2;
            sub_8279DFD0(f, base);
          }
        return;
      }
    }
    uint32_t old = L32(base, mgr + kMgrIds[k]);
    if (old) {
      PPCContext f = ctx;
      f.r3.u64 = old;
      f.r4.u64 = 2;
      sub_8279DFD0(f, base);
    }
    S32(base, mgr + kMgrIds[k], arr[k]);
    S32(base, mgr + kMgrCount[k], 0);
  }
  for (int i = 0; i < n; ++i) {
    build(order[i]);
    for (int k = 0; k < 4; ++k)  // the fill writes from index 0 and counts on: point it at the running count
      if (arr[k]) S32(base, mgr + kMgrIds[k], arr[k] + 4 * L32(base, mgr + kMgrCount[k]));
    PPCContext c = ctx;
    c.r3.u64 = mgr;
    c.r4.u64 = L32(base, scratch);
    c.r5.u64 = scratch + 4;
    sub_82AA5180(c, base);
    for (int k = 0; k < 4; ++k) S32(base, mgr + kMgrIds[k], arr[k]);
  }
  std::string counts;
  for (int k = 0; k < 4; ++k) {  // drop duplicate ids (a fighter in two classes, shared DLC / CAF entries)
    uint32_t cnt = L32(base, mgr + kMgrCount[k]), out = 0;
    for (uint32_t i = 0; i < cnt; ++i) {
      uint32_t id = L32(base, arr[k] + 4 * i);
      bool dup = false;
      for (uint32_t j = 0; j < out && !dup; ++j) dup = L32(base, arr[k] + 4 * j) == id;
      if (!dup) S32(base, arr[k] + 4 * out++, id);
    }
    S32(base, mgr + kMgrCount[k], out);
    counts += fmt::format(" {}/{}", out, cnt);
  }
  REXLOG_INFO("[openweight] portrait manager {:08X} filled with {} classes: ids per category (kept/filled){}", mgr, n, counts);
}

// Where the portrait manager keeps a fighter id (category, index) and that slot's load handle (made by load step 0).
inline void PortraitCheck(uint8_t* base, uint32_t id) {
  uint32_t mgr = L32(base, kPortraitMgr);
  if (!mgr || !id) return;
  static const uint32_t kHandles[4] = {32, 36, 48, 384};
  for (int k = 0; k < 4; ++k) {
    uint32_t arr = L32(base, mgr + kMgrIds[k]), cnt = L32(base, mgr + kMgrCount[k]);
    for (uint32_t i = 0; arr && i < cnt; ++i)
      if (L32(base, arr + 4 * i) == id) {
        uint32_t h = L32(base, mgr + kHandles[k]);  // 8 bytes per id (lookup sub_82AA4F10 returns h + 8 * i)
        REXLOG_INFO("[openweight] portrait id {}: category {} index {}/{} handle array {:08X} [{}] = {:08X} {:08X} (mgr state {} step {})",
                    id, k, i, cnt, h, i, h ? L32(base, h + 8 * i) : 0, h ? L32(base, h + 8 * i + 4) : 0, L32(base, mgr + 4),
                    L32(base, mgr + 8));
        return;
      }
  }
  REXLOG_INFO("[openweight] portrait id {}: NOT in the portrait manager", id);
}

inline void Build(PPCContext& ctx, uint8_t* base, uint32_t list, int cls, uint32_t flags) {
  PPCContext c = ctx;
  c.r3.u64 = list;
  c.r4.u64 = L32(base, kDbPtr);
  c.r5.u64 = uint32_t(cls);
  c.r6.u64 = flags;
  c.r7.u64 = 0;
  sub_82EF6038(c, base);
}

// ---- Tournament (TOU-OW-MANUAL) ----
// The driver sub_8294D700 (state 0) sets up the screen BEFORE its init (sub_829A80C8) runs: class (sub_829A0EA0),
// shared list (sub_829A1F30, flags 63), each block's fighter sub_829ABC00(select, block, id) (the picker's own earlier
// pick or -1, the opponent's id or 9999) and the used ids sub_829A5E78 (-> select +3508 pids). Offline those look ids up
// in the shared one-class list, where an id from another class is entry -1 (garbage on screen). So the setup calls only
// record their ids (g_want, g_used_ids); after the init (AfterInit) block 1 gets its own list slot, an all-class pool is
// built (id, pid, class), a block whose fighter is from another class gets its list rebuilt for that class and the stock
// sub_829ABC00 runs again with every shared-slot lookup sent to that block's slot (g_force_slot), then the side is
// redrawn as after a flip; the used pids come from the pool. Random (9999) at the pick draws from the pool
// (TourRandom, tour_ow.h's sub_829A0F38 hook).
struct PoolEntry {
  int32_t id;
  uint32_t pid;  // entry +404 (the grey-out and random compare these)
  int cls;
};
inline std::vector<PoolEntry> g_pool;
inline int32_t g_want[2] = {-1, -1};  // per block: the id the setup showed
inline uint32_t g_used_ids = 0;       // the setup's used-id array (16 ids, -1 = none)
inline int32_t g_force_slot = -1;
inline const PoolEntry* PoolFind(int32_t id) {
  for (auto& p : g_pool)
    if (p.id == id) return &p;
  return nullptr;
}

// One side's redraw after its list changed (the stock class refresh order, sub_8298C0A0): category, landing (3D
// preview + 2D render), slot flag, portrait column, category tabs, name bar.
// Side object +44 + 4*cat = the row each category (column) last had; LEFT / RIGHT jump to first + row with no bounds
// check (sub_829A1358). Rows kept from the old class ran past a shorter new list: LW col 1 row 20 -> RB -> FW -> RIGHT
// read past FW's column -> chara\-4019920 + null read (idl-select-all). Every category starts at its top again;
// sub_829A13C8 below sets the cursor's own category.
inline void Refresh(PPCContext& ctx, uint8_t* base, uint32_t select, int side, int32_t pick) {
  if (uint32_t obj = L32(base, select + kSideObj[side]))
    for (uint32_t cat = 0; cat < kCats; ++cat) S32(base, obj + 44 + 4 * cat, 0);
  PPCContext c = ctx;
  c.r3.u64 = select;
  c.r4.u64 = SideBlock(base, select, side);  // block index, not the screen side
  sub_829A13C8(c, base);
  c = ctx;
  c.r3.u64 = select;
  c.r4.u64 = select + kSlots + SideSlot(base, select, side) * 4;  // the slot's address: entries = [[r4]]
  c.r5.u64 = uint32_t(side);
  ufc3_attire::g_landing[side] = {select, c.r4.u32};
  __imp__sub_829A8EE8(c, base);
  c = ctx;
  c.r3.u64 = select;
  c.r4.u64 = SideSlot(base, select, side);
  c.r5.u64 = 1;
  sub_829A1268(c, base);
  c = ctx;  // portrait column (the init filled the portrait manager with every class: FillAllPortraits)
  c.r3.u64 = select;
  c.r4.u64 = uint32_t(side);
  c.r5.u64 = 0;
  sub_829AADF0(c, base);
  c = ctx;
  c.r3.u64 = select;
  c.r4.u64 = uint32_t(side);
  sub_829A19D8(c, base);
  c = ctx;
  c.r3.u64 = select;
  c.r4.u64 = uint32_t(side);
  c.r5.u64 = uint32_t(pick);
  sub_829A7B18(c, base);
}

inline void TourInit(PPCContext& ctx, uint8_t* base, uint32_t select) {
  const uint32_t s0 = L32(base, select + kSideList), s1 = L32(base, select + kSideStride + kSideList);  // block slots
  const uint32_t own = s0 != s1 ? s1 : (s0 == 0 ? 1 : 0);
  const uint32_t l0 = SlotList(base, select, s0), l1 = SlotList(base, select, own);
  const uint32_t mgr = L32(base, kPortraitMgr);
  REXLOG_INFO("[openweight] tournament select init {:08X}: block slots {} / {}, lists {:08X} / {:08X}, portrait manager {:08X} "
              "state {}, setup ids {} / {}", select, s0, s1, l0, l1, mgr, mgr ? int32_t(L32(base, mgr + 4)) : -1, g_want[0],
              g_want[1]);
  if (l0 < 0x40000000 || l1 < 0x40000000) {
    REXLOG_INFO("[openweight] tournament: no free list slot: open weight off this screen");
    return;
  }
  FillAllPortraits(ctx, base, l1, 63, Pride(base) ? 1 : 0);
  S32(base, l1 + 40, L32(base, l0 + 40));
  static const int kUfc[] = {0, 1, 2, 3, 4, 5, 6}, kPride[] = {0, 2, 3, 4};
  const bool pride = Pride(base);
  g_pool.clear();
  int bins[7] = {};
  for (int k = 0; k < (pride ? 4 : 7); ++k) {
    const int c = pride ? kPride[k] : kUfc[k];
    Build(ctx, base, l1, c, 63);
    int cnt = int32_t(L32(base, l1 + 12));
    if (L32(base, l1 + 8) & 0x20) --cnt;  // the 9999 placeholder
    const uint32_t arr = L32(base, l1);
    const BarnettRows barnett(base,arr,cnt,c);
    for (int e = 0; arr && e < cnt && e < 1024; ++e) {
      const int32_t id = int32_t(L32(base, arr + e * 416 + 396));
      if (id <= 0 || id == 9999 || barnett.Target(e) != uint32_t(e) || PoolFind(id)) continue;
      g_pool.push_back({id, L32(base, arr + e * 416 + 404), c});
      ++bins[c];
    }
  }
  S32(base, select + kSideStride + kSideList, own);
  const int cls = L16(base, select + kClass);
  Build(ctx, base, l1, cls, 63);
  // Block 0's list (the shared slot): the stock setup builds it only on the FIRST open (select +3588 == 0); later opens
  // keep whatever class the last LB / RB flip left in it, under a plate that says the tournament class (tou-16man-1 pick
  // 15: HEAVYWEIGHT plate over the LIGHTWEIGHT list, Huerta picked). A picker with no pick keeps its old cursor index,
  // which can point past a shorter stale list: garbage name, no model, lock-up (player report 12-03, 16-man last pick).
  // Only when stale: rebuilding the game's fresh list on the first open froze the screen (tou-16man-2).
  const bool l0_stale = int(L16(base, l0 + 4)) != cls;
  if (l0_stale) Build(ctx, base, l0, cls, 63);
  g_class[0] = g_class[1] = cls;
  g_select = select;
  REXLOG_INFO("[openweight] tournament select: block 1 list slot {} -> {}, class {}, pool {} (HW {} LHW {} MW {} WW {} LW {} "
              "FW {} BW {})", s0, own, kClassName[cls % 7], g_pool.size(), bins[0], bins[1], bins[2], bins[3], bins[4],
              bins[5], bins[6]);
  // The used ids: pids from the pool (the stock lookup read entry -1 for other classes).
  if (g_used_ids) {
    std::string used;
    for (uint32_t i = 0; i < 16; ++i) {
      const int32_t id = int32_t(L32(base, g_used_ids + 4 * i));
      if (id == -1) continue;
      const PoolEntry* p = PoolFind(id);
      // A previously picked alias also occupies its visible partner's slot.
      if (!p && id==341) p=PoolFind(281);
      if (!p && id==280) p=PoolFind(340);
      if (p) S32(base, select + 3508 + 4 * i, p->pid);
      used += fmt::format(" {}({})", id, p ? kClassName[p->cls % 7] : "?");
    }
    REXLOG_INFO("[openweight] tournament used ids:{}", used);
  }
  // Each block's fighter from another class: its list for that class, the stock setter again, then the redraw.
  bool drawn[2] = {};
  for (uint32_t block = 0; block < 2; ++block) {
    const PoolEntry* p = PoolFind(g_want[block]);
    // Resolve only the class of a legacy selection. The native rebuild
    // below still searches for the exact ID before cursor projection.
    if (!p && g_want[block]==341) p=PoolFind(281);
    if (!p && g_want[block]==280) p=PoolFind(340);
    const int side = SideBlock(base, select, 0) == block ? 0 : 1;
    if (!p || p->cls == cls) continue;
    drawn[side] = true;
    const uint32_t slot = L32(base, select + block * kSideStride + kSideList);
    const uint32_t list = SlotList(base, select, slot);
    if (list < 0x40000000) continue;
    Build(ctx, base, list, p->cls, 63);
    g_class[side] = p->cls;
    // The PICKING block (its side object +0 = a pad) re-opened on its own cross-class pick: land the cursor like a
    // LB / RB flip does (index + Refresh). The stock setter sub_829ABC00 run a second time after the init also reset
    // the other block's fields (+244 and the side's cursor 1 -> 0, tou-reopen-cross-5) and left the picker with dead
    // UP / DOWN / A (player report 12-03: re-opening a set matchup to change a fighter). Same-class re-opens never
    // reach this loop and worked.
    if (const uint32_t pobj = L32(base, select + kSideObj[side]); pobj && int32_t(L32(base, pobj)) != -1) {
      const uint32_t arr = L32(base, list);
      const int32_t n = int32_t(L32(base, list + 12));
      int32_t at = -1;
      for (int32_t e = 0; arr && e < n && e < 1024 && at < 0; ++e)
        if (int32_t(L32(base, arr + uint32_t(e) * 416 + 396)) == g_want[block]) at = e;
      if (at >= 0) {
        S32(base, pobj + 20, uint32_t(at));
        Refresh(ctx, base, select, side, at);
      }
      REXLOG_INFO("[openweight] tournament picking block {} (screen side {}) re-opened on id {} ({}): cursor {} in list slot {}",
                  block, side, g_want[block], kClassName[p->cls % 7], at, slot);
      continue;
    }
    PPCContext c = ctx;
    c.r3.u64 = select;
    c.r4.u64 = block;
    c.r5.u64 = uint32_t(g_want[block]);
    g_force_slot = int32_t(slot);
    __imp__sub_829ABC00(c, base);
    g_force_slot = -1;
    const uint32_t obj = L32(base, select + kSideObj[side]);
    const int32_t idx = obj ? int32_t(L32(base, obj + 20)) : -1;
    if (idx >= 0) Refresh(ctx, base, select, side, idx);
    REXLOG_INFO("[openweight] tournament block {} (screen side {}) id {} -> class {} list slot {}: side id {} index {} pad {}",
                block, side, g_want[block], kClassName[p->cls % 7], slot, obj ? int32_t(L32(base, obj + 16)) : -9, idx,
                obj ? int32_t(L32(base, obj)) : -9);
  }
  // Every side not landed above, on its rebuilt tournament-class list: its own fighter (the opponent's id, 9999 = the
  // empty placeholder, the picker's earlier pick), else the picker's cursor clamped into the list. The setup placed them
  // in the lists as they were BEFORE the rebuild (tou-man-6: a stale Jon Fitch name bar under a HEAVYWEIGHT plate).
  for (int side = 0; side < 2; ++side) {
    const uint32_t obj = L32(base, select + kSideObj[side]);
    if (drawn[side] || !obj) continue;
    const uint32_t block = SideBlock(base, select, side) & 1;
    const bool picker = int32_t(L32(base, obj)) != -1;
    // Both blocks initially share a list. The previous open may have folded
    // DLC into UFC, but block 1 always gets a freshly built list above.
    // Even at the same weight, a locked opponent's old index can now point
    // at another fighter. Resolve by ID before MergeDlc remaps both sides.
    const bool locked = !picker && g_want[block] > 0 && g_want[block] != 9999;
    if (!picker && !locked && !(block == 0 && l0_stale)) continue;
    const uint32_t list = SlotList(base, select, SideSlot(base, select, side));
    if (list < 0x40000000) continue;
    const uint32_t arr = L32(base, list);
    const int32_t n = int32_t(L32(base, list + 12)), want = g_want[block];
    if (!arr || n <= 0) continue;
    int32_t idx = -1;
    for (int32_t e = 0; want != -1 && e < n && e < 1024 && idx < 0; ++e)
      if (int32_t(L32(base, arr + uint32_t(e) * 416 + 396)) == want) idx = e;
    const int32_t was = int32_t(L32(base, obj + 20));
    if (idx < 0) {
      if (want != -1 && int32_t(L32(base, obj)) == -1) continue;  // an opponent not in this list: as the setup left it
      idx = was >= 0 && was < n ? was : 0;
    }
    if (locked) {
      const uint32_t row = arr + uint32_t(idx) * 416;
      const uint32_t pid = L32(base, row + 404);
      if (idx == was && L32(base, obj + 16) == uint32_t(want) && L32(base, obj + 12) == pid) continue;
      // Keep the same identity, portrait and cursor as sub_829ABC00.
      S32(base, obj + 12, pid);
      S32(base, obj + 16, uint32_t(want));
      REXLOG_INFO("[openweight] locked side {} block {} id {} row {} -> {}", side, block, want, was, idx);
    }
    if (idx != was) S32(base, obj + 20, uint32_t(idx));
    // The empty opponent (9999 = the placeholder entry): index only. Redrawing it here froze the screen (hf-pride-tour-1
    // pick 3, PRIDE swap; tou-16man-2 first open); the stock re-land on the next frame (+3468 == 2) draws it.
    if (want == 9999 && !picker) {
      REXLOG_INFO("[openweight] tournament side {} (block {}): empty opponent on entry {} of {}, no redraw", side, block, idx,
                  n);
      continue;
    }
    Refresh(ctx, base, select, side, idx);
    if (idx != was || Trace())
      REXLOG_INFO("[openweight] tournament side {} (block {}) id {}: cursor {} -> {} of {} on the {} list", side, block, want,
                  was, idx, n, kClassName[cls % 7]);
  }
  Dump(ctx, base, select, "tourinit");
}

// The select init sets +3468 = 1; the next frame (sub_829ABD80, or sub_829AA830 for both sides) lands BOTH screen sides
// from the shared slot [+208]. Split, each side lands from its own slot: with PRIDE rules screen side 0 is block 1, whose
// cross-class index (LW 63) read past the 44-entry HW list -> id 0x20000000, null read (tou-fight-p2 / -p4 crash).
inline uint32_t LandingSlot(uint8_t* base, uint32_t select, uint32_t side, uint32_t lr, uint32_t addr) {
  if (!g_select || select != g_select || g_class[1] < 0) return addr;
  if (lr != 0x829ABEF0 && lr != 0x829ABF00 && lr != 0x829AA8A8 && lr != 0x829AA8B8) return addr;
  const uint32_t slot = SideSlot(base, select, int(side));
  const uint32_t own = slot < kMaxSlots ? select + kSlots + slot * 4 : addr;
  if (own != addr && Trace()) REXLOG_INFO("[openweight] re-land side {} (lr {:08X}): shared slot -> slot {}", side, lr, slot);
  return own;
}

// Select init, after the original (quick_fight.h's hook): side 1 gets its own list slot for the same class.
inline void InitOpenWeight(PPCContext& ctx, uint8_t* base, uint32_t select) {
  g_class[0] = g_class[1] = -1;
  g_select = 0;
  g_flip[0] = g_flip[1] = 0;
  ufc3_ow_plate::Hide();
  Dump(ctx, base, select, "init");
  if (!On(base, select)) return;
  if (Tournament(base)) {
    TourInit(ctx, base, select);
    return;
  }
  uint32_t s0 = SideSlot(base, select, 0), s1 = SideSlot(base, select, 1);
  uint32_t own = s0 == 0 ? 1 : 0;
  uint32_t l0 = SlotList(base, select, s0), l1 = SlotList(base, select, own);
  if (s0 != s1) {
    REXLOG_INFO("[openweight] sides already apart (slots {} / {}): left alone", s0, s1);
    return;
  }
  if (l0 < 0x40000000 || l1 < 0x40000000) {
    REXLOG_INFO("[openweight] no free list slot (slot {} = {:08X}, slot {} = {:08X}): open weight off this screen", s0, l0,
                own, l1);
    return;
  }
  int cls = L16(base, select + kClass);
  S32(base, l1 + 40, L32(base, l0 + 40));  // the rule set (UFC / PRIDE class field) of the shared list
  FillAllPortraits(ctx, base, l1, L32(base, l0 + 8));  // l1 is rebuilt for the init class right below
  PPCContext c = ctx;
  c.r3.u64 = l1;
  c.r4.u64 = L32(base, kDbPtr);
  c.r5.u64 = uint32_t(cls);
  c.r6.u64 = L32(base, l0 + 8);
  c.r7.u64 = 0;
  sub_82EF6038(c, base);
  S32(base, select + kSideStride + kSideList, own);
  g_class[0] = g_class[1] = cls;
  g_select = select;
  REXLOG_INFO("[openweight] on: block 1 list slot {} -> {} (class {}, screen side {}), LB / RB flip each side's class", s0,
              own, kClassName[cls % 7], SideBlock(base, select, 0) == 1 ? 0 : 1);
  Dump(ctx, base, select, "split");
}

// UI5: keep original category counts until the DLC portrait handles are built.
// Only project offline finished lists. DLC goes into the UFC tab regardless of bout rules.
inline bool UnifiedUfc(uint8_t* base, uint32_t select) {
  return !Online(base,select) && (Tournament(base) || (Exhibition(base) &&
      // +4516 can be zero on a fully populated offline Exhibition selector.
      // The game mode, selector mode and legend lock identify the eligible list.
      g_legend_block.load() < 0 && L32(base,select+kMode)==0));
}

inline void MergeDlc(PPCContext& ctx, uint8_t* base, uint32_t select, uint32_t list, bool init, uint32_t bracket=0) {
  if (list < 0x40000000 || list > 0xFFFFFFD0 || L32(base,list+40)>1 ||
      L16(base,list+4)>=7) return;
  // GP often masks Random on the active picker (31). An existing list can
  // still end in 9999, while rebuilding on a class flip may omit that row.
  const auto flags=L32(base,list+8);
  const bool hiddenRandom=flags==31 && Tournament(base);
  if(flags!=63 && !hiddenRandom)return;
  const uint32_t arr=L32(base,list), n=L32(base,list+12), u=L32(base,list+16),
                 p=L32(base,list+20), d=L32(base,list+24), caf=L32(base,list+32);
  constexpr uint32_t stride=416;
  const uint64_t fighters=uint64_t(u)+p+d+caf;
  const bool hasRandom=fighters+1==n;
  if (!n || n>150 || d>80 || L32(base,list+28) || (!hasRandom && (!hiddenRandom || fighters!=n)) ||
      arr<0x40000000 || arr>UINT32_MAX-n*stride) return;
  auto id=[&](uint32_t i){return L32(base,arr+i*stride+396);};
  if((id(n-1)==9999)!=hasRandom)return;
  const bool merge=REXCVAR_GET(ufc3_exhibition_unified_dlc);
  BarnettRows barnett(base,arr,u+p,L16(base,list+4),bracket);
  if(init && Tournament(base)) {
    for(int block=0;block<2;++block){
      const auto obj=select+224+block*kSideStride;
      if(L32(base,obj)==UINT32_MAX && SlotList(base,select,L32(base,obj+1592))==list)
        barnett.KeepLocked(L32(base,obj+16));
    }
  }
  // Index remap keeps existing selections intact, including PRIDE's swapped blocks.
  uint32_t order[150]{}, remap[150]{}, next=0;
  bool seen[80]{};
  auto append=[&](uint32_t i){remap[i]=next;order[next++]=i;};
  for(uint32_t i=0;i<u;++i){
    const auto key=id(i);
    if(key>=1300 && key<1380 && d)return; // malformed or mixed original and projected bins
    if(barnett.Target(i)!=i)continue;
    append(i);
  }
  const auto normal=next;
  uint32_t pride=0;
  auto appendPride=[&]{
    for(uint32_t i=u;i<u+p;++i)if(barnett.Target(i)==i){append(i);++pride;}
  };
  if(!merge)appendPride();
  const auto beforeDlc=next;
  for(uint32_t i=u+p;i<u+p+d;++i){
    const auto key=id(i)-1300u;
    if(key>=80)return;
    if(seen[key]) {
      for(uint32_t k=0;k<next;++k)if(id(order[k])==id(i)){remap[i]=k;break;}
      continue;
    }
    seen[key]=true;
    append(i);
  }
  const auto eligible=next-beforeDlc;
  if(merge)appendPride();
  for(uint32_t i=0;i<u+p;++i)remap[i]=remap[barnett.Target(i)];
  for(uint32_t i=u+p+d;i<n;++i)append(i);
  if(next==n && (!merge || !d))return;
  uint32_t objects[2]{};
  if(init) {
    for(int block=0;block<2;++block){
      const auto obj=select+224+block*kSideStride;
      if(SlotList(base,select,L32(base,obj+1592))!=list)continue;
      if(L32(base,obj+20)>=n)return;
      objects[block]=obj;
    }
    if(!objects[0] && !objects[1])return;
  }
  std::vector<uint8_t> rows(next*stride);
  for(uint32_t i=0;i<next;++i)std::memcpy(rows.data()+i*stride,base+arr+order[i]*stride,stride);
  std::memcpy(base+arr,rows.data(),rows.size());
  S32(base,list+12,next); S32(base,list+16,normal+(merge?eligible:0));
  S32(base,list+20,pride); S32(base,list+24,merge?0:eligible);
  for(int block=0;block<2;++block){
    const auto obj=objects[block];
    if(!obj)continue;
    S32(base,obj+20,remap[L32(base,obj+20)]);
    for(int cat=0;cat<kCats;++cat) S32(base,obj+44+4*cat,0);
    PPCContext c=ctx;c.r3.u64=select;c.r4.u64=block;sub_829A13C8(c,base);
  }
  if(Trace())REXLOG_INFO("[ui5] projected {:08X} UFC {} PRIDE {} DLC {} total {}",list,L32(base,list+16),pride,L32(base,list+24),next);
}

inline void AfterInit(PPCContext& ctx, uint8_t* base, uint32_t select) {
  InitOpenWeight(ctx, base, select);  // includes all-class portrait fills and the second list build
  if (!UnifiedUfc(base, select)) return;
  for (int block = 0; block < 2; ++block)
    MergeDlc(ctx, base, select, SlotList(base, select, L32(base, select + kSideList + block * kSideStride)), true);
  Dump(ctx, base, select, "ui5");
}

// Pad hook (bare_knuckle.h): LB / RB while the select screen runs.
inline void OnPad(uint8_t* base, uint32_t user, uint16_t buttons) {
  static bool held[4][2] = {};
  bool lb = (buttons & 0x0100) != 0, rb = (buttons & 0x0200) != 0;
  bool plb = lb && !held[user & 3][0], prb = rb && !held[user & 3][1];
  held[user & 3][0] = lb;
  held[user & 3][1] = rb;
  if (!(plb || prb) || !g_select || GetTickCount64() - g_select_tick.load(std::memory_order_relaxed) > 1500)
    return;  // select frames stall while a 3D preview loads (a 500 ms window dropped an RB in ow-plate-ufc2)
  // The screen side this press is for (see below).
  int side = -1;
  if (Tournament(base)) {  // one side picks: its side object +0 = the pad (sub_829A0E08 / E20), the other has -1
    for (int sd = 0; sd < 2; ++sd)
      if (uint32_t obj = L32(base, g_select + kSideObj[sd]); obj && L32(base, obj) == user) side = sd;
    if (side < 0) return;
    g_flip[side] += prb ? 1 : -1;
    if (Trace()) REXLOG_INFO("[openweight] pad {} {} -> tournament side {}", user, prb ? "RB" : "LB", side);
    return;
  }
  // The stock input handler sub_829AA268 decides it the same way: side object +0 = the pad driving that screen side
  // (-1 = COM / none). Both sides with a pad: each pad moves its own side. One pad: select +3480 says which
  // pick that pad moves now, 0 = its OWN side, 1 = the COM opponent's after a confirm (attire_pick.h ActiveSide).
  // Owner play test 11-29: we used the corner records instead, so LB/RB on the opponent's pick flipped HIS side.
  // Player report 12-24: we took +3480 as the screen side, so with the pad on screen side 1 (red under PRIDE rules,
  // blue under UFC rules) LB/RB flipped the other corner.
  uint32_t o0 = L32(base, g_select + kSideObj[0]), o1 = L32(base, g_select + kSideObj[1]);
  int32_t p0 = o0 ? int32_t(L32(base, o0)) : -1, p1 = o1 ? int32_t(L32(base, o1)) : -1;
  int32_t cur = int32_t(L32(base, g_select + 3480));
  const char* why;
  if (p0 >= 0 && p1 >= 0 && p0 != p1) {
    side = p0 == int32_t(user) ? 0 : p1 == int32_t(user) ? 1 : -1;
    why = "two pads: the side this pad owns";
  } else if (p0 >= 0 || p1 >= 0) {
    if (cur == 0 || cur == 1) {
      side = int(ufc3_attire::ActiveSide(base, g_select));
      why = "one pad: the stock active side";
    } else {
      side = p0 >= 0 ? 0 : 1;
      why = "one pad, +3480 not 0/1: the pad's own side";
    }
  } else {  // no side has a pad (CPU vs CPU test runs): the side moved last, or the other once that is READY
    side = ufc3_attire::g_last_side.load() & 1;
    uint32_t obj = side ? o1 : o0, other = side ? o0 : o1;
    if (obj && L32(base, obj + 24) == 3 && other && L32(base, other + 24) != 3) side ^= 1;
    why = "no side pad: last moved side";
  }
  // A legend encounter: the legend's class stays (owner 12-07 17:55); the pad flips the player's side whatever +3480 says.
  if (side >= 0 && g_legend_block.load() >= 0 && int(SideBlock(base, g_select, side)) == g_legend_block.load()) side ^= 1;
  REXLOG_INFO("[openweight] pad {} {} -> side {} ({}; side pads {} / {}, +3480 {}, +24 {} / {}, +64 {} / {})", user,
              prb ? "RB" : "LB", side, why, p0, p1, cur, o0 ? int32_t(L32(base, o0 + 24)) : -9,
              o1 ? int32_t(L32(base, o1 + 24)) : -9, o0 ? int32_t(L32(base, o0 + 64)) : -9,
              o1 ? int32_t(L32(base, o1 + 64)) : -9);
  if (side < 0) return;
  g_flip[side] += prb ? 1 : -1;
}

inline int StepClass(int cls, int dir, bool pride) {
  static const int kUfc[] = {0, 1, 2, 3, 4, 5, 6}, kPride[] = {0, 2, 3, 4};
  const int* order = pride ? kPride : kUfc;
  int n = pride ? 4 : 7, at = 0;
  for (int i = 0; i < n; ++i)
    if (order[i] == cls) at = i;
  return order[((at + dir) % n + n) % n];
}

// Select frame (attire_pick.h's sub_829ABD80 hook): apply queued flips once that side's 3D preview is idle.
inline void OnFrame(PPCContext& ctx, uint8_t* base, uint32_t select) {
  g_select_tick.store(GetTickCount64(), std::memory_order_relaxed);
  if (select != g_select) {
    g_flip[0] = g_flip[1] = 0;
    return;
  }
  ufc3_ow_plate::Publish(g_class[0], g_class[1], Pride(base));
  if (Trace()) {  // who changes the corner records (fighter id*100 + attire) while the screen runs
    static uint32_t prev[2] = {};
    for (int sd = 0; sd < 2; ++sd) {
      uint32_t v = L32(base, kSettings + sd * kCorner);
      if (v != prev[sd]) REXLOG_INFO("[openweight] corner {} record {} -> {}", sd, prev[sd], v);
      prev[sd] = v;
    }
  }
  for (int side = 0; side < 2; ++side) {
    int steps = g_flip[side].exchange(0);
    if (!steps || g_class[side] < 0) continue;
    uint32_t pv = L32(base, select + 4536);
    uint32_t sb = pv ? pv + side * 96 + 52 : 0;
    uint32_t st = sb ? L32(base, sb) : 0;
    uint32_t rel = sb ? L32(base, sb + 4) : 0;
    uint32_t pend = sb ? L32(base, sb + 12) : 0;
    uint32_t qv = pv ? L32(base, pv + side * 24 + 4) : 0;
    if (qv != 0 || rel != 0 || (st != 6 && (st != 0 || pend != 0))) {  // still loading or queued: keep it queued
      g_flip[side] += steps;
      continue;
    }
    uint32_t list = SlotList(base, select, SideSlot(base, select, side));
    uint32_t obj = L32(base, select + kSideObj[side]);
    if (list < 0x40000000 || !obj) continue;
    // CONFIRMED = side object +24 == 3 (the stock frame sub_829ABD80 ends the screen when both read 3; the owner's
    // log 11-29: P1 +24 0 -> 3 at his A, the COM pick +24 0 while browsing). +28 is NOT a ready flag: it reads 3 / 1
    // while a side is still choosing (preview / cursor state), which blocked 27 of his 34 presses.
    if (L32(base, obj + 24) == 3) {  // confirmed: the pick is made, its list stays
      REXLOG_INFO("[openweight] side {} is confirmed (+24 3, +28 {}): no flip", side, L32(base, obj + 28));
      continue;
    }
    // The category the cursor is in (UFC / PRIDE / DLC / CAF page).
    int32_t idx = int32_t(L32(base, obj + 20)), cat_now = 0;
    for (uint32_t cat = 0; cat < kCats; ++cat) {
      int32_t first = CatCall(ctx, base, list, cat, true), n = CatCall(ctx, base, list, cat, false);
      if (n > 0 && idx >= first && idx < first + n) cat_now = int32_t(cat);
    }
    bool pride = Pride(base);
    int cls = g_class[side];
    int32_t pick = -1, pick_cat = -1;
    for (int tries = 0; tries < 7 && pick < 0; ++tries) {
      for (int s = 0; s < (steps < 0 ? -steps : steps); ++s) cls = StepClass(cls, steps < 0 ? -1 : 1, pride);
      PPCContext c = ctx;
      c.r3.u64 = list;
      c.r4.u64 = L32(base, kDbPtr);
      c.r5.u64 = uint32_t(cls);
      c.r6.u64 = L32(base, list + 8);
      c.r7.u64 = 0;
      sub_82EF6038(c, base);
      if (UnifiedUfc(base, select)) MergeDlc(ctx, base, select, list, false);
      // Same category if it has fighters in this class, else the first one that does.
      for (int k = -1; k < kCats && pick < 0; ++k) {
        uint32_t cat = k < 0 ? uint32_t(cat_now) : uint32_t(k);
        if (CatCall(ctx, base, list, cat, false) > 0) {
          pick = CatCall(ctx, base, list, cat, true);
          pick_cat = int32_t(cat);
        }
      }
      steps = steps < 0 ? -1 : 1;  // an empty class: one more step the same way
    }
    if (pick < 0) continue;
    if (int want = g_land_id[SideBlock(base, select, side)]; want >= 0 && L32(base, list))
      for (uint32_t cat = 0; cat < kCats; ++cat) {
        int32_t first = CatCall(ctx, base, list, cat, true), n = CatCall(ctx, base, list, cat, false);
        for (int32_t i = first; n > 0 && i < first + n; ++i)
          if (int32_t(L32(base, L32(base, list) + uint32_t(i) * 416 + 396)) == want) {
            pick = i;
            pick_cat = int32_t(cat);
            cat = kCats;
            break;
          }
      }
    g_class[side] = cls;
    S32(base, obj + 20, uint32_t(pick));
    Refresh(ctx, base, select, side, pick);
    uint32_t arr = L32(base, list);
    REXLOG_INFO("[openweight] side {} class -> {} ({}), category {} entry {} = id {}", side, kClassName[cls], cls, pick_cat,
                pick, arr ? int32_t(L32(base, arr + uint32_t(pick) * 416 + 396)) : -1);
    if (arr) PortraitCheck(base, L32(base, arr + uint32_t(pick) * 416 + 404));  // the fill takes ids from entry +404
    Dump(ctx, base, select, "flip");
  }
}

// sub_829A0EA8(select, -1) = the shared slot [+208] (= side 0's). Offline, three side callers still ask for it; with
// open weight on, side 1 gets its own slot instead. Return address -> side (register the caller keeps it in):
// 0x829A7BAC sub_829A7B18 name bar / text (r27 = side; the cursor move sub_829A9038 calls it: side 1's DOWN read
// side 0's list), 0x829A1A64 sub_829A19D8 category tabs (r25 = side object), 0x829A24EC sub_829A24B0 side 1's
// random pick. Every other -1 caller works for side object [+3448]. The slot is that object's own (+1592): with PRIDE
// rules [+3448] is block 1, so its callers need block 1's list, not the shared slot.
inline uint32_t CallerSlot(PPCContext& ctx, uint8_t* base, uint32_t select) {
  if (g_force_slot >= 0) return uint32_t(g_force_slot);  // tournament: sub_829ABC00 run for one block
  switch (uint32_t(ctx.lr)) {
    case 0x829A7BAC: return SideSlot(base, select, ctx.r27.s32 == 1 ? 1 : 0);
    case 0x829A1A64: return ctx.r25.u32 ? L32(base, ctx.r25.u32 + 1592) : SideSlot(base, select, 0);
    case 0x829A24EC:  // these three load block 1's slot [+3428] when online, -1 offline
    case 0x829A2674:
    case 0x829A27FC: return L32(base, select + kSideStride + kSideList);
    case 0x829A243C:  // their block-0 twins load [+1816] when online (0x829A2754 = block 0's pick at the select exit:
    case 0x829A259C:  // sent to [+3448] it gave red the PRIDE LW list's entry, ow-pfp-2 red=39)
    case 0x829A2754: return L32(base, select + kSideList);
    default: return SideSlot(base, select, 0);
  }
}

}  // namespace ufc3_ow

extern "C" REX_FUNC(sub_829A0EA8) {
  using namespace ufc3_ow;
  uint32_t select = ctx.r3.u32;
  if (ctx.r4.s32 == -1 && g_select && select == g_select && Trace()) {
    static uint32_t seen[32] = {};
    uint32_t lr = uint32_t(ctx.lr);
    for (auto& s : seen) {
      if (s == lr) break;
      if (!s) {
        s = lr;
        REXLOG_INFO("[openweight] shared-slot caller {:08X} -> slot {}", lr, CallerSlot(ctx, base, select));
        break;
      }
    }
  }
  if (ctx.r4.s32 == -1 && g_select && select == g_select && g_class[1] >= 0) {
    uint32_t slot = CallerSlot(ctx, base, select);
    if (slot < kMaxSlots && slot != L32(base, select + 208)) {  // the shared slot itself: the original
      ctx.r3.u64 = select + kSlots + slot * 4;
      return;
    }
  }
  __imp__sub_829A0EA8(ctx, base);
}

// Tournament SELECT FIGHTER setup (sub_8294D700 state 0, before the screen's init): record each block's id and the
// used-id array; TourInit (after the init) applies them (see the Tournament section above).
extern "C" REX_FUNC(sub_829ABC00) {
  using namespace ufc3_ow;
  if (ctx.r4.u32 < 2 && Tournament(base)) {
    g_want[ctx.r4.u32] = ctx.r5.s32;
    if (Trace() || REXCVAR_GET(ufc3_tour_ow_trace_sel))
      REXLOG_INFO("[openweight] tournament setup: block {} id {}", ctx.r4.u32, ctx.r5.s32);
  }
  __imp__sub_829ABC00(ctx, base);
}
REX_EXTERN(__imp__sub_829A5E78);
extern "C" REX_FUNC(sub_829A5E78) {
  if (ufc3_ow::Tournament(base)) ufc3_ow::g_used_ids = ctx.r4.u32;
  __imp__sub_829A5E78(ctx, base);
}
namespace ufc3_ow {
// Random (9999) at the pick (tour_ow.h's sub_829A0F38 hook): one fighter of the all-class pool that is not used yet.
// Returns the id, or -1 to leave it to the stock code.
inline int32_t TourRandom(uint8_t* base, uint32_t select, uint32_t side) {
  if (g_select != select || g_pool.empty() || !Tournament(base) || side > 1) return -1;
  const uint32_t obj = L32(base, select + kSideObj[side]);
  if (!obj || int32_t(L32(base, obj + 16)) != 9999) return -1;
  std::vector<const PoolEntry*> avail;
  for (auto& p : g_pool) {
    bool used = false;
    for (uint32_t i = 0; i < 16 && !used; ++i) used = L32(base, select + 3508 + 4 * i) == p.pid;
    if (!used) avail.push_back(&p);
  }
  if (avail.empty()) return -1;
  const PoolEntry* p = avail[(GetTickCount64() * 2654435761ull >> 7) % avail.size()];
  static size_t test_next = 0;  // test aid: the next id of ufc3_tour_ow_test_ids
  {
    std::vector<int32_t> ids;
    const std::string list = REXCVAR_GET(ufc3_tour_ow_test_ids);
    for (const char* s = list.c_str(); *s;) {
      char* end = nullptr;
      const long v = std::strtol(s, &end, 10);
      if (end == s) break;
      ids.push_back(int32_t(v));
      for (s = end; *s == ',' || *s == ' '; ++s) {}
    }
    while (test_next < ids.size()) {
      const int32_t want = ids[test_next++];
      auto it = std::find_if(avail.begin(), avail.end(), [&](const PoolEntry* e) { return e->id == want; });
      if (it != avail.end()) {
        p = *it;
        break;
      }
    }
  }
  S32(base, select + (side ? 4512 : 4508), 1);  // as the stock random: the side's 'random' flag
  S32(base, obj + 16, uint32_t(p->id));
  S32(base, obj + 12, p->pid);
  REXLOG_INFO("[openweight] tournament random: side {} -> id {} ({}) from {} free", side, p->id, kClassName[p->cls % 7],
              avail.size());
  return p->id;
}
}  // namespace ufc3_ow

// Trace (ufc3_open_weight_trace): what the portrait column redraw (select, side, r5) looks up for each slot.
namespace ufc3_ow {
inline int g_col_trace = 0;
}
REX_EXTERN(__imp__sub_829AADF0);
REX_EXTERN(__imp__sub_82AA50B8);
extern "C" REX_FUNC(sub_829AADF0) {
  using namespace ufc3_ow;
  uint32_t select = ctx.r3.u32;
  bool tr = Trace() && g_select && select == g_select;
  if (tr) {
    uint32_t obj = L32(base, select + kSideObj[ctx.r4.u32 & 1]);
    REXLOG_INFO("[openweight] column redraw side {} r5 {} from {:08X}: idx {} cat {} rows {} {} {} {} {} slot-setter {:08X}",
                ctx.r4.s32, ctx.r5.s32, uint32_t(ctx.lr), int32_t(L32(base, obj + 20)), int32_t(L32(base, obj + 40)),
                int32_t(L32(base, obj + 44)), int32_t(L32(base, obj + 48)), int32_t(L32(base, obj + 52)),
                int32_t(L32(base, obj + 56)), int32_t(L32(base, obj + 60)), L32(base, L32(base, select) + 232));
    ++g_col_trace;
  }
  __imp__sub_829AADF0(ctx, base);
  if (tr) --g_col_trace;
}
extern "C" REX_FUNC(sub_82AA50B8) {
  using namespace ufc3_ow;
  uint32_t pid = ctx.r4.u32, fid = ctx.r5.u32;
  __imp__sub_82AA50B8(ctx, base);
  if (g_col_trace > 0) {
    uint32_t h = ctx.r3.u32;
    REXLOG_INFO("[openweight]   portrait lookup fighter {} pid {} -> {:08X} = {:08X} {:08X}", int32_t(fid), int32_t(pid), h,
                h ? L32(base, h) : 0, h ? L32(base, h + 4) : 0);
  }
}
