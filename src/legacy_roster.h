// ufc3 - mod fighters for existing saves, and a fighter table past 600.
//
// The fighter table (static_x.mpc sys/plpm, 276-byte records) is copied into
// the system data when a save is created and saved with it (SYSTEM.DAT keeps
// it at sys+0x204C8 with room for 600 records; both loaders, sub_82ED15F0 and
// sub_82ED2088, cap the copy at 600). After that the game only reads the
// save's copy, through [[0x83576FC8]] (u32 count, u32 0, u64 version, then the
// records) and three accessors: by ID (sub_82EDA778, linear search), by index
// (sub_82EDA7D8) and count (sub_82EDA818). Nothing else indexes it.
//
// With ufc3_roster_cap > 0 (default 1024) we point [0x83576FC8] at our own
// guest buffer of that many records: the save's records, followed by every
// record of the overlaid static_x.mpc (<mods_root>/DAT/static_x.mpc) that the
// save lacks. Fighters a mod adds (IDs not in the disc's static_x.mpc) always
// take the mod's current record unless the game has edited them. The save's
// own table is left as the game wrote it, so the save stays readable by a
// build without this hook. Before every save request (sub_82EE9128) the
// records that came from the save are copied back (edits persist), and edited
// extra records (flag 0x40 in word 0, the bit sub_82EDB9E0 merges on) go to
// <user_data_root>/legacy_roster_extra.bin, which is read back when the
// buffer is rebuilt. The buffer is rebuilt whenever the source table's
// address, count, version or end records change (save load, roster update).
//
// ufc3_roster_cap = 0 keeps the old behaviour: append mod records into the
// save's table in place, up to 600.

#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <toml++/toml.hpp>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "ufc3_paths.h"

REXCVAR_DEFINE_BOOL(ufc3_merge_mod_fighters, true, "ufc3",
                    "Add fighters from a modded static_x.mpc to the fighter table");

REXCVAR_DEFINE_UINT32(ufc3_roster_cap, 1024, "ufc3",
                      "Fighter table size in records; 0 = the game's own 600-record table");

REXCVAR_DEFINE_BOOL(ufc3_trace_roster, false, "ufc3",
                    "Log fighter-table queries (selectable checks, index walks) with callers");

REX_EXTERN(__imp__sub_8234C280);  // roster builder (walks every record)
REX_EXTERN(__imp__sub_82B99628);  // fight scene setup (loads the slots' move tables)
REX_EXTERN(__imp__sub_82EF1B48);  // move table loader (wazatbl<ID>.bin for a fight slot)
REX_EXTERN(__imp__sub_8234AA58);  // IsSelectable(id, decoded record)
REX_EXTERN(__imp__sub_82EDA7D8);  // fighter ID by table index
REX_EXTERN(__imp__sub_82EDA778);  // record by fighter ID
REX_EXTERN(__imp__sub_82EDA818);  // fighter count
REX_EXTERN(__imp__sub_82EE9128);  // save wrapper: request(kind, params)
REX_EXTERN(__imp__sub_82D9A8D8);  // fpara row by fighter id (fighter_edits ai_from)
REX_EXTERN(__imp__sub_82D9AA40);  // ftactics row by fighter id (fighter_edits ai_from)

