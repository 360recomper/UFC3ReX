// ufc3 - career "special encounter" presentation: host-drawn cards over the game (ImGui draw lists).
//
// The game has no traced way to show new text (FINDINGS-career-mods-design.md section 7), so the reveal of a special
// encounter is drawn by the host on top of the career screens:
//   - kFull:   the call-out / aftermath card. White flash, the screen dims, a black band wipes in with gold (legend),
//              red (rival) or steel (comeback) rules, kicker line, the name in big type, tagline, two body lines, a
//              pulsing footer and rising embers. One at a time, queued. May start a stinger sound.
//   - kLower:  a name strip (top left; the versus screen's own plates sit low) for the fight night ("LEGEND FIGHT / CHUCK LIDDELL / THE ICEMAN"). Queued like kFull.
//   - kRibbon: a thin strip under the top edge while the offer is on the table. One slot, replaced or cleared by the
//              director.
// Nothing here reads game memory or takes input; the game keeps running underneath. career_director.h decides what is
// shown and when. The dialog only exists while something is on screen (native renderer: an empty ImGui drawer skips
// the overlay pass, src/ufc3_app.h).
//
// Type: Impact for headlines and Arial Bold for body text, read from the Windows font folder at start-up (nothing is
// shipped); without them ImGui's own font is used, scaled. Text is ASCII only.
//
// --ufc3_career_reveal_test=legend|revenge|royce|ken|rival|comeback|defeated|lower|ribbon: shows that sample 20 s after start-up (look checks
// without a career).

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>

#include "career_portrait.h"
#include "music_player.h"

REXCVAR_DEFINE_BOOL(ufc3_career_reveal, true, "ufc3",
                    "Career special encounters: show the call-out card, ribbon and fight-night banner");
REXCVAR_DEFINE_STRING(ufc3_career_reveal_test, "", "ufc3",
                      "Test: show a sample card 20 s after start-up (legend, rival, comeback, lower or ribbon)");

