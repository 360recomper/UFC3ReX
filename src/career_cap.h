// ufc3 - a bigger career fighter table: every added + DLC fighter in career next to the stock fillers.
//
// Career keeps its fighters in rankObj+8: 360 entries of 144 B, built from DAT/careermode/career_ranking.bin
// (FINDINGS-career-analysis.md sections 1, 5, 6). Here the table holds kCareerCap entries:
// - The recompiled functions that bake in 360 run as copies with the size raised (src/career_cap_gen.h, written by
//   tools/career_cap_gen.py with counted replacements): the table ctor, reset, season pass, rank rebuild, list
//   refresh, two unrolled flag loops, the shuffle with stack arrays, and the manager ctor's per-class rank lists
//   (40 -> 50 slots; sub_8235DE70 keeps per-slot data only below 50).
// - The pack's file has a tail after the reserve (mods_src/legacy_roster/tools/career_ranking.py). The stock builder
//   reads fixed counts and never sees it; BuildTail turns each tail record into an entry the way the builder's UFC
//   part does (class, sub_822F3300 with the seed position from +0x10, points, W/L, factor, flags).
// - The save keeps 360 entries (block D at fixed offsets inside the digest-keyed system save). Entries past 360 go
//   to <user_data_root>/career_extra/<key>.bin when the career saves (sub_822F25F8 + history sub_8230E0B8), keyed by
//   an FNV-1a hash of the save's own 360-entry block; a load that finds the same key restores them before the rank
//   lists are rebuilt (in sub_822E3EB0, which the loader calls after reading the 360).

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "career_cap_gen.h"
#include "legacy_roster.h"
#include "ufc3_paths.h"

REXCVAR_DEFINE_BOOL(ufc3_career_sidecar, true, "ufc3",
                    "Keep career fighters past the save's 360 entries in <user_data_root>/career_extra");

REX_EXTERN(sub_822F3300);  // entry init (entry, fighter ID, position)
REX_EXTERN(sub_822F20B8);  // entry W/L from a 7 x u32 record (entry, record)
REX_EXTERN(sub_822F25F8);  // entry -> 320 B save record (entry, dst)
REX_EXTERN(sub_822F2770);  // 320 B save record -> entry (entry, src)
REX_EXTERN(sub_8230E0B8);  // history -> 92 B (history, dst)
REX_EXTERN(sub_8230E100);  // 92 B -> history (history, src)
REX_EXTERN(sub_82ED16F0);  // fighter ID -> 416 B fighter info (id, dst); 0 = no such fighter

