// ufc3 - career opponents: guard the career fighter table, and a test cvar that forces an opponent.
//
// Career builds its own 360-entry fighter table (rankObj+8, 144 B per entry) from DAT/careermode/career_ranking.bin
// (sub_822E5568), and a loaded career overwrites it from the save (sub_822EC188). The pack's career_ranking.bin
// (mods_src/legacy_roster/tools/career_ranking.py) lists the pack's added fighters and the DLC fighters there, so a
// career can hold an ID that this player's game doesn't have: DLC they don't own, or a fighter a later pack dropped.
// After both, every used entry (+52 index < 0x8000) whose ID is not in the fighter table, is DLC (1300-1379) that fails
// the select screen's own test (licence + loaded record, sub_82318F40), or is a pack fighter without his model file,
// gets the disc file's fighter at the same index instead: class (+56) from that
// record, then sub_822F3300(entry, stock ID, position +70), the call the builder makes. The UFC part of the pack's
// file keeps the stock record count, so the index matches. FINDINGS-career-analysis.md.
//
// --ufc3_trace_career logs each guard pass with a table dump (i cls lg id pos flags) and every fallback.
// --ufc3_career_force_opponent=<ID>: after the offers are built (sub_82308608), each offer's opponent (+12, entry index)
// becomes that fighter's entry (all of them, so a scripted cursor can't miss him). Test only.

#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "career_cap.h"
#include "career_length.h"
#include "legacy_roster.h"
#include "ufc3_paths.h"

REXCVAR_DEFINE_BOOL(ufc3_trace_career, false, "ufc3",
                    "Log the career fighter table (dump after each build/load) and every guard fallback");
REXCVAR_DEFINE_INT32(ufc3_career_force_opponent, 0, "ufc3",
                     "Test: every career offer gets this fighter ID as opponent (0 = off)");
REXCVAR_DEFINE_BOOL(ufc3_test_career_skip_tutorial, false, "ufc3",
                    "Test: a new career goes from its base-style setup straight to the difficulty choice (no skill tests)");
REXCVAR_DEFINE_BOOL(ufc3_career_guard, true, "ufc3",
                    "Replace career-table fighters this game lacks (unowned DLC, dropped mod fighters) with the disc's");
REXCVAR_DEFINE_INT32(ufc3_test_career_saved_booking, 0, "ufc3",
                     "Test: a career load reads every saved offer and the player's booked bouts as against this fighter ID");


REX_EXTERN(__imp__sub_822E5568);  // build the career table from career_ranking.bin (rankObj, file data)
REX_EXTERN(__imp__sub_822EC188);  // career save load: block D -> the 360 entries
REX_EXTERN(__imp__sub_82308608);  // build the career offers (matchObj)
REX_EXTERN(__imp__sub_822EBCC8);  // career save write: the 360 entries -> block D
REX_EXTERN(__imp__sub_82A3FA88);  // career scene object init (obj, scene id)
REX_EXTERN(sub_8280D5A8);         // DLC licence (licence object, fighter ID)
REX_EXTERN(sub_82ECF0E8);         // fighter info init (info)
REX_EXTERN(sub_82EDBBD8);         // fighter info from plpm (db, ID, info, 1)
REX_EXTERN(sub_82ED1790);         // fighter info in use (info, 0, 0)

