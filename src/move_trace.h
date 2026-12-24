// ufc3 R1 (FINDINGS-eamma-moves.md "R1 results"): which motion clip a move plays, where its hit timing comes from,
// and a per-fighter clip swap. Test aid, everything off by default.
//
// Chain found in the disasm (static, see the findings):
//   merged move table entry (player+0x7248, 32 bytes: slot[8], move[8], +24 motion-request ptr, +28 wdat entry)
//   +28 = sub_82EF2AA8(*(0x8357776C) = game_x sys/wdat, move code incl. level): a hash-tree lookup, key = 6 base-36
//   chars x 16^k (+ (9 * level) << 22). wdat entry +0x10 = clip id string ("00110" = move.mpc /0/0110, "AA150" =
//   common_1 /A/A150; optional "_vv" variant), turned into a 24-bit motion key by sub_8223A598 (c0 | c1 << 6 |
//   (c2 & 15) << 12 | (c3 & 15) << 16 | (c4 & 15) << 20) and loaded by the motion library (vtable 0x821BB488):
//   sub_8223C920(lib, key, variant 0-99, side 0=A/1=B) -> slot. The library indexes every bank's folders when the bank
//   is registered (sub_8223C588), so a new folder/leaf in a motion MPC is found without code changes.
//
// Verified in game (FINDINGS-eamma-moves.md "R1 results (11-22)", runs mt-trace1/2, mt-swap1):
//   - ONE motion library object serves every fighter (all strike loads go through the same lib), so the clip load
//     itself has no fighter; the fighter is known one step earlier, where player code resolves a motion descriptor
//     {u32 value, u32 kind} (kind 1 = key, 2 = motion request index, 3 = wdat hash):
//       sub_82B994E8(player, desc) -> motion request {char name[7] = clip id + variant "0011000", +20 wdat, +28 flag}
//       sub_82B9C7E8(player, desc) -> wdat entry (global hash lookup sub_82EF2B40), clip id at +16
//   - the strike's contact check (sub_82D8A398) runs inside the PLAYED clip's YATR window [0xe7, 0x21] (overhand
//     00110 frame 22.7 of [20,25]; head kick 00651 31.6 of [31,39]; a head-kick clip swapped behind Overhand Right hit
//     at 31.9-33.8): hit timing comes from the clip, not from wdat. Clips play at 60 frames per second.
//   - variant 02A of a clip is loaded at the contact frame (kicks 00651/00755: the connected follow-through).
//
// --ufc3_move_trace=true logs [movetrace] lines:
//   setup   at the end of each fighter's moveset setup (sub_82EF1A10 called from sub_82B9F320, caller r31 = player):
//           fighter id (player+1644 / 100), player, table, and the entries whose move code starts with one of
//           ufc3_move_trace_moves (slot, move, wdat entry, its clip id). Wildcard-filled entries carry wdat 0.
//   load    every clip load through the motion library (sub_8223C920): key -> clip id, variant, side, slot, caller
//           (libowner is meaningless: the library is shared); byk/vars = the two other key lookups, first few per key
//   start   sub_82B9F008(player, ...) descriptors (the per-frame {FFFFFFFF,2} calls are skipped)
//   clip    per animation object (sub_82C02B58): when its clip pointer ([[obj+16]+68] = YANM body, tag 8 bytes
//           before) changes: owner fighter, pointer, size, crc of the in-memory chunk (pointers inside are fixed up
//           at load, so it does NOT match the disc bytes), frame ([[obj+16]+48])
//   hit     the clean-hit check sub_82D8A398: striker fighter, result, and every animation object's clip + frame
// --ufc3_move_clip_swap="<fighter id>:<clip id>:<clip id>[;...]" (e.g. "334:00110:08110"): for that fighter the two
//   resolvers above return a clone (guest heap, one per original) of the request / wdat entry whose clip id is the
//   second one; shared data and every other fighter are untouched. Fighter id 0 = global swap at the library.
//   Proof mt-swap1: Chuck (1) with "1:00110:08110" (/0/8110/00A = a copy of the head kick added to move.mpc in a
//   mod overlay) throws the head kick on LB+Y; the new folder is found without code (the library indexes folders).
//   The same rules also apply in sub_82B9CB50 (descriptor -> key, every kind) to clips requested BY KEY (kind 1), which
//   never reach the two resolvers: the stand-up guard idle is such a clip (navigation.mpc AK012 for Fedor's style,
//   AK025 for Bas's; the idle depends on the fighter's style). Proof ohfix/stance 11-22: "334:AK012:AK334" and
//   "263:AK025:AK263" (EA idles added to navigation.mpc by tools/motion/install_idle.py) while the opponent keeps AK012.
//   --ufc3_move_trace also logs "key" lines there: per fighter and caller, the descriptor kind and resolved clip.

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

