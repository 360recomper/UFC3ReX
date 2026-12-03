// ufc3 - blood on the shorts, PROOF ONLY (blood-cuts-1114 part 5; REVIEW-blood-system-1114 B3). Default off.
//
// No attire shader samples the liquid map, so the game can't show blood on shorts. This proof paints blood drips straight
// into the fighter's shorts colour texture ("<id>_trunks_c", DXT5, in the same texture package the cut object keeps at
// cut+244) in guest memory, one step each time his chest blood steps up (blood.h chest layers), and puts every touched
// block back at the round break, the fight end and before a rematch's first bell. The native renderer re-hashes the
// texture and refreshes its copy on its own.
//
// Texture: the package lookup the cut code uses (sub_827A0568 name, sub_82758DE8 find, resource vtable+20 -> D3D
// texture). The D3D texture's fetch constant at +28: dword0 bit 31 tiled, bits 22-30 pitch / 32; dword1 (+32) & ~0xFFF
// = level 0 data, low 6 bits format (0x14 DXT4/5); dword2 (+36) width-1 / height-1; +48 & ~0xFFF = mips 1+. The address
// is used as the game's own scar code uses it (sub_83112810 copies blocks to it). Blocks are 16-bit swapped (8in16).
// Placement per fighter from the shorts mesh (Layout below); the look: a soaked, irregular band at the front of the waist
// and wavy, tapering drips with a heavier drop (Mask).

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "blood.h"
#include "gameplay_sliders.h"
#include "native/ufc_tex_watch.h"

REXCVAR_DEFINE_BOOL(ufc3_shorts_blood, false, "ufc3", "PROOF: blood drips painted on the shorts as the chest bleeds (bare, pack)");
REXCVAR_DEFINE_STRING(ufc3_shorts_blood_rect, "", "ufc3",
                      "Debug: u0,v0,u1,v1 of the front waistband on the shorts texture (empty = from the shorts mesh)");