namespace ufc3_career {

constexpr uint32_t kEntries = kCareerCap;  // career_cap.h

using ufc3_legacy_roster::Load32;
inline uint16_t Load16(uint8_t* base, uint32_t a) { return uint16_t(base[a] << 8 | base[a + 1]); }
inline void Store16(uint8_t* base, uint32_t a, uint16_t v) {
  base[a] = uint8_t(v >> 8);
  base[a + 1] = uint8_t(v);
}

struct StockRec {
  uint16_t id, cls;
};

// The disc's career_ranking.bin, by record index (= table index).
inline const std::vector<StockRec>& Stock() {
  static std::vector<StockRec> recs;
  static bool loaded = false;
  if (loaded) return recs;
  loaded = true;
  auto path = ufc3_paths::GameDataRoot() / "DAT" / "careermode" / "career_ranking.bin";
  std::ifstream f(path, std::ios::binary);
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (d.size() < 16 || std::string(reinterpret_cast<char*>(d.data()), 7) != "Ranking") {
    REXLOG_ERROR("[career] disc career_ranking.bin not readable at {}; no fallback IDs", path.string());
    return recs;
  }
  uint32_t n = ufc3_legacy_roster::BE32(&d[12]);
  for (uint32_t i = 0; i < n && 16 + (i + 1) * kRecSize <= d.size(); ++i) {
    const uint8_t* r = &d[16 + i * kRecSize];
    recs.push_back({uint16_t(r[0] << 8 | r[1]), uint16_t(r[2] << 8 | r[3])});
  }
  REXLOG_INFO("[career] disc career_ranking.bin: {} records", recs.size());
  return recs;
}

// The fighter table ([[0x83576FC8]]: u32 count, u32, u64 version, 276-byte records) holds this ID.
inline bool InFighterTable(uint8_t* base, uint32_t id) {
  uint32_t db = Load32(base, ufc3_legacy_roster::kFighterDbPtr);
  if (!db) return false;
  uint32_t tbl = Load32(base, db);
  if (!tbl) return false;
  uint32_t n = Load32(base, tbl);
  if (n > 4096) return false;
  for (uint32_t i = 0; i < n; ++i) {
    if (Load16(base, tbl + ufc3_legacy_roster::kTableHeader + i * ufc3_legacy_roster::kRecordSize) == id) return true;
  }
  return false;
}

// The stock DLC test, sub_82318F40 minus its object: the licence ([0x83444460], +152 bit 31, sub_8280D5A8), then the
// fighter info (sub_82EDBBD8 with 1) must be in use (sub_82ED1790). The disc's 1300-1314 rows are stubs until that
// DLC's own PlayerParamDLC record loads; the licence alone passed a stub (REVIEW 12-05 F2a).
inline bool DlcLoaded(PPCContext& ctx, uint8_t* base, int32_t id) {
  static uint32_t info = 0;
  if (!info) info = REX_KERNEL_MEMORY()->SystemHeapAlloc(512);
  uint32_t lic = Load32(base, 0x83444460);
  if (!info || !lic || !(Load32(base, lic + 152) & 0x80000000u)) return false;
  PPCContext c = ctx;
  c.r3.u64 = lic;
  c.r4.s64 = id;
  sub_8280D5A8(c, base);
  if (!c.r3.u32) return false;
  c = ctx;
  c.r3.u64 = info;
  sub_82ECF0E8(c, base);
  c = ctx;
  c.r3.u64 = Load32(base, ufc3_legacy_roster::kFighterDbPtr);
  c.r4.s64 = id;
  c.r5.u64 = info;
  c.r6.u64 = 1;
  sub_82EDBBD8(c, base);
  c = ctx;
  c.r3.u64 = info;
  c.r4.u64 = 0;
  c.r5.u64 = 0;
  sub_82ED1790(c, base);
  return c.r3.u32 != 0;
}

// A pack fighter (not in the disc's career_ranking.bin) needs his model: DAT/chara/<model>/<model>.pac (record +4) in
// the mods folder or on the disc, else a partial pack books an invisible opponent (REVIEW 12-05 F2b). Cached per ID.
inline bool HasModel(uint8_t* base, uint32_t id) {
  static std::unordered_map<uint32_t, bool> seen;
  if (auto it = seen.find(id); it != seen.end()) return it->second;
  uint32_t db = Load32(base, ufc3_legacy_roster::kFighterDbPtr), tbl = db ? Load32(base, db) : 0;
  uint32_t n = tbl ? Load32(base, tbl) : 0, model = 0;
  for (uint32_t i = 0; i < n && i < 4096; ++i) {
    uint32_t r = tbl + ufc3_legacy_roster::kTableHeader + i * ufc3_legacy_roster::kRecordSize;
    if (Load16(base, r) == id) {
      model = Load16(base, r + 4);
      break;
    }
  }
  if (!model) return false;  // table not up yet: ask again later
  char name[16];
  std::snprintf(name, sizeof name, "%03u", model);
  auto rel = std::filesystem::path("DAT") / "chara" / name / (std::string(name) + ".pac");
  std::error_code ec;
  std::string mods = rex::cvar::GetFlagByName("mods_root");
  bool ok = std::filesystem::exists(ufc3_paths::GameDataRoot() / rel, ec) ||
            (!mods.empty() && rex::cvar::GetFlagByName("mods_enabled") != "false" &&
             std::filesystem::exists(rex::to_path(mods) / rel, ec));
  if (!ok) REXLOG_WARN("[career] fighter {}: no model {} in the pack or on the disc; kept out of career", id, rel.string());
  seen[id] = ok;
  return ok;
}

inline bool InStockFile(uint32_t id) {
  static std::unordered_set<uint32_t> ids;
  if (ids.empty())
    for (const auto& r : Stock()) ids.insert(r.id);
  return ids.count(id) != 0;
}

inline bool Usable(PPCContext& ctx, uint8_t* base, int32_t id) {
  if (id <= 0 || !InFighterTable(base, uint32_t(id))) return false;
  // DLC: the select screen's own test (licence + the package's record loaded). An owned DLC fighter stays in career
  // (CAREER-DLC-WORK: his career pictures are src/career_dlc.h); one this player lacks gets the disc's fighter.
  if (id >= 1300 && id < 1380) return DlcLoaded(ctx, base, id);
  // Pack IDs only (below the generated 700+, CAF 1200+ and the player's 1000).
  if (id < 700 && !InStockFile(uint32_t(id)) && !HasModel(base, uint32_t(id))) return false;
  return true;
}

inline uint32_t Table(uint8_t* base, uint32_t rank) { return rank ? Load32(base, rank + 8) : 0; }

// Rank lists per class (manager + 4n): n = 24+c all, 31+c UFC league, 38+c WFA league. List: +4 slots, +8 24-B
// items (+8 < 0 = free).
inline void DumpLists(uint8_t* base) {
  uint32_t mgr = Load32(base, 0x8335D4A0);
  if (!mgr) return;
  auto used = [&](uint32_t list, uint32_t& cap) {
    cap = list ? Load32(base, list + 4) : 0;
    uint32_t items = list ? Load32(base, list + 8) : 0, n = 0;
    for (uint32_t k = 0; items && k < cap && k < 64; ++k) n += int32_t(Load32(base, items + k * 24 + 8)) >= 0;
    return n;
  };
  for (uint32_t c = 0; c < 7; ++c) {
    uint32_t ca, cu, cw;
    uint32_t a = used(Load32(base, mgr + 4 * (24 + c)), ca), u = used(Load32(base, mgr + 4 * (31 + c)), cu),
             w = used(Load32(base, mgr + 4 * (38 + c)), cw);
    REXLOG_INFO("[career] lists class {}: all {}/{} UFC {}/{} WFA {}/{}", c, a, ca, u, cu, w, cw);
  }
}

inline void Dump(uint8_t* base, uint32_t table, const char* from) {
  REXLOG_INFO("[career] table dump ({}): i cls lg id pos state flags", from);
  for (uint32_t i = 0; i < kEntries; ++i) {
    uint32_t e = table + i * kEntrySize;
    if (Load16(base, e + 52) >= 0x8000) continue;
    REXLOG_INFO("[career] {} cls {} lg {} id {} pos {} st {} fl {:08X}", i, Load16(base, e + 56), Load32(base, e + 60),
                int16_t(Load16(base, e + 54)), int8_t(base[e + 70]), base[e + 69], Load32(base, e + 40));
  }
}

inline void Guard(PPCContext& ctx, uint8_t* base, uint32_t rank, const char* from) {
  uint32_t table = Table(base, rank);
  if (!table) return;
  ufc3_legacy_roster::MergeModFighters(base, "career");
  const auto& stock = Stock();
  uint32_t fixed = 0;
  if (REXCVAR_GET(ufc3_career_guard)) {
    for (uint32_t i = 0; i < kEntries; ++i) {
      uint32_t e = table + i * kEntrySize;
      uint16_t idx = Load16(base, e + 52);
      if (idx >= 0x8000) continue;
      int32_t id = int16_t(Load16(base, e + 54));
      if (Usable(ctx, base, id)) continue;
      if (idx >= stock.size()) {  // a tail fighter (career_cap.h): drop him, a swap would duplicate an ID
        Store16(base, e + 52, 0xFFFF);
        ++fixed;
        if (REXCVAR_GET(ufc3_trace_career)) REXLOG_INFO("[career] fallback {} id {} -> removed (tail)", i, id);
        continue;
      }
      if (!Usable(ctx, base, stock[idx].id)) {
        REXLOG_WARN("[career] fallback {} id {}: no usable disc fighter at index {}; left as is", i, id, idx);
        continue;
      }
      Store16(base, e + 56, stock[idx].cls);
      PPCContext c = ctx;
      c.r3.u64 = e;
      c.r4.s64 = stock[idx].id;
      c.r5.s64 = int8_t(base[e + 70]);
      sub_822F3300(c, base);
      ++fixed;
      if (REXCVAR_GET(ufc3_trace_career)) {
        REXLOG_INFO("[career] fallback {} id {} -> {} (cls {})", i, id, stock[idx].id, stock[idx].cls);
      }
    }
  }
  if (fixed) REXLOG_INFO("[career] {}: {} entries replaced by the disc's fighters", from, fixed);
  if (REXCVAR_GET(ufc3_trace_career)) Dump(base, table, from);
}

inline uint32_t RankObj(uint8_t* base) {
  uint32_t mgr = Load32(base, kCareerMgr);
  return mgr ? Load32(base, mgr + 20) : 0;
}

// Before the loader (after ApplyIndexRestore): an offer or a fight-card slot in block D (offers 0x1CAE4, schedule
// 0x1CC10; career_cap.h ForEachIndexField) that points at an entry the build's Guard took out (+52 no longer its own
// index: DLC this player lacks, a dropped pack fighter) gets a live fighter of the same class, the same league first,
// who is on no other offer or card. Tail stand-ins kept by ApplyIndexRestore are live already. A save that booked a
// fighter this game can't load then plays on with a stand-in.
inline void ScrubBookings(PPCContext& ctx, uint8_t* base, uint32_t d) {
  uint32_t table = Table(base, RankObj(base));
  if (!d || !table) return;
  if (int32_t want = REXCVAR_GET(ufc3_test_career_saved_booking); want > 0) {  // TEST: plant the booking first
    for (uint32_t i = 0; i < kEntries; ++i) {
      if (int16_t(Load16(base, table + i * kEntrySize + 54)) != want) continue;
      for (uint32_t k = 0; k < 5; ++k) {
        uint32_t o = d + 0x1CAE4 + 60 * k;
        if (int32_t(Load32(base, o)) == -1) continue;
        Store16(base, o + 12, uint16_t(i));
        REXLOG_INFO("[career] test: saved offer {} now against entry {} (id {})", k, i, want);
      }
      for (uint32_t ev = 0; ev < 4; ++ev) {  // the player's booked bouts (schedule 0x1CC10, 7 x 16 B, +2 / +4)
        for (uint32_t k = 0; k < 7; ++k) {
          uint32_t b = d + 0x1CC10 + 320 * ev + 4 + 16 * k;
          for (uint32_t side = 0; side < 2; ++side) {
            if (Load16(base, b + 2 + 2 * side) != 1000) continue;
            Store16(base, b + 4 - 2 * side, uint16_t(i));
            REXLOG_INFO("[career] test: saved card {} bout {} now the player against entry {} (id {})", ev, k, i, want);
          }
        }
      }
      break;
    }
  }
  if (!REXCVAR_GET(ufc3_career_guard)) return;
  std::vector<uint32_t> offs;
  ForEachIndexField(base, d, [&](const IdxField& f) {
    if (f.off >= 0x1CAE4 && f.off < 0x1D110) offs.push_back(f.off);
  });
  auto live = [&](uint32_t i) {
    uint32_t e = table + i * kEntrySize;
    return Load32(base, e) != 0 && Load16(base, e + 52) == i && !(Load32(base, e + 40) & (0x4000000 | 0x200 | 0x40)) &&
           Usable(ctx, base, int16_t(Load16(base, e + 54)));
  };
  std::vector<bool> busy(kEntries, false);
  for (uint32_t off : offs)
    if (uint16_t v = Load16(base, d + off); v < kEntries) busy[v] = true;
  std::vector<int32_t> map(kEntries, -2);  // -2 = not looked at; one stand-in per dead entry
  for (uint32_t off : offs) {
    uint16_t v = Load16(base, d + off);
    if (v >= kEntries || v == 1000) continue;
    if (map[v] == -2) {
      map[v] = -1;
      uint32_t ev = table + v * kEntrySize;
      if (Load16(base, ev + 52) != v || !Usable(ctx, base, int16_t(Load16(base, ev + 54)))) {
        uint16_t cls = Load16(base, ev + 56);
        uint32_t league = Load32(base, ev + 60);
        for (int pass = 0; pass < 2 && map[v] < 0; ++pass) {
          for (uint32_t i = 0; i < kEntries && map[v] < 0; ++i) {
            uint32_t e = table + i * kEntrySize;
            if (busy[i] || Load16(base, e + 56) != cls || (pass == 0 && Load32(base, e + 60) != league)) continue;
            if (live(i)) map[v] = int32_t(i);
          }
        }
        if (map[v] >= 0) {
          busy[map[v]] = true;
          REXLOG_INFO("[career] load: booked entry {} (id {}) can't fight in this game -> entry {} (id {}, cls {})", v,
                      int16_t(Load16(base, ev + 54)), map[v],
                      int16_t(Load16(base, table + uint32_t(map[v]) * kEntrySize + 54)), cls);
        } else {
          REXLOG_WARN("[career] load: booked entry {} (id {}) can't fight in this game; no stand-in of class {}", v,
                      int16_t(Load16(base, ev + 54)), cls);
        }
      }
    }
    if (map[v] >= 0) Store16(base, d + off, uint16_t(map[v]));
  }
}

inline void ForceOpponent(uint8_t* base, uint32_t match) {
  int32_t want = REXCVAR_GET(ufc3_career_force_opponent);
  if (want <= 0 || !match) return;
  uint32_t table = Table(base, RankObj(base));
  uint32_t offers = Load32(base, match + 44), count = Load32(base, match + 48);
  if (!table || !offers || count == 0 || count > 5) {
    REXLOG_INFO("[career] force {}: no offers to change (table {:08X}, offers {:08X}, count {})", want, table, offers,
                count);
    return;
  }
  for (uint32_t i = 0; i < kEntries; ++i) {
    uint32_t e = table + i * kEntrySize;
    if (Load16(base, e + 52) >= 0x8000 || int16_t(Load16(base, e + 54)) != want) continue;
    // Every offer: the matchup list's cursor position then doesn't matter (scripted test runs).
    for (uint32_t k = 0; k < count; ++k) {
      uint32_t o = offers + k * 60;
      uint16_t was = Load16(base, o + 12);
      Store16(base, o + 12, uint16_t(i));
      if (was < kEntries && was != i) {  // the replaced pick keeps no "offered" mark (see the director's swap)
        uint32_t we = table + was * kEntrySize;
        ufc3_legacy_roster::Store32(base, we + 40, Load32(base, we + 40) & ~4u);
      }
      REXLOG_INFO("[career] force: offer {} (type {}, kind {}) opponent entry {} -> {} (id {}, cls {}, lg {})", k,
                  Load32(base, o), Load32(base, o + 4), int16_t(was), i, want, Load16(base, e + 56),
                  Load32(base, e + 60));
    }
    return;
  }
  REXLOG_WARN("[career] force: fighter {} is not in the career table", want);
}

}  // namespace ufc3_career