REXCVAR_DEFINE_BOOL(ufc3_move_trace, false, "ufc3",
                    "Test (R1): log move table setup, motion clip loads, clip changes and strike contacts (src/move_trace.h)");
REXCVAR_DEFINE_STRING(ufc3_move_trace_moves, "A021a0,A02017,A023a7", "ufc3",
                      "Test (R1): move code prefixes whose table entries the setup lines list (comma list)");
REXCVAR_DEFINE_STRING(ufc3_move_clip_swap, "", "ufc3",
                      "Test (R1): per-fighter clip swap, '<fighter id>:<clip id>:<clip id>[;...]' (e.g. 334:00110:00034)");

REX_EXTERN(__imp__sub_82EF1A10);  // moveset setup tail: resolve '?' moves (r3 alist, r4 table); caller r31 = player
REX_EXTERN(__imp__sub_8223C920);  // motion library: load clip (lib, key, variant, side) -> slot or -1
REX_EXTERN(__imp__sub_8223CB30);  // motion library: lookup by key
REX_EXTERN(__imp__sub_8223CC48);  // motion library: variants of a key
REX_EXTERN(__imp__sub_82B9F008);  // player motion start from descriptors
REX_EXTERN(__imp__sub_82C02B58);  // per-frame animation update of one animation object
REX_EXTERN(__imp__sub_82D8A398);  // clean-hit check (strike contact)
REX_EXTERN(__imp__sub_82B994E8);  // descriptor kind 2 -> motion request (player)
REX_EXTERN(__imp__sub_82B9C7E8);  // descriptor kind 3 -> wdat entry (player)
REX_EXTERN(__imp__sub_82B9CB50);  // descriptor (any kind) -> motion key (out, player, desc, &variant, &request)

