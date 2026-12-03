// ufc3 - per-attire shoes (Ken Shamrock 271: wrestling shoes in his third attire only, owner 11-29).
//
// The engine swaps only textures between attires (attire_pick.h), never meshes. A fighter listed in
// <mods>/DAT/chara/attire_counts.txt as
//     <id> shoes <attire> [<group>]          e.g. "271 shoes 3"   (attire 1-based: 1 main, 2 alt, 3 the first extra)
// carries a shoe mesh in its body model, in its own plain group (default "obj_00", the group stock PRIDE
// Coleman 303 keeps his shoes in; the engine names no "obj_" group itself). That group is shown only while the
// fighter's REAL attire (attire_pick.h: loader code + g_slot) is <attire>, and kept hidden in every other attire.
// The bare feet stay in the body meshes (the shoe covers them), so nothing else changes. Old exes read the line
// as a bad count and skip it (the shoe then shows in every attire).
//
// How (static disassembly 11-29; notes in UFC-tests/ken-shamrock/attire_271_flag/STATE.md):
//   - sub_82B65288 (fighter init; select preview, walkout, fight, replays...) stores the fighter's loader at
//     +0x68C and calls sub_82C32350(fighter, loader), which builds the body model INTO the fighter object
//     (model base class: +0x130 model data, group flag arrays at +0x278..; the gear/hair/shorts models
//     are separate objects at +0x694..+0x6A4). Our hook on sub_82C32350 looks up the group by name
//     (sub_82764068), decides shown/hidden from the loader's real attire and hides it (sub_82763888, slots 0+1).
//   - The group setters re-show groups later (sub_82764380 "all groups", the mask / mesh setters, the slot
//     restore sub_827646A8). bare_knuckle.h's filter on sub_82763888 and its re-hide after sub_82763920 /
//     sub_82763A48 call Hidden() / Rehide() here too; sub_827646A8 is hooked below.
// Unlisted fighters, CAF and stock mode (no mod pack marker) are untouched.

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/filesystem.h>
#include <rex/system/kernel_state.h>

#include "attire_pick.h"
#include "mod_pack.h"
#include "skip_trace.h"  // ufc3_skip_trace::g_calls / kAddr (sub_82C32350 was a counted function)

REXCVAR_DEFINE_BOOL(ufc3_shoes_trace, false, "ufc3", "Log per-attire shoe decisions and re-hides ([shoes] lines; debug)");

REX_EXTERN(__imp__sub_82763888);
REX_EXTERN(__imp__sub_82764068);

namespace ufc3_shoes {

inline uint32_t Load32(uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return _byteswap_ulong(v);
}

constexpr uint32_t kLoader = 0x68C;  // fighter -> its loader (set by sub_82B65288 before sub_82C32350)
constexpr uint32_t kModelData = 0x130;

struct Rule {
  uint32_t attire = 0;   // 0-based real attire that shows the shoes
  std::string group;     // group name in the body model
};
inline const std::unordered_map<uint32_t, Rule>& Rules() {
  static const std::unordered_map<uint32_t, Rule> table = [] {
    std::unordered_map<uint32_t, Rule> m;
    if (!ufc3_pack::Active()) return m;
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    if (mods.empty()) return m;
    std::ifstream f(rex::to_path(mods) / "DAT" / "chara" / "attire_counts.txt");
    std::string line;
    while (std::getline(f, line)) {
      std::istringstream in(line);
      uint32_t id, attire;
      std::string word, group;
      if (!(in >> id >> word) || word != "shoes" || !(in >> attire) || attire < 1 || attire > 9) continue;
      if (!(in >> group) || group.empty() || group.size() > 15) group = "obj_00";
      m[id] = Rule{attire - 1, group};
    }
    if (!m.empty()) REXLOG_INFO("[shoes] {} fighters with per-attire shoes", m.size());
    return m;
  }();
  return table;
}

// One entry per body model we decided on (a handful live at once: two previews, two fighters, walkout copies).
struct Entry {
  uint32_t obj = 0, vtable = 0, loader = 0, model = 0;
  int32_t group = -1;
  bool hide = false;
};
constexpr int kEntries = 16;
inline std::mutex g_mutex;
inline Entry g_entry[kEntries] = {};
inline std::atomic<int> g_live{0};  // entries with hide set (fast way out for every other model)

inline bool Same(uint8_t* base, const Entry& e) {
  return e.obj && Load32(base, e.obj) == e.vtable && Load32(base, e.obj + kLoader) == e.loader &&
         Load32(base, e.obj + kModelData) == e.model;
}

inline void Put(const Entry& n) {
  std::lock_guard<std::mutex> lock(g_mutex);
  int slot = -1;
  for (int i = 0; i < kEntries; ++i) {
    if (g_entry[i].obj == n.obj) { slot = i; break; }
    if (slot < 0 && !g_entry[i].obj) slot = i;
  }
  if (slot < 0) {  // full: drop the first (oldest) and shift
    for (int i = 0; i < kEntries - 1; ++i) g_entry[i] = g_entry[i + 1];
    slot = kEntries - 1;
  }
  g_entry[slot] = n;
  int live = 0;
  for (const auto& e : g_entry) live += e.obj && e.hide ? 1 : 0;
  g_live.store(live, std::memory_order_relaxed);
}

// Does the per-attire shoe rule keep group `h` of model `obj` hidden?
inline bool Hidden(uint8_t* base, uint32_t obj, int32_t h) {
  if (h < 0 || g_live.load(std::memory_order_relaxed) == 0) return false;
  std::lock_guard<std::mutex> lock(g_mutex);
  for (const auto& e : g_entry)
    if (e.obj == obj && e.hide && e.group == h) return Same(base, e);
  return false;
}

inline void Trace(const char* who, uint32_t obj, int32_t h, uint32_t slot) {
  static std::atomic<int> n{0};
  int k = ++n;
  if (REXCVAR_GET(ufc3_shoes_trace) && (k <= 64 || k % 500 == 0))
    REXLOG_INFO("[shoes] kept hidden #{} by {} obj {:08X} group {} slot {}", k, who, obj, h, static_cast<int32_t>(slot));
}

// After a setter that writes the flag arrays itself: hide the shoe group of `obj` again in `slot`.
inline void Rehide(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t slot, const char* who) {
  if (g_live.load(std::memory_order_relaxed) == 0) return;
  int32_t h = -1;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const auto& e : g_entry)
      if (e.obj == obj && e.hide && Same(base, e)) h = e.group;
  }
  if (h < 0) return;
  PPCContext c = ctx;  // own registers; the callee's frame goes below the caller's r1
  c.r3.u64 = obj;
  c.r4.s64 = h;
  c.r5.u64 = 0;
  c.r6.s64 = static_cast<int32_t>(slot);
  __imp__sub_82763888(c, base);
  Trace(who, obj, h, slot);
}