namespace ufc3_legacy_roster {

constexpr uint32_t kFighterDbPtr = 0x83576FC8;  // -> {table*}
constexpr uint32_t kRecordSize = 276;
constexpr uint32_t kTableHeader = 16;
constexpr uint32_t kMaxRecords = 600;           // the game's own table
constexpr uint32_t kEditedFlag = 0x40;          // record word 0: set on every record, NOT an edit marker
constexpr bool kSidecarEnabled = false;         // keep edited extra records in the sidecar (no reliable edit marker found)
constexpr char kSidecarName[] = "legacy_roster_extra.bin";
constexpr char kSidecarMagic[4] = {'L', 'R', 'X', '1'};

inline uint32_t BE32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

inline uint32_t Load32(uint8_t* base, uint32_t addr) { return BE32(base + addr); }

inline uint64_t Load64(uint8_t* base, uint32_t addr) {
  return (uint64_t(Load32(base, addr)) << 32) | Load32(base, addr + 4);
}

inline void Store32(uint8_t* base, uint32_t addr, uint32_t v) {
  uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
  std::memcpy(base + addr, b, 4);
}

inline uint32_t RecId(const uint8_t* rec) { return BE32(rec) >> 16; }

// plpm leaf of an MPC file (node table of 40-byte {tag, name[32], value}).
inline std::vector<uint8_t> ReadPlpm(const std::filesystem::path& mpc) {
  std::ifstream f(mpc, std::ios::binary);
  if (!f) return {};
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (d.size() < 16) return {};
  uint32_t table_size = BE32(&d[0]), start = BE32(&d[8]), data_start = BE32(&d[12]);
  if (start + table_size > d.size()) return {};
  std::vector<uint8_t> out;
  auto node = [&](uint32_t i, uint32_t& tag, std::string& name, uint32_t& value) {
    const uint8_t* e = &d[start + i * 40];
    tag = BE32(e);
    name.assign(reinterpret_cast<const char*>(e + 4), strnlen(reinterpret_cast<const char*>(e + 4), 32));
    value = BE32(e + 36);
  };
  const char* want[] = {"root", "sys", "plpm"};
  uint32_t first = 0, count = 1;
  for (int depth = 0; depth < 3; ++depth) {
    bool found = false;
    for (uint32_t k = 0; k < count; ++k) {
      uint32_t tag, value;
      std::string name;
      node(first + k, tag, name, value);
      if (name != want[depth]) continue;
      found = true;
      if (depth == 2) {
        if (tag >> 24 != 0xFF) return {};
        uint32_t off = data_start + value, size = (tag & 0xFFFFFF) * 32;
        if (off + size > d.size()) return {};
        out.assign(d.begin() + off, d.begin() + off + size);
      } else {
        first = value;
        count = tag & 0xFFFF;
      }
      break;
    }
    if (!found) return {};
  }
  return out;
}

// Records of a plpm blob (count at 0, records from kTableHeader).
inline std::vector<const uint8_t*> Records(const std::vector<uint8_t>& plpm) {
  std::vector<const uint8_t*> out;
  if (plpm.size() < kTableHeader) return out;
  uint32_t n = BE32(&plpm[0]);
  if (kTableHeader + uint64_t(n) * kRecordSize > plpm.size()) return out;
  for (uint32_t i = 0; i < n; ++i) out.push_back(&plpm[kTableHeader + i * kRecordSize]);
  return out;
}

// Mod plpm, read once. Empty when there is no modded static_x.mpc.
inline const std::vector<uint8_t>& ModPlpm() {
  static std::vector<uint8_t> plpm;
  static bool loaded = false;
  if (loaded) return plpm;
  loaded = true;
  std::string enabled = rex::cvar::GetFlagByName("mods_enabled");
  std::string mods = rex::cvar::GetFlagByName("mods_root");
  if (enabled == "false" || mods.empty()) {
    REXLOG_INFO("[roster] no mods (mods_enabled={}, mods_root='{}'); nothing to merge", enabled, mods);
    return plpm;
  }
  auto path = rex::to_path(mods) / "DAT" / "static_x.mpc";
  plpm = ReadPlpm(path);
  if (Records(plpm).empty()) {
    REXLOG_INFO("[roster] no usable plpm in {}; nothing to merge", path.string());
    plpm.clear();
  } else {
    REXLOG_INFO("[roster] mod plpm: {} records from {}", BE32(&plpm[0]), path.string());
  }
  return plpm;
}

// The disc's (unmodded) static_x.mpc plpm, kept for its records.
inline const std::vector<uint8_t>& DiscPlpm() {
  static std::vector<uint8_t> plpm;
  static bool loaded = false;
  if (loaded) return plpm;
  loaded = true;
  auto path = ufc3_paths::GameDataRoot() / "DAT" / "static_x.mpc";
  plpm = ReadPlpm(path);
  if (Records(plpm).empty()) {
    REXLOG_ERROR("[roster] disc fighter table not found at {}; roster merge off", path.string());
  }
  return plpm;
}

// IDs on the disc, to tell mod-added fighters apart.
inline const std::unordered_set<uint32_t>& DiscIds() {
  static std::unordered_set<uint32_t> ids;
  static bool loaded = false;
  if (loaded) return ids;
  loaded = true;
  for (auto* r : Records(DiscPlpm())) ids.insert(RecId(r));
  REXLOG_INFO("[roster] disc fighter table: {} records", ids.size());
  return ids;
}

// Rating bytes: the 22 attributes and the overall (FINDINGS-ratings.md).
constexpr uint32_t kRatingsOff = 0x30, kRatingsLen = 0x16, kOverallOff = 0x109;
// Height: u16, cm in the top 10 bits (FINDINGS-height-scale.md).
constexpr uint32_t kHeightOff = 0x4C;
// Height as feet*100 + inches in the top 10 bits of the u32 here (Cain 601 = 6'1");
// the tale of the tape and walkout card show this one (sub_829A3520).
constexpr uint32_t kHeightFtInOff = 0x48;

// A disc fighter keeps the save's record, so a mod rating override never reached
// him (Liddell stayed 85 while mod-added Classic Tito showed 90). Copy the mod's
// ratings (and height) onto the save's record, but only where the mod changed them
// from the disc, so everything else in the save's record stays. Returns true if it did.
// <mods>/DAT/chara/rating_resets.txt: disc IDs whose old override must leave the save (build_roster_mod.py).
inline const std::unordered_set<uint32_t>& ResetIds() {
  static const std::unordered_set<uint32_t> ids = [] {
    std::unordered_set<uint32_t> out;
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    if (mods.empty()) return out;
    std::ifstream f(pt6::input(rex::to_path(mods) / "DAT" / "chara" / "rating_resets.txt"));
    uint32_t id;
    while (f >> id) out.insert(id);
    return out;
  }();
  return ids;
}

inline bool ApplyModRatings(uint8_t* rec, uint32_t id) {
  static std::unordered_map<uint32_t, const uint8_t*> mod, disc;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    for (auto* r : Records(ModPlpm())) mod[RecId(r)] = r;
    for (auto* r : Records(DiscPlpm())) disc[RecId(r)] = r;
  }
  auto m = mod.find(id);
  auto d = disc.find(id);
  if (m == mod.end() || d == disc.end()) return false;
  const uint8_t* mr = m->second;
  const uint8_t* dr = d->second;
  bool height = false;
  if (std::memcmp(mr + kHeightOff, dr + kHeightOff, 2) != 0 && std::memcmp(rec + kHeightOff, mr + kHeightOff, 2) != 0) {
    std::memcpy(rec + kHeightOff, mr + kHeightOff, 2);
    height = true;
  }
  // The tale of the tape shows the feet/inches field (top 10 bits), not the cm.
  auto ft_in = [](const uint8_t* r) { return r[kHeightFtInOff] << 2 | r[kHeightFtInOff + 1] >> 6; };
  if (ft_in(mr) != ft_in(dr) && ft_in(rec) != ft_in(mr)) {
    rec[kHeightFtInOff] = mr[kHeightFtInOff];
    rec[kHeightFtInOff + 1] = uint8_t((rec[kHeightFtInOff + 1] & 0x3F) | (mr[kHeightFtInOff + 1] & 0xC0));
    height = true;
  }
  if (std::memcmp(mr + kRatingsOff, dr + kRatingsOff, kRatingsLen) == 0 && mr[kOverallOff] == dr[kOverallOff]) {
    // No override for him any more: an earlier pack's override that SyncForSave wrote into the save would
    // otherwise stay for good (Chuck 1/332/1122 kept the old boost after it moved to Classic Chuck, 2026-11-07).
    // Only fighters the pack lists in DAT/chara/rating_resets.txt: DLC fighters (1300+) get their real ratings
    // from the DLC into the save, so a blanket reset put them back to the disc's placeholders.
    if (ResetIds().count(id) &&
        (std::memcmp(rec + kRatingsOff, dr + kRatingsOff, kRatingsLen) != 0 || rec[kOverallOff] != dr[kOverallOff])) {
      std::memcpy(rec + kRatingsOff, dr + kRatingsOff, kRatingsLen);
      rec[kOverallOff] = dr[kOverallOff];
      REXLOG_INFO("[roster] {}: ratings back to the disc's (an old override was in the save)", id);
      return true;
    }
    return height;
  }
  if (std::memcmp(rec + kRatingsOff, mr + kRatingsOff, kRatingsLen) == 0 && rec[kOverallOff] == mr[kOverallOff]) {
    return height;
  }
  std::memcpy(rec + kRatingsOff, mr + kRatingsOff, kRatingsLen);
  rec[kOverallOff] = mr[kOverallOff];
  return true;
}