namespace ufc3_reveal {

enum Layout { kFull = 0, kLower = 1, kRibbon = 2 };
enum Style { kLegend = 0, kRival = 1, kComeback = 2 };

struct Card {
  int layout = kFull;
  int style = kLegend;
  std::string kicker;   // small spaced line above the name
  std::string title;    // the big line
  std::string tagline;  // under the name, in quotes when set
  std::string body;     // up to two lines, '\n' between them
  std::string footer;   // pulsing line under the band
  float seconds = 7.0f;
  std::filesystem::path sting;  // sound started with the card (empty = none)
  float sting_volume = 0.9f;
  int portrait = 0;       // fighter ID: his arena-screen picture on the left (src/career_portrait.h); 0 = none
  std::string stat_head;  // result block under the body (LEGEND DEFEATED: "LEGACY EARNED")
  std::string stat_line;  // "KNOCKOUT  -  ROUND 1"
};

struct Active {
  Card card;
  std::chrono::steady_clock::time_point start;
};

struct State {
  std::mutex mutex;
  std::deque<Card> queue;
  std::optional<Active> now;     // kFull / kLower
  std::optional<Active> ribbon;  // kRibbon
  rex::ui::ImGuiDrawer* drawer = nullptr;
  rex::ui::ImmediateDrawer* immediate = nullptr;  // makes the portrait textures (UI thread)
  std::function<void(std::function<void()>)> post;  // run on the UI thread
  rex::ui::ImGuiDialog* dialog = nullptr;           // UI thread only
  ImFont* head = nullptr;
  ImFont* text = nullptr;
};

inline State& S() {
  static State s;
  return s;
}

inline ufc3_music::MusicPlayer& StingPlayer() {
  static ufc3_music::MusicPlayer* p = new ufc3_music::MusicPlayer;  // its own voice: menu music keeps playing
  return *p;
}

// ---- drawing ---------------------------------------------------------------------------------------------------

struct Palette {
  ImVec4 hi, mid, lo;  // rule colours: bright, base, dark
  ImVec4 band_top, band_bot;
};

inline Palette Colours(int style) {
  switch (style) {
    case kRival:
      return {{1.00f, 0.42f, 0.36f, 1}, {0.86f, 0.10f, 0.10f, 1}, {0.35f, 0.02f, 0.03f, 1},
              {0.05f, 0.03f, 0.03f, 1}, {0.13f, 0.03f, 0.03f, 1}};
    case kComeback:
      return {{0.80f, 0.90f, 1.00f, 1}, {0.36f, 0.56f, 0.80f, 1}, {0.08f, 0.16f, 0.28f, 1},
              {0.03f, 0.04f, 0.06f, 1}, {0.05f, 0.08f, 0.13f, 1}};
    default:
      return {{1.00f, 0.93f, 0.62f, 1}, {0.90f, 0.70f, 0.22f, 1}, {0.38f, 0.26f, 0.05f, 1},
              {0.04f, 0.04f, 0.05f, 1}, {0.10f, 0.08f, 0.03f, 1}};
  }
}

inline ImU32 Col(ImVec4 c, float a) { return ImGui::ColorConvertFloat4ToU32({c.x, c.y, c.z, c.w * a}); }
inline float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
inline float EaseOut(float v) {
  v = 1 - Clamp01(v);
  return 1 - v * v * v;
}
inline float Hash(uint32_t n) {
  n = (n ^ 61) ^ (n >> 16);
  n *= 9;
  n ^= n >> 4;
  n *= 0x27d4eb2d;
  n ^= n >> 15;
  return float(n & 0xFFFFFF) / float(0x1000000);
}

struct Pen {
  ImDrawList* dl;
  ImFont* head;
  ImFont* text;
};

// Width of `s` at `size` with `track` extra pixels between glyphs.
inline float TextWidth(ImFont* f, float size, const std::string& s, float track) {
  if (s.empty()) return 0;
  ImVec2 v = f->CalcTextSizeA(size, FLT_MAX, 0, s.c_str());
  return v.x + track * float(s.size() - 1);
}

inline void DrawText(const Pen& p, ImFont* f, float size, ImVec2 pos, ImU32 col, const std::string& s, float track) {
  if (track == 0) {
    p.dl->AddText(f, size, pos, col, s.c_str());
    return;
  }
  char one[2] = {0, 0};
  for (char c : s) {
    one[0] = c;
    p.dl->AddText(f, size, pos, col, one);
    pos.x += f->CalcTextSizeA(size, FLT_MAX, 0, one).x + track;
  }
}

// Centred on cx; shrinks to fit max_w. Returns the size used.
inline float Centered(const Pen& p, ImFont* f, float size, float cx, float y, float max_w, ImU32 col, ImU32 shadow,
                      const std::string& s, float track, float shadow_px) {
  float w = TextWidth(f, size, s, track);
  if (w > max_w && w > 0) {
    float k = max_w / w;
    size *= k;
    track *= k;
    w = max_w;
  }
  ImVec2 pos(std::floor(cx - w * 0.5f), std::floor(y));
  if (shadow_px > 0) DrawText(p, f, size, {pos.x + shadow_px, pos.y + shadow_px}, shadow, s, track);
  DrawText(p, f, size, pos, col, s, track);
  return size;
}

// Horizontal rule that fades out at both ends, with a bright streak moving along it.
inline void Rule(const Pen& p, const Palette& pal, float x0, float x1, float y, float h, float a, float t) {
  float mid = (x0 + x1) * 0.5f;
  ImU32 edge = Col(pal.lo, 0.0f), core = Col(pal.mid, a);
  p.dl->AddRectFilledMultiColor({x0, y}, {mid, y + h}, edge, core, core, edge);
  p.dl->AddRectFilledMultiColor({mid, y}, {x1, y + h}, core, edge, edge, core);
  float span = x1 - x0, sw = span * 0.16f;
  float sx = x0 + std::fmod(t * 0.33f, 1.0f) * (span + sw) - sw;
  float a0 = std::max(sx, x0), a1 = std::min(sx + sw, x1);
  if (a1 > a0) {
    float m = (a0 + a1) * 0.5f;
    ImU32 z = Col(pal.hi, 0.0f), b = Col(pal.hi, a);
    p.dl->AddRectFilledMultiColor({a0, y}, {m, y + h}, z, b, b, z);
    p.dl->AddRectFilledMultiColor({m, y}, {a1, y + h}, b, z, z, b);
  }
}

inline void DrawFull(const Pen& p, const Card& c, float t, float W, float H) {
  const Palette pal = Colours(c.style);
  const float s = H / 1080.0f;
  const float out = Clamp01((c.seconds - t) / 0.55f);  // fade out
  const float in = Clamp01(t / 0.30f);
  const float a = out;

  // Dim, then the opening flash.
  p.dl->AddRectFilled({0, 0}, {W, H}, IM_COL32(0, 0, 0, int(228 * in * a)));
  float flash = Clamp01(1 - t / 0.32f) * 0.60f + Clamp01(1 - std::fabs(t - 0.78f) / 0.14f) * 0.16f;
  if (flash > 0.01f) p.dl->AddRectFilled({0, 0}, {W, H}, Col({1, 1, 1, 1}, flash * a));

  // Band: wipes in from the left. Its height follows the content (kicker + name + rule, then the tagline, up to two
  // body lines and the result block), centred on the screen: the full call-out (tagline + 2 lines) is the original
  // 0.285..0.735 band, and a card with less text gets a shorter band instead of an empty strip under the rule.
  const size_t body_nl = c.body.find('\n');
  const int body_lines = c.body.empty() ? 0 : (body_nl == std::string::npos || body_nl + 1 >= c.body.size() ? 1 : 2);
  const bool stats = !c.stat_head.empty() || !c.stat_line.empty();
  const float content = (284.0f + 20.0f + (c.tagline.empty() ? 0.0f : 70.0f) + 40.0f * float(body_lines) +
                         (stats ? 104.0f : 0.0f) + 32.0f) * s;
  const float y0 = H * 0.5f - content * 0.5f, y1 = H * 0.5f + content * 0.5f;

  // Portrait (the game's own arena-screen picture) on the left; the text then centres in the space right of it.
  const ufc3_portrait::Image* pinfo = nullptr;
  rex::ui::ImmediateTexture* ptex = ufc3_portrait::Texture(c.portrait, S().immediate, &pinfo);
  const float ph = (y1 - y0) + 70 * s;                // a little taller than the band: the head rises out of it
  const float pw = pinfo ? ph * float(pinfo->w) / (float(pinfo->h) * pinfo->crop_h) : 0;
  const float px0 = W * 0.075f, px1 = px0 + pw;
  const float cx = ptex ? (px1 + W) * 0.5f - 20 * s : W * 0.5f;
  const float text_w = ptex ? (W - px1) * 0.86f : W * 0.80f;

  const float wipe = EaseOut((t - 0.05f) / 0.38f);
  const float bx1 = W * wipe;
  p.dl->PushClipRect({0, 0}, {bx1, H}, true);
  // Opaque: the native overlay blends with a linearised alpha (0.97 came out near 0.9, and the menu text behind the
  // band showed through), so the band is drawn at full alpha.
  p.dl->AddRectFilledMultiColor({0, y0}, {W, y1}, Col(pal.band_top, a), Col(pal.band_top, a), Col(pal.band_bot, a),
                                Col(pal.band_bot, a));
  // Slanted stripes at the right end of the band (and the left one when there is no portrait).
  for (int i = 0; i < 5; ++i) {
    float sw = 26 * s, gap = 44 * s, lean = (y1 - y0) * 0.35f;
    float xl = 40 * s + gap * float(i), xr = W - 40 * s - gap * float(i);
    float sa = (0.50f - 0.09f * float(i)) * a;
    if (!ptex)
      p.dl->AddQuadFilled({xl + lean, y0}, {xl + lean + sw, y0}, {xl + sw, y1}, {xl, y1}, Col(pal.mid, sa * 0.55f));
    p.dl->AddQuadFilled({xr - lean - sw, y0}, {xr - lean, y0}, {xr, y1}, {xr - sw, y1}, Col(pal.mid, sa * 0.55f));
  }
  // Embers rising through the band.
  for (uint32_t i = 0; i < 46; ++i) {
    float life = std::fmod(t * (0.10f + 0.16f * Hash(i * 3 + 1)) + Hash(i * 3 + 2), 1.0f);
    float ex = W * Hash(i * 3) + std::sin(t * 1.3f + float(i)) * 12 * s;
    float ey = y1 - life * (y1 - y0);
    float ea = std::sin(life * 3.14159f) * 0.75f * a;
    float er = (1.5f + 2.5f * Hash(i * 7 + 5)) * s;
    p.dl->AddRectFilled({ex - er, ey - er}, {ex + er, ey + er}, Col(pal.hi, ea));
  }
  Rule(p, pal, 0, W, y0 - 5 * s, 5 * s, a, t);
  Rule(p, pal, 0, W, y1, 5 * s, a, t + 1.4f);
  p.dl->AddRectFilled({0, y0 - 9 * s}, {W, y0 - 7 * s}, Col(pal.mid, 0.35f * a));
  p.dl->AddRectFilled({0, y1 + 7 * s}, {W, y1 + 9 * s}, Col(pal.mid, 0.35f * a));
  p.dl->PopClipRect();

  // Portrait: slides in from the left behind the wipe, cut at the band's bottom rule, faded into the band on its right.
  if (ptex && pinfo) {
    float pa = Clamp01((t - 0.25f) / 0.35f) * a;
    float slide = (1 - EaseOut((t - 0.25f) / 0.45f)) * 60 * s;
    float top = y1 - ph;
    p.dl->PushClipRect({0, y0 - 70 * s}, {W, y1}, true);
    p.dl->AddImage(reinterpret_cast<ImTextureID>(ptex), {px0 - slide, top}, {px1 - slide, top + ph}, {0, 0},
                   {1, pinfo->crop_h}, Col({1, 1, 1, 1}, pa));
    ImU32 z = Col(pal.band_bot, 0.0f), b = Col(pal.band_bot, 0.95f * pa);
    p.dl->AddRectFilledMultiColor({px1 - pw * 0.22f - slide, y0}, {px1 - slide + 2 * s, y1}, z, b, b, z);
    p.dl->PopClipRect();
    // Thin red edge on the portrait's slanted right side, like the game's panels.
    float lean = 34 * s;
    p.dl->AddQuadFilled({px1 - slide + lean, y0}, {px1 - slide + lean + 4 * s, y0}, {px1 - slide + 4 * s, y1},
                        {px1 - slide, y1}, Col({0.86f, 0.10f, 0.10f, 1}, 0.9f * pa));
  }

  // Kicker on a slanted red header panel with a thin bright red accent line (the game's "SCHEDULE FIGHT" bars).
  const ImVec4 red_hi{0.62f, 0.06f, 0.06f, 1}, red_lo{0.30f, 0.02f, 0.02f, 1}, red_line{0.93f, 0.16f, 0.12f, 1};
  float ka = Clamp01((t - 0.40f) / 0.25f) * a;
  if (!c.kicker.empty()) {
    float kw = std::min(TextWidth(p.head, 38 * s, c.kicker, 8 * s), text_w) + 80 * s;
    float ky0 = y0 + 24 * s, ky1 = ky0 + 52 * s, lean = 20 * s, kx0 = cx - kw * 0.5f, kx1 = cx + kw * 0.5f;
    float km = (ky0 + ky1) * 0.5f;
    p.dl->AddQuadFilled({kx0 + lean, ky0}, {kx1 + lean, ky0}, {kx1 + lean * 0.5f, km}, {kx0 + lean * 0.5f, km},
                        Col(red_hi, 0.92f * ka));
    p.dl->AddQuadFilled({kx0 + lean * 0.5f, km}, {kx1 + lean * 0.5f, km}, {kx1, ky1}, {kx0, ky1}, Col(red_lo, 0.92f * ka));
    p.dl->AddQuadFilled({kx0, ky1}, {kx1, ky1}, {kx1 - 2 * s, ky1 + 3 * s}, {kx0 - 2 * s, ky1 + 3 * s},
                        Col(red_line, ka));
    Centered(p, p.head, 38 * s, cx + 6 * s, ky0 + 6 * s, text_w, Col({1, 0.95f, 0.88f, 1}, ka),
             IM_COL32(0, 0, 0, int(200 * ka)), c.kicker, 8 * s, 2 * s);
  }

  // Name: punches in a little oversized and settles. Gold for a legend, white otherwise.
  float nt = (t - 0.70f) / 0.22f;
  float na = Clamp01(nt * 2.5f) * a;
  float punch = 1.0f + 0.28f * (1 - EaseOut(nt));
  float nsize = 168 * s * punch;
  float ny = y0 + 92 * s - (nsize - 168 * s) * 0.5f;
  ImVec4 name_col = c.style == kLegend ? ImVec4{1.00f, 0.84f, 0.42f, 1} : ImVec4{1, 1, 1, 1};
  if (na > 0) {
    Centered(p, p.head, nsize, cx, ny, text_w * punch, Col(name_col, na), Col(pal.lo, na), c.title, 2 * s, 6 * s);
  }
  // Underline grows from the centre.
  float ut = EaseOut((t - 0.95f) / 0.40f);
  float uy = y0 + 284 * s, uw = text_w * 0.30f * ut;
  p.dl->AddRectFilled({cx - uw, uy}, {cx + uw, uy + 4 * s}, Col(pal.mid, a));

  // Tagline and body.
  float ta = Clamp01((t - 1.15f) / 0.30f) * a;
  float by = uy + 20 * s;
  if (!c.tagline.empty()) {
    Centered(p, p.head, 52 * s, cx, by, text_w, Col(pal.mid, ta), IM_COL32(0, 0, 0, int(220 * ta)),
             "\"" + c.tagline + "\"", 4 * s, 2 * s);
    by += 70 * s;
  }
  float ba = Clamp01((t - 1.55f) / 0.35f) * a;
  std::string l1 = c.body.substr(0, body_nl), l2 = body_nl == std::string::npos ? "" : c.body.substr(body_nl + 1);
  if (!l1.empty()) {
    Centered(p, p.text, 31 * s, cx, by, text_w, IM_COL32(236, 236, 236, int(255 * ba)), IM_COL32(0, 0, 0, int(230 * ba)),
             l1, 0.5f * s, 2 * s);
  }
  if (!l2.empty()) {
    Centered(p, p.text, 31 * s, cx, by + 40 * s, text_w, IM_COL32(236, 236, 236, int(255 * ba)),
             IM_COL32(0, 0, 0, int(230 * ba)), l2, 0.5f * s, 2 * s);
  }
  by += 40 * s * float(body_lines);

  // Result block (LEGEND DEFEATED): a gold heading on a short red-edged plate and the result line under it.
  if (stats) {
    float sa = Clamp01((t - 1.95f) / 0.35f) * a;
    float sy = by + 14 * s;
    if (!c.stat_head.empty()) {
      float hw = std::min(TextWidth(p.head, 34 * s, c.stat_head, 7 * s), text_w) + 60 * s, lean = 16 * s;
      p.dl->AddQuadFilled({cx - hw * 0.5f + lean, sy}, {cx + hw * 0.5f + lean, sy}, {cx + hw * 0.5f, sy + 44 * s},
                          {cx - hw * 0.5f, sy + 44 * s}, Col(pal.band_top, 0.9f * sa));
      p.dl->AddRectFilled({cx - hw * 0.5f, sy + 44 * s}, {cx + hw * 0.5f, sy + 47 * s}, Col(red_line, sa));
      Centered(p, p.head, 34 * s, cx + 4 * s, sy + 5 * s, text_w, Col(pal.hi, sa), IM_COL32(0, 0, 0, int(220 * sa)),
               c.stat_head, 7 * s, 2 * s);
    }
    if (!c.stat_line.empty()) {
      Centered(p, p.text, 30 * s, cx, sy + 56 * s, text_w, IM_COL32(245, 245, 245, int(255 * sa)),
               IM_COL32(0, 0, 0, int(230 * sa)), c.stat_line, 2 * s, 2 * s);
    }
  }

  // Footer under the band.
  float fa = Clamp01((t - 2.1f) / 0.4f) * a * (0.62f + 0.38f * std::sin(t * 4.2f));
  if (!c.footer.empty() && fa > 0) {
    Centered(p, p.head, 30 * s, W * 0.5f, y1 + 30 * s, W * 0.90f, Col(pal.hi, fa), IM_COL32(0, 0, 0, int(255 * fa)),
             c.footer, 5 * s, 2 * s);
  }
}

inline void DrawLower(const Pen& p, const Card& c, float t, float W, float H) {
  const Palette pal = Colours(c.style);
  const float s = H / 1080.0f;
  const float a = Clamp01((c.seconds - t) / 0.45f);
  const float slide = EaseOut(t / 0.45f);
  const float bw = W * 0.46f, x0 = -bw * (1 - slide), y0 = H * 0.075f, y1 = H * 0.245f;  // top left: the game's name plates are low
  const float lean = 60 * s;
  p.dl->AddQuadFilled({x0, y0}, {x0 + bw + lean, y0}, {x0 + bw, y1}, {x0, y1}, Col(pal.band_top, a));
  p.dl->AddQuadFilled({x0 + bw + lean + 8 * s, y0}, {x0 + bw + lean + 26 * s, y0}, {x0 + bw + 26 * s, y1},
                      {x0 + bw + 8 * s, y1}, Col(pal.mid, 0.9f * a));
  Rule(p, pal, x0, x0 + bw + lean, y0 - 4 * s, 4 * s, a, t);
  float tx = x0 + 70 * s;
  float ka = Clamp01((t - 0.35f) / 0.25f) * a;
  DrawText(p, p.head, 34 * s, {tx, y0 + 16 * s}, Col(pal.hi, ka), c.kicker, 7 * s);
  float max_w = bw - 90 * s;
  float size = 88 * s, w = TextWidth(p.head, size, c.title, 2 * s);
  if (w > max_w) size *= max_w / w;
  DrawText(p, p.head, size, {tx + 4 * s, y0 + 58 * s + 4 * s}, Col(pal.lo, ka), c.title, 2 * s);
  DrawText(p, p.head, size, {tx, y0 + 58 * s}, Col({1, 1, 1, 1}, ka), c.title, 2 * s);
  if (!c.tagline.empty()) {
    DrawText(p, p.text, 28 * s, {tx, y0 + 146 * s}, Col(pal.mid, ka), c.tagline, 1 * s);
  }
}

inline void DrawRibbon(const Pen& p, const Card& c, float t, float W, float H) {
  const Palette pal = Colours(c.style);
  const float s = H / 1080.0f;
  float a = Clamp01(t / 0.4f);
  if (c.seconds > 0) a *= Clamp01((c.seconds - t) / 0.4f);
  const float y0 = H * 0.030f, y1 = H * 0.088f, cx = W * 0.5f, half = W * 0.47f * EaseOut(t / 0.5f);
  ImU32 z = Col(pal.band_top, 0.0f), b = Col(pal.band_top, a);
  p.dl->AddRectFilledMultiColor({cx - half, y0}, {cx, y1}, z, b, b, z);
  p.dl->AddRectFilledMultiColor({cx, y0}, {cx + half, y1}, b, z, z, b);
  Rule(p, pal, cx - half, cx + half, y0 - 3 * s, 3 * s, a, t);
  Rule(p, pal, cx - half, cx + half, y1, 3 * s, a, t + 1.5f);
  std::string line = c.kicker;
  if (!c.title.empty()) line += "   |   " + c.title;
  if (!c.tagline.empty()) line += "   |   " + c.tagline;
  float pulse = 0.80f + 0.20f * std::sin(t * 3.0f);
  Centered(p, p.head, 36 * s, cx, y0 + 12 * s, W * 0.80f, Col(pal.hi, a * pulse), IM_COL32(0, 0, 0, int(230 * a)), line,
           4 * s, 2 * s);
}

// ---- dialog ----------------------------------------------------------------------------------------------------

class RevealDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit RevealDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}

 protected:
  void OnClose() override { S().dialog = nullptr; }

  void OnDraw(ImGuiIO& io) override {
    State& st = S();
    std::optional<Active> now, ribbon;
    {
      std::lock_guard lock(st.mutex);
      auto t0 = std::chrono::steady_clock::now();
      if (st.now && std::chrono::duration<float>(t0 - st.now->start).count() >= st.now->card.seconds) st.now.reset();
      if (!st.now && !st.queue.empty()) {
        st.now = Active{st.queue.front(), t0};
        st.queue.pop_front();
        const Card& c = st.now->card;
        REXLOG_INFO("[reveal] card on screen: layout {} style {} '{}' / '{}'", c.layout, c.style, c.kicker, c.title);
        if (!c.sting.empty() && rex::cvar::GetFlagByName("audio_mute") != "true") {
          std::error_code ec;
          if (std::filesystem::is_regular_file(c.sting, ec)) StingPlayer().Play(c.sting, c.sting_volume, false);
        }
      }
      if (st.ribbon && st.ribbon->card.seconds > 0 &&
          std::chrono::duration<float>(t0 - st.ribbon->start).count() >= st.ribbon->card.seconds) {
        st.ribbon.reset();
      }
      now = st.now;
      ribbon = st.ribbon;
    }
    if (!now && !ribbon) {
      Close();
      return;
    }
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (W < 16 || H < 16) return;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({W, H});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##career_reveal", nullptr, flags)) {
      Pen pen{ImGui::GetWindowDrawList(), st.head ? st.head : ImGui::GetFont(), st.text ? st.text : ImGui::GetFont()};
      auto tnow = std::chrono::steady_clock::now();
      if (now) {
        float t = std::chrono::duration<float>(tnow - now->start).count();
        if (now->card.layout == kLower) {
          DrawLower(pen, now->card, t, W, H);
        } else {
          DrawFull(pen, now->card, t, W, H);
        }
      } else if (ribbon) {
        DrawRibbon(pen, ribbon->card, std::chrono::duration<float>(tnow - ribbon->start).count(), W, H);
      }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
  }
};