// Special encounters (uses the helpers above; its On* functions are called from the wrappers below).
#include "career_director.h"

extern "C" REX_FUNC(sub_822E5568) {
  uint32_t rank = ctx.r3.u32, file = ctx.r4.u32;
  __imp__sub_822E5568(ctx, base);
  ufc3_career::BuildTail(ctx, base, rank, file);
  ufc3_career::Guard(ctx, base, rank, "build");
  ufc3_director::OnBuild();
}

extern "C" REX_FUNC(sub_822EBCC8) {
  uint32_t obj = ctx.r3.u32;
  __imp__sub_822EBCC8(ctx, base);
  // Stand-ins first: the sidecar key (and the director's) is the hash of the block as it goes to disk.
  uint32_t d = ufc3_career::L32(base, obj + 56);
  std::vector<ufc3_career::IdxPatch> patches;
  if (d) patches = ufc3_career::StandIns(base, d);
  ufc3_career::SaveSidecar(ctx, base, obj, patches);
  ufc3_career_len::SaveAwards(base, obj);
  ufc3_director::OnSaved(base, obj);
}

extern "C" REX_FUNC(sub_822EC188) {
  ufc3_career::ArmRestore(base, ctx.r3.u32);
  ufc3_career_len::ArmAwards(base, ctx.r3.u32);
  ufc3_director::OnLoading(base, ctx.r3.u32);
  // A block saved by a build without the bigger table since: the director state of the matched sidecar.
  if (ufc3_career::Pending().fallback) ufc3_director::G().load_key = ufc3_career::PendingKey();
  ufc3_career::ApplyIndexRestore(base);
  ufc3_career::ScrubBookings(ctx, base, ufc3_career::LoadBlock(base, ctx.r3.u32));
  __imp__sub_822EC188(ctx, base);
  ufc3_career::RevertIndexRestore(base);
  ufc3_career::PendingKey() = 0;
  ufc3_career::RefreshLooks(ctx, base);
  ufc3_career_len::AfterCareerLoad(ctx, base);
  ufc3_career::Guard(ctx, base, ufc3_career::RankObj(base), "save load");
  ufc3_director::OnLoaded(base);
}

