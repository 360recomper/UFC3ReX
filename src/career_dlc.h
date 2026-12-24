// ufc3 - DLC fighters in career (CAREER-DLC-WORK 12-05).
//
// Career menus ask for a fighter's pictures by the career entry's LOOK (entry +132, the model ID), not his fighter ID:
// sub_82900D30 formats "TEX:facepack/fighterFace.pac/fc%03d", sub_82900E20 ":CmTYLE:TEX:CmPATH:eventinterface:...
// :CmSDIR:%04d" (index -1 = 997, the stock "no fighter" picture; 1000 = the player). Stock fighters' look is their ID.
// A DLC fighter's is his DLC model (Anthony Johnson 1306 = 181, chara_181.pac in his package), which has no picture in
// either file: with him booked, the CAREER MAIN MENU waited for the missing picture forever (the player's save; runs
// cdw-tex-hang vs cdw-tex-ctl: the hub asked for eventinterface 0181 + fc181 and never finished loading), and his offer
// card had no face. The pack now has DLC pictures under both IDs (mods_src/legacy_roster/tools/dlc_menu_pics.py). Here,
// whatever the pack holds: a look with no picture in the file asks for the fighter ID's picture instead, then 997, so a
// missing picture can't hang a career again. The two files' names are read once from the mods overlay or the disc.
//
// --ufc3_trace_career_pics logs every distinct menu texture name formatted (guest snprintf sub_827A0878) and each
// fallback.

#pragma once

#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "career_portrait.h"  // ufc3_portrait::ReadAt / BE32

REXCVAR_DEFINE_BOOL(ufc3_trace_career_pics, false, "ufc3",
                    "Log the menu texture names formatted (TEX: / CmPATH) and career picture fallbacks");
REXCVAR_DEFINE_BOOL(ufc3_career_pic_fallback, true, "ufc3",
                    "Career pictures: a fighter whose look has no picture uses his fighter ID's picture, else 997");

REX_EXTERN(__imp__sub_82900D30);  // career cell face (cell, entry index or -1 / 1000, ...)
REX_EXTERN(__imp__sub_82900E20);  // career cell arena picture (cell, entry index, picture 0-2, ...)
REX_EXTERN(__imp__sub_827A0878);  // guest snprintf(buf, size, fmt, ...)

