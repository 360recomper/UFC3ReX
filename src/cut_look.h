// ufc3 - cut look: what a fighter's cut stamps show, and when they are cleared (claude/blood-cuts-1114).
//
// Cut stamps (static analysis 2026-11-14, default.xex):
// - Each fighter has a cut object at fighter+0xEC4 (3780). SetCutLevel sub_82C17A18(cut, site, f1 = level) stores the
//   level at cut+4+4*site (site 12 = all twelve) and redraws through sub_82C177E8: per site, int(level * stages) picks the
//   stage (s00 / s01) whose scar.map stamp is shown, a level <= 0 hides both (sub_831128E0 hide / sub_83112810 show,
//   four layers each). Sites = the table at 0x83334D38 (20 bytes: stage count, s00 name, s01 name):
//   0 fore_l, 1 leye_t, 2 reye_t, 3 leye_b, 4 reye_b, 6 bridge, 9 lcheek, 10 rcheek, 11 fore_r; 5/7/8 (nose, mouth)
//   have no stamp, so cuts there only bleed (stock; see "New cut sites" below).
// - Scar-stamp builders (blood-cuts-1114 part 5, static analysis): the cut object's constructor sub_82C16CE0(cut, fighter)
//   takes the scar map at [[fighter+1676]+784] ({1, count, ->rects {->name, u0 v0 u1 v1} stride 20, ->x}) into
//   cut+248 and, per site and stage, stores the index of the map rect named like the table's stage name at
//   cut+52+16*site+4*stage (last match wins, -1 = none); it sizes the per-rect element arrays (cut+288 / +304 per mip, 4
//   mips) by the map's count. sub_82C16FF8 loads the skin diffuse / normal ("%03d_skin", "%03d_skin_n") as the four
//   layer pairs (cut+256.. diffuse, cut+272.. normal). sub_82C172F8 then, per map rect, looks up a stamp texture named
//   like the rect (fighter_cmn.pac scar.tex, "<name>" and "<name>_n"; a missing one ends the loop) and has
//   sub_831149C0 pre-blend it over the skin at the rect's pixels (stamp resized to the rect, multiply), one element per
//   mip. Show / hide (sub_83112810 / sub_831128E0) only copy those pre-made DXT blocks over the live skin texture.
//
// New cut sites (ufc3_cut_new_sites, pack mode): the table is writable .data, so sites 5 nose, 7 lmouth, 8 rmouth get
// two stages each ("00_nose_s00/s01", "00_lmouth_s00/s01", "00_rmouth_s00/s01"). Around the constructor the fighter's
// scar map is swapped for a copy with those six rects appended (placed from the fighter's own bridge and lower-lid
// rects, so ports with moved faces follow), and around the stamp build the six rects borrow the stamp art of
// bridge (nose), leye_t (lmouth, "\") and fore_r (rmouth, "/") by name; afterwards they get their own names back.
// - The damage look sub_82C71E88 sets them every face update from the zone table at 0x8213AB48 (16 bytes: site, alt
//   site, alt flag dmg+0x16C+4i, forehead flag): eye zones pick top / bottom, the mouth left / right; level =
//   severity * 0.5 - 0.1, the forehead's = int(sub_82C70320 meter level) * 0.25 - 0.1. The forehead row has no alt
//   site: stock only ever shows fore_l, site 11 fore_r is never set.
// - The per-fighter look reset sub_82B56E98 (swelling, bruises, cuts via SetCutLevel(12, 0), blood) runs from the
//   match "reset effects" sub_82BC2A88 (rematch / restart) for the 10 characters at match+380.
//
// Rematch clear (QUEUE BLOOD-GUTS-MORE (a), advisor review bugs 3/4): blood.h keeps the liquid map at the fight end for
// the verdict scene and cleared it only at the fighter's next face update, which runs only once the next fight is live,
// so a rematch showed the last fight's blood (and any cut level not reset) through the pre-fight scenes, then it vanished
// at the bell. ufc3_rematch_clear: after the game's own per-character look reset (sub_82B56E98, from the match reset
// sub_82BC2A88 on rematch / restart) the kept map is cleared, our build-up progress starts over and the cut stamps are
// set to 0 once more. And since the damage look already runs in the pre-fight scenes, on any path where the game's
// reset comes only at the bell, cut stamps (here) and blood levels (blood.h ufc3_blood_level) read clean until round 1's
// clock has run (PreFight). Pack mode only. Test: ufc3_test_skip_look_reset fakes that late-reset path.
// Debug: ufc3_cut_show_all shows every cut stamp at stage 2 whenever the damage look runs (both fighters), for
// placement checks (KIMBO-ONE-SIDED-CUTS) without waiting for real cuts.
//
// --ufc3_cut_trace adds [cutlook] lines: every stamp level change (object, site, level, caller), the look resets and
// the match resets, each with the match phase, to time the rematch cut flash (QUEUE BLOOD-GUTS-MORE (a)).