inline std::filesystem::path SidecarPath() {
  return ufc3_paths::UserDataRoot() / kSidecarName;
}

// Edited extra records saved by an earlier session, by ID.
inline std::unordered_map<uint32_t, std::vector<uint8_t>> ReadSidecar() {
  std::unordered_map<uint32_t, std::vector<uint8_t>> out;
  std::ifstream f(SidecarPath(), std::ios::binary);
  if (!f) return out;
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (d.size() < 8 || std::memcmp(d.data(), kSidecarMagic, 4) != 0) return out;
  uint32_t n = BE32(&d[4]);
  if (8 + uint64_t(n) * kRecordSize > d.size()) return out;
  for (uint32_t i = 0; i < n; ++i) {
    const uint8_t* r = &d[8 + i * kRecordSize];
    out[RecId(r)] = std::vector<uint8_t>(r, r + kRecordSize);
  }
  return out;
}

// Legacy mode (cap 0): append mod records into the game's table, up to 600.
inline void MergeInPlace(uint8_t* base, const char* from) {
  static uint32_t merged_table = 0, merged_count = 0, merged_last = 0;
  uint32_t db = Load32(base, kFighterDbPtr);
  uint32_t table = db ? Load32(base, db) : 0;
  if (!table) return;
  uint32_t count = Load32(base, table);
  if (count == 0 || count > kMaxRecords) return;
  uint32_t last = Load32(base, table + kTableHeader + (count - 1) * kRecordSize);
  if (table == merged_table && count == merged_count && last == merged_last) return;
  std::unordered_set<uint32_t> have;
  uint32_t rated = 0;
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* rec = base + table + kTableHeader + i * kRecordSize;
    uint32_t id = Load32(base, table + kTableHeader + i * kRecordSize) >> 16;
    have.insert(id);
    if (DiscIds().count(id) && ApplyModRatings(rec, id)) ++rated;
  }
  if (rated) REXLOG_INFO("[roster] {}: mod ratings applied to {} disc fighters", from, rated);
  uint32_t before = count;
  for (auto* rec : Records(ModPlpm())) {
    if (have.count(RecId(rec))) continue;
    if (count >= kMaxRecords) {
      REXLOG_WARN("[roster] fighter table full ({}), skipping mod fighter {}", kMaxRecords, RecId(rec));
      continue;
    }
    std::memcpy(base + table + kTableHeader + count * kRecordSize, rec, kRecordSize);
    ++count;
  }
  if (count != before) Store32(base, table, count);
  REXLOG_INFO("[roster] {}: table {:08X}, {} -> {} records (in place)", from, table, before, count);
  merged_table = table;
  merged_count = count;
  merged_last = Load32(base, table + kTableHeader + (count - 1) * kRecordSize);
}

struct Relocated {
  std::mutex lock;
  uint32_t buffer = 0, cap = 0;     // our table (guest address) and its size in records
  uint32_t src = 0, src_count = 0;  // the game's table we built it from
  uint64_t src_version = 0;
  uint32_t src_first = 0, src_last = 0;
  uint32_t rebuilds = 0;  // bumped each time the table is rebuilt from the save (fighter_edits reapply)
  // Save records of mod fighters the current mod no longer has, hidden under a
  // spare ID in our table; SyncForSave puts the originals back.
  std::vector<std::pair<uint32_t, std::vector<uint8_t>>> orphans;
};

