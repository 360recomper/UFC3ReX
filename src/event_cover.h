// The PRIDE and Vale Tudo event openings end about three seconds before the first scene is loaded, and the game shows
// black meanwhile. The film's last picture (its logo, held still for the final second) stays up until that scene starts.
// A skipped film has no last picture: the PRIDE arenas then show the pack's logo, Vale Tudo stays as it was.
#pragma once
#include "career_reveal.h"
#include "native/ufc_photo.h"
#include "pride_matchup.h"
#include "venues.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

REXCVAR_DEFINE_BOOL(ufc3_event_cover, true, "ufc3", "Keep the event film's last picture up until the first scene starts");

namespace ufc3_event_cover {
using Clock = std::chrono::steady_clock;
constexpr float kShotAt = 10.0f;    // both films hold their logo from 9.4 s and fade to black from 10.35 s (10.68 s long)
constexpr float kShowAt = 10.2f;
constexpr float kMaxWait = 30.0f;   // after the film; never stay up longer (a skipped film waits about 10 s for the scene)
constexpr float kFade = 0.35f;

struct State {
  std::mutex m;
  unsigned gen = 0;                 // one per film
  bool live = false, pride = false, asked = false, ended = false, hiding = false, logo = false;
  Clock::time_point start, end, hide;
  std::vector<uint8_t> rgba;        // waits for the UI thread
  uint32_t w = 0, h = 0;
  bool picture = false;
  std::atomic<bool> posted{false};
  std::unique_ptr<rex::ui::ImmediateTexture> tex;  // UI thread
  unsigned tex_gen = 0;
};
inline State& S() {
  static State s;
  return s;
}
inline float Since(Clock::time_point t) { return std::chrono::duration<float>(Clock::now() - t).count(); }

// The present pass's colour change (ufc_photo.cpp DisplayCurve), so the still matches the film on screen.
inline uint8_t Display(float x) {
  x = std::clamp(x, 0.0f, 1.0f);
  const float lin = x < 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
  const float o = lin < 0.018f ? lin * 4.5f : 1.099f * std::pow(lin, 0.45f) - 0.099f;
  return uint8_t(std::clamp(o, 0.0f, 1.0f) * 255.0f + 0.5f);
}
inline float Half(uint16_t h) {
  const int exp = (h >> 10) & 31, man = h & 1023;
  const float v = exp ? std::ldexp(float(man + 1024), exp - 25) : std::ldexp(float(man), -24);
  return h & 0x8000 ? -v : v;
}
inline std::vector<uint8_t> ToRgba(uint32_t w, uint32_t h, int format, const std::vector<uint8_t>& in) {
  std::vector<uint8_t> out(size_t(w) * h * 4, 255);
  if (format == 0 || format == 1) {
    uint8_t lut[256];
    for (int i = 0; i < 256; ++i) lut[i] = Display(i / 255.0f);
    const int r = format ? 0 : 2;
    for (size_t i = 0; i < out.size(); i += 4) {
      out[i] = lut[in[i + r]];
      out[i + 1] = lut[in[i + 1]];
      out[i + 2] = lut[in[i + 2 - r]];
    }
  } else {
    std::vector<uint8_t> lut(65536);
    for (int i = 0; i < 65536; ++i) lut[i] = Display(format == 2 ? Half(uint16_t(i)) : i / 65535.0f);
    for (size_t i = 0; i < out.size(); i += 4)
      for (int k = 0; k < 3; ++k) {
        uint16_t v;
        std::memcpy(&v, in.data() + i * 2 + k * 2, 2);
        out[i + k] = lut[v];
      }
  }
  return out;
}

class CoverDialog final : public rex::ui::ImGuiDialog {
  bool closed_by_draw_ = false;

 public:
  explicit CoverDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}