#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "blood.h"
#include "cuts.h"
#include "gameplay_sliders.h"  // ufc3_sliders::SkipCount (skip_trace counters of the functions replaced here)

REXCVAR_DEFINE_BOOL(ufc3_test_skip_look_reset, false, "ufc3",
                    "Test: skip the game's per-character look reset at the match reset (the late-reset rematch path)");
REXCVAR_DEFINE_BOOL(ufc3_forehead_sides, true, "ufc3",
                    "Forehead cuts on both sides: the side whose eye took more damage (stock: always the left forehead)");
REXCVAR_DEFINE_STRING(ufc3_cut_show_sites, "", "ufc3",
                      "Debug: show these cut stamps (stage 2) during the fight, comma list of sites (2 reye_t, 10 rcheek, ...)");
REXCVAR_DEFINE_BOOL(ufc3_cut_show_all, false, "ufc3", "Debug: show every cut stamp (stage 2) on both fighters during the fight");
REXCVAR_DEFINE_BOOL(ufc3_cut_new_sites, true, "ufc3",
                    "Cut stamps on the nose and both lip corners too (stock: those cuts only bleed); they borrow the bridge / brow stamp art");
REXCVAR_DEFINE_INT32(ufc3_cut_stamp_test, 0, "ufc3",
                     "Debug: cut stamp layers left out at build time, bits 1 normal-map stamps, 2 colour stamps");
REXCVAR_DEFINE_STRING(ufc3_cut_stamp_test_rects, "", "ufc3",
                      "Debug: ufc3_cut_stamp_test only for these scar rects (comma list, e.g. 00_nose_s01,00_bridge_s01; empty = all)");