// Spare IDs for orphans: the disc plpm has no fighter in 930-989 (it does use
// 990-993 and 999, so these must stay below 990), sub_82C35938 does not
// special-case them (it handles 700-929, 990-991, ...), the roster builder only
// lists 1-498, and the unlock bitfield still covers them.
constexpr uint32_t kOrphanIdTop = 989, kOrphanIdBottom = 930;

inline Relocated& State() {
  static Relocated s;
  return s;
}

inline bool SourceUnchanged(uint8_t* base, const Relocated& st) {
  uint32_t n = Load32(base, st.src);
  return n == st.src_count && Load64(base, st.src + 8) == st.src_version && n > 0 &&
         Load32(base, st.src + kTableHeader) == st.src_first &&
         Load32(base, st.src + kTableHeader + (n - 1) * kRecordSize) == st.src_last;
}

inline void RememberSource(uint8_t* base, Relocated& st, uint32_t src) {
  uint32_t n = Load32(base, src);
  st.src = src;
  st.src_count = n;
  st.src_version = Load64(base, src + 8);
  st.src_first = Load32(base, src + kTableHeader);
  st.src_last = Load32(base, src + kTableHeader + (n - 1) * kRecordSize);
}

// Called on every fighter-table access; the common path is a few loads.
inline void MergeModFightersCore(uint8_t* base, const char* from) {
  if (!REXCVAR_GET(ufc3_merge_mod_fighters)) return;
  // Without the disc list a mod fighter can't be told from a disc one, and
  // without a mod plpm there is nothing to add: leave the game's own table.
  if (DiscIds().empty() || Records(ModPlpm()).empty()) return;
  if (REXCVAR_GET(ufc3_roster_cap) == 0) {
    MergeInPlace(base, from);
    return;
  }
  uint32_t db = Load32(base, kFighterDbPtr);
  if (!db) return;
  auto& st = State();
  uint32_t cur = Load32(base, db);
  if (st.buffer && cur == st.buffer && st.src && SourceUnchanged(base, st)) return;

  std::lock_guard<std::mutex> guard(st.lock);
  cur = Load32(base, db);
  uint32_t src = (st.buffer && cur == st.buffer) ? st.src : cur;
  if (!src) return;
  uint32_t n = Load32(base, src);
  if (n == 0 || n > kMaxRecords) return;  // not loaded yet, or not a table
  if (!st.buffer) {
    uint32_t cap = std::max<uint32_t>(REXCVAR_GET(ufc3_roster_cap), kMaxRecords);
    st.buffer = REX_KERNEL_MEMORY()->SystemHeapAlloc(kTableHeader + cap * kRecordSize);
    if (!st.buffer) {
      REXLOG_ERROR("[roster] could not allocate a {}-record fighter table; using the game's 600", cap);
      REXCVAR_SET(ufc3_roster_cap, 0u);
      return;
    }
    st.cap = cap;
    REXLOG_INFO("[roster] fighter table cap {} (the game's own: {}), buffer {:08X}", cap, kMaxRecords,
                st.buffer);
  }
  const auto& disc = DiscIds();
  std::unordered_map<uint32_t, const uint8_t*> mod;
  for (auto* r : Records(ModPlpm())) mod[RecId(r)] = r;
  auto sidecar = kSidecarEnabled ? ReadSidecar() : decltype(ReadSidecar()){};  // older builds' files held stale copies

  // Header and the save's records first, in their order (SyncForSave relies on it).
  std::memcpy(base + st.buffer, base + src, kTableHeader);
  std::unordered_set<uint32_t> have;
  uint32_t count = 0, refreshed = 0, rated = 0;
  st.orphans.clear();
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t at = st.buffer + kTableHeader + count * kRecordSize;
    std::memcpy(base + at, base + src + kTableHeader + i * kRecordSize, kRecordSize);
    uint32_t id = Load32(base, at) >> 16;
    auto m = mod.find(id);
    // Flag 0x40 is set on every record the game has (disc ones included), so
    // it cannot mean "edited": gating on it left every stale copy of a mod
    // fighter in the save (e.g. Werdum with an older build's name flag) unrefreshed.
    if (!disc.count(id) && m != mod.end()) {
      std::memcpy(base + at, m->second, kRecordSize);  // mod fighter an older build merged in
      ++refreshed;
    } else if (!disc.count(id) && kOrphanIdTop - st.orphans.size() >= kOrphanIdBottom) {
      // A mod fighter an older build merged in that this mod dropped: his model
      // is gone, so selecting him would crash. Hide him; the save keeps him.
      st.orphans.emplace_back(i, std::vector<uint8_t>(base + at, base + at + kRecordSize));
      uint32_t hidden = kOrphanIdTop - uint32_t(st.orphans.size() - 1);
      Store32(base, at, (hidden << 16) | (Load32(base, at) & 0xFFFF));
      REXLOG_INFO("[roster] save fighter {} is not in the mod: hidden as {}", id, hidden);
    } else if (disc.count(id) && ApplyModRatings(base + at, id)) {
      ++rated;
    }
    have.insert(id);
    ++count;
  }
  uint32_t added = 0, from_sidecar = 0, dropped = 0;
  for (auto* r : Records(ModPlpm())) {
    uint32_t id = RecId(r);
    if (have.count(id)) continue;
    if (count >= st.cap) {
      ++dropped;
      continue;
    }
    const uint8_t* use = r;
    auto it = sidecar.find(id);
    if (it != sidecar.end()) {
      use = it->second.data();
      ++from_sidecar;
    }
    std::memcpy(base + st.buffer + kTableHeader + count * kRecordSize, use, kRecordSize);
    have.insert(id);
    ++count;
    ++added;
  }
  Store32(base, st.buffer, count);
  Store32(base, db, st.buffer);
  RememberSource(base, st, src);
  ++st.rebuilds;
  REXLOG_INFO("[roster] {}: fighter table {:08X} -> {:08X}: {} from the save ({} mod records "
              "refreshed) + {} from the mod ({} edited ones from {}) = {} of {}",
              from, src, st.buffer, n, refreshed, added, from_sidecar, kSidecarName, count, st.cap);
  if (rated) REXLOG_INFO("[roster] {}: mod ratings applied to {} disc fighters", from, rated);
  if (dropped) {
    REXLOG_WARN("[roster] {} mod fighters did not fit (ufc3_roster_cap {})", dropped, st.cap);
  }
}

