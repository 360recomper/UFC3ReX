// ufc3 - select-screen champion marks for every promotion (WEC-SF 3, user pick 11-23: mockup 2 option A).
//
// Stock (sub_829A4D38, FINDINGS-titles.md section 15): the exhibition SELECT FIGHTER screen marks the fighter under each
// cursor with one small icon left of "RATING nn", per side (side object = screen +3448 / +3452, its +1584 = 0 left,
// else right; fighter info = list entry, id at +396, 9999 = random). It plays layout animations (EXH_chs.mad, FNV-1
// hashed) through the screen's vt+120 (sub_828F7930). UFC rules: 'champ_on_<s>' + 'ufc_champ_<s>' (the UFC polygon,
// texture exh_cic00) or + 'ufc_f_champ_<s>' (the same, dimmed: former champion), else 'champ_off_<s>'. PRIDE rules
// (mode object [0x834458F8] vt+36 != 0): the PRIDE polygon, 'champ_on_<s>_p' (exh_cic03, drawn faint) /
// 'champ_off_<s>_p'. Each mark texture has its own polygon per side. Marks follow the cursor's class (screen +3484).
//
// Ours (ufc3_belt_marks, needs ufc3_titles and the native renderer): ONE mark per fighter for all his belts in the
// cursor's class (titles.json): the top belt by the ruleset (PRIDE rules: PRIDE first; then UFC > STRIKEFORCE > WEC;
// PRIDE belts only under PRIDE rules, as stock), up to two more peeking out behind it. No WEC / STRIKEFORCE former
// marks (user 11-23); the UFC former mark and a lone PRIDE mark stay stock.
//
// How: the pack's EXH_chs.pac (mods_src/venues/tools/era_mat/hud/make_belt_marks.py) gives the right side's UFC
// polygon its own texture xh_cic00 (the left one keeps exh_cic00), and DAT/menu/belt_marks.bin holds every mark as a
// whole tiled payload in exh_cic00's format. Each side's texture is found by its stock bytes (page-aligned in physical
// memory; the two differ in one invisible block), rewritten with that side's mark, the native mirror invalidated, and
// the UFC polygon shown ('ufc_champ_<s>'; under PRIDE rules with the PRIDE polygon off). PRIDE rules load the same
// screen from EXH_chs_pr.pac, patched the same way. Textures are checked before
// every write (a fresh screen load brings stock bytes back: found again). The stock function still runs first with
// its animation calls captured instead of played (venues.h's sub_828F7930 hook), so its own decisions (random, the
// former-champion code tables, early exits) count.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <windows.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "native/ufc_native.h"
#include "titles.h"
#include "venues.h"

REXCVAR_DEFINE_BOOL(ufc3_belt_marks, true, "ufc3",
                    "Title belts: the select screen's champion mark shows WEC / STRIKEFORCE belts and every belt a "
                    "fighter holds in that class (top belt, the others peeking out behind). Needs ufc3_titles and the "
                    "native renderer; off = the stock UFC / PRIDE marks");
REXCVAR_DEFINE_BOOL(ufc3_belt_marks_trace, false, "ufc3", "Title belts: log each select-screen mark decision");

#if defined(UFC3_NATIVE_HOOKS)
namespace bd::gpu {
void SvrMirrorsInvalidateRange(uint32_t physical, uint32_t size);  // ufc_resources.cpp
}
#endif

REX_EXTERN(__imp__sub_829A4D38);  // select screen: champion mark of one side (r3 screen, r4 side 0/1)
REX_EXTERN(sub_829A0EA8);         // select screen: list object of a category
REX_EXTERN(sub_82A77658);         // list object -> first entry (416 bytes each)