namespace ufc3_cutlook {

constexpr uint32_t kMatch = 0x83574A08;  // match object pointer; +15632 = match phase (-1 in round 1, 101+ round end)
constexpr int kSites = 12;
inline const char* SiteName(int s) {
  static const char* n[] = {"fore_l", "leye_t", "reye_t", "leye_b", "reye_b", "nose", "bridge", "lmouth", "rmouth",
                            "lcheek", "rcheek", "fore_r", "all"};
  return s >= 0 && s <= 12 ? n[s] : "?";
}
inline uint32_t L32(uint8_t* base, uint32_t a) { return ufc3_cuts::Load32(base, a); }
inline float LF(uint8_t* base, uint32_t a) { return ufc3_cuts::LoadF(base, a); }
inline int32_t Phase(uint8_t* base) {
  uint32_t m = L32(base, kMatch);
  return m ? static_cast<int32_t>(L32(base, m + 15632)) : -999;
}
inline bool Trace() { return REXCVAR_GET(ufc3_cut_trace); }
inline float Elapsed(uint8_t* base) {
  uint32_t m = L32(base, kMatch);
  return m ? LF(base, m + 15832) : 0.0f;
}

// Pre-fight guard (the rematch flash on paths where the game's look reset comes only at the bell): traced, the damage
// look runs from the match load on (walkouts, tale of the tape, intros), so a damage object that still holds the last
// fight's severities redraws its cuts there until the reset. Before round 1's clock has ever run (match phase -1,
// round +732 = 0, elapsed +15832 = 0) nobody has been hit in this match, so the damage look's cut stamps are shown clean.
inline bool PreFight(uint8_t* base) { return ufc3_blood::PreFight(base); }
inline bool ShowSite(int site) {
  const std::string& v = REXCVAR_GET(ufc3_cut_show_sites);
  if (v.empty()) return false;
  size_t i = 0;
  while (i < v.size()) {
    size_t j = v.find(',', i);
    if (j == std::string::npos) j = v.size();
    if (std::atoi(v.substr(i, j - i).c_str()) == site && j > i) return true;
    i = j + 1;
  }
  return false;
}

// Forehead side per cut object (shared with blood.h, whose forehead blood follows it).
inline int& ForeSide(uint32_t obj) { return ufc3_blood::ForeSide(obj); }

// Last levels per cut object (trace only: log changes, not the per-frame repeats).
struct Seen {
  uint32_t obj = 0;
  float lv[kSites] = {};
};
inline Seen g_seen[8];
inline int g_next = 0;
inline Seen& SeenFor(uint32_t obj) {
  for (auto& s : g_seen)
    if (s.obj == obj) return s;
  Seen& s = g_seen[g_next++ & 7];
  s = Seen{};
  s.obj = obj;
  return s;
}

// ---- New cut sites ----
constexpr uint32_t kSiteTable = 0x83334D38;  // 12 x {stage count, 4 stage name pointers}
constexpr int kNumNew = 3;
struct NewSite {
  int site;
  const char* name[2];    // our rect names (the stage names in the table)
  const char* borrow[2];  // stamp art borrowed for the build (names in fighter_cmn.pac scar.tex)
  const char* anchor;     // the fighter's own scar rect the new rect is placed from
};
constexpr NewSite kNew[kNumNew] = {
    {5, {"00_nose_s00", "00_nose_s01"}, {"00_bridge_s00", "00_bridge_s01"}, "00_bridge_s00"},
    {7, {"00_lmouth_s00", "00_lmouth_s01"}, {"00_leye_t_s00", "00_leye_t_s01"}, "00_leye_b_s00"},
    {8, {"00_rmouth_s00", "00_rmouth_s01"}, {"00_fore_r_s00", "00_fore_r_s01"}, "00_reye_b_s00"},
};
// Placement from the anchor rect (fighter 001's skin: nose dorsum above the nostrils, lip corners; the face UV layout
// is shared, ports carry their face rects relative to the eyes).
inline void NewRect(int k, const float a[4], float out[4]) {
  const float cu = 0.5f * (a[0] + a[2]);
  if (k == 0) {  // nose: under the bridge stamp, 0.8 x 0.75 of its size
    const float w = 0.8f * (a[2] - a[0]), h = 0.75f * (a[3] - a[1]);
    // 0.0055 under it (was 0.0005: bc5-sites-show2 showed it high on the dorsum, close to the bridge cut)
    out[0] = cu - 0.5f * w, out[1] = a[3] + 0.0055f, out[2] = cu + 0.5f * w, out[3] = a[3] + 0.0055f + h;
    return;
  }
  // lip corner, fallback without the blood map: below the lower lid, a little towards the middle; 56 x 40 px of a 2048 skin
  const float c = k == 1 ? cu - 0.011f : cu + 0.008f, vc = a[3] + 0.0478f;
  out[0] = c - 0.01365f, out[1] = vc - 0.00975f, out[2] = c + 0.01365f, out[3] = vc + 0.00975f;
}
// Lip corner from the fighter's own mouth flow rect (blood map 00_lmouth_ba0 / 00_rmouth_ba0, which starts at the
// corner): the eye-relative rule missed on narrower, higher mouths (bc5-sites-show: Kongo's cut sat outside the corner).
// Corner = 0.6 (left) / 0.3 (right) across the flow rect, just under its top (fighters 001 and 012, within 0.005);
// the cut sits 0.004 in from it, on the lip.
inline void MouthRect(int k, const float b[4], float out[4]) {
  const float w = b[2] - b[0];
  const float corner = k == 1 ? b[0] + 0.6f * w : b[0] + 0.3f * w;
  const float c = k == 1 ? corner - 0.004f : corner + 0.004f, vc = b[1] + 0.004f;
  out[0] = c - 0.01365f, out[1] = vc - 0.00975f, out[2] = c + 0.01365f, out[3] = vc + 0.00975f;
}
// Mild nose and lip stamps previously occupied the full severe footprint.
// Keep the same center and orientation on each fighter's own atlas. Resize
// both diffuse and normal via the shared map, leaving severe art untouched.
inline void ShapeFreshCut(int k, float rect[4]) {
  const float dx = (rect[2] - rect[0]) * (k == 0 ? 0.06f : 0.08f);
  const float dy = (rect[3] - rect[1]) * (k == 0 ? 0.10f : 0.125f);
  rect[0] += dx;
  rect[2] -= dx;
  rect[1] += dy;
  rect[3] -= dy;
}
// A rect of the liquid's blood map (liquid +0x68: {1, count, ->rects, ->x}) by name, or false.
inline bool BloodRect(uint8_t* base, uint32_t liquid, const char* name, float out[4]) {
  if (liquid < 0x40000000u || liquid >= 0xE0000000u) return false;
  const uint32_t map = L32(base, liquid + 0x68);
  if (map < 0x10000u || map >= 0xE0000000u) return false;
  const uint32_t n = L32(base, map + 4), rects = L32(base, map + 8);
  if (!n || n > 1024 || rects < 0x10000u) return false;
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t p = L32(base, rects + 20 * i);
    if (p && std::strncmp(reinterpret_cast<const char*>(base + p), name, 16) == 0) {
      for (int j = 0; j < 4; ++j) out[j] = LF(base, rects + 20 * i + 4 + 4 * j);
      return true;
    }
  }
  return false;
}
inline bool NewSitesOn() { return ufc3_pack::Active() && REXCVAR_GET(ufc3_cut_new_sites); }
inline uint32_t g_new_names = 0;  // guest strings: kNumNew * 2 names, 16 bytes each
struct ScarCopy {
  uint32_t buf = 0, count = 0;  // copy, the original rect count (the new rects follow it, no gaps)
  int made = 0;                 // new rects appended
  uint32_t own[kNumNew * 2] = {};     // per appended rect: our name pointer
  uint32_t borrow[kNumNew * 2] = {};  // per appended rect: the borrowed stamp's name pointer
  std::vector<uint8_t> orig;          // the original map's rect bytes (a reused address is a new map)
};
inline std::mutex g_scar_mutex;
inline std::unordered_map<uint32_t, ScarCopy> g_scar;     // copy address -> copy
inline std::unordered_map<uint32_t, uint32_t> g_scar_of;  // original map -> its copy (0 = none made)

