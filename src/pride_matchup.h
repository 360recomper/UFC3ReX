// ufc3 - PRIDE matchup screen lines at the PRIDE venues (QUEUE PV-MATCHUP-OVERLAY, owner FINAL-LIST 1+2).
//
// The PRIDE match-up screen (hud_matchup_prd, HUD class vtable 0x8214E5C8) shows each fighter's render on the venue's
// backdrop movie (prd_mtchup_op/rp, PV-MATCHUP-MOVIES) with the game's name plate, country plate and VS sprite. At
// venues 56 + 57 (PRIDE GP 2003 look, mockup M2) and 58 (PRIDE FC look, M4) those plates are replaced by host-drawn
// lines like the PS2 PRIDE games: per fighter the katakana/kanji name, the romaji name, his style and his flag
// (FC: dark name bars + the PRIDE FC logo in the middle). The fighters' renders stay the game's, at their size.
//
// Game side:
//   - sub_82D3C480 (the HUD's set-data call, vtable slot 0xE8) fills the text records under [hud+292] (84 bytes
//     each, +68 text buffer, UTF-16BE): PRIDE branch (rule byte 1/2) = record 13/14 corner 0 name, 11/12 corner 1
//     name, 3 corner 0 country, 1 corner 1 country. After it runs at 56/57/58 we keep those strings (fallback for a
//     fighter not in the table below), empty the six records, and publish the screen.
//   - The plate / VS textures are blank in <mods>/DAT/hud/v<id>/ovl/hud_matchup_prd.pac
//     (mods_src/venues/tools/era_mat/hud/make_matchup_overlay.py): venues.h RedirectHud loads that copy only while
//     this overlay is on and the drawer and UI-thread poster are available.
//   - Shown while the HUD object still has its vtable and its draw bit (+280 & 0x2000, clock_hide.h); read from the
//     UI thread each frame (a stale pointer fails the vtable check). Fades in after the renders' slide-in, out when
//     the layout sets its closing bit 0x0200 (the screen dims from there; runs pvmo-56c/57/58).
// Art: <mods>/pride_vibe/matchup_art.rgba + .txt (flags from the PS2 GP 2003 disc, PRIDE FC logo, and the table's
// katakana/kanji baked from Yu Gothic Bold as glyph cells). Latin lines use the career reveal fonts.
// --ufc3_trace_pride_matchup logs the screen, its strings and the draw-bit changes.

#pragma once

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_dialog.h>

#include "career_reveal.h"
#include "venues.h"

// ufc3_pride_matchup_overlay (on/off) is defined in venues.h (its HUD redirect reads it).
REXCVAR_DEFINE_BOOL(ufc3_trace_pride_matchup, false, "ufc3", "Log the PRIDE matchup overlay");
REXCVAR_DEFINE_INT32(ufc3_pride_matchup_delay_ms, 750, "ufc3",
                     "PRIDE matchup overlay: wait after the screen appears (its zoom-in) before fading the lines in");