namespace ufc3_move_trace {

// The swap rules: the cvar, or (cvar empty) the pack's DAT/motion/legend_strikes.txt "swap" lines (src/legend_power.h).
inline std::string SwapSpec() {
  std::string c = REXCVAR_GET(ufc3_move_clip_swap);
  return c.empty() ? ufc3_legend_power::PackSpec("swap") : c;
}

constexpr uint32_t kMatchPtr = 0x83574A08;  // [ ] -> match; +380 + 4*i = character objects (sub_82B994E8)
constexpr uint32_t kWdatPtr = 0x8357776C;   // [[ ]] -> game_x sys/wdat
constexpr uint32_t kFidOff = 1644;          // character: id * 100 + attire
constexpr uint32_t kTableOff = 29256;       // character: merged move table
constexpr uint32_t kLibOff = 672;           // object: motion library (sub_82B45C68)
constexpr uint32_t kSetupRet = 0x82B9F40C;  // return address of sub_82B9F320's call to sub_82EF1A10

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
inline float LF(uint8_t* base, uint32_t a) {
  uint32_t v = L32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
// Guest range readable now (page table, no system call). The obj_clip map outlives the objects: after a round reset a
// freed object's +16 can hold a float (0x42xxxxxx) that passes a plain range test and faults on read (PT-FEDOR-HIT-CRASH).
inline bool Readable(uint32_t a, uint32_t n) {
  if (a < 0x30000000u || a >= 0xF0000000u || n == 0 || uint64_t(a) + n > 0xF0000000ull) return false;
  auto* mem = rex::system::kernel_memory();
  auto* heap = mem ? mem->LookupHeap(a) : nullptr;
  if (!heap || heap->QueryRangeAccess(a, a + n - 1) == rex::memory::PageAccess::kNoAccess) return false;
  // a reserved, never-committed page can still carry a read flag (thr334_ctg_84: a float as a pointer faulted)
  // QueryRegionInfo walks forward to the end of the contiguous region while
  // holding the heap lock. Both endpoints usually share one page. Use its
  // current commitment once, without caching stale pointers across resets.
  rex::memory::HeapAllocationInfo lo{};
  if (!heap->QueryRegionInfo(a, &lo) || !(lo.state & rex::memory::kMemoryAllocationCommit)) return false;
  const uint32_t page = heap->page_size();
  if (page && n <= page - (a - heap->heap_base()) % page) return true;
  rex::memory::HeapAllocationInfo hi{};
  return heap->QueryRegionInfo(a + n - 1, &hi) && (hi.state & rex::memory::kMemoryAllocationCommit);
}
inline bool Ptr(uint32_t a) { return Readable(a, 4); }  // guest heap is up at 0xAxxxxxxx
inline bool On() { return REXCVAR_GET(ufc3_move_trace); }

inline double Ms() {
  static const auto t0 = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// 5-char clip id <-> 24-bit motion key (sub_8223A598)
inline uint32_t Key(const char* s) {
  auto six = [](char c) { return uint32_t(c >= 'A' ? c - 55 : c - 48) & 63u; };
  return (six(s[0]) | six(s[1]) << 6 | (uint32_t(s[2]) & 15u) << 12 | (uint32_t(s[3]) & 15u) << 16 |
          (uint32_t(s[4]) & 15u) << 20) & 0xFFFFFFu;
}
inline std::string ClipId(uint32_t k) {
  auto ch = [](uint32_t v) { return char(v < 10 ? '0' + v : 'A' + v - 10); };
  std::string s;
  s += ch(k & 63);
  s += ch((k >> 6) & 63);
  s += char('0' + ((k >> 12) & 15));
  s += char('0' + ((k >> 16) & 15));
  s += char('0' + ((k >> 20) & 15));
  return s;
}

inline uint32_t Crc32(const uint8_t* p, size_t n) {
  static uint32_t t[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
    init = true;
  }
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; ++i) c = t[(c ^ p[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

struct Swap {
  int fid;
  uint32_t from, to;
  std::string sfrom, sto;
};

struct State {
  std::mutex mu;
  std::string swap_src;
  std::vector<Swap> swaps;
  std::map<uint32_t, int> lib_fid;          // motion library -> owner fighter id (-1 unknown)
  std::map<uint32_t, uint32_t> obj_clip;    // animation object -> current clip pointer
  std::map<uint32_t, uint32_t> clip_crc;    // clip pointer -> crc (cached while the pointer holds the same size)
  std::map<std::pair<uint32_t, uint32_t>, int> key_seen;
  int start_lines = 0, hit_lines = 0, clip_lines = 0;
};
inline State g;

inline const std::vector<Swap>& Swaps() {
  std::string src = SwapSpec();
  if (src != g.swap_src) {
    g.swap_src = src;
    g.swaps.clear();
    std::stringstream ss(src);
    std::string item;
    while (std::getline(ss, item, ';')) {
      int fid = 0;
      char a[8] = {}, b[8] = {};
      if (std::sscanf(item.c_str(), "%d:%7[^:]:%7s", &fid, a, b) == 3 && std::strlen(a) == 5 && std::strlen(b) == 5) {
        g.swaps.push_back({fid, Key(a), Key(b), a, b});
        REXLOG_INFO("[movetrace] swap rule: fighter {} clip {} (key {:06X}) -> {} (key {:06X})", fid, a, Key(a), b, Key(b));
      } else if (!item.empty()) {
        REXLOG_WARN("[movetrace] bad ufc3_move_clip_swap item '{}'", item);
      }
    }
  }
  return g.swaps;
}

inline int FidOf(uint8_t* base, uint32_t c) {
  if (!Readable(c + kFidOff, 4)) return -1;
  uint32_t v = L32(base, c + kFidOff);
  int fid = int(v / 100);
  return (fid >= 1 && fid < 2000) ? fid : -1;
}

inline std::vector<uint32_t> Characters(uint8_t* base) {
  std::vector<uint32_t> out;
  uint32_t m = L32(base, kMatchPtr);
  if (!Ptr(m)) return out;
  for (uint32_t i = 0; i < 10; ++i) {
    uint32_t c = L32(base, m + 380 + 4 * i);
    if (Ptr(c)) out.push_back(c);
  }
  return out;
}

// Owner fighter id of a motion library (cached; caller holds g.mu).
inline int LibFid(uint8_t* base, uint32_t lib) {
  auto it = g.lib_fid.find(lib);
  if (it != g.lib_fid.end() && it->second >= 0) return it->second;
  int fid = -1;
  uint32_t where = 0, owner = 0;
  for (uint32_t c : Characters(base)) {
    if (L32(base, c + kLibOff) == lib) {
      fid = FidOf(base, c), where = kLibOff, owner = c;
      break;
    }
  }
  if (fid < 0) {
    for (uint32_t c : Characters(base)) {
      for (uint32_t o = 0; o < 0x8000 && fid < 0; o += 4)
        if (L32(base, c + o) == lib) fid = FidOf(base, c), where = o, owner = c;
      if (fid >= 0) break;
    }
  }
  if (it == g.lib_fid.end() || fid >= 0) {
    g.lib_fid[lib] = fid;
    if (On())
      REXLOG_INFO("[movetrace] lib {:08X}: owner {:08X} fighter {} (field +{})", lib, owner, fid, where);
  }
  return fid;
}

inline uint32_t SwapKey(uint8_t* base, uint32_t lib, uint32_t key, int* fid_out) {
  const auto& sw = Swaps();
  int fid = LibFid(base, lib);
  if (fid_out) *fid_out = fid;
  for (const auto& s : sw)
    if (s.fid == 0 && (key & 0xFFFFFFu) == s.from) return s.to;  // one library serves every fighter: global only
  return key;
}

inline std::string ReadStr(uint8_t* base, uint32_t a, size_t n) {
  std::string s(reinterpret_cast<char*>(base + a), n);
  s.resize(strnlen(s.c_str(), n));
  return s;
}

inline void LogSetup(uint8_t* base, uint32_t player, uint32_t table) {
  int fid = FidOf(base, player);
  uint32_t n = Ptr(table) ? L32(base, table) : 0;
  REXLOG_INFO("[movetrace] setup fighter {} player {:08X} table {:08X} entries {} lib {:08X} wdat {:08X}", fid, player,
              table, n, L32(base, player + kLibOff), L32(base, L32(base, kWdatPtr)));
  std::vector<std::string> pre;
  {
    const std::string list = REXCVAR_GET(ufc3_move_trace_moves);
    std::stringstream ss(list);
    std::string p;
    while (std::getline(ss, p, ',')) if (!p.empty()) pre.push_back(p);
  }
  if (n > 20000) return;
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t e = table + 4 + 32 * i;
    std::string slot = ReadStr(base, e, 8), move = ReadStr(base, e + 8, 8);
    bool want = false;
    for (auto& p : pre) want |= move.compare(0, p.size(), p) == 0;
    if (!want) continue;
    uint32_t w = L32(base, e + 28);
    std::string clip = Ptr(w) ? ReadStr(base, w + 16, 8) : "-";
    REXLOG_INFO("[movetrace] setup   fighter {} #{} slot {} move {} req {:08X} wdat {:08X} hash {:08X} clip {}", fid, i,
                slot, move, L32(base, e + 24), w, Ptr(w) ? L32(base, w) : 0, clip);
  }
}

}  // namespace ufc3_move_trace

extern "C" REX_FUNC(sub_82EF1A10) {
  namespace mt = ufc3_move_trace;
  const uint32_t lr = uint32_t(ctx.lr), player = ctx.r31.u32, table = ctx.r4.u32;
  __imp__sub_82EF1A10(ctx, base);
  if (mt::On() && lr == mt::kSetupRet && mt::Ptr(player) && mt::L32(base, player + mt::kTableOff) == table) {
    std::lock_guard<std::mutex> lk(mt::g.mu);
    mt::LogSetup(base, player, table);
  }
}

extern "C" REX_FUNC(sub_8223C920) {
  namespace mt = ufc3_move_trace;
  const bool on = mt::On();
  if (!on && ufc3_move_trace::SwapSpec().empty()) {
    __imp__sub_8223C920(ctx, base);
    return;
  }
  const uint32_t lr = uint32_t(ctx.lr), lib = ctx.r3.u32, key = ctx.r4.u32, var = ctx.r5.u32, side = ctx.r6.u32;
  int fid = -1;
  uint32_t nk;
  {
    std::lock_guard<std::mutex> lk(mt::g.mu);
    nk = mt::SwapKey(base, lib, key, &fid);
  }
  if (nk != key) ctx.r4.u64 = nk;
  __imp__sub_8223C920(ctx, base);
  if (on)
    REXLOG_INFO("[movetrace] load t={:.1f} lib {:08X} libowner {} key {:06X} clip {}{} var {:02d}{} slot {} lr {:08X}",
                mt::Ms(), lib, fid, key & 0xFFFFFF, mt::ClipId(key),
                nk != key ? std::string(" SWAPPED->") + mt::ClipId(nk) : std::string(), var,
                char('A' + (side & 1)), int32_t(ctx.r3.u32), lr);
}

extern "C" REX_FUNC(sub_8223CB30) {
  namespace mt = ufc3_move_trace;
  if (!mt::On() && ufc3_move_trace::SwapSpec().empty()) {
    __imp__sub_8223CB30(ctx, base);
    return;
  }
  const uint32_t lr = uint32_t(ctx.lr), lib = ctx.r3.u32, key = ctx.r4.u32;
  int fid = -1, seen = 0;
  uint32_t nk;
  {
    std::lock_guard<std::mutex> lk(mt::g.mu);
    nk = mt::SwapKey(base, lib, key, &fid);
    seen = mt::g.key_seen[{lib, key | 0x40000000u}]++;
  }
  if (nk != key) ctx.r4.u64 = nk;
  __imp__sub_8223CB30(ctx, base);
  if (mt::On() && seen < 3)
    REXLOG_INFO("[movetrace] byk  t={:.1f} lib {:08X} libowner {} key {:06X} clip {}{} -> {:08X} lr {:08X}", mt::Ms(), lib,
                fid, key & 0xFFFFFF, mt::ClipId(key), nk != key ? std::string(" SWAPPED->") + mt::ClipId(nk) : "",
                ctx.r3.u32, lr);
}

extern "C" REX_FUNC(sub_8223CC48) {
  namespace mt = ufc3_move_trace;
  if (!mt::On() && ufc3_move_trace::SwapSpec().empty()) {
    __imp__sub_8223CC48(ctx, base);
    return;
  }
  const uint32_t lr = uint32_t(ctx.lr), lib = ctx.r3.u32, key = ctx.r4.u32, r5 = ctx.r5.u32;
  int fid = -1, seen = 0;
  uint32_t nk;
  {
    std::lock_guard<std::mutex> lk(mt::g.mu);
    nk = mt::SwapKey(base, lib, key, &fid);
    seen = mt::g.key_seen[{lib, key | 0x80000000u}]++;
  }
  if (nk != key) ctx.r4.u64 = nk;
  __imp__sub_8223CC48(ctx, base);
  if (mt::On() && seen < 3)
    REXLOG_INFO("[movetrace] vars t={:.1f} lib {:08X} libowner {} key {:06X} clip {}{} r5 {:08X} -> {:08X} lr {:08X}",
                mt::Ms(), lib, fid, key & 0xFFFFFF, mt::ClipId(key),
                nk != key ? std::string(" SWAPPED->") + mt::ClipId(nk) : "", r5, ctx.r3.u32, lr);
}

extern "C" REX_FUNC(sub_82B9F008) {
  namespace mt = ufc3_move_trace;
  const uint32_t lr = uint32_t(ctx.lr), p = ctx.r3.u32, r4 = ctx.r4.u32, d5 = ctx.r5.u32, r6 = ctx.r6.u32,
                 r7 = ctx.r7.u32;
  __imp__sub_82B9F008(ctx, base);
  if (!mt::On()) return;
  // {FFFFFFFF,2} (no request) every frame from 82CCCD94/82CCCE28 (mt-trace1): skip those
  if (mt::Ptr(d5) && mt::L32(base, d5) == 0xFFFFFFFFu && mt::L32(base, d5 + 4) == 2) return;
  {
    std::lock_guard<std::mutex> lk(mt::g.mu);
    if (mt::g.start_lines++ > 1500) return;
  }
  auto desc = [&](uint32_t d) {
    if (!mt::Ptr(d)) return std::string("-");
    char b[64];
    std::snprintf(b, sizeof b, "{%08X,%u}", mt::L32(base, d), mt::L32(base, d + 4));
    return std::string(b);
  };
  REXLOG_INFO("[movetrace] start t={:.1f} fighter {} player {:08X} r4 {} d5 {:08X}{} r6 {:08X}{} r7 {:08X} -> {} lr {:08X}",
              mt::Ms(), mt::FidOf(base, p), p, int32_t(r4), d5, desc(d5), r6, desc(r6), r7, int32_t(ctx.r3.u32), lr);
}

// Per-fighter swap at the two descriptor resolvers every player-side motion path calls (sub_82B9CD70, sub_82B9F008, ...):
//   sub_82B994E8(player, desc kind 2) -> motion request {char name[7] = clip id + variant, ..., +20 wdat, +28 flag}
//   sub_82B9C7E8(player, desc kind 3) -> wdat entry via the global hash (sub_82EF2B40); clip id at +16
// For the swap's fighter the result is replaced by a clone (guest heap, cached per original) carrying the new clip id;
// the original (shared) data and every other fighter stay as they are.
namespace ufc3_move_trace {
inline std::map<std::pair<int, uint32_t>, uint32_t> g_clones;
// Called under g.mu. Do not walk guest pages for a clip that cannot
// possibly be substituted. Swaps() still refreshes changed pack settings.
inline bool HasRulesFor(int fid) {
  if (fid > 0)
    for (const auto& s : Swaps())
      if (s.fid == fid) return true;
  return false;
}
inline const Swap* RuleFor(int fid, const std::string& cid) {
  for (const auto& s : Swaps())
    if (s.fid > 0 && s.fid == fid && cid.compare(0, 5, s.sfrom) == 0) return &s;
  return nullptr;
}
inline uint32_t Clone(uint8_t* base, int fid, uint32_t src, uint32_t size, uint32_t name_off, const Swap& s,
                      uint32_t wdat_ptr_off, const char* what) {
  auto it = g_clones.find({fid, src});
  if (it != g_clones.end()) return it->second;
  uint32_t n = REX_KERNEL_MEMORY()->SystemHeapAlloc(size);
  if (!n) return src;
  std::memcpy(base + n, base + src, size);
  std::memcpy(base + n + name_off, s.sto.data(), 5);
  if (wdat_ptr_off) {  // the request's wdat entry gets its own clone as well
    uint32_t w = L32(base, src + wdat_ptr_off);
    if (Ptr(w)) {
      uint32_t wc = Clone(base, fid, w, 0xA0, 16, s, 0, "wdat");
      uint32_t be = _byteswap_ulong(wc);
      std::memcpy(base + n + wdat_ptr_off, &be, 4);
    }
  }
  g_clones[{fid, src}] = n;
  REXLOG_INFO("[movetrace] swap fighter {}: {} {:08X} ('{}') -> clone {:08X} ('{}')", fid, what, src,
              ReadStr(base, src + name_off, 8), n, ReadStr(base, n + name_off, 8));
  return n;
}
}  // namespace ufc3_move_trace

extern "C" REX_FUNC(sub_82B994E8) {
  namespace mt = ufc3_move_trace;
  const uint32_t p = ctx.r3.u32;
  __imp__sub_82B994E8(ctx, base);
  const uint32_t r = ctx.r3.u32;
  // the resolver runs every frame: log a fighter's request only when it changes
  static std::map<int, std::string> last_req;
  if ((REXCVAR_GET(ufc3_ai_act_sweep) > 0 || REXCVAR_GET(ufc3_ai_act_trace)) && mt::Ptr(r)) {
    const int f = mt::FidOf(base, p);  // src/ai_act_rules.h: which clip a CPU act turned into
    const std::string c = mt::ReadStr(base, r, 7);
    if (f > 0 && !c.empty() && c[0] == '0' && (f == REXCVAR_GET(ufc3_ai_act_sweep) || REXCVAR_GET(ufc3_ai_act_trace))) {
      std::lock_guard<std::mutex> lk(mt::g.mu);
      std::string& l = last_req[f];
      if (l != c) REXLOG_INFO("[aiact] request fighter {} clip {}", f, c);
      l = c;
    }
  }
  if (!r || mt::SwapSpec().empty()) return;
  std::lock_guard<std::mutex> lk(mt::g.mu);
  const int fid = mt::FidOf(base, p);
  if (!mt::HasRulesFor(fid) || !mt::Ptr(r)) return;
  static std::map<int, double> last_swap;
  if (const mt::Swap* s = mt::RuleFor(fid, mt::ReadStr(base, r, 7))) {
    ctx.r3.u64 = mt::Clone(base, fid, r, 64, 0, *s, 20, "request");
    // one line per use of the swapped clip (shot trigger for look tests): the resolver runs every frame, so at most
    // one line per fighter per second
    const double now = mt::Ms();
    if (mt::On() && now - last_swap[fid] > 1000.0) {
      REXLOG_INFO("[movetrace] swapuse fighter {} clip {}", fid, s->sto);
      last_swap[fid] = now;
    }
  }
}

extern "C" REX_FUNC(sub_82B9C7E8) {
  namespace mt = ufc3_move_trace;
  const uint32_t p = ctx.r3.u32;
  __imp__sub_82B9C7E8(ctx, base);
  const uint32_t r = ctx.r3.u32;
  if (!r || mt::SwapSpec().empty()) return;
  std::lock_guard<std::mutex> lk(mt::g.mu);
  const int fid = mt::FidOf(base, p);
  if (!mt::HasRulesFor(fid) || !mt::Ptr(r)) return;
  if (const mt::Swap* s = mt::RuleFor(fid, mt::ReadStr(base, r + 16, 8))) ctx.r3.u64 = mt::Clone(base, fid, r, 0xA0, 16, *s, 0, "wdat");
}

// sub_82B9CB50(out, player, desc, &variant, &request): the player's descriptor -> 24-bit motion key resolver that almost
// every player motion path calls (75 call sites). kind 2 / 3 go through the two resolvers above (swapped there); kind 1
// carries the key itself (desc.value, variant in its high bits) and never reaches them, so the same rules are applied
// here to the returned key: low 24 bits replaced, high bits (variant) kept. This makes a swap rule reach clips that are
// requested by key, e.g. the standing guard idle (stance swap, ohfix/stance 11-22).
namespace ufc3_move_trace {
inline bool IsCharacter(uint8_t* base, uint32_t p) {
  if (!Ptr(p)) return false;
  for (uint32_t c : Characters(base))
    if (c == p) return true;
  return false;
}
}  // namespace ufc3_move_trace

extern "C" REX_FUNC(sub_82B9CB50) {
  namespace mt = ufc3_move_trace;
  const uint32_t out = ctx.r3.u32, p = ctx.r4.u32, d = ctx.r5.u32, lr = uint32_t(ctx.lr);
  __imp__sub_82B9CB50(ctx, base);
  const bool on = mt::On();
  if (!on && mt::SwapSpec().empty()) return;
  if (!mt::Ptr(d)) return;
  const uint32_t kind = mt::L32(base, d + 4);
  // Kinds 2 and 3 already went through their individual resolvers above.
  if ((!on && kind != 1) || !mt::Ptr(out)) return;
  std::lock_guard<std::mutex> lk(mt::g.mu);
  if (!mt::IsCharacter(base, p)) return;
  const int fid = mt::FidOf(base, p);
  uint32_t key = mt::L32(base, out);
  if (kind == 1 && key != 0xFFFFFFFFu) {
    const std::string cid = mt::ClipId(key & 0xFFFFFFu);
    if (const mt::Swap* s = mt::RuleFor(fid, cid)) {
      const uint32_t nk = (key & 0xFF000000u) | s->to;
      const uint32_t be = _byteswap_ulong(nk);
      std::memcpy(base + out, &be, 4);
      static std::map<int, double> last_use;
      const double now = mt::Ms();
      if (on && now - last_use[fid] > 1000.0) {
        REXLOG_INFO("[movetrace] keyswap fighter {} clip {} -> {} (key {:08X} -> {:08X}) lr {:08X}", fid, cid, s->sto, key,
                    nk, lr);
        last_use[fid] = now;
      }
      key = nk;
    }
  }
  if (!on) return;
  // trace: one line per (player, caller) whenever the resolved key changes
  static std::map<std::pair<uint32_t, uint32_t>, uint32_t> last;
  static int lines = 0;
  auto& l = last[{p, lr}];
  if (l == key || lines > 6000) return;
  l = key;
  ++lines;
  REXLOG_INFO("[movetrace] key t={:.1f} fighter {} kind {} value {:08X} -> key {:08X} clip {} lr {:08X}", mt::Ms(), fid, kind,
              mt::L32(base, d), key, key == 0xFFFFFFFFu ? std::string("-") : mt::ClipId(key & 0xFFFFFFu), lr);
}

extern "C" REX_FUNC(sub_82C02B58) {
  namespace mt = ufc3_move_trace;
  const uint32_t obj = ctx.r3.u32;
  __imp__sub_82C02B58(ctx, base);
  if (!mt::On() || !mt::Ptr(obj)) return;
  const uint32_t st = mt::L32(base, obj + 16);
  if (!mt::Readable(st, 80)) return;
  const uint32_t clip = mt::L32(base, st + 68);
  std::lock_guard<std::mutex> lk(mt::g.mu);
  auto& last = mt::g.obj_clip[obj];
  if (clip == last) return;
  last = clip;
  if (mt::g.clip_lines++ > 6000 || !mt::Readable(clip - 8, 8)) return;
  const uint32_t owner = mt::L32(base, obj);
  int fid = -1;
  for (uint32_t c : mt::Characters(base))
    if (c == owner) fid = mt::FidOf(base, c);
  // [st+68] points at the YANM body (the 'YANM' tag and size are the 8 bytes before it; mt-swap1)
  uint32_t magic = mt::L32(base, clip - 8), size = mt::L32(base, clip - 4), crc = 0;
  if (magic == 0x59414E4Du && size > 0 && size < 0x40000 && mt::Readable(clip - 8, size + 8)) {
    crc = mt::Crc32(base + clip - 8, size + 8);
    mt::g.clip_crc[clip] = crc;
  }
  REXLOG_INFO("[movetrace] clip t={:.1f} obj {:08X} owner {:08X} fighter {} ptr {:08X} magic {:08X} size {} crc {:08X} "
              "frame {:.2f} +76 {:08X}",
              mt::Ms(), obj, owner, fid, clip, magic, size, crc, mt::LF(base, st + 48), mt::L32(base, st + 76));
}

extern "C" REX_FUNC(sub_82D8A398) {
  namespace mt = ufc3_move_trace;
  const uint32_t lr = uint32_t(ctx.lr), f = ctx.r3.u32, r4 = ctx.r4.u32, r5 = ctx.r5.u32, r6 = ctx.r6.u32,
                 r7 = ctx.r7.u32, r8 = ctx.r8.u32, r9 = ctx.r9.u32;
  const double f1 = ctx.f1.f64;
  if (!mt::On()) {
    __imp__sub_82D8A398(ctx, base);
    return;
  }
  std::string frames;
  {
    std::lock_guard<std::mutex> lk(mt::g.mu);
    if (mt::g.hit_lines++ < 1500) {
      for (auto& [obj, clip] : mt::g.obj_clip) {
        if (!mt::Readable(obj, 20)) continue;
        const uint32_t st = mt::L32(base, obj + 16);
        if (!mt::Readable(st, 72) || mt::L32(base, st + 68) != clip || !mt::Ptr(clip)) continue;
        auto it = mt::g.clip_crc.find(clip);
        char b[96];
        std::snprintf(b, sizeof b, " [%08X f%d crc %08X fr %.2f]", obj, mt::FidOf(base, mt::L32(base, obj)),
                      it == mt::g.clip_crc.end() ? 0u : it->second, mt::LF(base, st + 48));
        frames += b;
      }
    }
  }
  __imp__sub_82D8A398(ctx, base);
  if (mt::g.hit_lines <= 1500)
    REXLOG_INFO("[movetrace] hit t={:.1f} striker {:08X} fighter {} r4 {:08X} r5 {:08X} r6 {:08X} r7 {:08X} r8 {:08X} "
                "r9 {:08X} f1 {:.3f} -> {} lr {:08X}{}",
                mt::Ms(), f, mt::FidOf(base, f), r4, r5, r6, r7, r8, r9, f1, int32_t(ctx.r3.u32), lr, frames);
}