namespace ufc3_shorts {
using ufc3_blood::Load32;
// Host pointer of a guest address. Texture data sits at 0xE0000000+, which the SDK maps 4 KB further on (the console's
// physical offset, rex::memory::detail::PhysicalHostOffset); bc5-shorts1..3 wrote base + addr and missed the texture.
inline uint8_t* Host(uint8_t* base, uint32_t a) { return base + a + rex::memory::detail::PhysicalHostOffset(a); }

struct Painted {
  uint32_t tex = 0, fetch1 = 0;  // texture and its fetch dword1 when painted (a freed texture is never written back)
  int stage = 0;
  std::vector<std::pair<uint32_t, std::array<uint8_t, 16>>> saved;  // guest block address -> original bytes
};
inline std::mutex g_mutex;
inline std::unordered_map<uint32_t, int> g_cut_id;      // cut object -> fighter id (sub_82C16FF8 r5)
inline std::unordered_map<uint32_t, Painted> g_painted;  // shorts texture -> what was painted on it

inline bool On() { return ufc3_pack::Active() && REXCVAR_GET(ufc3_shorts_blood) && ufc3_bk::Hands() != ufc3_bk::kGloves; }

// Xenos 2D tiling (block units), as Xenia's texture_address: byte offset of block (x, y) in a tiled level.
inline uint32_t TiledOffset(uint32_t x, uint32_t y, uint32_t pitch, uint32_t log2_bpp) {
  const uint32_t macro_r = ((y >> 5) * (pitch >> 5)) << (log2_bpp + 7);
  const uint32_t micro_r = ((y & 6) << 2) << log2_bpp;
  const uint32_t row = macro_r + ((micro_r & ~0xFu) << 1) + (micro_r & 0xF) + ((y & 8) << (3 + log2_bpp)) + ((y & 1) << 4);
  const uint32_t macro = (x >> 5) << (log2_bpp + 7);
  const uint32_t micro = (x & 7) << log2_bpp;
  const uint32_t off = row + macro + ((micro & ~0xFu) << 1) + (micro & 0xF);
  const uint32_t t = ((off & ~0x1FFu) << 3) + ((off & 0x1C0) << 2) + (off & 0x3F) + ((y & 16) << 7) +
                     (((((y & 8) >> 2) + (x >> 3)) & 3) << 6);
  return (t >> log2_bpp) << log2_bpp;
}

inline uint32_t Hash(uint32_t a) {
  a ^= a >> 16, a *= 0x7FEB352D, a ^= a >> 15, a *= 0x846CA68B, a ^= a >> 16;
  return a;
}
// Where the front waistband is on this fighter's shorts texture, from the shorts mesh at model load (layouts differ per
// fighter; the trunks.map rects don't say front from back). Model coordinates: y down (the waist has the lowest y), +z
// forward (the eyes' normals face +z). Vertex record at mesh +104: 4 bytes, then position float3, normal float3 (28
// bytes, the array has 4 bytes up front); UVs float2 at +112. Checked offline on 001, 011, 012, 017: the front of the
// waist is the texture's middle (u ~0.3-0.7), the back its two edges, the band the top ~0.1 of v.
struct Layout {
  float fu0 = 0.30f, fu1 = 0.70f;  // front of the waist, u
  float v0 = 0.01f, v1 = 0.10f;    // waistband, v (top, bottom)
  bool from_mesh = false;
};
inline std::unordered_map<std::string, Layout> g_layouts;  // fighter id ("017") -> layout

inline void NoteModel(uint8_t* base, uint32_t m) {
  using ufc3_blood::LoadF;
  if (!m || Load32(base, m) != 0x4A424F59) return;
  const uint32_t size = Load32(base, m + 4);
  std::string id;
  const uint32_t tc = Load32(base, m + 0x24), to = Load32(base, m + 0x2C);
  for (uint32_t i = 0; i < tc && i < 256 && to < size && size - to >= (i + 1) * 16; ++i) {
    const char* t = reinterpret_cast<const char*>(base + m + 8 + to + i * 16);
    std::string name(t, strnlen(t, 16));
    const size_t cut = name.find("_trunks_c");
    if (cut != std::string::npos && cut + 9 == name.size()) {
      id = name.substr(0, cut);
      break;
    }
  }
  if (id.empty()) return;
  const uint32_t mc = Load32(base, m + 0x18), mo = Load32(base, m + 0x1C);
  if (!mc || mc > 512 || mo >= size || size - mo < mc * 184) return;
  struct V { float y, nz, u, v; };
  std::vector<V> vs;
  for (uint32_t k = 0; k < mc; ++k) {
    const uint32_t h = m + 8 + mo + k * 184;
    if (std::strncmp(reinterpret_cast<const char*>(base + h + 124), "yVFighterTrunks", 15) != 0) continue;
    const uint32_t n = Load32(base, h), pos = Load32(base, h + 104), nrm = Load32(base, h + 108), uv = Load32(base, h + 112);
    if (!n || n > 65535 || nrm < pos || nrm - pos != 28 * n + 4 || uv >= size || size - uv < 8 * n || pos >= size) continue;
    for (uint32_t j = 0; j < n; ++j) {
      const uint32_t r = m + 8 + pos + 4 + 28 * j;
      vs.push_back({LoadF(base, r + 4), LoadF(base, r + 20), LoadF(base, m + 8 + uv + 8 * j), LoadF(base, m + 8 + uv + 8 * j + 4)});
    }
  }
  if (vs.size() < 32) return;
  float ytop = 1e9f, ybot = -1e9f;
  for (const V& v : vs) ytop = std::min(ytop, v.y), ybot = std::max(ybot, v.y);
  std::vector<float> fu, fv, bandv;
  for (const V& v : vs) {
    if (v.y > ytop + 0.15f * (ybot - ytop)) continue;
    bandv.push_back(v.v);
    if (v.nz > 0.4f) fu.push_back(v.u), fv.push_back(v.v);
  }
  if (fu.size() < 6) return;
  auto pct = [](std::vector<float> x, float q) {
    std::sort(x.begin(), x.end());
    return x[std::min(x.size() - 1, static_cast<size_t>(q * (x.size() - 1) + 0.5f))];
  };
  Layout L;
  L.fu0 = pct(fu, 0.1f), L.fu1 = pct(fu, 0.9f);
  L.v0 = pct(bandv, 0.0f), L.v1 = pct(fv, 0.85f);
  // Sparse front vertices (017: 16 of them) give a thin, wide box: keep the front 0.15-0.45 wide and the band >= 0.05.
  const float c = 0.5f * (L.fu0 + L.fu1), hw = std::clamp(0.5f * (L.fu1 - L.fu0), 0.075f, 0.225f);
  L.fu0 = c - hw, L.fu1 = c + hw;
  L.v1 = std::max(L.v1, L.v0 + 0.05f);
  if (!(L.fu1 > L.fu0 + 0.05f && L.v1 > L.v0 + 0.01f && L.v1 < 0.5f)) return;
  L.from_mesh = true;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_layouts[id] = L;
  }
  REXLOG_INFO("[shorts] model {:08X} '{}': front waist u {:.3f}-{:.3f}, band v {:.3f}-{:.3f} ({} shorts verts)", m, id, L.fu0, L.fu1,
              L.v0, L.v1, vs.size());
}