// ---- Player fighter edits: <user data>/fighter_edits/<id>.toml, written by the launcher's FIGHTERS tab ----
//   ratings = [22 ints]   (+0x30.., the order of FINDINGS-ratings.md)      overall = N (optional)
//   ai_from = N           (optional: the CPU uses fighter N's fpara + ftactics rows; see the AI row hooks below)
// A file needs ratings, ai_from or both. Ratings are applied in memory to the relocated fighter table only
// (cap mode) and taken back out before every save (SyncForSave), so the save never holds an edit and deleting
// the file is a reset. A changed file is picked up within ~1.5 s, i.e. at the next fight/menu table access.
// Bad files are skipped with a log line.
struct FighterEdit {
  uint8_t ratings[kRatingsLen];
  bool has_ratings = false;
  int overall = -1;
  int ai_from = -1;
};
struct EditState {
  // The package loader replaces DLC rows after the initial roster merge.
  struct DlcRow { uint32_t index, id; uint8_t overall; };
  std::vector<DlcRow> dlc;
  std::unordered_map<uint32_t, FighterEdit> edits;
  std::unordered_map<uint32_t, std::vector<uint8_t>> stock;  // id -> stock ratings + overall of what we changed
  std::string stamp = "?";
  uint32_t rebuilds = 0;
  std::chrono::steady_clock::time_point checked{};
  bool applied = false;
};
inline EditState& Edits() {
  static EditState s;
  return s;
}

inline std::string EditsStamp(const std::filesystem::path& dir) {
  std::error_code ec;
  std::string out;
  if (!std::filesystem::is_directory(dir, ec)) return out;
  for (auto& e : std::filesystem::directory_iterator(dir, ec)) {
    if (e.path().extension() != ".toml") continue;
    std::error_code e2;
    out += e.path().filename().string() + ":" + std::to_string(e.file_size(e2)) + ":" +
           std::to_string(e.last_write_time(e2).time_since_epoch().count()) + ";";
  }
  return out;
}

inline void LoadEdits(const std::filesystem::path& dir, EditState& es) {
  es.edits.clear();
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) return;
  for (auto& e : std::filesystem::directory_iterator(dir, ec)) {
    if (e.path().extension() != ".toml") continue;
    const std::string fname = e.path().filename().string();
    uint32_t id = 0;
    try {
      const std::string stem = e.path().stem().string();
      size_t used = 0;
      id = uint32_t(std::stoul(stem, &used));
      if (used != stem.size()) continue;  // "42-backup.toml" is not fighter 42
    } catch (...) {
      continue;
    }
    try {
      auto tbl = toml::parse_file(e.path().u8string());
      FighterEdit fe;
      if (tbl.contains("ai_from")) {
        auto a = tbl["ai_from"].value<int64_t>();
        if (!a || *a < 1 || *a > 0x7FFF) {
          REXLOG_WARN("[fighter_edits] {}: 'ai_from' must be a fighter id; skipped", fname);
          continue;
        }
        fe.ai_from = int(*a);
      }
      auto* arr = tbl["ratings"].as_array();
      if (arr || fe.ai_from < 0) {
        if (!arr || arr->size() != kRatingsLen) {
          REXLOG_WARN("[fighter_edits] {}: 'ratings' must list {} numbers; skipped", fname, kRatingsLen);
          continue;
        }
        bool ok = true;
        for (size_t i = 0; i < kRatingsLen; ++i) {
          auto v = (*arr)[i].value<int64_t>();
          if (!v || *v < 0 || *v > 100) ok = false;
          else fe.ratings[i] = uint8_t(*v);
        }
        if (!ok) {
          REXLOG_WARN("[fighter_edits] {}: ratings must be whole numbers 0-100; skipped", fname);
          continue;
        }
        fe.has_ratings = true;
      }
      if (auto o = tbl["overall"].value<int64_t>(); o && *o >= 0 && *o <= 100) fe.overall = int(*o);
      es.edits[id] = fe;
    } catch (const std::exception& ex) {
      REXLOG_WARN("[fighter_edits] {}: {}; skipped", fname, ex.what());
    }
  }
}