namespace ufc3_career {

constexpr uint32_t kCareerCap = kCareerCapGen;
constexpr uint32_t kSaveEntries = 360;
constexpr uint32_t kEntrySize = 144;
constexpr uint32_t kRecSize = 56;
constexpr uint32_t kSaveRec = 320, kHistRec = 92;
constexpr uint32_t kSaveEntryOff = 2268;          // block D: the 360 x 320 B entries
constexpr uint32_t kFactorScale = 0x820D9A8C;     // float the builder multiplies +0x18 with (sub_822E5568: f31)
constexpr uint32_t kCareerMgr = 0x8335D4A0;       // -> manager; +20 = rankObj
constexpr uint32_t kSaveMain = 0x83577438;        // -> save buffer; block D = +152 (slot mode 0)
constexpr int kKeepSidecars = 16;

inline uint32_t L32(uint8_t* base, uint32_t a) { return ufc3_legacy_roster::Load32(base, a); }
inline uint16_t L16(uint8_t* base, uint32_t a) { return uint16_t(base[a] << 8 | base[a + 1]); }
inline void S16(uint8_t* base, uint32_t a, uint16_t v) {
  base[a] = uint8_t(v >> 8);
  base[a + 1] = uint8_t(v);
}
inline void S32(uint8_t* base, uint32_t a, uint32_t v) { ufc3_legacy_roster::Store32(base, a, v); }

inline void CallGuest(PPCContext& ctx, uint8_t* base, uint32_t fn, uint32_t r3) {
  PPCFunc* f = rex::runtime::ResolveIndirectFunction(fn);
  if (!f) return;
  PPCContext c = ctx;
  c.r3.u64 = r3;
  f(c, base);
}

// Tail of the pack's career_ranking.bin -> entries (FINDINGS section 6). rank = rankObj, file = the file's data.
inline uint32_t BuildTail(PPCContext& ctx, uint8_t* base, uint32_t rank, uint32_t file) {
  uint32_t table = L32(base, rank + 8);
  if (!table || !file) return 0;
  // The stock builder reset only 0..359 (its first loop, vtable +8); do the rest the same way.
  for (uint32_t i = kSaveEntries; i < kCareerCap; ++i) {
    uint32_t e = table + i * kEntrySize, vt = L32(base, e);
    if (vt) CallGuest(ctx, base, L32(base, vt + 8), e);
  }
  uint32_t count = L32(base, file + 12);
  uint32_t start = 210 + L32(base, rank + 12) + 105;  // UFC part + PRIDE run + reserve
  if (count <= start) return 0;
  if (count > kCareerCap) {
    REXLOG_WARN("[career] career_ranking.bin has {} records, the table holds {}; the rest is ignored", count,
                kCareerCap);
    count = kCareerCap;
  }
  uint32_t player = L32(base, rank + 4);
  int32_t player_id = player ? int16_t(L16(base, player + 54)) : -1;
  float scale;
  {
    uint32_t bits = L32(base, kFactorScale);
    std::memcpy(&scale, &bits, 4);
  }
  uint32_t built = 0;
  for (uint32_t i = start; i < count; ++i) {
    uint32_t rec = file + 16 + i * kRecSize, e = table + i * kEntrySize;
    int32_t id = int16_t(L16(base, rec));
    S16(base, e + 56, L16(base, rec + 2));
    PPCContext c = ctx;
    c.r3.u64 = e;
    c.r4.s64 = id;
    c.r5.s64 = int8_t(L16(base, rec + 0x10));  // seed position (tail field)
    sub_822F3300(c, base);
    S32(base, e + 36, L32(base, rec + 8));
    S32(base, e + 32, L32(base, rec + 0xC));
    int32_t pts = int32_t(L32(base, rec + 4)), lo = int32_t(L32(base, e + 32)), hi = int32_t(L32(base, e + 36));
    pts = pts < lo ? lo : (pts > hi ? hi : pts);
    S32(base, e + 28, uint32_t(pts));
    S16(base, e + 52, uint16_t(i));
    S16(base, e + 64, 0xFFFF);
    c = ctx;
    c.r3.u64 = e;
    c.r4.u64 = rec + 0x1C;
    sub_822F20B8(c, base);
    S16(base, e + 66, L16(base, rec + 0x12));
    float f = float(base[rec + 0x18]) * scale;
    uint32_t fb;
    std::memcpy(&fb, &f, 4);
    S32(base, e + 44, fb);
    uint32_t flags = L32(base, e + 40);
    if (int8_t(base[rec + 0x14]) <= 0) {
      flags |= 0x40000;
    } else {
      S16(base, e + 104, uint16_t(L16(base, e + 104) + int8_t(base[rec + 0x14])));
    }
    if (base[rec + 0x16]) flags |= 0x80000;
    if (base[rec + 0x15]) flags |= 0x80;
    if (base[rec + 0x17]) flags |= 0x1000000;
    if (id == player_id || int16_t(L16(base, e + 66)) == player_id) flags |= 0x4000000;
    S32(base, e + 40, flags);
    ++built;
  }
  REXLOG_INFO("[career] table {} entries; {} extra fighters from the file's tail (records {}..{})", kCareerCap, built,
              start, count - 1);
  return built;
}

// Entries past 360 that never fought have no history object (entry +128 = 0): the stock builder only makes them for
// its own 360 (the entry method sub_822F44D0: a 3-record history on heap 6). The fight-information pages of the
// offer list read the opponent's history (+128 -> +8) and crashed on a legend's offer (user play-test 11-13,
// "read of guest 0x00000008"). Every live entry past 360 gets one the same way. Returns how many were made.
inline uint32_t EnsureHistory(PPCContext& ctx, uint8_t* base) {
  uint32_t mgr = L32(base, kCareerMgr), rank = mgr ? L32(base, mgr + 20) : 0, table = rank ? L32(base, rank + 8) : 0;
  if (!table) return 0;
  uint32_t made = 0;
  for (uint32_t i = kSaveEntries; i < kCareerCap; ++i) {
    uint32_t e = table + i * kEntrySize;
    if (L16(base, e + 52) >= 0x8000 || L32(base, e) == 0 || L32(base, e + 128) != 0) continue;
    CallGuest(ctx, base, 0x822F44D0, e);
    if (L32(base, e + 128)) ++made;
  }
  if (made) REXLOG_INFO("[career] {} entries past 360 got a history object (none before)", made);
  return made;
}

// ---- sidecar for entries >= 360 --------------------------------------------------------------------------------

inline uint64_t SaveKey(uint8_t* base, uint32_t d) {
  uint64_t h = 1469598103934665603ull;
  const uint8_t* p = base + d + kSaveEntryOff;
  for (uint32_t i = 0; i < kSaveEntries * kSaveRec; ++i) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}

// ---- entry indices >= 360 in the save: stand-ins (FINDINGS-career-analysis.md section 7) -------------------------
// A build with the stock 360-entry table turns a saved index into table + index * 144 and calls its vtable: an index
// past 360 crashed public v1.1.9 / v1.1.10 on Career > CONTINUE (sub_8230F7A0, the news object). So block D only
// ever holds indices below 360: after the writer, every index field (map below, offsets from D) that holds 360..cap-1
// gets a stand-in, a live stock entry of the same class; the real value goes to the sidecar. A load puts the real
// value back only where the field still holds that stand-in and its whole record is byte-identical to what was saved
// (else the stand-in stays), runs the loader, then puts the stand-ins back so the buffer stays stock-safe.

inline uint32_t Table(uint8_t* base) {
  uint32_t mgr = L32(base, kCareerMgr);
  uint32_t rank = mgr ? L32(base, mgr + 20) : 0;
  return rank ? L32(base, rank + 8) : 0;
}

struct IdxField {
  uint32_t off, rec, len;  // field, its record (the restore check), record length (all offsets from D)
};

// Every halfword of block D that holds a career entry index (1000 = the player, 0xFFFF / negative = none).
// `d` is only read to find how many history-pool items the writer stored.
template <typename F>
inline void ForEachIndexField(uint8_t* base, uint32_t d, F&& f) {
  f(IdxField{68, 64, 8});  // player struct: last opponent (player +116, sub_822F7D50)
  // Two 12 B opponent records at player +25560 / +25572 (u16 index, init -1 by sub_822F6xxx; read by the career UI
  // at 82B02AF8 / 82B02B24), saved at +2240 / +2252.
  f(IdxField{2240, 2240, 12});
  f(IdxField{2252, 2252, 12});
  for (uint32_t i = 0; i < kSaveEntries; ++i) {  // 320 B records (sub_822F25F8): +76 last opponent, +80 60 x
    uint32_t r = kSaveEntryOff + i * kSaveRec;   // {u16 opponent, u8, u8} (entry +116 / [entry +124])
    f(IdxField{r + 76, r + 76, 244});
    for (uint32_t k = 0; k < 60; ++k) f(IdxField{r + 80 + 4 * k, r + 76, 244});
  }
  for (uint32_t k = 0; k < 5; ++k) f(IdxField{0x1CAE4 + 60 * k + 12, 0x1CAE4 + 60 * k, 60});  // offers: +12 opponent
  for (uint32_t e = 0; e < 4; ++e) {  // schedule (sub_822FF8C0, 4 x 320): 7 x 16 B card bouts, 7 x 28 B results
    uint32_t s = 0x1CC10 + 320 * e;
    for (uint32_t k = 0; k < 7; ++k) {
      uint32_t b = s + 4 + 16 * k, r = s + 116 + 28 * k;
      f(IdxField{b + 2, b, 16});
      f(IdxField{b + 4, b, 16});
      f(IdxField{r, r, 28});
      f(IdxField{r + 2, r, 28});
    }
  }
  for (uint32_t k = 0; k < 4; ++k) f(IdxField{0x1D118 + 8 * k, 0x1D110, 64});  // tournament: R1 winners
  for (uint32_t k = 0; k < 2; ++k) f(IdxField{0x1D138 + 8 * k, 0x1D110, 64});  // finalists
  f(IdxField{0x1D148, 0x1D110, 64});                                           // GP champion
  for (uint32_t k = 0; k < 60; ++k) {  // player history: 60 x 28 B results (+0 / +2 the two fighters)
    uint32_t r = 0x1D3A4 + 28 * k;
    f(IdxField{r, r, 28});
    f(IdxField{r + 2, r, 28});
  }
  // Opponents' histories: 92 B each (3 x 28 B results, +84 owner index, +86 count), owners ascending.
  int32_t last_owner = -1;
  for (uint32_t k = 0; k < 250; ++k) {
    uint32_t p = 0x1DA3C + 92 * k;
    int32_t owner = int16_t(L16(base, d + p + 84));
    if (owner <= last_owner || owner >= int32_t(kSaveEntries)) break;
    last_owner = owner;
    for (uint32_t j = 0; j < 3; ++j) {
      f(IdxField{p + 28 * j, p + 28 * j, 28});
      f(IdxField{p + 28 * j + 2, p + 28 * j, 28});
    }
  }
  for (uint32_t k = 0; k < 90; ++k) {  // sub_8230B100: 90 x 44 B fight records, fighters at +0 and +12
    uint32_t r = 0x23414 + 44 * k;
    f(IdxField{r, r, 44});
    f(IdxField{r + 12, r, 44});
  }
  // News object ([mgr+92] + 8, 4280 B at D+0x24BFC; N = object base): lists of 14 / 14 / 28 indices,
  // 4 event cards (288 B: 7 x 40 B bouts, fighters at +8 / +24 of a bout), 80 x 28 B results (fighters +12 / +14).
  constexpr uint32_t N = 0x24BFC - 8;
  for (uint32_t i = 0; i < 14; ++i) f(IdxField{N + 728 + 2 * i, N + 728, 28});
  for (uint32_t i = 0; i < 14; ++i) f(IdxField{N + 756 + 2 * i, N + 756, 28});
  for (uint32_t i = 0; i < 28; ++i) f(IdxField{N + 784 + 2 * i, N + 784, 56});
  for (uint32_t r = 0; r < 4; ++r) {
    for (uint32_t k = 0; k < 7; ++k) {
      uint32_t b = N + 896 + 288 * r + 8 + 40 * k;
      f(IdxField{b + 8, b, 40});
      f(IdxField{b + 24, b, 40});
    }
  }
  for (uint32_t n = 0; n < 80; ++n) {
    uint32_t r = N + 2048 + 28 * n;
    f(IdxField{r + 12, r, 28});
    f(IdxField{r + 14, r, 28});
  }
}

struct IdxPatch {
  uint32_t off;
  uint16_t real, stand;
  uint32_t rec, len;
  uint64_t hash;  // FNV-1a of the record as saved (stand-ins in)
};

inline uint64_t Fnv(const uint8_t* p, uint32_t n) {
  uint64_t h = 1469598103934665603ull;
  for (uint32_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}

inline bool IsTailIndex(uint16_t v) { return v >= kSaveEntries && v < kCareerCap; }

// After the writer filled D: tail indices -> stand-ins. Returns the patches (real values) for the sidecar.
inline std::vector<IdxPatch> StandIns(uint8_t* base, uint32_t d) {
  std::vector<IdxPatch> out;
  uint32_t table = Table(base);
  if (!table) return out;
  std::vector<IdxField> fields;
  ForEachIndexField(base, d, [&](const IdxField& f) { fields.push_back(f); });
  // Fighters already on a card or an offer don't stand in (no fighter twice on one card).
  std::vector<bool> busy(kSaveEntries, false);
  for (const auto& f : fields) {
    if ((f.off >= 0x1CAE4 && f.off < 0x1D110) || f.off >= 0x24BFC - 8 + 896) {
      uint16_t v = L16(base, d + f.off);
      if (v < kSaveEntries) busy[v] = true;
    }
  }
  // Only the disc file's own records: entries from the tail start (210 + PRIDE run + 105 reserve; 346 with the stock
  // PRIDE run) up to 359 hold pack fighters, which a stock build's table doesn't have.
  uint32_t mgr = L32(base, kCareerMgr), rank = mgr ? L32(base, mgr + 20) : 0;
  const uint32_t disc_end = std::min<uint32_t>(kSaveEntries, 210 + (rank ? L32(base, rank + 12) : 0) + 105);
  auto live = [&](uint32_t i) {
    uint32_t e = table + i * kEntrySize;
    return i < disc_end && L32(base, e) != 0 && L16(base, e + 52) == i && int16_t(L16(base, e + 54)) > 0 &&
           !(L32(base, e + 40) & (0x4000000 | 0x200 | 0x40));
  };
  std::vector<uint16_t> real;
  for (const auto& f : fields) {
    uint16_t v = L16(base, d + f.off);
    if (IsTailIndex(v) && std::find(real.begin(), real.end(), v) == real.end()) real.push_back(v);
  }
  std::sort(real.begin(), real.end());
  std::vector<uint16_t> map(kCareerCap, 0xFFFF);
  std::vector<bool> used(kSaveEntries, false);
  for (uint16_t r : real) {
    uint32_t er = table + r * kEntrySize;
    uint16_t cls = L16(base, er + 56);
    uint32_t league = L32(base, er + 60);
    // Best first: UFC part (0..209) of the same class and league, not on a card or offer; then the same class
    // anywhere in the disc records; then anybody live.
    std::vector<uint16_t> pool;
    for (int pass = 0; pass < 4 && pool.empty(); ++pass) {
      for (uint32_t i = 0; i < kSaveEntries; ++i) {
        uint32_t e = table + i * kEntrySize;
        if (!live(i)) continue;
        if (pass < 2 && i >= 210) continue;
        if (pass < 3 && L16(base, e + 56) != cls) continue;
        if (pass < 1 && L32(base, e + 60) != league) continue;
        if (pass < 2 && busy[i]) continue;
        pool.push_back(uint16_t(i));
      }
    }
    if (pool.empty()) {
      map[r] = 0;  // nobody live at all: entry 0 (never seen; a stock table always has it)
      continue;
    }
    size_t start = r % pool.size(), pick = start;
    for (size_t k = 0; k < pool.size(); ++k) {
      size_t j = (start + k) % pool.size();
      if (!used[pool[j]]) {
        pick = j;
        break;
      }
    }
    map[r] = pool[pick];
    used[pool[pick]] = true;
  }
  for (const auto& f : fields) {
    uint16_t v = L16(base, d + f.off);
    if (!IsTailIndex(v)) continue;
    S16(base, d + f.off, map[v]);
    out.push_back({f.off, v, map[v], f.rec, f.len, 0});
  }
  // Entries disc_end..359 hold pack fighters inside the 360 saved ones. A stock build ranks them like its own, and
  // with them in the class lists its opponent search (no past-slot-29 fallback there) kept widening after a
  // fight (v1.1.10 on a career-roster save, b1-p1c-calib: sub_82306330, lr 8230646C). In the file they carry the
  // reserve flag 0x200 (out of every rank list and card, sub_822F2028); a load here clears it again. Flag patches
  // are IDX1 records with length 0: field = the record's flags word (+28), hash = the flags as they were.
  uint32_t hidden = 0;
  for (uint32_t i = disc_end; i < kSaveEntries; ++i) {
    uint32_t e = table + i * kEntrySize, f = kSaveEntryOff + i * kSaveRec + 28;
    uint32_t flags = L32(base, d + f);
    if (L16(base, e + 52) != i || (flags & 0x200)) continue;
    S32(base, d + f, flags | 0x200);
    out.push_back({f, 0, 0, f, 0, flags});
    ++hidden;
  }
  // The "offered" mark (+40 bit 4, set by the opponent pick) on anyone not in the saved offers is a leak (an
  // encounter swap replaced that pick; nothing clears it after). In the file it is dropped: a stock build with too
  // many marked fighters in a class widened its opponent search endlessly (b1-cmp3-booked38-v1110).
  std::vector<bool> offered(kSaveEntries, false);
  for (uint32_t k = 0; k < 5; ++k) {
    uint16_t v = L16(base, d + 0x1CAE4 + 60 * k + 12);
    if (v < kSaveEntries) offered[v] = true;
  }
  uint32_t unmarked = 0;
  for (uint32_t i = 0; i < kSaveEntries; ++i) {
    uint32_t f = kSaveEntryOff + i * kSaveRec + 28, flags = L32(base, d + f);
    if (!(flags & 4) || offered[i]) continue;
    S32(base, d + f, flags & ~4u);
    ++unmarked;
  }
  if (unmarked) REXLOG_INFO("[career] save: {} stale 'offered' marks dropped", unmarked);
  for (auto& p : out)
    if (p.len) p.hash = Fnv(base + d + p.rec, p.len);
  if (real.empty()) {
    if (hidden) REXLOG_INFO("[career] save: {} pack entries below 360 marked reserve for stock builds", hidden);
    return out;
  }
  std::string pairs;
  for (uint16_t r : real) pairs += fmt::format(" {}->{}", r, map[r]);
  REXLOG_INFO("[career] save: {} index fields past 360 got stand-ins, {} pack entries below 360 marked reserve "
              "(stock-safe save):{}",
              out.size() - hidden, hidden, pairs);
  return out;
}

inline void AppendPatches(std::vector<uint8_t>& out, const std::vector<IdxPatch>& patches) {
  auto put32 = [&](uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out.push_back(uint8_t(v >> s));
  };
  out.insert(out.end(), {'I', 'D', 'X', '1'});
  put32(uint32_t(patches.size()));
  for (const auto& p : patches) {
    put32(p.off);
    put32(uint32_t(p.real) << 16 | p.stand);
    put32(p.rec);
    put32(p.len);
    put32(uint32_t(p.hash >> 32));
    put32(uint32_t(p.hash));
  }
}

// The IDX1 section after a CEX1 file's entry records (none in files from before it).
inline std::vector<IdxPatch> ReadPatches(const std::vector<uint8_t>& d) {
  std::vector<IdxPatch> out;
  if (d.size() < 8 || std::memcmp(d.data(), "CEX1", 4)) return out;
  uint32_t n = ufc3_legacy_roster::BE32(&d[4]);
  size_t off = 8 + size_t(n) * (6 + kSaveRec + kHistRec);
  if (off + 8 > d.size() || std::memcmp(&d[off], "IDX1", 4)) return out;
  uint32_t m = ufc3_legacy_roster::BE32(&d[off + 4]);
  off += 8;
  for (uint32_t k = 0; k < m && off + 24 <= d.size(); ++k, off += 24) {
    auto g = [&](size_t o) { return ufc3_legacy_roster::BE32(&d[off + o]); };
    uint32_t rv = g(4);
    IdxPatch p{g(0), uint16_t(rv >> 16), uint16_t(rv), g(8), g(12), uint64_t(g(16)) << 32 | g(20)};
    if (p.len == 0 ? (p.off >= kSaveEntryOff + kSaveEntries * kSaveRec || p.off < kSaveEntryOff)
                   : (p.rec + p.len > 0x26000 || p.off < p.rec || p.off + 2 > p.rec + p.len))
      continue;
    out.push_back(p);
  }
  return out;
}

// Patches whose field still holds the stand-in and whose record is unchanged since the save.
inline bool PatchHolds(uint8_t* base, uint32_t d, const IdxPatch& p) {
  if (p.len == 0) return (L32(base, d + p.off) & 0x200) && !(uint32_t(p.hash) & 0x200);  // flag patch
  return L16(base, d + p.off) == p.stand && Fnv(base + d + p.rec, p.len) == p.hash;
}

inline std::filesystem::path SidecarDir() { return ufc3_paths::UserDataRoot() / "career_extra"; }

inline std::filesystem::path SidecarPath(uint64_t key) {
  char name[32];
  std::snprintf(name, sizeof name, "%016llx.bin", static_cast<unsigned long long>(key));
  return SidecarDir() / name;
}

inline uint32_t Scratch() {
  static uint32_t buf = 0;
  if (!buf) buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(512);
  return buf;
}

// After sub_822EBCC8 filled block D (obj+56) and StandIns ran. File: "CEX1", u32 n, n x (u16 index, u16 ID, u8 has
// history, u8 0, 320 B record, 92 B history); then "IDX1", u32 m, m x 24 B (u32 field, u16 real, u16 stand-in,
// u32 record, u32 length, u64 record FNV-1a), all big-endian.
inline void SaveSidecar(PPCContext& ctx, uint8_t* base, uint32_t obj, const std::vector<IdxPatch>& patches) {
  if (!REXCVAR_GET(ufc3_career_sidecar)) return;
  uint32_t d = L32(base, obj + 56), table = Table(base), tmp = Scratch();
  if (!d || !table || !tmp) return;
  std::vector<uint8_t> out = {'C', 'E', 'X', '1', 0, 0, 0, 0};
  uint32_t n = 0;
  for (uint32_t i = kSaveEntries; i < kCareerCap; ++i) {
    uint32_t e = table + i * kEntrySize;
    if (L16(base, e + 52) >= 0x8000) continue;
    PPCContext c = ctx;
    c.r3.u64 = e;
    c.r4.u64 = tmp;
    sub_822F25F8(c, base);
    uint8_t head[6] = {uint8_t(i >> 8), uint8_t(i), base[e + 54], base[e + 55], 0, 0};
    uint32_t hist = L32(base, e + 128);
    std::vector<uint8_t> rec(base + tmp, base + tmp + kSaveRec);
    std::vector<uint8_t> hrec(kHistRec, 0);
    if (hist) {
      c = ctx;
      c.r3.u64 = hist;
      c.r4.u64 = tmp + kSaveRec;
      sub_8230E0B8(c, base);
      hrec.assign(base + tmp + kSaveRec, base + tmp + kSaveRec + kHistRec);
      head[4] = 1;
    }
    out.insert(out.end(), head, head + 6);
    out.insert(out.end(), rec.begin(), rec.end());
    out.insert(out.end(), hrec.begin(), hrec.end());
    ++n;
  }
  out[4] = uint8_t(n >> 24), out[5] = uint8_t(n >> 16), out[6] = uint8_t(n >> 8), out[7] = uint8_t(n);
  AppendPatches(out, patches);
  uint64_t key = SaveKey(base, d);
  std::error_code ec;
  std::filesystem::create_directories(SidecarDir(), ec);
  auto path = SidecarPath(key);
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
  REXLOG_INFO("[career] save: {} entries past 360, {} index stand-ins -> {}", n, patches.size(), path.string());
  // Keep the newest few.
  std::vector<std::filesystem::directory_entry> files;
  for (auto& de : std::filesystem::directory_iterator(SidecarDir(), ec)) {
    if (de.is_regular_file() && de.path().extension() == ".bin") files.push_back(de);
  }
  if (int(files.size()) > kKeepSidecars) {
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return a.last_write_time() > b.last_write_time(); });
    for (size_t i = kKeepSidecars; i < files.size(); ++i) std::filesystem::remove(files[i].path(), ec);
  }
}