namespace ufc3_pride_mu {

constexpr uint32_t kHudVt = 0x8214E5C8;   // hud_matchup_prd HUD class
constexpr uint32_t kElems = 292;          // [hud+292] = text records
constexpr uint32_t kRec = 84, kRecText = 68;
constexpr uint32_t kFlags = 280;          // u16 HUD object flags
constexpr uint16_t kDrawBit = 0x2000;
constexpr uint16_t kClosing = 0x0200;     // set ~0.25 s before the screen goes, as it dims (B100 -> B700/B200 -> 8A00)
constexpr uint32_t kSettings = 0x83541FE0, kCornerBytes = 20712, kRuleByte = kSettings + 0x32922;
constexpr int kLeftCorner = 1;            // PRIDE puts corner 1 on the left plate (run pvmm-56c: blue 301 left)

struct Fighter {
  int id;
  const char* kana;    // UTF-8 katakana / kanji (PS2 PRIDE spelling where the discs have one)
  const char* romaji;  // as the GP 2003 screen writes it (FC upper-cases it)
  const char* style;
  const char* flag;    // matchup_art.txt flag_<code>
};

// The PRIDE roster (301-336, 338) and the imports that can fight in PRIDE mode.
inline const Fighter kFighters[] = {
    {301, "アントニオ・ホドリゴ・ノゲイラ", "Antonio Rodrigo Nogueira", "JIU-JITSU", "BRA"},
    {302, "ドン・フライ", "Don Frye", "WRESTLING", "USA"},
    {303, "マーク・コールマン", "Mark Coleman", "WRESTLING", "USA"},
    {304, "ミルコ・クロコップ", "Mirko Cro Cop", "KICK-BOXING", "CRO"},
    {305, "デニス・カーン", "Denis Kang", "JIU-JITSU", "FRA"},
    {306, "ダン・スバーン", "Dan Severn", "WRESTLING", "USA"},
    {307, "ボブ・サップ", "Bob Sapp", "FREESTYLE", "USA"},
    {308, "イエンス・パルヴァー", "Jens Pulver", "BOXING", "USA"},
    {309, "アンデウソン・シウバ", "Anderson Silva", "MUAY-THAI", "BRA"},
    {310, "ゲーリー・グッドリッジ", "Gary Goodridge", "KICK-BOXING", "CAN"},
    {311, "ムリーロ・ブスタマンチ", "Murilo Bustamante", "JIU-JITSU", "BRA"},
    {312, "マーク・ハント", "Mark Hunt", "KICK-BOXING", "NZL"},
    {313, "ギルバート・アイブル", "Gilbert Yvel", "KICK-BOXING", "NED"},
    {314, "パウロ・フィリョ", "Paulo Filho", "JIU-JITSU", "BRA"},
    {315, "郷野 聡寛", "Akihiro Gono", "SHOOTO", "JPN"},
    {316, "ケビン・ランデルマン", "Kevin Randleman", "WRESTLING", "USA"},
    {317, "ヒース・ヒーリング", "Heath Herring", "FREESTYLE", "USA"},
    {318, "長南 亮", "Ryo Chonan", "JUDO", "JPN"},
    {319, "ヴァンダレイ・シウバ", "Wanderlei Silva", "MUAY-THAI", "BRA"},
    {320, "ダン・ヘンダーソン", "Dan Henderson", "WRESTLING", "USA"},
    {321, "マウリシオ・ショーグン", "Mauricio Shogun", "MUAY-THAI", "BRA"},
    {322, "クイントン・ジャクソン", "Quinton Jackson", "WRESTLING", "USA"},
    {323, "カーロス・ニュートン", "Carlos Newton", "JIU-JITSU", "CAN"},
    {324, "五味 隆典", "Takanori Gomi", "SHOOTO", "JPN"},
    {325, "フィル・バローニ", "Phil Baroni", "WRESTLING", "USA"},
    {326, "中村 和裕", "Kazuhiro Nakamura", "JUDO", "JPN"},
    {327, "ホイス・グレイシー", "Royce Gracie", "JIU-JITSU", "BRA"},
    {328, "ヴィトー・ベウフォート", "Vitor Belfort", "JIU-JITSU", "BRA"},
    {329, "ソクジュ", "Sokoudjou", "JUDO", "CMR"},
    {330, "マーカス・アウレリオ", "Marcus Aurelio", "JIU-JITSU", "BRA"},
    {331, "アントニオ・ホジェリオ・ノゲイラ", "Antonio Rogerio Nogueira", "BOXING", "BRA"},
    {332, "チャック・リデル", "Chuck Liddell", "KICK-BOXING", "USA"},
    {333, "ムリーロ・ニンジャ", "Murilo Ninja", "MUAY-THAI", "BRA"},
    {334, "エメリヤーエンコ・ヒョードル", "Fedor Emelianenko", "SAMBO", "RUS"},
    {335, "桜庭 和志", "Kazushi Sakuraba", "PRO-WRESTLING", "JPN"},
    {336, "高山 善廣", "Yoshihiro Takayama", "PRO-WRESTLING", "JPN"},
    {338, "ホイス・グレイシー", "Royce Gracie", "JIU-JITSU", "BRA"},
    {346, "ホイス・グレイシー", "Royce Gracie", "JIU-JITSU", "BRA"},
    {200, "マーク・コールマン", "Mark Coleman", "WRESTLING", "USA"},
    {202, "ケビン・ランデルマン", "Kevin Randleman", "WRESTLING", "USA"},
    {263, "バス・ルッテン", "Bas Rutten", "KICK-BOXING", "NED"},
    {270, "ホイス・グレイシー", "Royce Gracie", "JIU-JITSU", "BRA"},
    {271, "ケン・シャムロック", "Ken Shamrock", "SHOOTFIGHTING", "USA"},
    {272, "ケン・シャムロック", "Ken Shamrock", "SHOOTFIGHTING", "USA"},
    {273, "フランク・シャムロック", "Frank Shamrock", "SHOOTFIGHTING", "USA"},
    {275, "マイク・タイソン", "Mike Tyson", "BOXING", "USA"},
    {276, "マイク・タイソン", "Mike Tyson", "BOXING", "USA"},
    {277, "ランディ・クートゥア", "Randy Couture", "WRESTLING", "USA"},
    {278, "ランディ・クートゥア", "Randy Couture", "WRESTLING", "USA"},
};

inline const Fighter* Find(int id) {
  for (const Fighter& f : kFighters)
    if (f.id == id) return &f;
  return nullptr;
}

// Game country text -> flag code (fighters not in the table).
inline std::string FlagOfCountry(const std::string& c) {
  static const std::pair<const char*, const char*> kMap[] = {
      {"BRAZIL", "BRA"},      {"USA", "USA"},       {"CROATIA", "CRO"},     {"JAPAN", "JPN"},
      {"RUSSIA", "RUS"},      {"NETHERLANDS", "NED"}, {"THE NETHERLANDS", "NED"}, {"NEW ZEALAND", "NZL"},
      {"CANADA", "CAN"},      {"FRANCE", "FRA"},    {"CAMEROON", "CMR"},    {"UK", "ENG"},
      {"ENGLAND", "ENG"},     {"AUSTRALIA", "AUS"}, {"CUBA", "CUB"},        {"CHINA", "CHN"},
      {"ARMENIA", "ARM"},     {"BELARUS", "BLR"},   {"GERMANY", "GER"},     {"SOUTH KOREA", "KOR"},
      {"KOREA", "KOR"}};
  std::string u;
  for (char ch : c) u += char(std::toupper(static_cast<unsigned char>(ch)));
  for (auto& [k, v] : kMap)
    if (u == k) return v;
  return {};
}

// ---- published state (game thread writes, UI thread reads) -----------------------------------------------------

struct Side {
  std::string kana, romaji, style, flag;
};

struct Screen {
  uint32_t hud = 0;
  bool fc = false;   // 58: PRIDE FC layout, else GP 2003
  Side side[2];      // 0 = left plate, 1 = right
  std::chrono::steady_clock::time_point made;
};

struct Art {
  uint32_t w = 0, h = 0;
  std::vector<uint8_t> rgba;
  std::map<std::string, ImVec4> cells;  // x, y, w, h in pixels
  struct Glyph {
    ImVec4 cell;
    float adv, ox, oy;  // at glyph_px: advance, the cell's offset from the pen (line top)
  };
  std::map<uint32_t, Glyph> glyphs;     // kana / kanji (g_<hex>)
  float glyph_px = 96;
  bool tried = false;
};

struct State {
  std::mutex m;
  Screen screen;
  bool live = false;
  std::atomic<bool> posted{false};
  Art art;
  std::unique_ptr<rex::ui::ImmediateTexture> tex;  // UI thread
  std::unique_ptr<rex::ui::ImmediateTexture> gpPoster;
  bool gpPosterTried = false;
  std::vector<uint8_t> gpPixels;
  unsigned gpUploadAttempts = 0;
  ImFont* lat = nullptr;
};
inline State& S() {
  static State s;
  return s;
}

inline bool Trace() { return REXCVAR_GET(ufc3_trace_pride_matchup); }

inline uint32_t L32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}
inline uint16_t L16(const uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, base + a, 2);
  return __builtin_bswap16(v);
}