// Called under the roster lock. Only watch edited DLC slots. A late package
// supplies the true unedited ratings, which must survive both saves and reset.
inline void RefreshDlcEdits(uint8_t* base, uint32_t table, EditState& es) {
  if (es.dlc.empty()) return;
  const uint32_t count = Load32(base, table);
  if (count > kMaxRecords * 8) return;
  for (auto& row : es.dlc) {
    if (row.index >= count) continue;
    const uint32_t at = table + kTableHeader + row.index * kRecordSize;
    if ((Load32(base, at) >> 16) != row.id) continue;
    auto* rec = base + at;
    const auto& fe = es.edits.at(row.id);
    if (rec[kOverallOff] == row.overall &&
        !std::memcmp(rec + kRatingsOff, fe.ratings, kRatingsLen)) continue;
    auto& stock = es.stock.at(row.id);
    std::memcpy(stock.data(), rec + kRatingsOff, kRatingsLen);
    stock[kRatingsLen] = rec[kOverallOff];
    if (fe.overall < 0) {
      int delta = 0;
      for (uint32_t i = 0; i < kRatingsLen; ++i) delta += int(fe.ratings[i]) - stock[i];
      row.overall = uint8_t(std::clamp(int(stock[kRatingsLen]) +
          int(std::lround(1.135 * delta / kRatingsLen)), 0, 100));
    }
    std::memcpy(rec + kRatingsOff, fe.ratings, kRatingsLen);
    rec[kOverallOff] = row.overall;
    REXLOG_INFO("[fighter_edits] DLC {} refreshed after package load, overall {} -> {}", row.id, stock[kRatingsLen], row.overall);
  }
}

// Put the stock ratings back into the table records we edited.
inline void RestoreEdits(uint8_t* base, uint32_t table, EditState& es) {
  uint32_t count = Load32(base, table);
  if (count > kMaxRecords * 8) return;
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* rec = base + table + kTableHeader + i * kRecordSize;
    auto it = es.stock.find(Load32(base, table + kTableHeader + i * kRecordSize) >> 16);
    if (it == es.stock.end()) continue;
    std::memcpy(rec + kRatingsOff, it->second.data(), kRatingsLen);
    rec[kOverallOff] = it->second[kRatingsLen];
  }
}

inline void ApplyEditsToTable(uint8_t* base, uint32_t table, EditState& es) {
  es.dlc.clear();
  uint32_t count = Load32(base, table), hit = 0;
  if (count > kMaxRecords * 8) return;
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* rec = base + table + kTableHeader + i * kRecordSize;
    uint32_t id = Load32(base, table + kTableHeader + i * kRecordSize) >> 16;
    auto it = es.edits.find(id);
    if (it == es.edits.end() || !it->second.has_ratings) continue;
    const FighterEdit& fe = it->second;
    if (!es.stock.count(id)) {
      std::vector<uint8_t> keep(rec + kRatingsOff, rec + kRatingsOff + kRatingsLen);
      keep.push_back(rec[kOverallOff]);
      es.stock[id] = keep;
    }
    const auto& st = es.stock[id];
    int overall = fe.overall;
    if (overall < 0) {  // FINDINGS-ratings.md: overall ~ 1.135 * mean - 0.87; keep the stock offset
      int a = 0, b = 0;
      for (uint32_t k = 0; k < kRatingsLen; ++k) a += fe.ratings[k], b += st[k];
      overall = int(st[kRatingsLen]) + int(std::lround(1.135 * double(a - b) / kRatingsLen));
    }
    std::memcpy(rec + kRatingsOff, fe.ratings, kRatingsLen);
    rec[kOverallOff] = uint8_t(std::clamp(overall, 0, 100));
    if (id >= 1300 && id <= 1314) es.dlc.push_back({i, id, rec[kOverallOff]});
    REXLOG_INFO("[fighter_edits] fighter {}: overall {} -> {}, first ratings {} {} {} (stock {} {} {})", id, st[kRatingsLen],
                rec[kOverallOff], rec[kRatingsOff], rec[kRatingsOff + 1], rec[kRatingsOff + 2], st[0], st[1], st[2]);
    ++hit;
  }
  if (hit) REXLOG_INFO("[fighter_edits] {} fighter records edited ({} files)", hit, es.edits.size());
}

// Re-read the edits folder (at most every 1.5 s) and apply it to the relocated table.
inline void ApplyFighterEdits(uint8_t* base) {
  if (REXCVAR_GET(ufc3_roster_cap) == 0) return;
  auto& st = State();
  auto& es = Edits();
  std::lock_guard<std::mutex> guard(st.lock);  // SyncForSave holds it too: no save between the restore and the reapply
  auto now = std::chrono::steady_clock::now();
  bool rebuilt = es.rebuilds != st.rebuilds;
  if (!es.dlc.empty() && st.buffer && st.src) RefreshDlcEdits(base, st.buffer, es);
  if (es.applied && !rebuilt && now - es.checked < std::chrono::milliseconds(1500)) return;
  es.checked = now;
  uint32_t db = Load32(base, kFighterDbPtr);
  if (!db || !st.buffer || Load32(base, db) != st.buffer) return;
  auto dir = ufc3_paths::UserDataRoot() / "fighter_edits";
  std::string stamp = EditsStamp(dir);
  if (es.applied && !rebuilt && stamp == es.stamp) return;
  // The remembered stock is by id, so it is right for a rebuilt table too (SyncForSave may have reapplied edits to it).
  RestoreEdits(base, st.buffer, es);
  es.stock.clear();
  es.rebuilds = st.rebuilds;
  if (stamp != es.stamp || !es.applied) LoadEdits(dir, es);
  es.stamp = stamp;
  es.applied = true;
  ApplyEditsToTable(base, st.buffer, es);
}

inline void MergeModFighters(uint8_t* base, const char* from) {
  MergeModFightersCore(base, from);
  ApplyFighterEdits(base);
}