inline void EnsureDialog() {
  State& st = S();
  if (!st.post || !st.drawer) return;
  st.post([] {
    State& s = S();
    if (!s.dialog && s.drawer) s.dialog = new RevealDialog(s.drawer);
  });
}

// ---- API (any thread) ------------------------------------------------------------------------------------------

inline void Show(Card card) {
  if (!REXCVAR_GET(ufc3_career_reveal)) return;
  if (card.portrait > 0) ufc3_portrait::Prepare(card.portrait);  // decode here (game thread), upload on the UI thread
  State& st = S();
  {
    std::lock_guard lock(st.mutex);
    if (card.layout == kRibbon) {
      st.ribbon = Active{std::move(card), std::chrono::steady_clock::now()};
    } else {
      if (st.queue.size() >= 4) st.queue.pop_front();
      st.queue.push_back(std::move(card));
    }
  }
  EnsureDialog();
}

inline void ClearRibbon() {
  std::lock_guard lock(S().mutex);
  S().ribbon.reset();
}

// Drops queued cards and ends the one on screen with its fade (a fight is starting).
// min_total = least total seconds the full card must have been up (legend pick card: held >= 3 s, 12-06 owner "goes away too quickly").
inline void CutShort(float min_total = 0.0f) {
  State& st = S();
  std::lock_guard lock(st.mutex);
  st.queue.clear();
  if (st.now && st.now->card.layout == kFull) {
    float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - st.now->start).count();
    const float end = std::max(t + 0.55f, min_total);
    if (st.now->card.seconds > end) st.now->card.seconds = end;
  }
}