inline void PutUtf8(std::string& out, uint32_t c) {
  if (c < 0x80) {
    out += char(c);
  } else if (c < 0x800) {
    out += char(0xC0 | (c >> 6));
    out += char(0x80 | (c & 0x3F));
  } else {
    out += char(0xE0 | (c >> 12));
    out += char(0x80 | ((c >> 6) & 0x3F));
    out += char(0x80 | (c & 0x3F));
  }
}

// Next code point of a UTF-8 string (BMP only, which is all the table and the game's text use).
inline uint32_t NextUtf8(const char*& p) {
  const uint8_t* s = reinterpret_cast<const uint8_t*>(p);
  uint32_t c = s[0];
  int n = 1;
  if (c >= 0xE0 && s[1] && s[2]) {
    c = (c & 0x0F) << 12 | (s[1] & 0x3F) << 6 | (s[2] & 0x3F);
    n = 3;
  } else if (c >= 0xC0 && s[1]) {
    c = (c & 0x1F) << 6 | (s[1] & 0x3F);
    n = 2;
  }
  p += n;
  return c;
}

inline std::string GuestText(const uint8_t* base, uint32_t p) {
  std::string out;
  if (!p) return out;
  for (int i = 0; i < 128; ++i) {
    uint16_t c = L16(base, p + 2 * i);
    if (!c) break;
    PutUtf8(out, c);
  }
  return out;
}

inline std::string Title(const std::string& s) {  // "ANTONIO NOGUEIRA" -> "Antonio Nogueira"
  std::string o = s;
  bool start = true;
  for (char& ch : o) {
    unsigned char u = static_cast<unsigned char>(ch);
    if (u < 0x80 && std::isalpha(u)) {
      ch = char(start ? std::toupper(u) : std::tolower(u));
      start = false;
    } else {
      start = u == ' ' || u == '-';
    }
  }
  return o;
}

inline std::string Upper(const std::string& s) {
  std::string o = s;
  for (char& ch : o)
    if (static_cast<unsigned char>(ch) < 0x80) ch = char(std::toupper(static_cast<unsigned char>(ch)));
  return o;
}

inline std::filesystem::path ModsRoot() {
  std::string mods = rex::cvar::GetFlagByName("mods_root");
  return mods.empty() ? rex::filesystem::GetExecutableFolder() / "mods" : rex::to_path(mods);
}

inline bool LoadArt(Art& a) {
  if (a.tried) return !a.rgba.empty();
  a.tried = true;
  std::filesystem::path d = rex::to_path(rex::cvar::GetFlagByName("mods_root")) / "pride_vibe";
  std::ifstream f(d / "matchup_art.rgba", std::ios::binary);
  char hdr[12] = {};
  if (!f.read(hdr, 12) || std::memcmp(hdr, "RGBA", 4) != 0) return false;
  std::memcpy(&a.w, hdr + 4, 4);
  std::memcpy(&a.h, hdr + 8, 4);
  if (!a.w || !a.h || a.w > 4096 || a.h > 4096) return false;
  a.rgba.resize(size_t(a.w) * a.h * 4);
  if (!f.read(reinterpret_cast<char*>(a.rgba.data()), std::streamsize(a.rgba.size()))) {
    a.rgba.clear();
    return false;
  }
  std::ifstream t(d / "matchup_art.txt");
  std::string line;
  while (std::getline(t, line)) {
    std::istringstream ls(line);
    std::string name;
    float x, y, w, h, adv, ox, oy;
    if (!(ls >> name)) continue;
    if (name == "glyph_px") {
      ls >> a.glyph_px;
      continue;
    }
    if (!(ls >> x >> y >> w >> h)) continue;
    if (name.rfind("g_", 0) == 0 && (ls >> adv >> ox >> oy))
      a.glyphs[uint32_t(std::stoul(name.substr(2), nullptr, 16))] = {{x, y, w, h}, adv, ox, oy};
    else
      a.cells[name] = {x, y, w, h};
  }
  REXLOG_INFO("[pride-mu] art {}x{}, {} cells, {} glyphs", a.w, a.h, a.cells.size(), a.glyphs.size());
  return true;
}

// 56/57 -> GP, 58 -> FC, else 0.
inline int VenueLayout(uint8_t* base) {
  std::string dir = ufc3_venues::VenueMediaDir(base);
  if (dir == "v56" || dir == "v57") return 1;
  if (dir == "v58") return 2;
  return 0;
}

inline bool OverlayVenue(int id) { return id >= 56 && id <= 58; }