inline bool PatchTable(uint8_t* base) {
  if (!g_new_names) {
    uint32_t n = REX_KERNEL_MEMORY()->SystemHeapAlloc(16 * kNumNew * 2);
    if (!n) return false;
    std::memset(base + n, 0, 16 * kNumNew * 2);
    for (int k = 0; k < kNumNew; ++k)
      for (int s = 0; s < 2; ++s) std::memcpy(base + n + 16 * (2 * k + s), kNew[k].name[s], std::strlen(kNew[k].name[s]));
    g_new_names = n;
  }
  for (int k = 0; k < kNumNew; ++k) {
    const uint32_t row = kSiteTable + 20 * kNew[k].site;
    if (L32(base, row) == 2) continue;
    if (L32(base, row) != 0) return false;  // not the empty stock row
    ufc3_cuts::Store32(base, row, 2);
    ufc3_cuts::Store32(base, row + 4, g_new_names + 16 * (2 * k));
    ufc3_cuts::Store32(base, row + 8, g_new_names + 16 * (2 * k + 1));
    ufc3_cuts::Store32(base, row + 12, 0);
    ufc3_cuts::Store32(base, row + 16, 0);
  }
  return true;
}

// The scar map with the new rects appended, or 0 (no new rect fits this map).
inline uint32_t ScarWithNewSites(uint8_t* base, uint32_t map, uint32_t liquid) {
  std::lock_guard<std::mutex> lock(g_scar_mutex);
  if (g_scar.count(map)) return map;  // our copy already
  const uint32_t count = L32(base, map + 4), rects = L32(base, map + 8), x = L32(base, map + 12);
  if (!count || count > 256 || !rects) return 0;
  auto it = g_scar_of.find(map);
  if (it != g_scar_of.end()) {
    if (!it->second) return 0;
    const ScarCopy& old = g_scar[it->second];
    if (old.count == count && std::memcmp(old.orig.data(), base + rects, count * 20) == 0) return it->second;
    g_scar.erase(it->second);  // that map was freed and the address reused (its copy stays allocated: a live cut may hold it)
  }
  auto find = [&](const char* name) -> uint32_t {
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t p = L32(base, rects + 20 * i);
      if (p && std::strncmp(reinterpret_cast<const char*>(base + p), name, 16) == 0) return rects + 20 * i;
    }
    return 0;
  };
  ScarCopy sc;
  sc.count = count;
  sc.orig.assign(base + rects, base + rects + count * 20);
  const uint32_t room = count + kNumNew * 2;
  const uint32_t size = 16 + room * 20 + (x ? room * 8 : 0);
  sc.buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(size);
  if (!sc.buf) return 0;
  std::memset(base + sc.buf, 0, size);
  const uint32_t c = sc.buf;
  std::memcpy(base + c + 16, base + rects, count * 20);
  for (int k = 0; k < kNumNew; ++k) {
    const uint32_t a = find(kNew[k].anchor);
    for (int s = 0; s < 2; ++s) {
      const uint32_t borrow = find(kNew[k].borrow[s]);
      if (!a || !borrow) continue;  // no anchor or no art on this map: the site keeps no stamp
      float an[4], out[4];
      for (int j = 0; j < 4; ++j) an[j] = LF(base, a + 4 + 4 * j);
      float flow[4];
      if (k > 0 && BloodRect(base, liquid, k == 1 ? "00_lmouth_ba0" : "00_rmouth_ba0", flow))
        MouthRect(k, flow, out);
      else
        NewRect(k, an, out);
      if (s == 0) ShapeFreshCut(k, out);
      const uint32_t r = c + 16 + (count + sc.made) * 20;
      sc.own[sc.made] = g_new_names + 16 * (2 * k + s);
      sc.borrow[sc.made] = L32(base, borrow);
      ufc3_cuts::Store32(base, r, sc.own[sc.made]);
      for (int j = 0; j < 4; ++j) ufc3_cuts::StoreF(base, r + 4 + 4 * j, out[j]);
      ++sc.made;
    }
  }
  if (!sc.made) {
    REX_KERNEL_MEMORY()->SystemHeapFree(sc.buf);
    g_scar_of[map] = 0;
    return 0;
  }
  const uint32_t total = count + sc.made;
  ufc3_cuts::Store32(base, c, L32(base, map));
  ufc3_cuts::Store32(base, c + 4, total);
  ufc3_cuts::Store32(base, c + 8, c + 16);
  if (x) {  // the 8-byte-per-rect block (zero on every disc fighter), carried and padded
    const uint32_t nx = c + 16 + room * 20;
    std::memcpy(base + nx, base + x, count * 8);
    ufc3_cuts::Store32(base, c + 12, nx);
  }
  REXLOG_INFO("[cutlook] scar map {:08X}: {} rects + {} new cut-site rects -> copy {:08X}", map, count, sc.made, c);
  if (Trace())
    for (uint32_t i = count; i < total; ++i) {
      const uint32_t r = c + 16 + i * 20;
      REXLOG_INFO("[cutlook]   rect {:2} {:<14} {:.4f},{:.4f} - {:.4f},{:.4f}", i, reinterpret_cast<const char*>(base + L32(base, r)),
                  LF(base, r + 4), LF(base, r + 8), LF(base, r + 12), LF(base, r + 16));
    }
  g_scar_of[map] = c;
  g_scar[c] = std::move(sc);
  return c;
}

}  // namespace ufc3_cutlook