namespace ufc3_belt_marks {

using ufc3_titles::L16;
using ufc3_titles::L32;

constexpr uint32_t kModePtr = 0x834458F8;   // [ ] mode object; vt+36 != 0 = PRIDE rules
constexpr uint32_t kPlayAnim = 0x828F7930;  // base screen vt+120
constexpr uint32_t kSideObj[2] = {3448, 3452};
constexpr uint32_t kSideRight = 1584, kSideCat = 1592, kSideIndex = 20, kCursorClass = 3484;
constexpr uint32_t kEntryBytes = 416, kEntryId = 396;
constexpr uint32_t kPhysBytes = 0x20000000;  // guest physical memory

inline bool Trace() { return REXCVAR_GET(ufc3_belt_marks_trace); }

// ---- images ----
struct Images {
  bool tried = false;
  uint32_t size = 0;
  std::vector<std::pair<std::string, std::vector<uint8_t>>> list;
  const std::vector<uint8_t>* Get(const std::string& k) const {
    for (auto& p : list)
      if (p.first == k) return &p.second;
    return nullptr;
  }
};
inline Images g_img;

inline const Images& LoadImages() {
  if (g_img.tried) return g_img;
  g_img.tried = true;
  auto path = std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "menu" / "belt_marks.bin";
  std::ifstream f(path, std::ios::binary);
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  auto le = [&](size_t o) { uint32_t v; std::memcpy(&v, d.data() + o, 4); return v; };
  if (d.size() < 12 || std::memcmp(d.data(), "BMK1", 4) != 0) {
    REXLOG_WARN("[marks] {} missing or not a mark file: stock select-screen marks", path.string());
    return g_img;
  }
  uint32_t n = le(4), size = le(8);
  if (size == 0 || d.size() < 12 + size_t(n) * (32 + size)) {
    REXLOG_WARN("[marks] {} is short: stock select-screen marks", path.string());
    return g_img;
  }
  for (uint32_t i = 0; i < n; ++i) {
    const uint8_t* e = d.data() + 12 + size_t(i) * (32 + size);
    g_img.list.emplace_back(std::string(reinterpret_cast<const char*>(e), strnlen(reinterpret_cast<const char*>(e), 32)),
                            std::vector<uint8_t>(e + 32, e + 32 + size));
  }
  g_img.size = size;
  if (!g_img.Get("ufc") || !g_img.Get("ufc_r")) {
    REXLOG_WARN("[marks] {} has no stock images: stock select-screen marks", path.string());
    g_img.list.clear();
  } else {
    REXLOG_INFO("[marks] {} images of {} bytes from {}", n, size, path.string());
  }
  return g_img;
}

// ---- one texture per side: exh_cic00 (left), xh_cic00 (right; the pack's EXH_chs.pac) ----
struct Side {
  std::vector<uint32_t> phys;  // every live copy (normally one)
  std::string img;             // what they hold now
};
inline Side g_side[2];
constexpr const char* kStock[2] = {"ufc", "ufc_r"};

inline uint8_t* Phys(uint32_t p) { return REX_KERNEL_MEMORY()->TranslatePhysical<uint8_t*>(p); }

// Page-aligned copies of `want` in physical memory (committed pages only).
inline std::vector<uint32_t> FindPayload(const std::vector<uint8_t>& want) {
  std::vector<uint32_t> out;
  uint8_t* host = Phys(0);
  if (!host || want.size() < 64) return out;
  // Filter word: the first 16-byte block that is not the same as the one before it (transparent corners repeat).
  size_t key = 0;
  for (size_t o = 16; o + 16 <= want.size(); o += 16)
    if (std::memcmp(&want[o], &want[o - 16], 16) != 0) { key = o; break; }
  // Readable spans, neighbouring regions joined (a texture may straddle two regions with other page flags).
  std::vector<std::pair<uint32_t, uint32_t>> spans;
  uint32_t p = 0;
  while (p < kPhysBytes) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(host + p, &mi, sizeof mi)) break;
    uint32_t end = uint32_t(std::min<uint64_t>(kPhysBytes, uint64_t(reinterpret_cast<uint8_t*>(mi.BaseAddress) - host) + mi.RegionSize));
    if (end <= p) break;
    if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
      if (!spans.empty() && spans.back().second == p) spans.back().second = end;
      else spans.push_back({p, end});
    }
    p = end;
  }
  uint32_t near_at = 0;
  size_t near_bytes = 0;
  for (auto [s, end] : spans)
    for (uint32_t a = (s + 0xFFF) & ~0xFFFu; a + want.size() <= end; a += 0x1000) {
      if (std::memcmp(host + a + key, &want[key], 16)) continue;
      if (!std::memcmp(host + a, want.data(), want.size())) {
        out.push_back(a);
      } else if (out.empty()) {
        size_t same = 0;
        for (size_t i = 0; i < want.size(); ++i) same += host[a + i] == want[i];
        if (same > near_bytes) near_bytes = same, near_at = a;
      }
    }
  if (out.empty() && near_at)
    REXLOG_INFO("[marks] closest copy {:08X}: {} of {} bytes the same", near_at, near_bytes, want.size());
  return out;
}