// ---- drawing (UI thread) ---------------------------------------------------------------------------------------

struct Frame {  // the game's 16:9 picture in 1920x1080 units
  float x0, y0, k;
  ImVec2 P(float x, float y) const { return {x0 + x * k, y0 + y * k}; }
};

struct TextStyle {
  ImFont* font;
  float size;          // 1920x1080 units
  float track = 0;     // extra units between glyphs
  ImU32 col = IM_COL32_WHITE;
  float stroke = 0;    // units
  ImU32 stroke_col = IM_COL32_BLACK;
  float shadow = 0;    // offset in units (0 = none)
  float shadow_a = 0.7f;
};

// Tracked width and the ink top (glyph Y0 below the line top), in pixels at `px`.
inline void Measure(ImFont* f, float px, float track_px, const std::string& s, float* w, float* ink_top) {
  ImFontBaked* b = f->GetFontBaked(f->LegacySize);
  float k = px / f->LegacySize;
  float x = 0, top = 1e9f;
  int n = 0;
  for (const char* p = s.c_str(); *p;) {
    uint32_t c = NextUtf8(p);
    ImFontGlyph* g = b ? b->FindGlyph(ImWchar(c)) : nullptr;
    if (!g) continue;
    if (c != ' ') top = std::min(top, g->Y0 * k);
    x += g->AdvanceX * k + track_px;
    ++n;
  }
  *w = n ? x - track_px : 0;
  *ink_top = top < 1e8f ? top : 0;
}

inline void Run(ImDrawList* dl, ImFont* f, float px, float track_px, ImVec2 pos, ImU32 col, const std::string& s) {
  ImFontBaked* b = f->GetFontBaked(f->LegacySize);
  float k = px / f->LegacySize;
  char one[4];
  for (const char* p = s.c_str(); *p;) {
    const char* start = p;
    uint32_t c = NextUtf8(p);
    size_t n = size_t(p - start);
    std::memcpy(one, start, n);
    one[n] = 0;
    dl->AddText(f, px, pos, col, one);
    ImFontGlyph* g = b ? b->FindGlyph(ImWchar(c)) : nullptr;
    pos.x += (g ? g->AdvanceX * k : px * 0.5f) + track_px;
  }
}