REX_EXTERN(__imp__sub_82C16CE0);
REX_EXTERN(__imp__sub_82C172F8);

// Cut object constructor (r3 = cut, r4 = fighter): sees the scar map with the new rects.
extern "C" REX_FUNC(sub_82C16CE0) {
  namespace cl = ufc3_cutlook;
  ufc3_sliders::SkipCount(0x82C16CE0);
  const uint32_t fighter = ctx.r4.u32;
  const uint32_t holder = fighter ? cl::L32(base, fighter + 1676) : 0;
  const uint32_t map = holder ? cl::L32(base, holder + 784) : 0;
  uint32_t copy = 0;
  if (map && cl::NewSitesOn() && cl::PatchTable(base)) copy = cl::ScarWithNewSites(base, map, cl::L32(base, holder + 0x910));
  if (!copy || copy == map) {
    __imp__sub_82C16CE0(ctx, base);
    return;
  }
  ufc3_cuts::Store32(base, holder + 784, copy);
  __imp__sub_82C16CE0(ctx, base);
  ufc3_cuts::Store32(base, holder + 784, map);
  if (cl::Trace()) {
    const uint32_t cut = ctx.r3.u32;  // the constructor returns the cut object
    for (const auto& n : cl::kNew)
      REXLOG_INFO("[cutlook] cut {:08X} site {} {}: stamp rects {} / {}", cut, n.site, cl::SiteName(n.site),
                  static_cast<int32_t>(cl::L32(base, cut + 52 + 16 * n.site)), static_cast<int32_t>(cl::L32(base, cut + 56 + 16 * n.site)));
  }
}