// A full / lower card is on screen or queued (the ribbon does not count).
inline bool CardUp() {
  std::lock_guard lock(S().mutex);
  return S().now.has_value() || !S().queue.empty();
}

inline bool RibbonUp() {
  std::lock_guard lock(S().mutex);
  return S().ribbon.has_value();
}

inline Card Sample(const std::string& which) {
  Card c;
  if (which == "rival") {
    c.style = kRival;
    c.kicker = "UNFINISHED BUSINESS";
    c.title = "THE REMATCH";
    c.tagline = "RUN IT BACK";
    c.body = "He beat you. He says he can do it again.\nThe offer is on the table. Settle it.";
    c.footer = "CHECK YOUR MATCHUPS  -  THIS OFFER WILL NOT WAIT";
  } else if (which == "defeated") {  // aftermath card with the least text: no tagline, one body line
    c.style = kLegend;
    c.kicker = "LEGEND DEFEATED";
    c.title = "CHUCK LIDDELL";
    c.tagline = "THE ICEMAN";
    c.body = "You beat a legend. They will talk about this one for years.";
    c.stat_head = "LEGACY EARNED";
    c.stat_line = "KNOCKOUT  -  ROUND 2  -  RECORD 1-0";
  } else if (which == "comeback") {
    c.style = kComeback;
    c.kicker = "BACKS AGAINST THE CAGE";
    c.title = "THE COMEBACK FIGHT";
    c.body = "Three losses. One more and the phone stops ringing.\nA veteran has agreed to step in. Win, and you are back.";
    c.footer = "CHECK YOUR MATCHUPS";
  } else {
    c.style = kLegend;
    c.kicker = "A LEGEND HAS CALLED YOU OUT";
    c.title = "CHUCK LIDDELL";
    c.tagline = "THE ICEMAN";
    c.body = "Three knockouts in a row got his attention.\nOne night. No rankings. Only legacy.";
    c.footer = "CHECK YOUR MATCHUPS  -  THIS OFFER WILL NOT WAIT";
    c.portrait = 193;
    if (which == "revenge") {
      c.kicker = "REVENGE";
      c.body = "He beat you. He is offering you another night.\nTake it back.";
    } else if (which == "royce") {  // the career rules' text; picture = <mods_root>/career/portraits/270.png if there
      c.title = "ROYCE GRACIE";
      c.tagline = "UFC 1, 2 AND 4 TOURNAMENT CHAMPION";
      c.body = "Three submissions in a row. The family noticed.\nThe man who started all of this wants to roll.";
      c.portrait = 270;
    } else if (which == "ken") {
      c.title = "KEN SHAMROCK";
      c.tagline = "THE WORLD'S MOST DANGEROUS MAN";
      c.body = "Three submissions in a row at 205.\nHe has been finishing fights with leg locks since before the belt existed.";
      c.portrait = 271;
    }
  }
  if (which == "defeated") c.portrait = 193;
  if (which == "lower") {
    c.layout = kLower;
    c.kicker = "LEGENDARY ENCOUNTER";
    c.seconds = 8;
  } else if (which == "ribbon") {
    c.layout = kRibbon;
    c.kicker = "LEGENDARY ENCOUNTER ON OFFER";
    c.seconds = 12;
  }
  return c;
}