extern "C" REX_FUNC(sub_82308608) {
  uint32_t match = ctx.r3.u32;
  __imp__sub_82308608(ctx, base);
  ufc3_career::ForceOpponent(base, match);
  ufc3_director::OnOffers(ctx, base, match);
}

// Opponent search (sub_82306330(matchObj, args)): looks through rank slots [args+4, args+0] (clamped 0..29) of one
// class rank list for a free opponent; with args+28 set it widens the window by 2 each side and tries again, forever
// once the window is [0, 29] and every slot is still rejected. That is the post-fight "UFC loading screen" stall
// (ufc-lap-director-b1 hot trace: 45 M calls/s of its three leaf calls). The search is run here one window at a time
// (args+28 cleared for each call), and a full window with no pick returns -1, which every caller already handles
// (the game's own "empty slot" answer). args: +0 hi, +4 lo, +12 list (0 all, 1 UFC, 2 WFA, 3, 4), +16 class,
// +20 league mode, +24 skip the last opponent, +28 widen.
REX_EXTERN(__imp__sub_82306330);
REX_EXTERN(sub_8235D9A0);  // rank list slot -> entry index (-1 = empty)
namespace ufc3_career {
inline uint32_t RankList(uint8_t* base, uint32_t type, uint32_t cls) {
  uint32_t mgr = Load32(base, kCareerMgr);
  if (!mgr || type > 4) return 0;
  if (type == 0) return Load32(base, mgr + (cls + 24) * 4);
  if (type == 1) return Load32(base, mgr + (cls + 31) * 4);
  if (type == 2) return Load32(base, mgr + (cls + 38) * 4);
  if (type == 4) return Load32(base, mgr + 208);
  return 0;  // type 3 goes through sub_82ECF2B0 (class remap); not decoded here
}

inline int SlotEntry(PPCContext& ctx, uint8_t* base, uint32_t list, int slot) {
  PPCContext c = ctx;
  c.r3.u64 = list;
  c.r4.s64 = slot;
  sub_8235D9A0(c, base);
  return int16_t(c.r3.u32 & 0xFFFF);
}

// Why each slot of the full window was passed over (log only; mirrors the checks in sub_82306330).
inline std::string SearchReasons(PPCContext& ctx, uint8_t* base, uint32_t args) {
  uint32_t type = Load32(base, args + 12), cls = Load32(base, args + 16), mode = Load32(base, args + 20);
  uint32_t list = RankList(base, type, cls);
  uint32_t rank = RankObj(base), player = rank ? Load32(base, rank + 4) : 0;
  if (!list || !player) return fmt::format("list {:08X} player {:08X}", list, player);
  int wanted_lg = mode == 1 ? 1 : (mode == 2 ? int(Load32(base, player + 60)) : 0);
  std::string out;
  for (int slot = 0; slot < 30; ++slot) {
    int idx = SlotEntry(ctx, base, list, slot);
    std::string why;
    if (idx < 0) {
      why = "empty";
    } else {
      uint32_t e = idx == 1000 ? player : Table(base, rank) + uint32_t(idx) * kEntrySize;
      if (base[e + 69] == 3 && Load32(base, e + 60) == 1) why += "s3UFC,";
      if (type != 3 && (base[e + 71] == 0 || base[e + 72] == 0)) why += "champ,";
      if (mode != 3 && int(Load32(base, e + 60)) != wanted_lg) why += fmt::format("lg{},", Load32(base, e + 60));
      if (Load32(base, e + 40) & 4) why += "taken,";
      if (why.empty()) why = "ok?";
      why = fmt::format("{}(id {} st {} lg {})", why, int16_t(Load16(base, e + 54)), base[e + 69], Load32(base, e + 60));
    }
    out += fmt::format(" {}:{}={}", slot, idx, why);
  }
  return out;
}
// The same pick as sub_82306330, over rank slots 30..49 of the list (the lists hold 50 since career_cap.h; the game
// only looks at 0..29). Needed because the added UFC fighters fill the first 30 slots of a class's "all" list, so a
// WFA player's search (league mode 2) finds nobody there. Same filters, same choice (lowest +101, then lowest +100),
// same bookkeeping on the pick (+100 += 1, +40 |= 4). Returns the entry index or -1.
inline int SearchPast29(PPCContext& ctx, uint8_t* base, uint32_t args, uint32_t list) {
  uint32_t type = Load32(base, args + 12), mode = Load32(base, args + 20), skip_last = Load32(base, args + 24);
  uint32_t rank = RankObj(base), player = rank ? Load32(base, rank + 4) : 0, table = Table(base, rank);
  if (!list || !player || !table) return -1;
  int last_opp = -1;
  if (skip_last && base[player + 102] >= 1) {
    uint32_t p = Load32(base, player + 128);
    if (p) {
      uint32_t rec = Load32(base, p + 4) + uint32_t(base[p + 8]) * 28;
      last_opp = int16_t(base[rec - 17] == 0 ? Load16(base, rec - 26) : Load16(base, rec - 28));
    }
  }
  int wanted_lg = mode == 1 ? 1 : (mode == 2 ? int(Load32(base, player + 60)) : 0);
  uint32_t best = 0;
  int best101 = 10000, best100 = 10000;
  for (int slot = 30; slot < 50; ++slot) {
    int idx = SlotEntry(ctx, base, list, slot);
    if (idx < 0) break;
    if (idx == 1000 || uint32_t(idx) >= kEntries) continue;
    uint32_t e = table + uint32_t(idx) * kEntrySize;
    if (base[e + 69] == 3 && Load32(base, e + 60) == 1) continue;
    if (type != 3 && (base[e + 71] == 0 || base[e + 72] == 0)) continue;
    if (mode != 3 && int(Load32(base, e + 60)) != wanted_lg) continue;
    if (last_opp >= 0 && int16_t(Load16(base, e + 52)) == last_opp) continue;
    if (Load32(base, e + 40) & 4) continue;
    int v101 = base[e + 101], v100 = base[e + 100];
    if (v101 < best101 || (v101 == best101 && v100 < best100)) {
      best = e;
      best101 = v101;
      best100 = v100;
    }
  }
  if (!best) return -1;
  base[best + 100] = uint8_t(base[best + 100] + 1);
  ufc3_legacy_roster::Store32(base, best + 40, Load32(base, best + 40) | 4);
  return int16_t(Load16(base, best + 52));
}

}  // namespace ufc3_career