// Stamp build (r3 = cut): the new rects borrow their stamp art by name for the lookup.
extern "C" REX_FUNC(sub_82C172F8) {
  namespace cl = ufc3_cutlook;
  ufc3_sliders::SkipCount(0x82C172F8);
  const uint32_t cut = ctx.r3.u32;
  const uint32_t map = cut ? cl::L32(base, cut + 248) : 0;
  cl::ScarCopy sc;
  {
    std::lock_guard<std::mutex> lock(cl::g_scar_mutex);
    auto it = cl::g_scar.find(map);
    if (it != cl::g_scar.end()) sc = it->second;
  }
  if (!sc.buf) {
    __imp__sub_82C172F8(ctx, base);
    return;
  }
  for (int i = 0; i < sc.made; ++i) ufc3_cuts::Store32(base, sc.buf + 16 + (sc.count + i) * 20, sc.borrow[i]);
  __imp__sub_82C172F8(ctx, base);
  for (int i = 0; i < sc.made; ++i) ufc3_cuts::Store32(base, sc.buf + 16 + (sc.count + i) * 20, sc.own[i]);
  int built = 0;
  const uint32_t arr = cl::L32(base, cut + 288);  // mip 0 diffuse elements per rect (-1 = none)
  for (int i = 0; i < sc.made; ++i)
    if (arr && static_cast<int32_t>(cl::L32(base, arr + 4 * (sc.count + i))) >= 0) ++built;
  REXLOG_INFO("[cutlook] cut {:08X}: stamps built, {} of {} new cut-site rects have a stamp", cut, built, sc.made);
}

REX_EXTERN(__imp__sub_831149C0);

// One stamp layer pre-blend (sub_82C172F8's calls; the caller's stack word +116 = 0 colour, 1 normal map; -1 back =
// no element, the show / hide calls then leave that layer alone).
extern "C" REX_FUNC(sub_831149C0) {
  const int test = REXCVAR_GET(ufc3_cut_stamp_test);
  if (test && ufc3_pack::Active()) {
    namespace cl = ufc3_cutlook;
    const uint32_t layer = cl::L32(base, ctx.r1.u32 + 116);
    bool hit = true;
    const std::string only = REXCVAR_GET(ufc3_cut_stamp_test_rects);
    if (!only.empty()) {  // the caller's r31 = cut, r17 = 20 * rect index in its scar map (cut +248)
      const uint32_t map = cl::L32(base, ctx.r31.u32 + 248);
      uint32_t p = map ? cl::L32(base, cl::L32(base, map + 8) + ctx.r17.u32) : 0;
      {  // an appended rect carries its borrowed art's name during the build: use its own
        std::lock_guard<std::mutex> lock(cl::g_scar_mutex);
        auto it = cl::g_scar.find(map);
        const uint32_t idx = ctx.r17.u32 / 20;
        if (it != cl::g_scar.end() && idx >= it->second.count && idx < it->second.count + uint32_t(it->second.made))
          p = it->second.own[idx - it->second.count];
      }
      const std::string name = p ? std::string(reinterpret_cast<const char*>(base + p), strnlen(reinterpret_cast<const char*>(base + p), 16)) : "";
      hit = !name.empty() && ("," + only + ",").find("," + name + ",") != std::string::npos;
    }
    if (hit && ((layer == 1 && (test & 1)) || (layer == 0 && (test & 2)))) {
      ctx.r3.s64 = -1;
      return;
    }
  }
  __imp__sub_831149C0(ctx, base);
}

REX_EXTERN(__imp__sub_82C17A18);
REX_EXTERN(__imp__sub_82B56E98);
REX_EXTERN(__imp__sub_82BC2A88);

#include "tour_cuts.h"