inline bool Holds(const Side& s, const std::vector<uint8_t>& img) {
  for (uint32_t p : s.phys)
    if (std::memcmp(Phys(p), img.data(), img.size())) return false;
  return !s.phys.empty();
}

// Side `side`'s texture still holds what we last wrote (else the screen was loaded again: find the stock one).
inline bool EnsureSide(int side) {
  Side& s = g_side[side];
  const std::vector<uint8_t>* now = s.img.empty() ? nullptr : g_img.Get(s.img);
  if (now && Holds(s, *now)) return true;
  s.phys = FindPayload(*g_img.Get(kStock[side]));
  s.img = kStock[side];
  REXLOG_INFO("[marks] select-screen mark texture {}: x{} {:08X}", side ? "xh_cic00 (right)" : "exh_cic00 (left)",
              s.phys.size(), s.phys.empty() ? 0 : s.phys[0]);
  return !s.phys.empty();
}

inline void Write(int side, const std::string& key) {
  Side& s = g_side[side];
  if (s.img == key) return;
  const std::vector<uint8_t>& img = *g_img.Get(key);
  for (uint32_t p : s.phys) {
    std::memcpy(Phys(p), img.data(), img.size());
#if defined(UFC3_NATIVE_HOOKS)
    bd::gpu::SvrMirrorsInvalidateRange(p, uint32_t(img.size()));
#endif
  }
  s.img = key;
}

// ---- the stock function's animation calls, captured ----
inline thread_local std::vector<std::string>* g_sink = nullptr;
inline bool Capture(uint8_t* base, uint32_t name) {
  if (!g_sink) return false;
  g_sink->push_back(ufc3_venues::CStr(base, name));
  return true;
}

inline void Play(PPCContext& ctx, uint8_t* base, uint32_t screen, const std::string& name) {
  uint32_t buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(32);
  if (!buf) return;
  std::memset(base + buf, 0, 32);
  std::memcpy(base + buf, name.data(), std::min<size_t>(name.size(), 31));
  PPCContext c = ctx;
  c.r3.u64 = screen;
  c.r4.u64 = buf;
  c.r5.u64 = 0;
  c.r6.u64 = 1;
  c.r7.u64 = 0;
  c.f1.f64 = 0.0;
  __imp__sub_828F7930(c, base);
  REX_KERNEL_MEMORY()->SystemHeapFree(buf);
}

inline bool CallBool(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t vt_off) {
  PPCFunc* f = rex::runtime::ResolveIndirectFunction(L32(base, L32(base, obj) + vt_off));
  if (!f) return false;
  PPCContext c = ctx;
  c.r3.u64 = obj;
  f(c, base);
  return c.r3.u32 != 0;
}

// Belts `id` holds in class `cls`, in mark order (see the top), at most three.
inline std::string BeltKey(int id, int cls, bool pride) {
  using namespace ufc3_titles;
  if (id <= 0 || cls < 0 || cls >= kClasses) return "";
  std::lock_guard<std::mutex> lk(g_mu);
  if (!g_loaded) return "";
  struct P { int promo; const char* key; };
  static const P kOrder[] = {{kPride, "pride"}, {kUfc, "ufc"}, {kSf, "sf"}, {kWec, "wec"}};
  std::string key;
  int n = 0;
  for (const P& p : kOrder) {
    if (p.promo == kPride && !pride) continue;
    if (!kPromoClass[p.promo][cls] || !g_table.belt[p.promo][cls].Holds(id)) continue;
    if (n++ == 3) break;
    key += (key.empty() ? "" : "+") + std::string(p.key);
  }
  return key;
}

