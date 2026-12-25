// ufc3 - promotion gloves (WEC, venue 69): the UFC glove's picture is swapped in memory while that arena is active.
//
// chara/fighter_cmn.pac is loaded once at boot and stays resident, so every UFC-rules fighter wears the same `glove`
// texture. <mods>/DAT/chara/v<id>/gloves.swap holds it twice (stock, venue), level by level, as the console keeps it:
// linear rows of DXT5 blocks, 16-bit byte swap; the game creates the full size and one half size (no smaller ones).
// The levels are found once by their stock bytes (page-aligned in physical memory) and checked before every write:
// anything unexpected is left alone. Stock bytes go back when another arena is set. PRIDE gloves, the hand tape and
// arenas without the file are untouched. File: tools of the venues mod (make_gloves.py).
//   'GLOV', u32 version 2, u32 levels; per level: u32 size, stock bytes, venue bytes.
#pragma once
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "belt_marks.h"
#include "venues.h"

REXCVAR_DEFINE_BOOL(ufc3_venue_gloves, true, "ufc3", "Fighters wear the promotion's own gloves at arenas that have them (WEC)");
REXCVAR_DEFINE_STRING(ufc3_venue_gloves_file, "", "ufc3", "Dev: read this gloves.swap for venue 69 instead of the mod pack's");

namespace ufc3_gloves {
struct Level {
  std::vector<uint8_t> stock, venue;
  size_t key = 0;              // first block that differs from the one before it
  std::vector<uint32_t> at;    // physical addresses
};
struct State {
  std::string dir;             // venue the levels were read for
  std::vector<Level> levels;
  bool on = false;
  int tries = 0;               // failed searches for this venue: give up after two
};
inline State g;

inline bool Same(const uint8_t* p, const std::vector<uint8_t>& want) {
  return !std::memcmp(p, want.data(), want.size());
}

inline void Load(const std::string& dir) {
  g.levels.clear();
  g.dir = dir;
  g.tries = 0;
  std::filesystem::path p = std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "chara" / dir / "gloves.swap";
  if (dir == "v69" && !REXCVAR_GET(ufc3_venue_gloves_file).empty()) p = REXCVAR_GET(ufc3_venue_gloves_file);
  std::ifstream f(pt6::input(p), std::ios::binary);
  if (!f) return;
  const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  uint32_t head[2] = {};
  if (d.size() < 12 || std::memcmp(d.data(), "GLOV", 4)) return;
  std::memcpy(head, &d[4], 8);
  size_t pos = 12;
  std::vector<Level> levels;
  for (uint32_t i = 0; head[0] == 2 && i < head[1] && head[1] <= 12; ++i) {
    uint32_t n = 0;
    if (pos + 4 > d.size()) return;
    std::memcpy(&n, &d[pos], 4);
    pos += 4;
    if (n < 4096 || n % 4096 || n > 4u << 20 || pos + 2ull * n > d.size()) return;
    Level l;
    auto take = [&](std::vector<uint8_t>& v, size_t size) { v.assign(d.begin() + pos, d.begin() + pos + size); pos += size; };
    take(l.stock, n);
    take(l.venue, n);
    for (size_t b = 16; b < l.stock.size(); b += 16)
      if (std::memcmp(&l.stock[b], &l.stock[b - 16], 16)) { l.key = b; break; }
    if (!l.key) return;
    levels.push_back(std::move(l));
  }
  if (pos == d.size()) g.levels = std::move(levels);
  REXLOG_INFO("[gloves] {}: {} level(s) from {}", dir, g.levels.size(), p.string());
}

// One pass over committed physical memory for every level's stock bytes.
inline bool Find() {
  uint8_t* host = ufc3_belt_marks::Phys(0);
  if (!host) return false;
  for (Level& l : g.levels) l.at.clear();
  uint32_t start = 0, end = 0;
  auto scan = [&] {
    for (uint32_t a = (start + 0xFFF) & ~0xFFFu; a < end; a += 0x1000)
      for (Level& l : g.levels)
        if (uint64_t(a) + l.stock.size() <= end && !std::memcmp(host + a + l.key, &l.stock[l.key], 16) &&
            Same(host + a, l.stock))
          l.at.push_back(a);
  };
  for (uint32_t p = 0; p < ufc3_belt_marks::kPhysBytes;) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(host + p, &mi, sizeof mi)) break;
    const uint32_t e = uint32_t(std::min<uint64_t>(ufc3_belt_marks::kPhysBytes,
        uint64_t(reinterpret_cast<uint8_t*>(mi.BaseAddress) - host) + mi.RegionSize));
    if (e <= p) break;
    if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
      if (end != p) { scan(); start = p; }
      end = e;
    }
    p = e;
  }
  scan();
  bool all = true;
  for (size_t i = 0; i < g.levels.size(); ++i) {
    const Level& l = g.levels[i];
    all = all && !l.at.empty();
    REXLOG_INFO("[gloves] level {}: {} found, first {:08X}", i, l.at.size(), l.at.empty() ? 0 : l.at[0]);
  }
  return all;
}

inline void Apply(bool on) {
  if (on == g.on || g.levels.empty()) return;
  if (on) {
    bool known = true;
    for (const Level& l : g.levels) {
      known = known && !l.at.empty();
      for (uint32_t a : l.at) known = known && Same(ufc3_belt_marks::Phys(a), l.stock);
    }
    // All levels or none: a half-changed glove would change its look with distance.
    if (!known && (g.tries >= 2 || !Find())) { ++g.tries; return; }
  }
  int n = 0;
  for (const Level& l : g.levels) {
    const auto& have = on ? l.stock : l.venue;
    const auto& want = on ? l.venue : l.stock;
    for (uint32_t a : l.at) {
      uint8_t* p = ufc3_belt_marks::Phys(a);
      if (!Same(p, have)) continue;
      std::memcpy(p, want.data(), want.size());
#if defined(UFC3_NATIVE_HOOKS)
      bd::gpu::SvrMirrorsInvalidateRange(a, uint32_t(l.stock.size()));
#endif
      ++n;
    }
  }
  g.on = on;
  REXLOG_INFO("[gloves] {} {}: {} write(s)", g.dir, on ? "on" : "off (stock gloves)", n);
}

// Every stage change (venues.h SyncTransitionTextures).
inline void Sync(uint8_t* base) {
  const std::string dir = REXCVAR_GET(ufc3_venue_gloves) ? ufc3_venues::VenueMediaDir(base) : std::string();
  if (dir != g.dir) {
    Apply(false);
    if (!dir.empty()) Load(dir);
  }
  if (!dir.empty()) Apply(true);
}
inline const bool installed = (ufc3_venues::g_sync_gloves = &Sync, true);
}  // namespace ufc3_gloves