// SetCutLevel(cut, site, f1 = level).
extern "C" REX_FUNC(sub_82C17A18) {
  namespace cl = ufc3_cutlook;
  ufc3_sliders::SkipCount(0x82C17A18);
  const uint32_t obj = ctx.r3.u32, lr = static_cast<uint32_t>(ctx.lr);
  int site = ctx.r4.s32;
  const bool carried = lr == 0x82C71F90 && ufc3_gp2::show(ctx, base, obj, site);
  if (carried) {
    site = ctx.r4.s32;  // Trace the actual forehead side after redirection.
  } else if (lr == 0x82C71F90 && site >= 0 && site < cl::kSites && ufc3_pack::Active() &&
      (cl::NewSitesOn() || (site != 5 && site != 7 && site != 8)) &&
      (REXCVAR_GET(ufc3_cut_show_all) || cl::ShowSite(site))) {  // the damage look's own call; stock nose / mouth have no stamp
    ctx.f1.f64 = 0.9;
    const int other = site == 7 ? 8 : site == 8 ? 7 : site == 1 ? 3 : site == 3 ? 1 : site == 2 ? 4 : site == 4 ? 2 : -1;
    if (other >= 0 && (REXCVAR_GET(ufc3_cut_show_all) || cl::ShowSite(other))) {  // the look sets one slot per zone: both
      PPCContext c = ctx;
      c.r4.u64 = static_cast<uint64_t>(other);
      __imp__sub_82C17A18(c, base);
    }
  } else if (lr == 0x82C71F90 && site == 0 && ufc3_pack::Active() && REXCVAR_GET(ufc3_forehead_sides) && !cl::PreFight(base)) {
    // Forehead side (blood-cuts-1114 (c)): the damage look's forehead row has no alt site, so stock only ever shows
    // fore_l (site 11 fore_r has art but is never set). The forehead cut goes on the side whose eye zone took more
    // (meters dmg+8 left eye, dmg+12 right eye; r28 = the damage look's dmg), picked when it first shows and kept
    // until it heals to 0; the other side's stamp stays off.
    const uint32_t dmg = ctx.r28.u32;
    const float lv = static_cast<float>(ctx.f1.f64);
    int& side = cl::ForeSide(obj);
    if (lv <= 0.0f) {
      side = -1;
    } else if (side < 0 && dmg >= 0x40000000u && dmg < 0xE0000000u && cl::L32(base, dmg) && cl::L32(base, cl::L32(base, dmg) + 3780) == obj) {
      side = cl::LF(base, dmg + 12) > cl::LF(base, dmg + 8) ? 1 : 0;
      if (cl::Trace()) REXLOG_INFO("[cutlook] cut {:08X}: forehead cut on the {} side", obj, side ? "right (fore_r)" : "left (fore_l)");
    }
    if (side == 1) {
      PPCContext c = ctx;
      c.r4.u64 = 11;
      __imp__sub_82C17A18(c, base);  // fore_r gets the level
      ctx.f1.f64 = 0.0;              // fore_l stays off
    } else if (cl::LF(base, obj + 4 + 4 * 11) > 0.0f) {
      PPCContext c = ctx;
      c.r4.u64 = 11;
      c.f1.f64 = 0.0;
      __imp__sub_82C17A18(c, base);
    }
  } else if (lr == 0x82C71F90 && ctx.f1.f64 > 0.0 && ufc3_pack::Active() && REXCVAR_GET(ufc3_rematch_clear) &&
           cl::PreFight(base)) {
    static int logged = 0;
    if (cl::Trace() && logged++ < 40) REXLOG_INFO("[cutlook] cut {:08X} site {}: level {:.2f} before the first bell, shown clean", obj, site, ctx.f1.f64);
    ctx.f1.f64 = 0.0;
  }
  __imp__sub_82C17A18(ctx, base);
  if (!cl::Trace() || !obj || site < 0 || site > 12) return;
  cl::Seen& s = cl::SeenFor(obj);
  for (int i = 0; i < cl::kSites; ++i) {
    if (site != 12 && i != site) continue;
    float now = cl::LF(base, obj + 4 + 4 * i);
    if (now == s.lv[i]) continue;
    REXLOG_INFO("[cutlook] cut {:08X} site {} {} level {:.2f} (was {:.2f}) lr {:08X} phase {}", obj, i, cl::SiteName(i), now,
                s.lv[i], lr, cl::Phase(base));
    s.lv[i] = now;
  }
}

// Per-character look reset (r3 = fighter; cut object at +3780, damage object at +3820).
extern "C" REX_FUNC(sub_82B56E98) {
  namespace cl = ufc3_cutlook;
  namespace bl = ufc3_blood;
  ufc3_sliders::SkipCount(0x82B56E98);
  const uint32_t fighter = ctx.r3.u32, lr = static_cast<uint32_t>(ctx.lr);
  const uint32_t cut = fighter ? cl::L32(base, fighter + 3780) : 0;
  if (cl::Trace())
    REXLOG_INFO("[cutlook] look reset fighter {:08X} cut {:08X} lr {:08X} phase {}", fighter, cut, lr, cl::Phase(base));
  PPCContext saved = ctx;
  if (REXCVAR_GET(ufc3_test_skip_look_reset) && lr == 0x82BC2AB4) {  // test: the rematch path that resets only later
    if (cl::Trace()) REXLOG_INFO("[cutlook] test: look reset of fighter {:08X} skipped", fighter);
    return;
  }
  __imp__sub_82B56E98(ctx, base);
  if (!fighter || !ufc3_pack::Active() || !REXCVAR_GET(ufc3_rematch_clear)) return;
  if (cut) {  // the stock reset did this already; again, in case this path set a level after it
    PPCContext c = saved;
    c.r3.u64 = cut;
    c.r4.u64 = 12;
    c.f1.f64 = 0.0;
    __imp__sub_82C17A18(c, base);
  }
  if (bl::TakeKept(fighter)) {
    bl::SetDried(false);
    const uint32_t lq = bl::LiquidOf(base, fighter);
    if (lq) {
      PPCContext c = saved;
      c.r3.u64 = lq;
      sub_8310BD08(c, base);
    }
    const uint32_t dmg = cl::L32(base, fighter + 3820);
    for (auto& st : bl::g_states)
      if (dmg && st.dmg == dmg) {
        bl::ResetProgress(st);
        st.residue = 0;
      }
    if (cl::Trace() || REXCVAR_GET(ufc3_blood_trace))
      REXLOG_INFO("[cutlook] fighter {:08X}: match reset, kept blood map {:08X} cleared (dmg {:08X})", fighter, lq, dmg);
  }
}

