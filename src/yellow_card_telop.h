// ufc3 - PRIDE yellow card telop (PRIDE-YELLOW-CARD-STEP2; rule + penalty in rules.h YellowCardStallTick).
//
// On a stall break that warns or cards a fighter (ufc3_yellow_card 2), a host-drawn telop shows for a few seconds at
// the spot of the stock PRIDE fight-start name plate, as the owner-approved mockup:
// the stock plate (PRD_card Prd_crd: PRIDE coin + bar),
// a glossy yellow card in the slot right of the coin (cards only, not on a warning), row 1 the fighter's name in
// yellow, row 2 "YELLOW CARD" / "WARNING" in white. Letters = the career reveal font (the game's DIN-style face) via
// the PRIDE matchup overlay's text helpers. The game keeps running underneath (the stock break is already on screen).
// Art: <mods>/pride_vibe/yellow_card.rgba + .txt (mods_src/venues/tools/era_mat/hud/make_yellow_card.py). Without
// the art the telop is skipped (log line); the card's penalty still applies.

#pragma once

#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace ufc3_yc_telop {

struct Telop {
  std::string name, line;
  bool card = false;
  std::chrono::steady_clock::time_point at;
};

struct State {
  std::mutex m;
  Telop telop;
  bool live = false;
  std::atomic<bool> posted{false};
  uint32_t w = 0, h = 0;
  std::vector<uint8_t> rgba;
  std::map<std::string, ImVec4> cells;  // x, y, w, h in pixels
  bool tried = false;
  std::unique_ptr<rex::ui::ImmediateTexture> tex;  // UI thread
};
inline State& S() {
  static State s;
  return s;
}

constexpr float kShowSecs = 4.5f;
// Layout in 1920x1080 units: the stock fight-start plate's size and rows (subwheel-cleana 028), moved right by kShift
// so the round clock plate (bottom left, ends ~x 531) stays readable (yc-card-1 shot 027: the plate's own spot covers
// it). Coin centre, plate pixel scale, card centre, text column and the two rows' ink tops.
constexpr float kShift = 160;
constexpr float kCoinX = 452 + kShift, kCoinY = 902, kPlateScale = 1.11f, kCoinPx = 71.5f, kCoinPy = 60.5f;
constexpr float kCardX = 614 + kShift, kCardY = 904, kCardScale = 0.5f;
constexpr float kTextX = 721 + kShift, kRow1 = 867, kRow2 = 909, kTextSize = 43, kTextMaxW = 660;

inline bool LoadArt(State& st) {
  if (st.tried) return !st.rgba.empty();
  st.tried = true;
  std::filesystem::path d = ufc3_pride_mu::ModsRoot() / "pride_vibe";
  std::ifstream f(d / "yellow_card.rgba", std::ios::binary);
  char hdr[12] = {};
  if (!f.read(hdr, 12) || std::memcmp(hdr, "RGBA", 4) != 0) {
    REXLOG_WARN("[yc] telop art missing: {}", rex::path_to_utf8(d / "yellow_card.rgba"));
    return false;
  }
  std::memcpy(&st.w, hdr + 4, 4);
  std::memcpy(&st.h, hdr + 8, 4);
  if (!st.w || !st.h || st.w > 4096 || st.h > 4096) return false;
  st.rgba.resize(size_t(st.w) * st.h * 4);
  if (!f.read(reinterpret_cast<char*>(st.rgba.data()), std::streamsize(st.rgba.size()))) {
    st.rgba.clear();
    return false;
  }
  std::ifstream t(d / "yellow_card.txt");
  std::string line;
  while (std::getline(t, line)) {
    std::istringstream ls(line);
    std::string name;
    float x, y, w, h;
    if (ls >> name >> x >> y >> w >> h) st.cells[name] = {x, y, w, h};
  }
  if (!st.cells.count("plate") || !st.cells.count("card")) {
    REXLOG_WARN("[yc] telop art: cells missing in yellow_card.txt");
    st.rgba.clear();
    return false;
  }
  return true;
}

class TelopDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit TelopDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}

 protected:
  void OnClose() override { S().posted = false; }

  void OnDraw(ImGuiIO& io) override {
    State& st = S();
    Telop tp;
    {
      std::lock_guard lock(st.m);
      if (!st.live) {
        Close();
        return;
      }
      tp = st.telop;
    }
    const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - tp.at).count();
    if (t >= kShowSecs) {
      std::lock_guard lock(st.m);
      if (st.telop.at == tp.at) st.live = false;
      Close();
      return;
    }
    const float a = ufc3_pride_mu::Ease(t / 0.2f) * (1.0f - ufc3_pride_mu::Ease((t - (kShowSecs - 0.3f)) / 0.3f));
    if (a <= 0) return;
    if (!st.tex && !st.rgba.empty() && ufc3_reveal::S().immediate)
      st.tex = ufc3_reveal::S().immediate->CreateTexture(st.w, st.h, rex::ui::ImmediateTextureFilter::kLinear, false,
                                                         st.rgba.data());
    if (!st.tex) return;
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (W < 16 || H < 16) return;
    ufc3_pride_mu::Frame fr;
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
    if (ImGui::Begin("##yellow_card", nullptr, wf)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const auto tex = reinterpret_cast<ImTextureID>(st.tex.get());
      const ImU32 tint = IM_COL32(255, 255, 255, int(255 * a));
      auto image = [&](const ImVec4& c, float x, float y, float scale) {
        dl->AddImage(tex, fr.P(x, y), fr.P(x + c.z * scale, y + c.w * scale), {c.x / st.w, c.y / st.h},
                     {(c.x + c.z) / st.w, (c.y + c.w) / st.h}, tint);
      };
      const ImVec4 plate = st.cells.at("plate"), card = st.cells.at("card");
      image(plate, kCoinX - kCoinPx * kPlateScale, kCoinY - kCoinPy * kPlateScale, kPlateScale);
      if (tp.card)
        image(card, kCardX - card.z * kCardScale * 0.5f, kCardY - card.w * kCardScale * 0.5f, kCardScale);
      ImFont* font = ufc3_reveal::S().head ? ufc3_reveal::S().head : ImGui::GetFont();
      ufc3_pride_mu::TextStyle ts{font, kTextSize, 2, IM_COL32(250, 236, 60, 255)};
      ts.shadow = 2;
      ufc3_pride_mu::Line(dl, fr, ts, kTextX, kRow1, 0, kTextMaxW, tp.name, a);
      ts.col = IM_COL32(236, 236, 236, 255);
      ufc3_pride_mu::Line(dl, fr, ts, kTextX, kRow2, 0, kTextMaxW, tp.line, a);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
  }
};

// Game thread (rules.h YellowCardStallTick): show the telop for corner c's warning (card false) or card. Name = the
// corner's fighter as the game builds it (titles.h cache; built once via the titles screen's lookup when the cache has
// no entry: yc-card-1, Fedor 334 had none).
std::string Show(const PPCContext& ctx, uint8_t* base, int corner, const std::string& line, bool card) {
  const int id = ufc3_titles::CornerId(base, corner);
  std::string name = ufc3_tscreen::NameOf(ctx, base, id);
  const std::string log = fmt::format("id {} '{}'", id, name);
  if (name.empty()) name = corner ? "BLUE CORNER" : "RED CORNER";
  State& st = S();
  {
    std::lock_guard lock(st.m);
    if (!LoadArt(st)) return log + " no art";
    st.telop = {ufc3_pride_mu::Upper(name), line, card, std::chrono::steady_clock::now()};
    st.live = true;
  }
  if (st.posted.exchange(true)) return log;
  ufc3_reveal::State& rs = ufc3_reveal::S();
  if (!rs.post || !rs.drawer) {
    st.posted = false;
    return log + " no drawer";
  }
  rs.post([] {
    if (ufc3_reveal::S().drawer) new TelopDialog(ufc3_reveal::S().drawer);
  });
  return log;
}

}  // namespace ufc3_yc_telop