extern "C" REX_FUNC(sub_82306330) {
  using namespace ufc3_career;
  using ufc3_legacy_roster::Store32;
  const uint32_t args = ctx.r4.u32;
  const PPCContext in = ctx;
  const uint32_t hi0 = Load32(base, args + 0), lo0 = Load32(base, args + 4), widen = Load32(base, args + 28);
  if (!widen || !REXCVAR_GET(ufc3_career_guard)) {
    __imp__sub_82306330(ctx, base);
    return;
  }
  auto clamp = [](int32_t v) { return v < 0 ? 0 : (v > 29 ? 29 : v); };
  int32_t lo = clamp(int32_t(lo0)), hi = clamp(int32_t(hi0));
  const uint32_t list = RankList(base, Load32(base, args + 12), Load32(base, args + 16));
  Store32(base, args + 28, 0);
  bool endless = false;
  for (;;) {
    Store32(base, args + 0, uint32_t(hi));
    Store32(base, args + 4, uint32_t(lo));
    ctx = in;
    __imp__sub_82306330(ctx, base);
    if (ctx.r3.s32 != -1) break;
    // The game answers -1 at once for a window with an empty slot (no widening): keep that.
    bool empty = false;
    for (int k = lo; list && k <= hi && !empty; ++k) empty = SlotEntry(ctx, base, list, k) < 0;
    if (empty) break;
    if (lo == 0 && hi == 29) {
      endless = true;
      break;
    }
    lo = clamp(lo - 2);
    hi = clamp(hi + 2);
  }
  Store32(base, args + 0, hi0);
  Store32(base, args + 4, lo0);
  Store32(base, args + 28, widen);
  if (endless) {
    int pick = SearchPast29(ctx, base, args, list);
    if (pick >= 0) {
      ctx.r3.s64 = pick;
      if (REXCVAR_GET(ufc3_trace_career))
        REXLOG_INFO("[career] opponent search: slots 0-29 all taken (list {} class {} league mode {}); picked entry {} "
                    "past slot 29", Load32(base, args + 12), Load32(base, args + 16), Load32(base, args + 20), pick);
      return;
    }
    static int logged = 0;  // capped: never wraps (a 2^31 wrap logged again, final11)
    if (logged < 8) {
      ++logged;
      REXLOG_WARN("[career] opponent search: no free opponent in rank slots 0-49 (list {} class {} league mode {} "
                  "skip-last {}): -1 instead of the game's endless widening;{}",
                  Load32(base, args + 12), Load32(base, args + 16), Load32(base, args + 20), Load32(base, args + 24),
                  SearchReasons(ctx, base, args));
    }
  }
}