// Match "reset effects" (rematch / restart; r3 = match).
extern "C" REX_FUNC(sub_82BC2A88) {
  namespace cl = ufc3_cutlook;
  ufc3_sliders::SkipCount(0x82BC2A88);
  if (cl::Trace())
    REXLOG_INFO("[cutlook] match reset {:08X} lr {:08X} phase {}", ctx.r3.u32, static_cast<uint32_t>(ctx.lr), cl::Phase(base));
  __imp__sub_82BC2A88(ctx, base);
}

// Every frame of a match (the match-flow dispatcher sub_82CF1A18, bare_knuckle.h). Synthetic late-reset rematch
// (bc1114-latereset-off: ufc3_test_skip_look_reset): the last fight's cut levels stay on the cut object from the REMATCH
// press until the bell, with no damage look in between (the pre-fight scenes draw the stale stamps; that is the reported
// flash), and the kept blood map likewise. So once per loaded match, before the first bell (PreFight), the match's
// characters (match +380, 10 pointers: the list the game's own reset walks) get their cut stamps zeroed and a kept
// map cleared. Characters of the current match only, so no freed fighter is touched.
namespace ufc3_cutlook {
inline uint32_t g_cleared_match = 0;  // match object already handled for this pre-fight
}
void ufc3_cutlook_OnMatchTick(PPCContext& ctx, uint8_t* base) {
  namespace cl = ufc3_cutlook;
  namespace bl = ufc3_blood;
  if (!ufc3_pack::Active()) return;
  // Fighters freed on exit may never consume their markers. Forget only the cached counts,
  // even when rematch_clear leaves the visible maps alone until the bell.
  const bool pre_fight = cl::PreFight(base);
  static bool was_pre_fight = false;
  if (pre_fight && !was_pre_fight) bl::ClearHandLayers();
  was_pre_fight = pre_fight;
  if (pre_fight && ufc3_dried::g_on.load(std::memory_order_relaxed)) bl::SetDried(false);
  if (!REXCVAR_GET(ufc3_rematch_clear)) return;
  const uint32_t match = cl::L32(base, cl::kMatch);
  if (!match) return;
  if (!pre_fight) {
    if (cl::g_cleared_match == match && static_cast<int32_t>(cl::L32(base, match + 15632)) != -1) cl::g_cleared_match = 0;
    return;
  }
  if (cl::g_cleared_match == match) return;
  cl::g_cleared_match = match;
  int cleared = 0, maps = 0;
  for (int i = 0; i < 10; ++i) {
    const uint32_t ch = cl::L32(base, match + 380 + 4 * i);
    if (ch < 0x40000000u || ch >= 0xE0000000u) continue;
    const uint32_t cut = cl::L32(base, ch + 3780);
    if (cut >= 0x40000000u && cut < 0xE0000000u && cl::L32(base, cut + 248)) {
      bool any = false;
      for (int s = 0; s < cl::kSites; ++s) any |= cl::LF(base, cut + 4 + 4 * s) > 0.0f;
      if (any) {
        PPCContext c = ctx;
        c.r3.u64 = cut;
        c.r4.u64 = 12;
        c.f1.f64 = 0.0;
        __imp__sub_82C17A18(c, base);
        ++cleared;
      }
    }
    if (bl::TakeKept(ch)) {
      const uint32_t lq = bl::LiquidOf(base, ch);
      if (lq) {
        PPCContext c = ctx;
        c.r3.u64 = lq;
        sub_8310BD08(c, base);
        ++maps;
      }
      const uint32_t dmg = cl::L32(base, ch + 3820);
      for (auto& st : bl::g_states)
        if (dmg && st.dmg == dmg) {
          bl::ResetProgress(st);
          st.residue = 0;
        }
    }
  }
  if (cl::Trace() || REXCVAR_GET(ufc3_blood_trace))
    REXLOG_INFO("[cutlook] match {:08X} before the first bell: {} fighters' last-fight cuts cleared, {} kept blood maps cleared",
                match, cleared, maps);
}