// Before a save: copy the save's records back into its own table, and keep
// edited extra records in the sidecar.
inline void SyncForSave(uint8_t* base) {
  auto& st = State();
  if (!st.buffer || !st.src) return;
  std::lock_guard<std::mutex> guard(st.lock);
  uint32_t db = Load32(base, kFighterDbPtr);
  if (!db || Load32(base, db) != st.buffer) return;
  uint32_t n = st.src_count;
  RefreshDlcEdits(base, st.buffer, Edits());
  RestoreEdits(base, st.buffer, Edits());  // the save never holds a player edit
  std::memcpy(base + st.src + 8, base + st.buffer + 8, 8);  // version
  std::memcpy(base + st.src + kTableHeader, base + st.buffer + kTableHeader, size_t(n) * kRecordSize);
  for (auto& [i, rec] : st.orphans) {
    if (i < n) std::memcpy(base + st.src + kTableHeader + i * kRecordSize, rec.data(), kRecordSize);
  }
  RememberSource(base, st, st.src);
  uint32_t count = Load32(base, st.buffer);
  std::vector<uint8_t> out(kSidecarMagic, kSidecarMagic + 4);
  out.resize(8);
  uint32_t edited = 0;
  for (uint32_t i = n; i < count; ++i) {
    uint32_t at = st.buffer + kTableHeader + i * kRecordSize;
    // Nothing is "edited" yet: the flag below is on every record, and mod
    // fighters always come back from the mod (see MergeModFighters).
    if (!kSidecarEnabled) continue;
    out.insert(out.end(), base + at, base + at + kRecordSize);
    ++edited;
  }
  out[4] = uint8_t(edited >> 24);
  out[5] = uint8_t(edited >> 16);
  out[6] = uint8_t(edited >> 8);
  out[7] = uint8_t(edited);
  std::error_code ec;
  auto path = SidecarPath();
  if (edited == 0) {
    std::filesystem::remove(path, ec);
  } else {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(out.data()), out.size());
  }
  REXLOG_INFO("[roster] save: {} records synced to the save's table, {} edited extra records to {}", n,
              edited, path.string());
  ApplyEditsToTable(base, st.buffer, Edits());  // back in for the running game (stock bytes are still remembered)
}

inline bool Trace(uint32_t& n) { return REXCVAR_GET(ufc3_trace_roster) && ++n <= 3000; }

// The ai_from of fighter id's edit file, or -1. The files are (re)loaded by ApplyFighterEdits on table access.
inline int AiFrom(uint32_t id) {
  auto& es = Edits();
  std::lock_guard<std::mutex> guard(State().lock);
  auto it = es.edits.find(id);
  return it == es.edits.end() ? -1 : it->second.ai_from;
}

// Call a by-id AI row lookup (r3 = table or brain, r4 = id, r5 = slot; returns the row or 0) with the ai_from
// id swapped in. A donor without a row falls back to the fighter's own lookup.
inline void AiRowLookup(PPCContext& ctx, uint8_t* base, void (*imp)(PPCContext&, uint8_t*), const char* what) {
  const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, r5 = ctx.r5.u64;
  const uint32_t id = ctx.r4.u32;
  const int from = int32_t(id) > 0 ? AiFrom(id) : -1;
  if (from < 0) {
    imp(ctx, base);
    return;
  }
  ctx.r4.u64 = uint32_t(from);
  imp(ctx, base);
  const bool got = ctx.r3.u32 != 0;
  if (!got) {
    ctx.r3.u64 = r3, ctx.r4.u64 = r4, ctx.r5.u64 = r5;
    imp(ctx, base);
  }
  // The ftactics lookup also runs every frame in the fight (plan re-pick): one line per fighter, donor and table.
  static std::mutex log_lock;
  static std::unordered_set<uint64_t> logged;
  const uint64_t key = (uint64_t(id) << 32) | (uint64_t(uint32_t(from)) << 2) | (got ? 2 : 0) | (what[1] == 'p' ? 1 : 0);
  bool first;
  {
    std::lock_guard<std::mutex> g(log_lock);
    first = logged.size() < 4096 && logged.insert(key).second;
  }
  if (first) {
    if (got) REXLOG_INFO("[fighter_edits] AI: fighter {} uses fighter {}'s {} row", id, from, what);
    else REXLOG_WARN("[fighter_edits] AI: fighter {}: ai_from {} has no {} row; own row kept", id, from, what);
  }
}

}  // namespace ufc3_legacy_roster

// fpara row by fighter id (r3 = table, r4 = id; 192-byte rows). Callers: sub_82BAF7A0 / sub_82BAF690 (fight load:
// the brain's personality copy) and the call that returns to 0x82BAD2B0. FINDINGS-cpu-style-audit.md.
extern "C" REX_FUNC(sub_82D9A8D8) {
  ufc3_legacy_roster::AiRowLookup(ctx, base, __imp__sub_82D9A8D8, "fpara");
}

// ftactics row by fighter id (r4 = id, r5 = slot 0-9; 136-byte rows). sub_82BC1C78 copies its 132 plan dials into
// the brain at fight load; sub_82BAE9D8 then picks the tactics column from them.
extern "C" REX_FUNC(sub_82D9AA40) {
  ufc3_legacy_roster::AiRowLookup(ctx, base, __imp__sub_82D9AA40, "ftactics");
}

extern "C" REX_FUNC(sub_8234C280) {
  ufc3_legacy_roster::MergeModFighters(base, "roster builder");
  __imp__sub_8234C280(ctx, base);
}

extern "C" REX_FUNC(sub_82EDA818) {
  ufc3_legacy_roster::MergeModFighters(base, "count");
  __imp__sub_82EDA818(ctx, base);
}