// Smooth value noise in 0..1 (lattice from Hash, smoothstep blend) and two octaves of it.
inline float Noise(float x, float y, uint32_t seed) {
  const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
  const float fx = x - xi, fy = y - yi;
  auto at = [&](int a, int b) {
    return static_cast<float>(Hash(static_cast<uint32_t>(a) * 73856093u ^ static_cast<uint32_t>(b) * 19349663u ^ seed) & 1023) / 1023.0f;
  };
  const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
  const float a = at(xi, yi) + (at(xi + 1, yi) - at(xi, yi)) * sx;
  const float b = at(xi, yi + 1) + (at(xi + 1, yi + 1) - at(xi, yi + 1)) * sx;
  return a + (b - a) * sy;
}
inline float Fbm(float x, float y, uint32_t seed) { return 0.65f * Noise(x, y, seed) + 0.35f * Noise(x * 2.3f, y * 2.3f, seed + 7); }
inline float Smooth(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

// Blood amount 0..1 at texel (u, v), stage 1-3 (user: soaked, darker where it pools at the waistband; reference: real
// fights on white shorts). A soaked, irregular band at the front of the waist (fading round the sides, little at the
// back), darkest along its top edge, and wavy drips that run from its lower edge, taper and end in a heavier drop.
inline float Mask(float u, float v, const Layout& L, int stage) {
  const float st = static_cast<float>(stage) / 3.0f;
  const float cx = 0.5f * (L.fu0 + L.fu1), half = 0.5f * (L.fu1 - L.fu0) * 1.35f;
  const float front = Smooth(0.0f, 0.55f, 1.0f - std::abs(u - cx) / half);  // 1 mid-front, 0 past the sides
  const float bh = L.v1 - L.v0;
  float a = 0.0f;
  if (v >= L.v0 && v <= L.v1 + 0.35f * bh) {
    const float n = Fbm(u * 38.0f, v * 30.0f, 11);
    const float t = std::clamp((v - L.v0) / (bh * 1.35f), 0.0f, 1.0f);  // 0 at the top edge
    const float soak = front * (0.55f + 0.45f * st) + 0.12f * st;      // a little all the way round
    a = Smooth(0.35f, 0.62f, n * 0.70f + soak * 0.60f) * (1.0f - 0.45f * t) * std::min(1.0f, soak * 1.8f);
  }
  // drips: candidate every 1/60 of the width, mostly at the front, more and longer each stage
  const float cw = 1.0f / 60.0f;
  const int col0 = static_cast<int>(u / cw);
  for (int col = col0 - 1; col <= col0 + 1; ++col) {
    const uint32_t h = Hash(static_cast<uint32_t>(col) * 2654435761u + 91);
    const float r0 = static_cast<float>(h & 255) / 255.0f, r1 = static_cast<float>((h >> 8) & 255) / 255.0f,
                r2 = static_cast<float>((h >> 16) & 255) / 255.0f, r3 = static_cast<float>((h >> 24) & 255) / 255.0f;
    const float cxd = (static_cast<float>(col) + 0.5f) * cw;
    const float fr = Smooth(0.0f, 0.55f, 1.0f - std::abs(cxd - cx) / half);
    if (r0 > fr * (0.25f + 0.25f * st)) continue;  // this column has no drip (yet)
    const float top = L.v1 - 0.15f * bh;
    const float len = std::min(0.22f, bh * (0.8f + 3.2f * r1)) * (0.45f + 0.55f * st);
    const float dv = v - top;
    if (dv < 0.0f || dv > len + cw) continue;
    const float t = std::clamp(dv / len, 0.0f, 1.0f);
    const float w = cw * (0.30f + 0.28f * r2) * (1.0f - 0.40f * t) * (0.8f + 0.4f * Noise(dv * 40.0f, col * 1.7f, 9));  // tapers, uneven
    const float x = cxd + cw * 0.12f * std::sin(dv * (14.0f + 10.0f * r3) + r3 * 6.28f) + cw * 0.30f * (Noise(dv * 9.0f, col * 3.1f, 5) - 0.5f);
    float d = std::abs(u - x) / w;
    float body = d < 1.0f && dv <= len ? (1.0f - d * d) * (0.70f + 0.30f * t) : 0.0f;  // heavier towards the end
    const float drop_r = w * 1.6f, ddv = dv - len;  // the drop at the end
    const float dd = std::sqrt((u - x) * (u - x) + ddv * ddv * 0.5f) / drop_r;
    const float drop = dd < 1.0f ? (1.0f - dd * dd) : 0.0f;
    a = std::max(a, std::max(body, drop) * fr);
  }
  return std::clamp(a, 0.0f, 1.0f);
}

// RGB565 helpers.
inline void From565(uint16_t c, float o[3]) {
  o[0] = static_cast<float>((c >> 11) & 31) * (255.0f / 31.0f);
  o[1] = static_cast<float>((c >> 5) & 63) * (255.0f / 63.0f);
  o[2] = static_cast<float>(c & 31) * (255.0f / 31.0f);
}
inline uint16_t To565(const float c[3]) {
  auto q = [](float v, int bits) {
    const int m = (1 << bits) - 1;
    return static_cast<uint16_t>(std::clamp(static_cast<int>(v * m / 255.0f + 0.5f), 0, m));
  };
  return static_cast<uint16_t>((q(c[0], 5) << 11) | (q(c[1], 6) << 5) | q(c[2], 5));
}

// Blend blood into one DXT4/5 block (guest bytes, 16-bit swapped); the alpha half (gloss) stays.
inline void PaintBlock(uint8_t* g, const float amount[16]) {
  uint8_t b[16];
  for (int i = 0; i < 16; i += 2) b[i] = g[i + 1], b[i + 1] = g[i];
  const uint16_t c0 = static_cast<uint16_t>(b[8] | (b[9] << 8)), c1 = static_cast<uint16_t>(b[10] | (b[11] << 8));
  const uint32_t idx = b[12] | (b[13] << 8) | (b[14] << 16) | (static_cast<uint32_t>(b[15]) << 24);
  float p[4][3];
  From565(c0, p[0]);
  From565(c1, p[1]);
  for (int k = 0; k < 3; ++k) p[2][k] = (2 * p[0][k] + p[1][k]) / 3, p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
  float px[16][3];
  for (int i = 0; i < 16; ++i) {
    const float* s = p[(idx >> (2 * i)) & 3];
    const float a = std::clamp(amount[i], 0.0f, 1.0f);
    // multiply towards blood red (scar-stamp style), plus a little dark red so coloured cloth still shows it
    const float mul[3] = {1.0f - a * 0.45f, 1.0f - a * 0.94f, 1.0f - a * 0.94f};
    const float red[3] = {120.0f, 6.0f, 6.0f};
    for (int k = 0; k < 3; ++k) px[i][k] = s[k] * mul[k] * (1.0f - a * 0.35f) + red[k] * a * 0.35f;
  }
  // endpoints: brightest and darkest pixel by luma; 4-colour mode needs c0 > c1
  int hi = 0, lo = 0;
  auto luma = [&](int i) { return px[i][0] * 0.3f + px[i][1] * 0.59f + px[i][2] * 0.11f; };
  for (int i = 1; i < 16; ++i) {
    if (luma(i) > luma(hi)) hi = i;
    if (luma(i) < luma(lo)) lo = i;
  }
  uint16_t n0 = To565(px[hi]), n1 = To565(px[lo]);
  if (n0 < n1) std::swap(n0, n1);
  if (n0 == n1) n1 = n0 > 0 ? n0 - 1 : 0, n0 = n1 + 1;
  float q[4][3];
  From565(n0, q[0]);
  From565(n1, q[1]);
  for (int k = 0; k < 3; ++k) q[2][k] = (2 * q[0][k] + q[1][k]) / 3, q[3][k] = (q[0][k] + 2 * q[1][k]) / 3;
  uint32_t nidx = 0;
  for (int i = 0; i < 16; ++i) {
    int best = 0;
    float bd = 1e30f;
    for (int j = 0; j < 4; ++j) {
      float d = 0;
      for (int k = 0; k < 3; ++k) d += (px[i][k] - q[j][k]) * (px[i][k] - q[j][k]);
      if (d < bd) bd = d, best = j;
    }
    nidx |= static_cast<uint32_t>(best) << (2 * i);
  }
  b[8] = n0 & 255, b[9] = n0 >> 8, b[10] = n1 & 255, b[11] = n1 >> 8;
  b[12] = nidx & 255, b[13] = (nidx >> 8) & 255, b[14] = (nidx >> 16) & 255, b[15] = nidx >> 24;
  for (int i = 0; i < 16; i += 2) g[i] = b[i + 1], g[i + 1] = b[i];
}

// D3D texture of a texture object (its vtable +20, as the cut code does), or 0.
inline uint32_t D3DTexOf(PPCContext& ctx0, uint8_t* base, uint32_t obj) {
  PPCContext c = ctx0;
  c.r1.u64 = (ctx0.r1.u32 - 0x400) & ~0xFu;
  {
    PPCContext& ctx = c;  // REX_CALL_INDIRECT_FUNC works on `ctx`
    ctx.r3.u64 = obj;
    ctx.ctr.u64 = Load32(base, Load32(base, obj) + 20);
    REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  }
  const uint32_t tex = c.r3.u32;
  return tex >= 0x40000000u && tex < 0xE0000000u ? tex : 0;
}

// Every loaded shorts colour texture of the fighter ("<id>_trunks_c", "<id>_trunks_c1", ...: the attire loads its own
// copies, bc5-shorts1 painted the package's "<id>_trunks_c" and nothing showed). Texture objects resolve through the
// handle table at [0x833C82FC]+8 = {begin, ?, end}, 8 bytes per handle {handle, object}; the name is at object +16.
inline std::vector<uint32_t> FindShorts(PPCContext& ctx, uint8_t* base, uint32_t fighter) {
  std::vector<uint32_t> out;
  const uint32_t cut = Load32(base, fighter + 3780);
  if (cut < 0x40000000u || cut >= 0xE0000000u) return out;
  int id;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_cut_id.find(cut);
    if (it == g_cut_id.end()) return out;
    id = it->second;
  }  // the caller holds no lock
  char want[24];
  std::snprintf(want, sizeof(want), "%03d_trunks_c", id);
  const size_t wl = std::strlen(want);
  auto ok = [](uint32_t a) { return a >= 0x10000 && a < 0xE0000000u; };
  const uint32_t tbl = Load32(base, 0x833C82FC);
  if (!ok(tbl)) return out;
  const uint32_t begin = Load32(base, tbl + 8), end = Load32(base, tbl + 16);
  if (!ok(begin) || !ok(end) || end < begin || end - begin > 8 * 65536) return out;
  for (uint32_t e = begin; e + 8 <= end; e += 8) {
    const uint32_t obj = Load32(base, e + 4);
    if (!ok(obj)) continue;
    char name[17] = {};
    std::memcpy(name, base + obj + 16, 16);
    if (std::strncmp(name, want, 4) == 0 && std::strstr(name, "trunks") && std::strncmp(name, want, wl) != 0) {
      const uint32_t t = D3DTexOf(ctx, base, obj);  // the fighter's other shorts textures, for the bind log
      REXLOG_INFO("[shorts] fighter {:08X}: also {} object {:08X} texture {:08X} (fetch {:08X} {:08X})", fighter, name, obj, t,
                  t ? Load32(base, t + 32) : 0, t ? Load32(base, t + 36) : 0);
    }
    if (std::strncmp(name, want, wl) != 0) continue;
    // Only "<id>_trunks_c": the waist layout comes from the shorts mesh's own UVs, which _c_b (512x256) doesn't share.
    if (name[wl] != 0) continue;
    const uint32_t tex = D3DTexOf(ctx, base, obj);
    REXLOG_INFO("[shorts] fighter {:08X}: {} object {:08X} texture {:08X} (fetch {:08X} {:08X} {:08X} mips {:08X})", fighter, name,
                obj, tex, tex ? Load32(base, tex + 28) : 0, tex ? Load32(base, tex + 32) : 0, tex ? Load32(base, tex + 36) : 0,
                tex ? Load32(base, tex + 48) : 0);
    if (tex && std::find(out.begin(), out.end(), tex) == out.end()) out.push_back(tex);
  }
  if (out.empty()) REXLOG_INFO("[shorts] fighter {:08X}: no {}* texture loaded", fighter, want);
  return out;
}