inline uint64_t& PendingKey() {
  static uint64_t key = 0;
  return key;
}

// The load in progress: block D, the index patches to put back, the ones put back (reverted after the loader).
struct LoadPatches {
  uint32_t d = 0;
  std::vector<IdxPatch> todo, applied;
  std::vector<std::pair<uint16_t, uint16_t>> ids;  // the sidecar's (tail index, fighter ID) at save time
  bool fallback = false;
};
inline LoadPatches& Pending() {
  static LoadPatches p;
  return p;
}

inline std::vector<uint8_t> ReadFile(const std::filesystem::path& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

inline uint32_t LoadBlock(uint8_t* base, uint32_t obj) {
  if (L32(base, obj + 28) == 0) {
    uint32_t s = L32(base, kSaveMain);
    return s ? s + 152 : 0;
  }
  uint32_t p = L32(base, obj + 60);
  return p ? L32(base, p + 8) : 0;
}

// No sidecar for this exact block: a build without the bigger table (public v1.1.x) loaded and saved the career
// since (its own fights changed the block). The sidecar whose saved records still match best is that career's,
// if enough of its long records (>= 16 B: results with dates, fight cards) are byte-identical; else none.
inline uint64_t FindFallback(uint8_t* base, uint32_t d, std::vector<IdxPatch>& patches) {
  std::error_code ec;
  uint64_t best_key = 0;
  uint32_t best = 0;
  for (auto& de : std::filesystem::directory_iterator(SidecarDir(), ec)) {
    auto name = de.path().filename().string();
    if (!de.is_regular_file() || name.size() != 20 || de.path().extension() != ".bin") continue;
    auto p = ReadPatches(ReadFile(de.path()));
    uint32_t strong = 0, hit = 0;
    std::vector<uint32_t> seen;
    for (const auto& x : p) {
      if (x.len < 16 || std::find(seen.begin(), seen.end(), x.rec) != seen.end()) continue;
      seen.push_back(x.rec);
      ++strong;
      if (PatchHolds(base, d, x)) ++hit;
    }
    if (hit >= 2 && hit * 2 >= strong && hit > best) {
      best = hit;
      best_key = std::stoull(name.substr(0, 16), nullptr, 16);
      patches = std::move(p);
    }
  }
  if (best_key)
    REXLOG_INFO("[career] load: no sidecar for this block; {} matches it ({} saved records unchanged): a build "
                "without the bigger table saved this career since",
                SidecarPath(best_key).filename().string(), best);
  return best_key;
}

// Before sub_822EC188: the same block D the loader will read (it sets obj+56 the same way).
inline void ArmRestore(uint8_t* base, uint32_t obj) {
  PendingKey() = 0;
  Pending() = LoadPatches{};
  if (!REXCVAR_GET(ufc3_career_sidecar)) return;
  uint32_t d = LoadBlock(base, obj);
  if (!d) return;
  uint64_t key = SaveKey(base, d);
  LoadPatches& lp = Pending();
  lp.d = d;
  std::error_code ec;
  if (std::filesystem::exists(SidecarPath(key), ec)) {
    lp.todo = ReadPatches(ReadFile(SidecarPath(key)));
  } else if (uint64_t fb = FindFallback(base, d, lp.todo)) {
    key = fb;
    lp.fallback = true;
  }
  PendingKey() = key;
  if (!lp.todo.empty()) {
    std::vector<uint8_t> f = ReadFile(SidecarPath(key));
    uint32_t n = f.size() >= 8 ? ufc3_legacy_roster::BE32(&f[4]) : 0;
    for (size_t k = 0, off = 8; k < n && off + 4 <= f.size(); ++k, off += 6 + kSaveRec + kHistRec)
      lp.ids.push_back({uint16_t(f[off] << 8 | f[off + 1]), uint16_t(f[off + 2] << 8 | f[off + 3])});
  }
}

// Right before the loader: real indices back where the stand-in and its record are unchanged.
inline void ApplyIndexRestore(uint8_t* base) {
  LoadPatches& lp = Pending();
  if (!lp.d || lp.todo.empty()) return;
  std::vector<bool> ok(lp.todo.size());
  for (size_t k = 0; k < lp.todo.size(); ++k) ok[k] = PatchHolds(base, lp.d, lp.todo[k]);  // all checks first
  uint32_t table = Table(base), kept = 0, unhidden = 0;
  for (size_t k = 0; k < lp.todo.size(); ++k) {
    const IdxPatch& p = lp.todo[k];
    if (p.len == 0) {  // reserve flag a stock-safe save put on a pack entry below 360
      if (ok[k]) {
        S32(base, lp.d + p.off, L32(base, lp.d + p.off) & ~0x200u);
        lp.applied.push_back(p);
        ++unhidden;
      }
      continue;
    }
    // The real entry must be a live tail entry holding the same fighter as at save time (the pack's tail may
    // have changed since).
    uint32_t e = table + p.real * kEntrySize;
    auto it = std::find_if(lp.ids.begin(), lp.ids.end(), [&](const auto& x) { return x.first == p.real; });
    bool live = table && IsTailIndex(p.real) && L16(base, e + 52) == p.real && it != lp.ids.end() &&
                L16(base, e + 54) == it->second;
    if (!ok[k] || !live || !IsTailIndex(p.real)) {
      ++kept;
      continue;
    }
    S16(base, lp.d + p.off, p.real);
    lp.applied.push_back(p);
  }
  REXLOG_INFO("[career] load: {} saved indices past 360 put back, {} stand-ins kept, {} pack entries un-reserved{}",
              lp.applied.size() - unhidden, kept, unhidden, lp.fallback ? " (matched by records)" : "");
}

// After the loader: the buffer goes back to what the file holds (stand-ins), so it stays stock-safe.
inline void RevertIndexRestore(uint8_t* base) {
  LoadPatches& lp = Pending();
  for (const auto& p : lp.applied) {
    if (p.len == 0)
      S32(base, lp.d + p.off, L32(base, lp.d + p.off) | 0x200);
    else
      S16(base, lp.d + p.off, p.stand);
  }
  lp = LoadPatches{};
}

// From sub_822E3EB0 while a load is armed: entries past 360 from the sidecar, before the lists are rebuilt.
inline void RestorePending(PPCContext& ctx, uint8_t* base) {
  uint64_t key = PendingKey();
  if (!key) return;
  PendingKey() = 0;
  auto path = SidecarPath(key);
  std::vector<uint8_t> d = ReadFile(path);
  if (d.empty()) {
    REXLOG_INFO("[career] load: no sidecar {} (new tail entries stay as built)", path.string());
    return;
  }
  uint32_t table = Table(base), tmp = Scratch();
  if (d.size() < 8 || std::memcmp(d.data(), "CEX1", 4) || !table || !tmp) return;
  uint32_t n = ufc3_legacy_roster::BE32(&d[4]), restored = 0, skipped = 0;
  size_t off = 8, step = 6 + kSaveRec + kHistRec;
  for (uint32_t k = 0; k < n && off + step <= d.size(); ++k, off += step) {
    uint32_t i = uint32_t(d[off] << 8 | d[off + 1]);
    uint16_t id = uint16_t(d[off + 2] << 8 | d[off + 3]);
    uint32_t e = table + i * kEntrySize;
    if (i < kSaveEntries || i >= kCareerCap || L16(base, e + 52) >= 0x8000 || L16(base, e + 54) != id) {
      ++skipped;  // the pack's tail changed since that save
      continue;
    }
    std::memcpy(base + tmp, &d[off + 6], kSaveRec);
    PPCContext c = ctx;
    c.r3.u64 = e;
    c.r4.u64 = tmp;
    sub_822F2770(c, base);
    uint32_t hist = L32(base, e + 128);
    if (d[off + 4] && hist) {
      std::memcpy(base + tmp + kSaveRec, &d[off + 6 + kSaveRec], kHistRec);
      c = ctx;
      c.r3.u64 = hist;
      c.r4.u64 = tmp + kSaveRec;
      sub_8230E100(c, base);
    }
    ++restored;
  }
  REXLOG_INFO("[career] load: {} entries past 360 restored from {} ({} skipped)", restored, path.string(), skipped);
}

// ---- looks of real fighters after a load --------------------------------------------------------------------------
// The fight spec (entry vtable +56, sub_822F46B8) takes the fighter's look from the entry, not from plpm: entry
// +4..+27 -> info +156..+179, +108..+111 -> +188..+191, +132 -> +200 bits 0-10. The entry init (sub_822F3300) fills
// them from the fighter info, but the save loader (sub_822F2770) overwrites them with the saved record of that slot.
// A save from before a pack change holds another fighter's record there: PRIDE appends (241.. = the old reserve's
// generated fighters) fought with a stranger's body and head (Fedor 334 blond + kanji tattoo, Sakuraba 335 cornrows,
// crl-pride2/3 on the 11-13 career-legend-play save). Real fighters' looks never change in a career, so after a load
// every entry of a real fighter gets them back from its fighter info. Generated (700-929, 990-991, 1496-1497) and
// CAF / created IDs keep the saved ones. Returns how many entries were fixed.
inline uint32_t RefreshLooks(PPCContext& ctx, uint8_t* base) {
  uint32_t table = Table(base), tmp = Scratch();
  if (!table || !tmp) return 0;
  auto real = [](int id) {
    return id > 0 && !(id >= 700 && id <= 929) && !(id >= 990 && id <= 991) && id != 1000 &&
           !(id >= 1200 && id <= 1239) && !(id >= 1496 && id <= 1999);
  };
  uint32_t fixed = 0;
  std::string ids;
  for (uint32_t i = 0; i < kCareerCap; ++i) {
    uint32_t e = table + i * kEntrySize;
    int id = int16_t(L16(base, e + 54));
    if (L16(base, e + 52) != i || L32(base, e) == 0 || !real(id)) continue;
    PPCContext c = ctx;
    c.r3.s64 = id;
    c.r4.u64 = tmp;
    sub_82ED16F0(c, base);
    if (!c.r3.u32) continue;
    uint8_t want[24 + 3];
    std::memcpy(want, base + tmp + 156, 24);
    want[24] = base[tmp + 188], want[25] = base[tmp + 189], want[26] = base[tmp + 191];
    uint32_t part = (L32(base, tmp + 200) >> 21) & 0x7FF;
    uint16_t look = part ? uint16_t(part) : L16(base, tmp + 2);
    bool same = std::memcmp(base + e + 4, want, 24) == 0 && base[e + 108] == want[24] && base[e + 109] == want[25] &&
                base[e + 110] == want[26] && L16(base, e + 132) == look;
    if (same) continue;
    std::memcpy(base + e + 4, want, 24);
    base[e + 108] = want[24], base[e + 109] = want[25], base[e + 110] = want[26];
    S16(base, e + 132, look);
    if (++fixed <= 24) ids += fmt::format(" {}:{}", i, id);
  }
  if (fixed) REXLOG_INFO("[career] load: {} entries got their fighter's own look back (saved slot held another):{}",
                         fixed, ids);
  return fixed;
}

}  // namespace ufc3_career

// The size-raised copies (src/career_cap_gen.h).
extern "C" REX_FUNC(sub_822E4450) { capgen_sub_822E4450(ctx, base); }
extern "C" REX_FUNC(sub_822E30C0) { capgen_sub_822E30C0(ctx, base); }
extern "C" REX_FUNC(sub_822E32A0) { capgen_sub_822E32A0(ctx, base); }
extern "C" REX_FUNC(sub_822E3810) { capgen_sub_822E3810(ctx, base); }
extern "C" REX_FUNC(sub_822E3390) { capgen_sub_822E3390(ctx, base); }
extern "C" REX_FUNC(sub_822E3768) { capgen_sub_822E3768(ctx, base); }
extern "C" REX_FUNC(sub_822E4618) { capgen_sub_822E4618(ctx, base); }
extern "C" REX_FUNC(sub_822DB118) { capgen_sub_822DB118(ctx, base); }
// sub_822E3EB0 (list refresh + sidecar restore): career_roster.h