// Card fill pick (sub_822FE9F0(obj, class, list, range): the free fighter with the lowest +102 in rank slots
// [range+4, range+0] of a class list, marked +40 |= 2; -1 if none). Its callers (sub_823009E8, sub_822FFFD0: the
// simulated event cards) widen the window by 2 per side and call again until it answers, forever once the window is
// [floor, 29] and nobody is free: the same "UFC fighters fill slots 0-29" cause as the opponent search above (run
// desk-final27: the career hung after the REVENGE offer was scheduled, 3 M calls/s). Past slot 29 the same pick runs
// on slots 30-49; if that finds nobody either, a fighter already on a card (flag 2) is taken again rather than hang.
REX_EXTERN(__imp__sub_822FE9F0);
namespace ufc3_career {
inline bool CardEligible(uint8_t* base, uint32_t e, bool allow_taken) {
  uint32_t f = Load32(base, e + 40);
  if (f & (0x1 | 0x20 | 0x200 | 0x04000000)) return false;
  if (!allow_taken && (f & 0x2)) return false;
  if (f & (0x40 | 0x4000)) return false;  // sub_822F2028
  return Load16(base, e + 56) < 7;
}
// Taken-fighter fallback picks (flag 2 ignored) remembered so a small class pool is rotated instead of handing the same
// entry to both corners of one simulated bout (run B1 12-07: "Ryan Chambers vs Ryan Chambers", corners 179 / 179).
inline int g_recent_taken[6] = {-1, -1, -1, -1, -1, -1};
inline int g_recent_taken_n = 0;
inline bool RecentTaken(int idx) {
  for (int v : g_recent_taken) if (v == idx) return true;
  return false;
}
inline int CardPickPast29(PPCContext& ctx, uint8_t* base, uint32_t list, bool allow_taken, int first, int last,
                          bool avoid_recent = false) {
  uint32_t rank = RankObj(base), player = rank ? Load32(base, rank + 4) : 0, table = Table(base, rank);
  if (!list || !table) return -1;
  int best = -1, best102 = 1000;
  for (int slot = first; slot <= last; ++slot) {
    int idx = SlotEntry(ctx, base, list, slot);
    if (idx < 0) break;
    uint32_t e = idx == 1000 ? player : (uint32_t(idx) < kEntries ? table + uint32_t(idx) * kEntrySize : 0);
    if (!e || !CardEligible(base, e, allow_taken)) continue;
    if (avoid_recent && RecentTaken(idx)) continue;
    if (best < 0 || base[e + 102] < best102) {
      best = idx;
      best102 = base[e + 102];
    }
  }
  if (best >= 0) {
    uint32_t e = best == 1000 ? player : table + uint32_t(best) * kEntrySize;
    ufc3_legacy_roster::Store32(base, e + 40, Load32(base, e + 40) | 2);
  }
  return best;
}
}  // namespace ufc3_career