inline void PaintLevel(uint8_t* base, Painted& p, uint32_t data, uint32_t w_px, uint32_t h_px, uint32_t pitch_blocks, bool tiled,
                       const Layout& L, int stage) {
  const uint32_t bw = (w_px + 3) / 4, bh = (h_px + 3) / 4;
  const uint32_t y0 = static_cast<uint32_t>(std::max(0.0f, L.v0) * bh), x0 = 0, x1 = bw;  // the band runs all the way round
  const uint32_t y1 = std::min(bh, static_cast<uint32_t>((L.v1 + 0.25f) * bh) + 1);  // longest drip (0.22) and its drop
  for (uint32_t by = y0; by < y1; ++by)
    for (uint32_t bx = x0; bx < x1; ++bx) {
      float a[16];
      bool any = false;
      for (int i = 0; i < 16; ++i) {
        const float u = (bx * 4 + (i & 3) + 0.5f) / w_px, v = (by * 4 + (i >> 2) + 0.5f) / h_px;
        a[i] = Mask(u, v, L, stage);
        any |= a[i] > 0.01f;
      }
      if (!any) continue;
      const uint32_t addr = data + (tiled ? TiledOffset(bx, by, pitch_blocks, 4) : (by * pitch_blocks + bx) * 16);
      bool seen = false;
      for (auto& s : p.saved)
        if (s.first == addr) {
          seen = true;
          std::memcpy(Host(base, addr), s.second.data(), 16);  // repaint from the clean block
          break;
        }
      if (!seen) {
        std::array<uint8_t, 16> orig;
        std::memcpy(orig.data(), Host(base, addr), 16);
        p.saved.push_back({addr, orig});
      }
      PaintBlock(Host(base, addr), a);
    }
}