inline ImU32 WithAlpha(ImU32 c, float a) {
  uint32_t al = uint32_t(float((c >> IM_COL32_A_SHIFT) & 0xFF) * a + 0.5f);
  return (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
}

// Draws `s` with its ink top at y (units), anchored by `align` (0 left at x, 0.5 centred on x, 1 right at x), shrunk
// to max_w units. Returns the width used in units.
inline float Line(ImDrawList* dl, const Frame& fr, const TextStyle& ts, float x, float y, float align, float max_w,
                  const std::string& s, float alpha) {
  if (s.empty() || !ts.font) return 0;
  float px = ts.size * fr.k, track = ts.track * fr.k, w, top;
  Measure(ts.font, px, track, s, &w, &top);
  if (max_w > 0 && w > max_w * fr.k) {
    float q = max_w * fr.k / w;
    px *= q;
    track *= q;
    Measure(ts.font, px, track, s, &w, &top);
  }
  ImVec2 at = fr.P(x, y);
  at.x = std::floor(at.x - w * align);
  at.y = std::floor(at.y - top);
  if (ts.shadow > 0) {
    float o = ts.shadow * fr.k;
    ImU32 sc = IM_COL32(0, 0, 0, int(255 * ts.shadow_a * alpha * 0.5f));
    Run(dl, ts.font, px, track, {at.x + o, at.y + o}, sc, s);
    Run(dl, ts.font, px, track, {at.x + o * 1.5f, at.y + o * 1.5f}, sc, s);
  }
  if (ts.stroke > 0) {
    float r = std::max(1.0f, ts.stroke * fr.k);
    ImU32 sc = WithAlpha(ts.stroke_col, alpha);
    for (int i = 0; i < 8; ++i) {
      float a = float(i) * 3.14159265f / 4;
      Run(dl, ts.font, px, track, {at.x + r * std::cos(a), at.y + r * std::sin(a)}, sc, s);
    }
  }
  Run(dl, ts.font, px, track, at, WithAlpha(ts.col, alpha), s);
  return w / fr.k;
}

// Kana / kanji line from the art's glyph cells (the ImGui atlas can't take a Japanese font: make_matchup_overlay.py),
// same contract as Line().
inline float KanaLine(ImDrawList* dl, const Frame& fr, const TextStyle& ts, float x, float y, float align, float max_w,
                      const std::string& s, float alpha) {
  State& st = S();
  if (s.empty() || !st.tex || st.art.glyphs.empty()) return 0;
  std::vector<const Art::Glyph*> gs;
  for (const char* p = s.c_str(); *p;) {
    auto it = st.art.glyphs.find(NextUtf8(p));
    if (it != st.art.glyphs.end()) gs.push_back(&it->second);
  }
  if (gs.empty()) return 0;
  // kx/ky: a line wider than max_w is squeezed sideways only (the mockup's long names keep their height)
  float ky = ts.size * fr.k / st.art.glyph_px, kx = ky, track = ts.track * fr.k, w = 0, top = 1e9f;
  for (const Art::Glyph* g : gs) {
    w += g->adv * kx + track;
    if (g->cell.w > 1) top = std::min(top, g->oy * ky);
  }
  w -= track;
  if (max_w > 0 && w > max_w * fr.k) {
    float q = max_w * fr.k / w;
    kx *= q;
    track *= q;
    w = max_w * fr.k;
  }
  ImVec2 at = fr.P(x, y);
  at.x = std::floor(at.x - w * align);
  at.y = std::floor(at.y - (top < 1e8f ? top : 0));
  ImTextureID tex = reinterpret_cast<ImTextureID>(st.tex.get());
  auto run = [&](ImVec2 o, ImU32 col) {
    float px = at.x + o.x;
    for (const Art::Glyph* g : gs) {
      if (g->cell.w > 1) {
        ImVec2 p0(px + g->ox * kx, at.y + o.y + g->oy * ky);
        ImVec2 p1(p0.x + g->cell.z * kx, p0.y + g->cell.w * ky);
        ImVec2 uv0(g->cell.x / st.art.w, g->cell.y / st.art.h);
        ImVec2 uv1((g->cell.x + g->cell.z) / st.art.w, (g->cell.y + g->cell.w) / st.art.h);
        dl->AddImage(tex, p0, p1, uv0, uv1, col);
      }
      px += g->adv * kx + track;
    }
  };
  if (ts.shadow > 0) {
    float o = ts.shadow * fr.k;
    ImU32 sc = IM_COL32(0, 0, 0, int(255 * ts.shadow_a * alpha * 0.5f));
    run({o, o}, sc);
    run({o * 1.5f, o * 1.5f}, sc);
  }
  if (ts.stroke > 0) {
    float r = std::max(1.0f, ts.stroke * fr.k);
    for (int i = 0; i < 8; ++i) {
      float a = float(i) * 3.14159265f / 4;
      run({r * std::cos(a), r * std::sin(a)}, WithAlpha(ts.stroke_col, alpha));
    }
  }
  run({0, 0}, WithAlpha(ts.col, alpha));
  return w / fr.k;
}

// A cell of the art atlas, `h` units tall at (x, y); crop_w = part of the cell's width (plain flag = 36/44).
inline float Picture(ImDrawList* dl, const Frame& fr, const std::string& cell, float x, float y, float h, float alpha,
                     float crop_w = 1.0f) {
  State& st = S();
  auto it = st.art.cells.find(cell);
  if (it == st.art.cells.end() || !st.tex) return 0;
  ImVec4 c = it->second;
  float cw = c.z * crop_w, w = h * cw / c.w;
  ImVec2 uv0(c.x / st.art.w, c.y / st.art.h), uv1((c.x + cw) / st.art.w, (c.y + c.w) / st.art.h);
  dl->AddImage(reinterpret_cast<ImTextureID>(st.tex.get()), fr.P(x, y), fr.P(x + w, y + h), uv0, uv1,
               IM_COL32(255, 255, 255, int(255 * alpha)));
  return w;
}

inline float PictureWidth(const std::string& cell, float h, float crop_w = 1.0f) {
  auto it = S().art.cells.find(cell);
  return it == S().art.cells.end() ? 0 : h * it->second.z * crop_w / it->second.w;
}

// PRIDE GP 2003 (mockup M2): katakana, spaced romaji, style + flag with its code strip.
inline void DrawGp(ImDrawList* dl, const Frame& fr, const Screen& sc, float a) {
  State& st = S();
  ImFont* style_font = ufc3_reveal::S().head ? ufc3_reveal::S().head : st.lat;
  for (int i = 0; i < 2; ++i) {
    const Side& s = sc.side[i];
    float cx = i == 0 ? 520.0f : 1410.0f;
    int n = 0;
    for (const char* p = s.kana.c_str(); *p; NextUtf8(p)) ++n;
    TextStyle kana{nullptr, 92, n < 8 ? 10.0f : 0.0f, IM_COL32_WHITE, 2, IM_COL32(120, 20, 0, 255), 4, 0.7f};
    KanaLine(dl, fr, kana, cx, 585, 0.5f, 820, s.kana, a);
    TextStyle rom{st.lat, 54, 13, IM_COL32_WHITE, 1, IM_COL32(90, 10, 0, 255), 3, 0.7f};
    Line(dl, fr, rom, cx, 695, 0.5f, 820, s.romaji, a);
    TextStyle sty{style_font, 46, 3, IM_COL32_WHITE, 0, 0, 3, 0.6f};
    std::string cell = "flag_" + s.flag;
    float fw = s.flag.empty() ? 0 : PictureWidth(cell, 66);
    float sw = 0, top;
    if (!s.style.empty() && style_font) {
      Measure(style_font, sty.size * fr.k, sty.track * fr.k, s.style, &sw, &top);
      sw /= fr.k;
    }
    const float gap = (sw > 0 && fw > 0) ? 46 : 0;
    float x = cx - (sw + gap + fw) * 0.5f;
    if (i == 0) {  // style then flag (ref: PRO-WRESTLING [JPN])
      Line(dl, fr, sty, x, 772, 0, 0, s.style, a);
      if (fw > 0) Picture(dl, fr, cell, x + sw + gap, 760, 66, a);
    } else {       // flag then style (ref: [BRA] MUAY-THAI)
      if (fw > 0) Picture(dl, fr, cell, x, 760, 66, a);
      Line(dl, fr, sty, x + fw + gap, 772, 0, 0, s.style, a);
    }
  }
}

inline void BarFc(ImDrawList* dl, const Frame& fr, float x0, float x1, float y, float h, float a) {
  auto c = [&](int r, int g, int b, int al) { return IM_COL32(r, g, b, int(al * a)); };
  dl->AddRectFilledMultiColor(fr.P(x0, y), fr.P(x1, y + h), c(24, 32, 40, 225), c(24, 32, 40, 225), c(5, 6, 8, 225),
                              c(5, 6, 8, 225));
  dl->AddRectFilled(fr.P(x0, y), fr.P(x1, y + 5), c(200, 205, 210, 255));
  dl->AddRectFilled(fr.P(x0, y + 1), fr.P(x1, y + 2), c(250, 250, 250, 255));
  dl->AddRectFilled(fr.P(x0, y + h - 6), fr.P(x1, y + h), c(150, 155, 160, 255));
}

// PRIDE FC (mockup M4): dark name bars, big spaced romaji, katakana line, flag + style; PRIDE FC logo in the middle.
inline void DrawFc(ImDrawList* dl, const Frame& fr, const Screen& sc, float a) {
  State& st = S();
  for (int i = 0; i < 2; ++i) {
    const Side& s = sc.side[i];
    float x0 = i == 0 ? 0.0f : 1060.0f, x1 = i == 0 ? 880.0f : 1920.0f, cx = i == 0 ? 420.0f : 1500.0f;
    BarFc(dl, fr, x0, x1, 760, 300, a);
    TextStyle rom{st.lat, 66, 16, IM_COL32_WHITE, 2, IM_COL32_BLACK};
    Line(dl, fr, rom, cx, 790, 0.5f, 780, Upper(s.romaji), a);
    int n = 0;
    for (const char* p = s.kana.c_str(); *p; NextUtf8(p)) ++n;
    TextStyle kana{nullptr, 52, n < 8 ? 14.0f : 4.0f, IM_COL32_WHITE};
    KanaLine(dl, fr, kana, cx, 880, 0.5f, 640, s.kana, a);
    float lx = i == 0 ? x0 + 70 : x0 + 100;
    float fw = s.flag.empty() ? 0 : Picture(dl, fr, "flag_" + s.flag, lx, 960, 60, a, 36.0f / 44.0f);
    std::string style = s.style == "MUAY-THAI" ? "MUAY THAI" : s.style;
    TextStyle sty{st.lat, 58, 14, IM_COL32_WHITE, 1, IM_COL32_BLACK};
    Line(dl, fr, sty, fw > 0 ? lx + fw + 22 : lx, 962, 0, 600, style, a);
  }
  float lw = PictureWidth("logo_fc", 1) > 0 ? 330 / PictureWidth("logo_fc", 1) : 0;
  if (lw > 0) Picture(dl, fr, "logo_fc", 960 - 165, 845, lw, a);
}

inline float Ease(float v) { return v <= 0 ? 0 : (v >= 1 ? 1 : v * v * (3 - 2 * v)); }

class MatchupDialog final : public rex::ui::ImGuiDialog {
 private:
  bool closed_by_draw_ = false;

 public:
  explicit MatchupDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}

 protected:
  void OnClose() override {
    if (!closed_by_draw_) S().posted = false;
  }

  void OnDraw(ImGuiIO& io) override {
    State& st = S();
    Screen sc;
    {
      std::lock_guard lock(st.m);
      if (!st.live) {
        Close();
        return;
      }
      sc = st.screen;
    }
    // The HUD object: still the match-up class and drawn?
    uint8_t* mem = REX_KERNEL_MEMORY()->virtual_membase();
    const bool alive = sc.hud && L32(mem, sc.hud) == kHudVt;
    const uint16_t flags = alive ? L16(mem, sc.hud + kFlags) : 0;
    const bool drawn = alive && (flags & kDrawBit) && !(flags & kClosing);
    auto now = std::chrono::steady_clock::now();
    if (drawn != was_drawn_ || flags != last_flags_) {
      if (Trace())
        REXLOG_INFO("[pride-mu] hud {:08X}: alive {} flags {:04X} at {} ms", sc.hud, alive, flags,
                    std::chrono::duration_cast<std::chrono::milliseconds>(now - sc.made).count());
      last_flags_ = flags;
    }
    if (drawn && !was_drawn_) shown_ = now;
    if (!drawn && was_drawn_) hidden_ = now;
    was_drawn_ = drawn;
    float a;
    if (drawn) {
      float t = std::chrono::duration<float>(now - shown_).count() - REXCVAR_GET(ufc3_pride_matchup_delay_ms) / 1000.0f;
      a = Ease(t / 0.25f);
      ever_ = ever_ || a > 0;
    } else {
      a = ever_ ? 1.0f - Ease(std::chrono::duration<float>(now - hidden_).count() / 0.2f) : 0;
      // gone (or never shown within 60 s): end the screen
      if ((ever_ && a <= 0) || !alive || now - sc.made > std::chrono::seconds(60)) {
        std::lock_guard lock(st.m);
        if (st.screen.made != sc.made) return;  // a newer screen was published since the copy: keep this dialog for it
        if (st.screen.hud == sc.hud) st.live = false;
        st.posted = false;  // under the lock Publish uses: a screen published after this posts a new dialog
        closed_by_draw_ = true;
        Close();
        return;
      }
    }
    if (a <= 0) return;
    if (!st.tex && !st.art.rgba.empty() && ufc3_reveal::S().immediate)
      st.tex = ufc3_reveal::S().immediate->CreateTexture(st.art.w, st.art.h, rex::ui::ImmediateTextureFilter::kLinear,
                                                         false, st.art.rgba.data());
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (W < 16 || H < 16) return;
    Frame fr;
    fr.k = std::min(W / 1920.0f, H / 1080.0f);
    fr.x0 = (W - 1920 * fr.k) * 0.5f;
    fr.y0 = (H - 1080 * fr.k) * 0.5f;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({W, H});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    const ImGuiWindowFlags wf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##pride_matchup", nullptr, wf)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      if (sc.fc)
        DrawFc(dl, fr, sc, a);
      else
        DrawGp(dl, fr, sc, a);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
  }

 private:
  bool was_drawn_ = false, ever_ = false;
  uint16_t last_flags_ = 0xFFFF;
  std::chrono::steady_clock::time_point shown_{}, hidden_{};
};