// ---- app wiring (src/ufc3_app.h) -------------------------------------------------------------------------------

// ReXApp::OnConfigureFonts. Baked once (the SDK's atlas is static): drawn sizes scale from these.
inline void ConfigureFonts(ImFontAtlas* atlas) {
  wchar_t win[MAX_PATH] = {};
  if (!GetWindowsDirectoryW(win, MAX_PATH)) return;
  std::filesystem::path fonts = std::filesystem::path(win) / "Fonts";
  auto add = [&](const wchar_t* file, float px) -> ImFont* {
    std::filesystem::path p = fonts / file;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec)) return nullptr;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    return atlas->AddFontFromFileTTF(rex::path_to_utf8(p).c_str(), px, &cfg);
  };
  // The game's menus use a bold DIN-style face; the nearest Windows match is Bahnschrift Bold. Bahnschrift ships as a
  // variable font, which ImGui can't instance, so the pack carries a static Bold cut at <mods_root>/career/reveal_font.ttf
  // (mods_src/career/make_font.py). Without it: Impact / Arial Bold as before.
  ImFont* din = nullptr;
  {
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    std::filesystem::path f = (mods.empty() ? rex::filesystem::GetExecutableFolder() / "mods" : rex::to_path(mods)) /
                              "career" / "reveal_font.ttf";
    std::error_code ec;
    if (std::filesystem::is_regular_file(f, ec)) {
      ImFontConfig cfg;
      cfg.OversampleH = 2;
      cfg.OversampleV = 1;
      din = atlas->AddFontFromFileTTF(rex::path_to_utf8(f).c_str(), 96.0f, &cfg);
    }
  }
  S().head = din ? din : add(L"impact.ttf", 96.0f);
  S().text = din ? din : add(L"arialbd.ttf", 36.0f);
  REXLOG_INFO("[reveal] fonts: headline {}, text {}", din ? "reveal_font (DIN bold)" : (S().head ? "Impact" : "built-in"),
              din ? "reveal_font" : (S().text ? "Arial Bold" : "built-in"));
}

// ReXApp::OnCreateDialogs. `post` runs a function on the UI thread.
inline void Init(rex::ui::ImGuiDrawer* drawer, std::function<void(std::function<void()>)> post,
                 rex::ui::ImmediateDrawer* immediate = nullptr) {
  S().drawer = drawer;
  S().immediate = immediate;
  S().post = std::move(post);
  std::string test = REXCVAR_GET(ufc3_career_reveal_test);
  if (!test.empty()) {
    std::thread([test] {
      Sleep(20000);
      REXLOG_INFO("[reveal] test card '{}'", test);
      Show(Sample(test));
    }).detach();
  }
}

inline void Shutdown() {
  ufc3_portrait::Shutdown();
  S().immediate = nullptr;
  S().drawer = nullptr;
  S().post = nullptr;
}

}  // namespace ufc3_reveal