// Also the --ufc3_trace_imports save-request log (import_trace.h).
extern "C" REX_FUNC(sub_82EE9128) {
  ufc3_attire::CaptionsForSave(base, false);  // the save gets the record's own trunks colours (attire_pick.h)
  ufc3_legacy_roster::SyncForSave(base);
  ufc3_attire::CaptionsForSave(base, true);
  uint32_t r4 = ctx.r4.u32, r5 = ctx.r5.u32, lr = static_cast<uint32_t>(ctx.lr);
  __imp__sub_82EE9128(ctx, base);
  if (REXCVAR_GET(ufc3_trace_imports)) {
    REXLOG_INFO("[save] request 82EE9128(r4={:08X}, r5={:08X}) lr={:08X} -> {:08X}", r4, r5, lr,
                ctx.r3.u32);
  }
}

// Every by-ID record read goes through here, so merging here covers rosters,
// match setup and fight loading.
extern "C" REX_FUNC(sub_82EDA778) {
  ufc3_legacy_roster::MergeModFighters(base, "record lookup");
  static uint32_t n = 0;
  uint32_t id = ctx.r4.u32, lr = uint32_t(ctx.lr);
  __imp__sub_82EDA778(ctx, base);
  if (ufc3_legacy_roster::Trace(n)) {
    REXLOG_INFO("[roster] lookup id {} -> {:08X} (lr {:08X})", id, ctx.r3.u32, lr);
  }
}

// Fighter stat getter (field index in r4), from a UI field-descriptor builder.
// Not the tale of the tape's height: that is plpm +0x48 (sub_829A3520), see
// kHeightFtInOff. Kept as a trace of which fields a screen asks for.
// It is also the cutscene take chooser: the list builder sub_822C5A20 calls it (return 0x822C5B24) with a scene
// template's index rule (template +2) and stores the result as the take index. g_scene_rule_hook (venues.h, ring
// scenes) may change the rule before the call and sees the result after it.
namespace ufc3_legacy_roster {
inline void (*g_scene_rule_hook)(uint8_t* base, PPCContext& ctx, bool after) = nullptr;
}
extern "C" REX_FUNC(sub_822C5050) {
  static uint32_t n = 0;
  if (ufc3_legacy_roster::g_scene_rule_hook) ufc3_legacy_roster::g_scene_rule_hook(base, ctx, false);
  const uint64_t r30 = ctx.r30.u64, r31 = ctx.r31.u64, lr0 = ctx.lr;
  uint32_t obj = ctx.r3.u32, field = ctx.r4.u32 & 0xFFFF, lr = uint32_t(ctx.lr);
  __imp__sub_822C5050(ctx, base);
  if (ufc3_legacy_roster::g_scene_rule_hook) {   // callee-saved r30/r31 are restored by the callee; lr is not
    const uint64_t ret = ctx.lr;
    ctx.lr = lr0;
    ctx.r30.u64 = r30;
    ctx.r31.u64 = r31;
    ufc3_legacy_roster::g_scene_rule_hook(base, ctx, true);
    ctx.lr = ret;
  }
  if (ufc3_legacy_roster::Trace(n)) {
    REXLOG_INFO("[roster] stat {} of {:08X} = {} (lr {:08X})", field, obj, ctx.r3.s32, lr);
  }
}

extern "C" REX_FUNC(sub_8234AA58) {
  static uint32_t n = 0;
  uint32_t id = ctx.r3.u32, lr = uint32_t(ctx.lr);
  __imp__sub_8234AA58(ctx, base);
  if (ufc3_legacy_roster::Trace(n)) {
    REXLOG_INFO("[roster] selectable({}) = {} (lr {:08X})", id, ctx.r3.u32, lr);
  }
}

extern "C" REX_FUNC(sub_82EDA7D8) {
  static uint32_t n = 0;
  uint32_t idx = ctx.r4.u32, lr = uint32_t(ctx.lr);
  __imp__sub_82EDA7D8(ctx, base);
  if (ufc3_legacy_roster::Trace(n)) {
    REXLOG_INFO("[roster] index {} -> id {} (lr {:08X})", idx, ctx.r3.u32, lr);
  }
}

// Fight setup asks for each slot's move table here: wazatbl<r6>.bin, or the
// default when r6 < 0 or the file isn't in the table pack.
extern "C" REX_FUNC(sub_82EF1B48) {
  static uint32_t n = 0;
  uint32_t slot = ctx.r5.u32, id = ctx.r6.u32, lr = uint32_t(ctx.lr);
  __imp__sub_82EF1B48(ctx, base);
  if (ufc3_legacy_roster::Trace(n)) {
    REXLOG_INFO("[roster] move table slot {} id {} (lr {:08X})", slot, int32_t(id), lr);
  }
}

// Debug: the fight scene object's words around the move-table ids (+3560..+3760).
extern "C" REX_FUNC(sub_82B99628) {
  static uint32_t n = 0;
  uint32_t self = ctx.r3.u32;
  if (ufc3_legacy_roster::Trace(n)) {
    std::string line;
    for (uint32_t o = 3560; o < 3760; o += 4) {
      uint32_t v = __builtin_bswap32(*reinterpret_cast<uint32_t*>(base + self + o));
      char b[32];
      std::snprintf(b, sizeof b, " %u=%X", o, v);
      line += b;
    }
    REXLOG_INFO("[roster] fight scene {:08X}:{}", self, line);
  }
  __imp__sub_82B99628(ctx, base);
}