inline std::unordered_map<uint32_t, int> g_stage;                 // fighter -> stage painted
inline std::unordered_map<uint32_t, std::vector<uint32_t>> g_texs;  // fighter -> his shorts textures

inline void PaintTex(uint8_t* base, uint32_t fighter, uint32_t tex, int stage, const Layout& L) {
  Painted& p = g_painted[tex];
  p.tex = tex;
  const uint32_t d0 = Load32(base, tex + 28), d1 = Load32(base, tex + 32), d2 = Load32(base, tex + 36);
  if ((d1 & 0x3F) != 0x14) {
    REXLOG_INFO("[shorts] texture {:08X}: format {:02X}, not DXT4/5: left alone", tex, d1 & 0x3F);
    return;
  }
  if (p.fetch1 && p.fetch1 != d1) {  // the texture changed under us: forget the old blocks, never write them back
    p.saved.clear();
    p.stage = 0;
  }
  if (stage <= p.stage) return;  // a texture both fighters share (mirror match) is painted once per stage
  p.fetch1 = d1;
  const bool tiled = (d0 >> 31) != 0;
  const uint32_t w = (d2 & 0x1FFF) + 1, h = ((d2 >> 13) & 0x1FFF) + 1;
  const uint32_t pitch = ((d0 >> 22) & 0x1FF) * 32;  // texels
  PaintLevel(base, p, d1 & ~0xFFFu, w, h, std::max<uint32_t>(pitch, w) / 4, tiled, L, stage);
  // mips 1 and 2 (packed one after the other at +48, each aligned to 4 KB), so it shows from further away
  uint32_t mip = Load32(base, tex + 48) & ~0xFFFu;
  for (int lv = 1; lv <= 2 && mip; ++lv) {
    const uint32_t mw = std::max(w >> lv, 4u), mh = std::max(h >> lv, 4u);
    const uint32_t mpitch = std::max<uint32_t>((mw / 4 + 31) & ~31u, 32);
    PaintLevel(base, p, mip, mw, mh, mpitch, tiled, L, stage);
    mip += (mpitch * (((mh / 4) + 31) & ~31u) * 16 + 0xFFF) & ~0xFFFu;
  }
  p.stage = stage;
  ufc3_texwatch::Add(tex);
  ufc3_texwatch::g_paints.fetch_add(1);
  REXLOG_INFO("[shorts] fighter {:08X} texture {:08X}: stage {} painted ({}x{} {} pitch {}, {} blocks kept for the restore)", fighter,
              tex, stage, w, h, tiled ? "tiled" : "linear", pitch, p.saved.size());
}