extern "C" REX_FUNC(sub_822FE9F0) {
  using namespace ufc3_career;
  const uint32_t cls = ctx.r4.u32, type = ctx.r5.u32, range = ctx.r6.u32;
  const int32_t hi = int32_t(Load32(base, range + 0)), lo = int32_t(Load32(base, range + 4));
  const PPCContext in = ctx;
  __imp__sub_822FE9F0(ctx, base);
  // The callers clamp the window to [floor, 29] (floor = a rank bound of theirs, not always 0) and call again with
  // the same window once it stops growing: a failed call with the window of the previous failed call = the endless
  // loop. Then the pick runs past slot 29, and as a last resort takes a fighter already on a card.
  static uint32_t last_key = 0xFFFFFFFF;
  const uint32_t key = (cls & 0xFF) << 24 | (type & 0xFF) << 16 | (uint32_t(lo) & 0xFF) << 8 | (uint32_t(hi) & 0xFF);
  if (ctx.r3.s32 != -1 || !REXCVAR_GET(ufc3_career_guard)) {
    last_key = 0xFFFFFFFF;
    return;
  }
  if (key != last_key) {
    last_key = key;
    return;
  }
  last_key = 0xFFFFFFFF;
  PPCContext c = in;
  // sub_822FE9F0's own list switch: type 3 is mgr + (class + 45) * 4 here (no class remap as in sub_82306330).
  uint32_t list = RankList(base, type, cls);
  if (type == 3) {
    uint32_t mgr = Load32(base, kCareerMgr);
    list = mgr ? Load32(base, mgr + (cls + 45) * 4) : 0;
  }
  int pick = CardPickPast29(c, base, list, false, 30, 49);
  const char* how = "past slot 29";
  if (pick < 0) {
    pick = CardPickPast29(c, base, list, true, 0, 49, true);
    if (pick < 0) pick = CardPickPast29(c, base, list, true, 0, 49);
    how = "already on a card (nobody free in slots 0-49)";
    if (pick >= 0) g_recent_taken[g_recent_taken_n++ % 6] = pick;
  }
  if (pick < 0) {
    // Last resort (laptop run final11 hung here: class 6, list 2, nobody eligible even with the taken fallback, the
    // caller retried forever): any live entry of that class who isn't the player, from the list or else the table,
    // flags ignored. A fighter twice on a simulated card is fine; a hang is not.
    uint32_t rank = RankObj(base), table = Table(base, rank);
    for (int slot = 0; slot < 50 && list && pick < 0; ++slot) {
      int idx = SlotEntry(c, base, list, slot);
      if (idx < 0) break;
      if (idx == 1000 || uint32_t(idx) >= kEntries) continue;
      uint32_t e = table + uint32_t(idx) * kEntrySize;
      if (table && !(Load32(base, e + 40) & 0x04000000) && Load16(base, e + 56) == (cls & 0xFFFF)) pick = idx;
    }
    for (uint32_t i = 0; i < kEntries && table && pick < 0; ++i) {
      uint32_t e = table + i * kEntrySize;
      if (Load16(base, e + 52) == i && Load32(base, e) && !(Load32(base, e + 40) & 0x04000000) &&
          Load16(base, e + 56) == (cls & 0xFFFF))
        pick = int(i);
    }
    how = "any fighter of the class (nobody eligible)";
  }
  if (pick < 0) {
    static bool warned = false;
    if (!warned) {
      warned = true;
      REXLOG_WARN("[career] card fill: window {}-{} of list {} class {} stuck and nobody of that class at all (list "
                  "{:08X}); the caller keeps retrying",
                  lo, hi, type, cls, list);
    }
    return;
  }
  ctx.r3.s64 = int16_t(pick);
  static int logged = 0;
  if (logged < 4) ++logged;
  else if (!REXCVAR_GET(ufc3_trace_career)) return;
  REXLOG_INFO("[career] card fill: window {}-{} of list {} class {} stuck with nobody free; picked entry {} ({})", lo,
              hi, type, cls, pick, how);
}