// ---- game thread -----------------------------------------------------------------------------------------------

inline bool OverlayAvailable() {
  const auto& rs = ufc3_reveal::S();
  return REXCVAR_GET(ufc3_pride_matchup_overlay) && rs.drawer && rs.post;
}

inline void Publish(PPCContext& ctx, uint8_t* base, uint32_t hud) {
  if (hud && L32(base,hud)==kHudVt) ufc3_jukebox::StopForMatchup();
  if (!OverlayAvailable() || !hud) return;
  uint8_t rule = base[kRuleByte];
  if (rule != 1 && rule != 2) return;
  int layout = VenueLayout(base);
  unsigned fieldCount=0;
  const auto tour=L32(base,0x8335D5B8),mode=L32(base,0x83574A00);
  if(tour && mode && L32(base,hud)==kHudVt && base[mode+12]==8 &&
     (!layout || (layout==1 && ufc3_venues::VenueMediaDir(base)=="v56"))){
    auto field=gp_open::read(tour);
    if(field.generation && gp_open::readyTitle.load()==field.generation &&
       L32(base,tour+12)==1 && gp_open::allow(8,L32(base,kSettings+0x32914),0,L32(base,tour+20),
       L32(base,kSettings+0x32930),L32(base,kSettings+0x32934),1) &&
       gp_open::valid(field,L32(base,kSettings+kCornerBytes)/100,L32(base,kSettings)/100))
       fieldCount=field.count;
  }
  if(fieldCount){
    {auto& st=S();std::lock_guard guard(st.m);LoadArt(st.art);}
    gp_open::beginTitle(fieldCount);
    return;
  }
  if (!layout) return;
  uint32_t el = L32(base, hud + kElems);
  if (!el) return;
  auto text_ptr = [&](int rec) { return L32(base, el + uint32_t(rec) * kRec + kRecText); };
  // corner c: name record, country record
  const int name_rec[2] = {13, 11}, country_rec[2] = {3, 1};
  Screen sc;
  sc.hud = hud;
  sc.fc = layout == 2;
  sc.made = std::chrono::steady_clock::now();
  for (int c = 0; c < 2; ++c) {
    int id = int(L32(base, kSettings + uint32_t(c) * kCornerBytes) / 100);
    std::string name = GuestText(base, text_ptr(name_rec[c]));
    std::string country = GuestText(base, text_ptr(country_rec[c]));
    Side& s = sc.side[c == kLeftCorner ? 0 : 1];
    if (const Fighter* f = Find(id)) {
      s = {f->kana, f->romaji, f->style, f->flag};
    } else {
      s = {"", Title(name), "", FlagOfCountry(country)};
    }
    if (Trace())
      REXLOG_INFO("[pride-mu] corner {} id {} game '{}' / '{}' -> {} '{}' {} {}", c, id, name, country,
                  c == kLeftCorner ? "left" : "right", s.romaji, s.style, s.flag);
  }
  // Empty the game's own name / country text (the plates themselves are blank in the ovl pack).
  for (int rec : {1, 3, 11, 12, 13, 14}) {
    uint32_t p = text_ptr(rec);
    if (p) std::memset(base + p, 0, 2);
  }
  State& st = S();
  {
    std::lock_guard lock(st.m);
    LoadArt(st.art);
    st.screen = std::move(sc);
    st.live = true;
  }
  REXLOG_INFO("[pride-mu] matchup screen at {} ({} layout), hud {:08X}", ufc3_venues::VenueMediaDir(base),
              layout == 2 ? "PRIDE FC" : "GP 2003", hud);
  if (st.posted.exchange(true)) return;
  ufc3_reveal::State& rs = ufc3_reveal::S();
  if (!rs.post || !rs.drawer) {
    st.posted = false;
    return;
  }
  rs.post([] {
    if (ufc3_reveal::S().drawer) new MatchupDialog(ufc3_reveal::S().drawer);
  });
}

