// ufc3 - fighter portraits for the career cards (src/career_reveal.h), from the game's own menu art.
//
// Source, first found wins:
//   0. <mods_root>/career/portraits/<ID>.png: a picture made for the card (PRIDE FC video stills for the legends,
//      mods_src/career/make_legend_stills.py). Any PNG; drawn whole, its own alpha.
//   1. menu/Textures/eventinterface.mpc /root/<ID 4 digits>/00.dds: the arena-screen picture (512x512, head and
//      chest, transparent background). Every pack fighter has one (mods_src/legacy_roster/tools/eventinterface.py).
//   2. menu/Textures/charasel/fgt_<ID 3 digits>_00.tex: the select-screen render (480x720, head to thigh), top part.
//      Blank (all zero) for the Forever ports, so it only counts when it holds pixels.
// Both are Xbox 360 textures: a 0x34-byte header ('360\0', Xenos fetch constant: format in word 1, size in word 2),
// then DXT5 data, 32x32-block tiled, 16-bit byte-swapped (mods_src/legacy_roster/tools/xtex.py). Files are read from
// the mods overlay first, then the game data. No picture = no portrait.
//
// Prepare(id) decodes to RGBA8 (any thread; called when a card is queued). Texture(id, drawer) makes the ImGui
// texture on the UI thread (the overlay drawer can only upload during a direct draw; a null answer is retried on the
// next frame, like the font atlas).

#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ui/image_decode.h>
#include <rex/ui/immediate_drawer.h>

#include "ufc3_paths.h"