// List refresh (size-raised copy): a pending save-load restore goes first, then the lists are rebuilt.
extern "C" REX_FUNC(sub_822E3EB0) {
  ufc3_career::RestorePending(ctx, base);
  ufc3_career::EnsureHistory(ctx, base);
  ufc3_director::ApplyExclusive(base);
  capgen_sub_822E3EB0(ctx, base);
  static uint32_t n = 0;
  if (REXCVAR_GET(ufc3_trace_career) && ++n <= 40) ufc3_career::DumpLists(base);
}

// Career scenes: table at 0x8332A790, 44 x {char name[64]; u32 id} (CAR_INIT, CAR_STRT, CAR_STRT_BACKBON,
// CAR_STRT_TUTO, CAR_STRT_DIFF, ...). sub_82A3FA88(obj, id) sets a scene object up for one of them: logged with
// --ufc3_trace_career; --ufc3_test_career_skip_tutorial turns CAR_STRT_TUTO (the Standup/Clinch/Ground skill tests,
// 5 minutes each, which the flow waits for) into CAR_STRT_DIFF.
namespace ufc3_career {
constexpr uint32_t kSceneTable = 0x8332A790, kSceneCount = 44;
constexpr uint32_t kSceneTuto = 0x2150DFC9, kSceneDiff = 0xA2574508;
inline std::string SceneName(uint8_t* base, uint32_t id) {
  for (uint32_t k = 0; k < kSceneCount; ++k) {
    uint32_t e = kSceneTable + k * 68;
    if (Load32(base, e + 64) == id) return std::string(reinterpret_cast<const char*>(base + e), strnlen(reinterpret_cast<const char*>(base + e), 64));
  }
  return "?";
}
}  // namespace ufc3_career

extern "C" REX_FUNC(sub_82A3FA88) {
  uint32_t id = ctx.r4.u32;
  if (REXCVAR_GET(ufc3_test_career_skip_tutorial) && id == ufc3_career::kSceneTuto) {
    ctx.r4.u64 = ufc3_career::kSceneDiff;
    REXLOG_INFO("[career] test: CAR_STRT_TUTO skipped -> CAR_STRT_DIFF");
  }
  if (REXCVAR_GET(ufc3_trace_career)) {
    REXLOG_INFO("[career] scene {} ({:08X})", ufc3_career::SceneName(base, ctx.r4.u32), ctx.r4.u32);
  }
  ufc3_director::OnScene(ctx, base, ctx.r4.u32);
  __imp__sub_82A3FA88(ctx, base);
}