// ReXApp::OnConfigureFonts (after the career fonts). No font of its own: the overlay drawer uploads the ImGui atlas
// once, and adding a Japanese face broke every overlay glyph (white boxes, career cards too: runs pvmo-56a/b,
// pvmo-card); the kana come from the art's glyph cells instead.
inline void ConfigureFonts(ImFontAtlas*) {
  S().lat = ufc3_reveal::S().text;
}

}  // namespace ufc3_pride_mu

REX_EXTERN(__imp__sub_82D3C480);
// hud_matchup_* set-data (vtable 0x8214E5C8 slot 0xE8): fills the name / country text records.
extern "C" REX_FUNC(sub_82D3C480) {
  uint32_t hud = ctx.r3.u32;
  __imp__sub_82D3C480(ctx, base);
  ufc3_pride_mu::Publish(ctx, base, hud);
}

// The event slate has its own lifetime. It must not depend on the VS plate draw bit.
void gp_open::drawTitle(unsigned count,float t,float w,float h){
 using namespace ufc3_pride_mu;
 auto& st=ufc3_pride_mu::S();
 auto* dl=ImGui::GetForegroundDrawList();
 const float k=std::min(w/1920.f,h/1080.f);
 const Frame f{(w-1920*k)*.5f,(h-1080*k)*.5f,k};
 auto p=[&](float x,float y){return f.P(x,y);};
 // Recording requests a direct draw and returns null. Keep pixels until upload.
 if(!st.gpPosterTried) {
   st.gpPosterTried=true;
   std::ifstream file(rex::to_path(rex::cvar::GetFlagByName("mods_root")) / "pride_vibe" / "gp_legacy.rgba",std::ios::binary);
   uint32_t hdr[3]={};
   if(file.read(reinterpret_cast<char*>(hdr),sizeof(hdr)) && !std::memcmp(hdr,"RGBA",4)
      && hdr[1]==1920 && hdr[2]==1080) {
     st.gpPixels.resize(1920*1080*4);
     if(!file.read(reinterpret_cast<char*>(st.gpPixels.data()),st.gpPixels.size()) || file.peek()!=EOF)
       st.gpPixels.clear();
   }
   REXLOG_INFO("[GP31] poster bytes={}",st.gpPixels.size());
 }
 if(!st.gpPoster && !st.gpPixels.empty() && ufc3_reveal::S().immediate && st.gpUploadAttempts<12) {
   ++st.gpUploadAttempts;
   st.gpPoster=ufc3_reveal::S().immediate->CreateTexture(1920,1080,rex::ui::ImmediateTextureFilter::kLinear,false,st.gpPixels.data());
   REXLOG_INFO("[GP31] poster attempt={} uploaded={}",st.gpUploadAttempts,bool(st.gpPoster));
   if(st.gpPoster || st.gpUploadAttempts==12) std::vector<uint8_t>().swap(st.gpPixels);
 }
 if(!st.gpPoster && !st.gpPixels.empty() && t<.18f) {
   dl->AddRectFilled({0,0},{w,h},IM_COL32(0,0,0,255));
   return;
 }
 if(st.gpPoster) {
   dl->AddRectFilled({0,0},{w,h},IM_COL32(0,0,0,255));
   dl->AddImage(reinterpret_cast<ImTextureID>(st.gpPoster.get()),p(0,0),p(1920,1080));
   return;
 }
 auto gold=IM_COL32(241,201,129,255);
 auto ivory=IM_COL32(255,247,221,255);
 auto* font=st.lat?st.lat:ImGui::GetFont();
 auto* head=ufc3_reveal::S().head?ufc3_reveal::S().head:font;
 dl->AddRectFilledMultiColor({0,0},{w,h},IM_COL32(9,15,29,255),IM_COL32(26,12,18,255),
                             IM_COL32(9,5,10,255),IM_COL32(3,7,16,255));
 // Opposing banks of arena lights, with soft beams behind the event crest.
 for(int side:{-1,1}){
   const bool blue=side<0;
   const auto hue=blue?IM_COL32(75,148,255,255):IM_COL32(247,72,41,255);
   float x=960+side*766.f;
   float aim=960+side*(285+98*std::sin(t*.61f));
   for(int i=0;i<18;i++){
     float r=85.f+i*30;
     dl->AddTriangleFilled(p(x,66),p(aim-r,1130),p(aim+r,1130),WithAlpha(hue,.010f));
     dl->AddCircleFilled(p(x,66),(52+i*23)*k,WithAlpha(hue,.026f),52);
   }
   for(int j=-3;j<=3;j++){
     float u=x+j*36,v=66-side*j*7;
     dl->AddCircleFilled(p(u,v),17*k,WithAlpha(hue,.32f));
     dl->AddCircleFilled(p(u,v),8*k,IM_COL32(255,247,231,230));
   }
   for(int j=0;j<3;j++){
     const float v=822+j*60.f;
     dl->AddLine(p(960+side*1060,v-100),p(960,v+68),IM_COL32(0,0,0,125),10*k);
     dl->AddLine(p(960+side*1060,v-104),p(960,v+64),WithAlpha(hue,.57f),5*k);
     dl->AddLine(p(960+side*1060,v-107),p(960,v+61),IM_COL32(253,235,200,65),1.5f*k);
   }
 }
 // Load the supplied full-resolution logo using the existing menu art atlas.
 if(!st.tex && !st.art.rgba.empty() && ufc3_reveal::S().immediate)
   st.tex=ufc3_reveal::S().immediate->CreateTexture(st.art.w,st.art.h,rex::ui::ImmediateTextureFilter::kLinear,false,st.art.rgba.data());
 float scale=Ease(t/1.15f);
 float width=532+38*scale;
 float ratio=PictureWidth("logo_fc",1);
 if(st.tex && ratio>0) Picture(dl,f,"logo_fc",960-width*.5f,267-width*.5f/ratio,width/ratio,1);
 else Line(dl,f,{head,124,16,ivory},960,201,.5f,650,"PRIDE",1);
 float span=145+490*scale;
 for(int s:{-1,1}){
   dl->AddLine(p(960+s*24,405),p(960+s*span,405),WithAlpha(gold,.77f),2*k);
   dl->AddLine(p(960+s*24,682),p(960+s*span,682),WithAlpha(gold,.77f),2*k);
 }
 for(float y:{405.f,682.f})dl->AddQuadFilled(p(950,y),p(960,y-10),p(970,y),p(960,y+10),gold);
 Line(dl,f,{head,202,8,IM_COL32(108,65,25,255),3,IM_COL32(45,22,10,255)},960,471,.5f,1260,"GRAND PRIX",1);
 Line(dl,f,{head,202,8,ivory,1,gold},960,464,.5f,1260,"GRAND PRIX",1);
 Line(dl,f,{font,47,10,gold,0,0,3},960,735,.5f,1100,"OPENING CEREMONY",1);
 Line(dl,f,{font,29,6,IM_COL32(221,225,235,255)},960,822,.5f,720,std::to_string(count)+" FIGHTERS",1);
}