inline void Paint(PPCContext& ctx, uint8_t* base, uint32_t fighter, int stage) {
  bool look;
  Layout L;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (stage <= g_stage[fighter]) return;
    look = !g_texs.count(fighter);
    const uint32_t cut = Load32(base, fighter + 3780);
    auto it = g_cut_id.find(cut);
    char id[8] = {};
    if (it != g_cut_id.end()) std::snprintf(id, sizeof(id), "%03d", it->second);
    auto lt = g_layouts.find(id);
    if (lt != g_layouts.end()) L = lt->second;
  }
  const std::string& over = REXCVAR_GET(ufc3_shorts_blood_rect);  // debug override: fu0,v0,fu1,v1
  if (!over.empty()) std::sscanf(over.c_str(), "%f,%f,%f,%f", &L.fu0, &L.v0, &L.fu1, &L.v1);
  std::vector<uint32_t> found;
  if (look) found = FindShorts(ctx, base, fighter);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (look) g_texs[fighter] = found;
  if (look)
    REXLOG_INFO("[shorts] fighter {:08X}: waist layout {} (front u {:.3f}-{:.3f}, band v {:.3f}-{:.3f})", fighter,
                L.from_mesh ? "from the shorts mesh" : "default", L.fu0, L.fu1, L.v0, L.v1);
  for (uint32_t tex : g_texs[fighter]) PaintTex(base, fighter, tex, stage, L);
  g_stage[fighter] = stage;
}