 protected:
  void OnClose() override {
    if (!closed_by_draw_) S().posted = false;
  }
  void OnDraw(ImGuiIO& io) override {
    State& st = S();
    float a = 1;
    bool logo = false;
    uint32_t w = 0, h = 0;
    {
      std::lock_guard lock(st.m);
      if (st.live && !st.hiding && (st.ended ? Since(st.end) > kMaxWait : Since(st.start) > 30.0f)) {
        st.hiding = true;
        st.hide = Clock::now();
      }
      if (st.hiding) a = 1.0f - ufc3_pride_mu::Ease((Since(st.hide) - 0.1f) / kFade);
      if (!st.live || a <= 0) {
        st.live = false;
        st.posted = false;  // under the lock Ensure's callers publish under
        closed_by_draw_ = true;
        Close();
        return;
      }
      if (!st.rgba.empty() && ufc3_reveal::S().immediate) {
        // null while the overlay is only being recorded: it is drawn directly the next time, so keep the pixels
        auto tex = ufc3_reveal::S().immediate->CreateTexture(st.w, st.h, rex::ui::ImmediateTextureFilter::kLinear, false,
                                                             st.rgba.data());
        if (tex) {
          st.tex = std::move(tex);
          st.tex_gen = st.gen;
          st.rgba = {};
        }
      }
      logo = st.logo;
      if (logo) a *= ufc3_pride_mu::Ease(Since(st.end) / 0.2f);
      else if (st.tex_gen != st.gen || !st.tex || (!st.ended && Since(st.start) < kShowAt)) return;
      w = st.w;
      h = st.h;
    }
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (W < 16 || H < 16) return;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({W, H});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    const ImGuiWindowFlags wf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##event_cover", nullptr, wf)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const int al = int(255 * a);
      if (logo) {
        dl->AddRectFilled({0, 0}, {W, H}, IM_COL32(6, 8, 34, al));
        ufc3_pride_mu::Frame fr;
        fr.k = std::min(W / 1920.0f, H / 1080.0f);
        fr.x0 = (W - 1920 * fr.k) * 0.5f;
        fr.y0 = (H - 1080 * fr.k) * 0.5f;
        ufc3_pride_mu::State& mu = ufc3_pride_mu::S();
        std::lock_guard lock(mu.m);
        if (!mu.tex && !mu.art.rgba.empty() && ufc3_reveal::S().immediate)
          mu.tex = ufc3_reveal::S().immediate->CreateTexture(mu.art.w, mu.art.h, rex::ui::ImmediateTextureFilter::kLinear,
                                                             false, mu.art.rgba.data());
        const float lh = 330, lw = ufc3_pride_mu::PictureWidth("logo_fc", lh);
        ufc3_pride_mu::Picture(dl, fr, "logo_fc", (1920 - lw) * 0.5f, (1080 - lh) * 0.5f, lh, a);
      } else {
        const float k = std::min(W / w, H / h), x = (W - w * k) * 0.5f, y = (H - h * k) * 0.5f;
        dl->AddRectFilled({0, 0}, {W, H}, IM_COL32(0, 0, 0, al));
        dl->AddImage(reinterpret_cast<ImTextureID>(st.tex.get()), {x, y}, {x + w * k, y + h * k}, {0, 0}, {1, 1},
                     IM_COL32(255, 255, 255, al));
      }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
  }
};

inline void Ensure() {
  State& st = S();
  if (st.posted.exchange(true)) return;
  ufc3_reveal::State& rs = ufc3_reveal::S();
  if (!rs.post || !rs.drawer) {
    st.posted = false;
    return;
  }
  rs.post([] {
    if (ufc3_reveal::S().drawer) new CoverDialog(ufc3_reveal::S().drawer);
    else S().posted = false;
  });
}

// Game thread: an opening film starts.
void Film(const char* clip) {
  if (!REXCVAR_GET(ufc3_event_cover)) return;
  State& st = S();
  std::lock_guard lock(st.m);
  ++st.gen;
  st.live = true;
  st.pride = std::strcmp(clip, "event_pride.bik") == 0;
  st.asked = st.ended = st.hiding = st.logo = st.picture = false;
  st.rgba = {};
  st.start = Clock::now();
}

// Game thread, every frame of the event's films (sub_8222DB60): `playing` turns false when the last is over or skipped.
inline void Tick(bool playing) {
  State& st = S();
  bool ask = false, ensure = false;
  unsigned gen;
  {
    std::lock_guard lock(st.m);
    if (!st.live || st.ended) return;
    gen = st.gen;
    if (playing) {
      if (!st.asked && Since(st.start) >= kShotAt) ask = st.asked = true;
    } else {
      st.ended = true;
      st.end = Clock::now();
      if (!st.picture && !st.asked) {
        if (st.pride) {
          std::lock_guard mu(ufc3_pride_mu::S().m);
          st.logo = ufc3_pride_mu::LoadArt(ufc3_pride_mu::S().art);
        }
        if (!st.logo) st.live = false;
        ensure = st.logo;
      }
      REXLOG_INFO("[event] opening over after {:.1f} s, cover: {}", Since(st.start),
                  st.logo ? "logo" : st.asked ? "last picture" : "none");
    }
  }
  if (ensure) Ensure();
  if (!ask) return;
  bd::gpu::UfcRequestScreenshot([gen](uint32_t w, uint32_t h, int format, std::vector<uint8_t>&& bytes) {
    if (format < 0 || !w || !h) return;
    std::thread([gen, w, h, format, b = std::move(bytes)] {
      std::vector<uint8_t> px = ToRgba(w, h, format, b);
      uint64_t sum = 0, n = 0;
      for (size_t i = 0; i < px.size(); i += 4 * 97, ++n) sum += px[i] + px[i + 1] + px[i + 2];
      const int light = int(sum / std::max<uint64_t>(1, 3 * n));
      REXLOG_INFO("[event] opening's last picture {}x{} format {} light {}", w, h, format, light);
      if (light < 8) return;
      State& s = S();
      {
        std::lock_guard lock(s.m);
        if (s.gen != gen || !s.live || s.hiding) return;
        s.rgba = std::move(px);
        s.w = w;
        s.h = h;
        s.picture = true;
      }
      Ensure();
    }).detach();
  });
}

// Game thread: a scene's first take starts.
void Scene() {
  State& st = S();
  std::lock_guard lock(st.m);
  if (!st.live || !st.ended || st.hiding) return;
  st.hiding = true;
  st.hide = Clock::now();
  REXLOG_INFO("[event] first scene {:.1f} s after the opening", Since(st.end));
}
struct Register {
  Register() {
    ufc3_venues::g_event_film = &Film;
    ufc3_venues::g_event_scene = &Scene;
    ufc3_skip_trace::g_film_tick = &Tick;
  }
};
inline Register g_register;
}  // namespace ufc3_event_cover