inline bool Active(uint8_t* base) {
  if (!ufc3_venues::g_anim_capture) ufc3_venues::g_anim_capture = Capture;
  return REXCVAR_GET(ufc3_belt_marks) && REXCVAR_GET(ufc3_titles) && g_ufc3_native &&
         !ufc3_titles::SkippedMode(ufc3_titles::GameMode(base)) && !LoadImages().list.empty();
}

inline void Mark(PPCContext& ctx, uint8_t* base) {
  const uint32_t screen = ctx.r3.u32;
  const uint32_t side_obj = L32(base, screen + kSideObj[ctx.r4.u32 ? 1 : 0]);
  const uint32_t mode = L32(base, kModePtr);
  if (!side_obj || !mode || L32(base, L32(base, screen) + 120) != kPlayAnim) return __imp__sub_829A4D38(ctx, base);
  // What stock would show.
  std::vector<std::string> stock;
  {
    PPCContext c = ctx;
    g_sink = &stock;
    __imp__sub_829A4D38(c, base);
    g_sink = nullptr;
  }
  const int side = L32(base, side_obj + kSideRight) ? 1 : 0;
  const std::string x = side ? "r" : "l";
  // The fighter under this cursor (the stock function's own lookup).
  PPCContext c = ctx;
  c.r3.u64 = screen;
  c.r4.u64 = L32(base, side_obj + kSideCat);
  sub_829A0EA8(c, base);
  uint32_t list = c.r3.u32, entry = 0;
  if (list) {
    c = ctx;
    c.r3.u64 = L32(base, list);
    sub_82A77658(c, base);
    if (c.r3.u32) entry = c.r3.u32 + L32(base, side_obj + kSideIndex) * kEntryBytes;
  }
  const bool pride = CallBool(ctx, base, mode, 36);
  const int id = entry ? int(L32(base, entry + kEntryId)) : 0;
  const int cls = int(L16(base, screen + kCursorClass));
  std::string key = (id == 9999) ? "" : BeltKey(id, cls, pride);
  const bool former = key.empty() && std::find(stock.begin(), stock.end(), "ufc_f_champ_" + x) != stock.end();
  if (former) key = "ufc";
  std::vector<std::string> play;
  if (!key.empty() && g_img.Get(key) && EnsureSide(side)) {
    Write(side, key == "ufc" ? kStock[side] : key);
    if (pride) play.push_back("champ_off_" + x + "_p");
    play.push_back("champ_on_" + x);
    play.push_back((former ? "ufc_f_champ_" : "ufc_champ_") + x);
  } else {
    // No mark, a former PRIDE champion (the faint stock PRIDE mark), no picture or no texture (an unpatched EXH_chs pac): stock. Under
    // PRIDE rules our UFC-polygon mark from before goes off first.
    if (pride) play.push_back("champ_off_" + x);
    for (const std::string& a : stock) {
      // Stock's own UFC mark reads this side's texture: give it the stock picture back.
      if ((a.rfind("ufc_champ_", 0) == 0 || a.rfind("ufc_f_champ_", 0) == 0) && EnsureSide(side))
        Write(side, kStock[side]);
      play.push_back(a);
    }
    key.clear();
  }
  for (const std::string& a : play) Play(ctx, base, screen, a);
  if (Trace()) {
    std::string st, pl;
    for (auto& a : stock) st += " " + a;
    for (auto& a : play) pl += " " + a;
    REXLOG_INFO("[marks] side {} id {} class {} {} -> '{}'{} (texture '{}') stock:{} play:{}", x, id, cls,
                pride ? "PRIDE" : "UFC", key, former ? " former" : "", g_side[side].img, st, pl);
  }
}

}  // namespace ufc3_belt_marks

extern "C" REX_FUNC(sub_829A4D38) {
  if (!ufc3_belt_marks::Active(base)) return __imp__sub_829A4D38(ctx, base);
  ufc3_belt_marks::Mark(ctx, base);
}