namespace ufc3_career_dlc {

inline uint32_t Ld32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
inline uint16_t Ld16(uint8_t* base, uint32_t a) { return uint16_t(base[a] << 8 | base[a + 1]); }
inline void St16(uint8_t* base, uint32_t a, uint16_t v) {
  base[a] = uint8_t(v >> 8);
  base[a + 1] = uint8_t(v);
}

// Printable text at a guest address (up to 96 chars), or "".
inline std::string Text(uint8_t* base, uint32_t a) {
  if (a < 0x40000000u || a >= 0xA0000000u) return "";
  std::string s;
  for (int i = 0; i < 96; ++i) {
    char c = char(base[a + i]);
    if (!c) break;
    if (!std::isprint(uint8_t(c))) return "";
    s += c;
  }
  return s;
}

inline int Num(const char* s, size_t n) {
  int v = 0;
  size_t k = 0;
  for (; k < n && s[k] >= '0' && s[k] <= '9'; ++k) v = v * 10 + (s[k] - '0');
  return k && (k == n || !s[k]) ? v : -1;
}

struct Pics {
  std::unordered_set<int> face, arena;  // fighterFace fc<N>, eventinterface /root/<NNNN>
};

// Where the game reads the two files from: the mods overlay (mods_root, else the portable ..\mods beside the exe's
// folder, as runtime.cpp mounts it, else <exe>\mods), then the disc.
inline std::vector<std::filesystem::path> Roots() {
  namespace fs = std::filesystem;
  std::vector<fs::path> r;
  if (rex::cvar::GetFlagByName("mods_enabled") != "false") {
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    std::error_code ec;
    fs::path exe = rex::filesystem::GetExecutableFolder();
    if (!mods.empty()) r.push_back(rex::to_path(mods));
    else if (fs::is_directory((exe / ".." / "mods").lexically_normal(), ec)) r.push_back((exe / ".." / "mods").lexically_normal());
    else r.push_back(exe / "mods");
  }
  r.push_back(ufc3_paths::GameDataRoot());
  return r;
}

// The picture names of the first fighterFace.pac / eventinterface.mpc found (mods overlay, then the disc).
inline const Pics& Known() {
  static Pics p;
  static std::once_flag once;
  std::call_once(once, [] {
    namespace fs = std::filesystem;
    using ufc3_portrait::BE32;
    std::error_code ec;
    for (const auto& root : Roots()) {
      fs::path f = root / "DAT" / "menu" / "Textures" / "facepack" / "fighterFace.pac";
      std::vector<uint8_t> h, t;
      if (!fs::is_regular_file(f, ec) || !ufc3_portrait::ReadAt(f, 0, 16, h)) continue;
      uint32_t n = BE32(&h[0]);
      if (n > 65536 || !ufc3_portrait::ReadAt(f, 0x10, n * 0x20, t)) continue;
      for (uint32_t i = 0; i < n; ++i) {
        const char* nm = reinterpret_cast<const char*>(&t[i * 0x20]);
        if (nm[0] == 'f' && nm[1] == 'c')
          if (int v = Num(nm + 2, strnlen(nm + 2, 14)); v >= 0) p.face.insert(v);
      }
      break;
    }
    for (const auto& root : Roots()) {
      fs::path f = root / "DAT" / "menu" / "Textures" / "eventinterface.mpc";
      std::vector<uint8_t> h, t;
      if (!fs::is_regular_file(f, ec) || !ufc3_portrait::ReadAt(f, 0, 16, h)) continue;
      uint32_t tsz = BE32(&h[0]), start = BE32(&h[8]);
      if (tsz == 0 || tsz > (64u << 20) || !ufc3_portrait::ReadAt(f, start, tsz, t)) continue;
      uint32_t nodes = tsz / 40, tag = BE32(&t[0]), first = BE32(&t[36]);  // node 0 = "root"
      for (uint32_t i = first; (tag >> 24) != 0xFF && i < first + (tag & 0xFFFF) && i < nodes; ++i) {
        const char* nm = reinterpret_cast<const char*>(&t[i * 40 + 4]);
        if (int v = Num(nm, strnlen(nm, 32)); v >= 0) p.arena.insert(v);
      }
      break;
    }
    REXLOG_INFO("[career] pictures: {} faces, {} arena sets", p.face.size(), p.arena.size());
  });
  return p;
}

// Runs the stock cell call with entry +132 pointing at a picture that exists (then puts the look back).
template <typename F>
inline void WithPicture(PPCContext& ctx, uint8_t* base, bool face, F&& call) {
  int32_t idx = ctx.r4.s32;
  if (!REXCVAR_GET(ufc3_career_pic_fallback) || idx < 0 || idx == 1000 || idx >= 0x8000) return call();
  uint32_t mgr = Ld32(base, 0x8335D4A0), rank = mgr ? Ld32(base, mgr + 20) : 0, table = rank ? Ld32(base, rank + 8) : 0;
  if (!table) return call();
  const uint32_t e = table + uint32_t(idx) * 144;
  const auto& have = face ? Known().face : Known().arena;
  const uint16_t look = Ld16(base, e + 132);
  if (have.empty() || have.count(look)) return call();
  const int id = int16_t(Ld16(base, e + 54));
  const uint16_t use = id > 0 && have.count(id) ? uint16_t(id) : 997;
  {
    static std::mutex m;
    static std::unordered_set<uint32_t> told;
    std::lock_guard lock(m);
    if (told.insert(uint32_t(look) << 1 | face).second)
      REXLOG_INFO("[career] {} picture: fighter {} look {} has none -> {}", face ? "face" : "arena", id, look, use);
  }
  St16(base, e + 132, use);
  call();
  St16(base, e + 132, look);
}

}  // namespace ufc3_career_dlc

extern "C" REX_FUNC(sub_82900D30) {
  ufc3_career_dlc::WithPicture(ctx, base, true, [&] { __imp__sub_82900D30(ctx, base); });
}

extern "C" REX_FUNC(sub_82900E20) {
  ufc3_career_dlc::WithPicture(ctx, base, false, [&] { __imp__sub_82900E20(ctx, base); });
}

extern "C" REX_FUNC(sub_827A0878) {
  ufc3_venues::CameramanRedirect(ctx, base);   // venue TV cameramen (venues.h)
  uint32_t buf = ctx.r3.u32, fmt_at = ctx.r5.u32, lr = uint32_t(ctx.lr);
  __imp__sub_827A0878(ctx, base);
  if (!REXCVAR_GET(ufc3_trace_career_pics)) return;
  std::string f = ufc3_career_dlc::Text(base, fmt_at);
  if (f.find("TEX:") == std::string::npos && f.find("CmPATH") == std::string::npos) return;
  std::string s = ufc3_career_dlc::Text(base, buf);
  static std::mutex m;
  static std::unordered_map<std::string, int> seen;
  std::lock_guard lock(m);
  if (seen[s]++ == 0) REXLOG_INFO("[career] menu texture '{}' lr {:08X}", s, lr);
}