namespace ufc3_portrait {

struct Image {
  uint32_t w = 0, h = 0;
  std::vector<uint8_t> rgba;  // empty = no picture
  float crop_h = 1.0f;        // part of the height to show (the select render is cropped to head and chest)
};

struct Cache {
  std::mutex m;
  std::map<int, std::shared_ptr<Image>> images;
  std::map<int, std::unique_ptr<rex::ui::ImmediateTexture>> textures;  // UI thread
};
inline Cache& C() {
  static Cache c;
  return c;
}

inline uint32_t BE32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

inline std::vector<std::filesystem::path> Roots() {
  std::vector<std::filesystem::path> r;
  std::string mods = rex::cvar::GetFlagByName("mods_root");
  if (!mods.empty()) { r.push_back(rex::to_path(mods)); }
  r.push_back(ufc3_paths::GameDataRoot());
  return r;
}

inline bool ReadAt(const std::filesystem::path& p, uint64_t off, uint32_t size, std::vector<uint8_t>& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  f.seekg(std::streamoff(off));
  out.resize(size);
  f.read(reinterpret_cast<char*>(out.data()), size);
  return f.gcount() == std::streamsize(size);
}

// The leaf `path` of an MPC (node table of 40-byte entries: u32 tag, char name[32], u32 value; a tag with 0xFF in the
// top byte is a leaf of (tag & 0xFFFFFF) * 32 bytes at data start + value, else (tag & 0xFFFF) children from `value`).
inline bool MpcLeaf(const std::filesystem::path& file, const std::string& path, std::vector<uint8_t>& out) {
  std::vector<uint8_t> hdr;
  if (!ReadAt(file, 0, 16, hdr)) return false;
  uint32_t tsz = BE32(&hdr[0]), start = BE32(&hdr[8]), dstart = BE32(&hdr[12]);
  if (tsz == 0 || tsz > (64u << 20)) return false;
  std::vector<uint8_t> table;
  if (!ReadAt(file, start, tsz, table)) return false;
  const uint32_t n = tsz / 40;
  // Walk the path one name at a time ("/root/0193/00.dds").
  std::vector<std::string> parts;
  for (size_t i = 1, j; i <= path.size(); i = j + 1) {
    j = path.find('/', i);
    if (j == std::string::npos) j = path.size();
    parts.push_back(path.substr(i, j - i));
  }
  auto name = [&](uint32_t i) {
    const char* s = reinterpret_cast<const char*>(&table[i * 40 + 4]);
    return std::string(s, strnlen(s, 32));
  };
  uint32_t first = 0, count = 1;
  for (size_t k = 0; k < parts.size(); ++k) {
    bool found = false;
    for (uint32_t i = first; i < first + count && i < n; ++i) {
      if (name(i) != parts[k]) continue;
      uint32_t tag = BE32(&table[i * 40]), val = BE32(&table[i * 40 + 36]);
      if (k + 1 == parts.size()) {
        if ((tag >> 24) != 0xFF) return false;
        return ReadAt(file, uint64_t(dstart) + val, (tag & 0xFFFFFF) * 32, out);
      }
      if ((tag >> 24) == 0xFF) return false;
      first = val;
      count = tag & 0xFFFF;
      found = true;
      break;
    }
    if (!found) return false;
  }
  return false;
}

// XGAddress2DTiledOffset for a `width`-block-wide surface (xtex.py tiled_offset).
inline uint32_t TiledOffset(uint32_t x, uint32_t y, uint32_t width, uint32_t log_bpp) {
  uint32_t aligned = (width + 31) & ~31u;
  uint32_t macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << (log_bpp + 7);
  uint32_t micro = ((x & 7) + ((y & 6) << 2)) << log_bpp;
  uint32_t off = macro + ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4);
  return (((off & ~511u) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) +
          (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> log_bpp;
}

inline void DecodeBlock(const uint8_t* b, uint8_t out[16][4]) {
  // Alpha.
  uint8_t a[8] = {b[0], b[1]};
  if (a[0] > a[1]) {
    for (int i = 1; i < 7; ++i) a[i + 1] = uint8_t(((7 - i) * a[0] + i * a[1]) / 7);
  } else {
    for (int i = 1; i < 5; ++i) a[i + 1] = uint8_t(((5 - i) * a[0] + i * a[1]) / 5);
    a[6] = 0;
    a[7] = 255;
  }
  uint64_t abits = 0;
  for (int i = 0; i < 6; ++i) abits |= uint64_t(b[2 + i]) << (8 * i);
  // Colour (always 4-colour in DXT5).
  uint16_t c0 = uint16_t(b[8] | b[9] << 8), c1 = uint16_t(b[10] | b[11] << 8);
  uint8_t c[4][3];
  auto unpack = [](uint16_t v, uint8_t* o) {
    o[0] = uint8_t(((v >> 11) & 31) * 255 / 31);
    o[1] = uint8_t(((v >> 5) & 63) * 255 / 63);
    o[2] = uint8_t((v & 31) * 255 / 31);
  };
  unpack(c0, c[0]);
  unpack(c1, c[1]);
  for (int k = 0; k < 3; ++k) {
    c[2][k] = uint8_t((2 * c[0][k] + c[1][k]) / 3);
    c[3][k] = uint8_t((c[0][k] + 2 * c[1][k]) / 3);
  }
  uint32_t cbits = uint32_t(b[12]) | uint32_t(b[13]) << 8 | uint32_t(b[14]) << 16 | uint32_t(b[15]) << 24;
  for (int i = 0; i < 16; ++i) {
    const uint8_t* col = c[(cbits >> (2 * i)) & 3];
    out[i][0] = col[0];
    out[i][1] = col[1];
    out[i][2] = col[2];
    out[i][3] = a[(abits >> (3 * i)) & 7];
  }
}

// A '360\0' texture entry (DXT5 only) -> RGBA8. False for other formats or an all-zero picture.
inline bool DecodeTex(const std::vector<uint8_t>& d, size_t at, Image& img) {
  if (d.size() < at + 0x34 || std::memcmp(&d[at], "360\0", 4) != 0) return false;
  uint32_t w1 = BE32(&d[at + 0x20]), w2 = BE32(&d[at + 0x24]);
  if ((w1 & 0x3F) != 0x14) return false;
  uint32_t w = (w2 & 0x1FFF) + 1, h = ((w2 >> 13) & 0x1FFF) + 1;
  uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
  const uint8_t* data = &d[at + 0x34];
  const size_t avail = d.size() - (at + 0x34);
  img.w = bw * 4;
  img.h = bh * 4;
  img.rgba.assign(size_t(img.w) * img.h * 4, 0);
  bool any = false;
  uint8_t block[16], px[16][4];
  for (uint32_t y = 0; y < bh; ++y) {
    for (uint32_t x = 0; x < bw; ++x) {
      size_t t = size_t(TiledOffset(x, y, bw, 4)) * 16;
      if (t + 16 > avail) continue;
      for (int i = 0; i < 16; i += 2) {  // 8in16: swap each byte pair
        block[i] = data[t + i + 1];
        block[i + 1] = data[t + i];
      }
      DecodeBlock(block, px);
      for (int i = 0; i < 16; ++i) {
        uint8_t* o = &img.rgba[((size_t(y) * 4 + i / 4) * img.w + x * 4 + i % 4) * 4];
        std::memcpy(o, px[i], 4);
        any |= px[i][3] != 0;
      }
    }
  }
  if (!any) img.rgba.clear();
  return any;
}

inline std::shared_ptr<Image> Load(int id) {
  auto img = std::make_shared<Image>();
  char ei[48], cs[64];
  std::snprintf(ei, sizeof ei, "/root/%04d/00.dds", id);
  std::snprintf(cs, sizeof cs, "fgt_%03d_00.tex", id);
  std::vector<uint8_t> d;
  {
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    std::filesystem::path f = (mods.empty() ? rex::filesystem::GetExecutableFolder() / "mods" : rex::to_path(mods)) /
                              "career" / "portraits" / (std::to_string(id) + ".png");
    std::error_code ec;
    auto size = std::filesystem::file_size(f, ec);
    if (!ec && size > 0 && size <= (16u << 20) && ReadAt(f, 0, uint32_t(size), d)) {
      int w = 0, h = 0;
      img->rgba = rex::ui::DecodeImageRGBA(d.data(), d.size(), w, h);
      if (!img->rgba.empty()) {
        img->w = uint32_t(w);
        img->h = uint32_t(h);
        REXLOG_INFO("[reveal] portrait {}: {}x{} from {}", id, img->w, img->h, f.string());
        return img;
      }
      REXLOG_WARN("[reveal] portrait {}: {} is not a readable PNG", id, f.string());
    }
  }
  for (const auto& root : Roots()) {
    std::filesystem::path f = root / "DAT" / "menu" / "Textures" / "eventinterface.mpc";
    std::error_code ec;
    if (std::filesystem::is_regular_file(f, ec) && MpcLeaf(f, ei, d) && DecodeTex(d, 0, *img)) {
      REXLOG_INFO("[reveal] portrait {}: {}x{} from {} {}", id, img->w, img->h, f.string(), ei);
      return img;
    }
  }
  for (const auto& root : Roots()) {
    std::filesystem::path f = root / "DAT" / "menu" / "Textures" / "charasel" / cs;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(f, ec)) continue;
    auto size = std::filesystem::file_size(f, ec);
    if (ec || size > (8u << 20) || !ReadAt(f, 0, uint32_t(size), d)) continue;
    size_t at = 0;
    for (size_t i = 0; i + 4 <= std::min<size_t>(d.size(), 4096); ++i) {
      if (std::memcmp(&d[i], "360\0", 4) == 0) {
        at = i;
        break;
      }
    }
    if (DecodeTex(d, at, *img)) {
      img->crop_h = 0.62f;  // head to chest of the 480x720 render
      REXLOG_INFO("[reveal] portrait {}: {}x{} from {}", id, img->w, img->h, f.string());
      return img;
    }
  }
  REXLOG_INFO("[reveal] portrait {}: no picture (no eventinterface entry, blank or missing select render)", id);
  return img;
}

// Any thread: decode once per fighter.
inline std::shared_ptr<Image> Prepare(int id) {
  if (id <= 0) return nullptr;
  {
    std::lock_guard lock(C().m);
    auto it = C().images.find(id);
    if (it != C().images.end()) return it->second;
  }
  auto img = Load(id);
  std::lock_guard lock(C().m);
  return C().images.emplace(id, img).first->second;
}

// UI thread: the ImGui texture for a prepared picture (nullptr while it can't be made yet, or when there is none).
inline rex::ui::ImmediateTexture* Texture(int id, rex::ui::ImmediateDrawer* drawer, const Image** info) {
  if (id <= 0 || !drawer) return nullptr;
  std::shared_ptr<Image> img;
  {
    std::lock_guard lock(C().m);
    auto it = C().images.find(id);
    if (it == C().images.end() || !it->second || it->second->rgba.empty()) return nullptr;
    img = it->second;
  }
  *info = img.get();
  auto& tex = C().textures[id];
  if (!tex) tex = drawer->CreateTexture(img->w, img->h, rex::ui::ImmediateTextureFilter::kLinear, false, img->rgba.data());
  return tex.get();
}

inline void Shutdown() { C().textures.clear(); }

}  // namespace ufc3_portrait