inline void RestoreAll(uint8_t* base, const char* why) {
  std::lock_guard<std::mutex> lock(g_mutex);
  size_t n = 0;
  for (auto& [fighter, p] : g_painted) {
    if (!p.tex || Load32(base, p.tex + 32) != p.fetch1) continue;  // texture gone or reused: leave that memory alone
    for (auto& s : p.saved) std::memcpy(Host(base, s.first), s.second.data(), 16);
    n += p.saved.size();
  }
  if (n) REXLOG_INFO("[shorts] {}: {} blocks put back", why, n);
  g_painted.clear();
  g_stage.clear();
  g_texs.clear();
}
}  // namespace ufc3_shorts

// Called by blood.h: chest layers of a fighter now / the clears.
void ufc3_shorts_OnChest(PPCContext& ctx, uint8_t* base, uint32_t fighter, int chest_layers) {
  if (!ufc3_shorts::On() || chest_layers <= 0) return;
  ufc3_shorts::Paint(ctx, base, fighter, std::min(chest_layers, 3));
}
void ufc3_shorts_NoteModel(uint8_t* base, uint32_t m) {
  if (ufc3_pack::Active()) ufc3_shorts::NoteModel(base, m);
}
void ufc3_shorts_Restore(uint8_t* base, const char* why) {
  if (!ufc3_shorts::g_painted.empty() || !ufc3_shorts::g_stage.empty()) ufc3_shorts::RestoreAll(base, why);
}

// Cut object skin layers (r3 = cut, r4 = texture package, r5 = fighter id): note the id for the shorts lookup.
REX_EXTERN(__imp__sub_82C16FF8);
extern "C" REX_FUNC(sub_82C16FF8) {
  ufc3_sliders::SkipCount(0x82C16FF8);
  {
    std::lock_guard<std::mutex> lock(ufc3_shorts::g_mutex);
    ufc3_shorts::g_cut_id[ctx.r3.u32] = ctx.r5.s32;
  }
  __imp__sub_82C16FF8(ctx, base);
}