// Guest copy of a group name (sub_82764068 takes a C string).
inline uint32_t GuestName(const std::string& s) {
  static std::mutex m;
  static std::unordered_map<std::string, uint32_t> names;
  std::lock_guard<std::mutex> lock(m);
  auto it = names.find(s);
  if (it != names.end()) return it->second;
  uint32_t p = REX_KERNEL_MEMORY()->SystemHeapAlloc(32);
  if (!p) return 0;
  uint8_t* mem = REX_KERNEL_MEMORY()->virtual_membase();
  std::memset(mem + p, 0, 32);
  std::memcpy(mem + p, s.data(), s.size());
  names[s] = p;
  return p;
}

// sub_82C32350 just built the body model of `fighter` from `loader`.
inline void OnBodyBuilt(PPCContext& ctx, uint8_t* base, uint32_t fighter, uint32_t loader) {
  if (Rules().empty() || !loader) return;
  uint32_t id = Load32(base, loader + 28);
  auto it = Rules().find(id);
  if (it == Rules().end()) return;
  uint32_t code = Load32(base, loader + 24);
  uint32_t real = ufc3_attire::LoadedReal(base, loader);
  uint32_t name = GuestName(it->second.group);
  if (!name) return;
  PPCContext c = ctx;
  c.r3.u64 = fighter;
  c.r4.u64 = name;
  __imp__sub_82764068(c, base);
  int32_t h = c.r3.s32;
  Entry e{fighter, Load32(base, fighter), loader, Load32(base, fighter + kModelData), h, h >= 0 && real != it->second.attire};
  Put(e);
  if (e.hide) {
    c = ctx;
    c.r3.u64 = fighter;
    c.r4.s64 = h;
    c.r5.u64 = 0;
    c.r6.s64 = -1;
    __imp__sub_82763888(c, base);
  }
  REXLOG_INFO("[shoes] fighter {:08X} id {} code {} real attire {} -> group {} '{}' {}", fighter, id, code, real + 1, h,
              it->second.group, h < 0 ? "MISSING" : e.hide ? "hidden" : "shown");
}

}  // namespace ufc3_shoes

// Body model build (fighter, loader, ...). Was a counted function of the walkout-skip trace (skip_trace_calls.h).
REX_EXTERN(__imp__sub_82C32350);
extern "C" REX_FUNC(sub_82C32350) {
  if (REXCVAR_GET(ufc3_skip_trace)) {
    const uint32_t* end = ufc3_skip_trace::kAddr + ufc3_skip_trace::kCount;
    const uint32_t* it = std::lower_bound(ufc3_skip_trace::kAddr, end, 0x82C32350u);
    if (it != end && *it == 0x82C32350u) ufc3_skip_trace::g_calls[it - ufc3_skip_trace::kAddr].fetch_add(1, std::memory_order_relaxed);
  }
  uint32_t fighter = ctx.r3.u32, loader = ctx.r4.u32;
  __imp__sub_82C32350(ctx, base);
  ufc3_shoes::OnBodyBuilt(ctx, base, fighter, loader);
}

// Slot restore (this, k): copies the saved flag array k+2 back over k; re-hide the shoes afterwards.
REX_EXTERN(__imp__sub_827646A8);
extern "C" REX_FUNC(sub_827646A8) {
  uint32_t obj = ctx.r3.u32;
  __imp__sub_827646A8(ctx, base);
  ufc3_shoes::Rehide(ctx, base, obj, 0xFFFFFFFFu, "restore");
}
