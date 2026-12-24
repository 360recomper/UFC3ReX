// PRIDE referee card display.
//
// On a stall break that warns or cards a fighter (ufc3_yellow_card 2), a host-drawn telop shows for a few seconds at
// the spot of the stock PRIDE fight-start name plate, as the owner-approved mockup
// (reference mockup): the stock plate (PRD_card Prd_crd: PRIDE coin + bar),
// a glossy yellow card in the slot right of the coin (cards only, not on a warning), row 1 the fighter's name in
// yellow, row 2 "YELLOW CARD" / "WARNING" in white. Letters = the career reveal font (the game's DIN-style face) via
// the PRIDE matchup overlay's text helpers. The game keeps running underneath (the stock break is already on screen).
// Art: <mods>/pride_vibe/yellow_card.rgba + .txt (mods_src/venues/tools/era_mat/hud/make_yellow_card.py). Without
// the art (old pack + new exe) the same rows are drawn on a plain dark bar, so a penalty is never silent (review B6).
// A 5-slot card meter fills from the right and is shown only with the
// telop (owner: never on screen the whole fight). The decision line (rules.h YellowCardDecision) uses the same plate
// for 12 s. One entry per corner: both on screen at once = blue one row above red.

#pragma once

#include <atomic>
#include <chrono>
#include <cmath>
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
  int kind = 0;                // 0 warning, 1 yellow, 2 red
  std::vector<uint8_t> meter;  // cards oldest first (1 yellow, 2 red)
  float secs = 0;
  bool live = false;
  std::chrono::steady_clock::time_point at;
};

struct State {
  std::mutex m;
  Telop telop[2];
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

// Drop both result plates. Keep the queued/open dialog:
// OnDraw either consumes a fresh submission or closes the now-empty dialog.
void ResetFight() {
  State& st = S();
  std::lock_guard lock(st.m);
  for (auto& entry : st.telop) entry = {};
}

// Layout in 1920x1080 units: the stock fight-start plate's size and rows (subwheel-cleana 028), moved right by kShift
// so the round clock plate (bottom left, ends ~x 531) stays readable (yc-card-1 shot 027: the plate's own spot covers
// it). Coin centre, plate pixel scale, card centre, text column and the two rows' ink tops.
constexpr float kShift = 160;
constexpr float kCoinX = 452 + kShift, kCoinY = 902, kPlateScale = 1.11f, kCoinPx = 71.5f, kCoinPy = 60.5f;
constexpr float kCardX = 614 + kShift, kCardY = 904, kCardScale = 0.5f;
constexpr float kTextX = 721 + kShift, kRow1 = 867, kRow2 = 909, kTextSize = 43, kTextMaxW = 660;
// Card meter at the plate's right end (dark inside ends at x ~1592, jyc-p1-ladder5b shot 002), across both rows as in
// the owner refs: 5 slots, slot size, gap, its right edge and top; the rows shrink to end kMeterGap left of it (12-05:
// placed after the text, "RED CARD: REPEAT WARNINGS" pushed it off the plate). A second entry sits kStackDy above.
constexpr int kMeterSlots = 5;
constexpr float kSlotW = 24, kSlotH = 58, kSlotGap = 4, kMeterRight = 1562, kSlotTop = 872, kMeterGap = 22;
constexpr float kMeterX = kMeterRight - kMeterSlots * kSlotW - (kMeterSlots - 1) * kSlotGap;
constexpr float kStackDy = 118;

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
 private:
  int last_trace_ = -99;
  bool closed_by_draw_ = false;

 public:
  explicit TelopDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}

 protected:
  void OnClose() override {
    if (!closed_by_draw_) S().posted = false;
  }

  void OnDraw(ImGuiIO& io) override {
    State& st = S();
    Telop tp[2];
    const auto now = std::chrono::steady_clock::now();
    {
      std::lock_guard lock(st.m);
      for (int c = 0; c < 2; ++c) {
        Telop& t = st.telop[c];
        if (t.live && std::chrono::duration<float>(now - t.at).count() >= t.secs) t.live = false;
        tp[c] = t;
      }
      if (!tp[0].live && !tp[1].live) {
        // posted clears under the lock Show publishes under: a card published after this point posts a new dialog.
        st.posted = false;
        closed_by_draw_ = true;
        Close();
        return;
      }
    }
    if (!st.tex && !st.rgba.empty() && ufc3_reveal::S().immediate)
      st.tex = ufc3_reveal::S().immediate->CreateTexture(st.w, st.h, rex::ui::ImmediateTextureFilter::kLinear, false,
                                                         st.rgba.data());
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
      const int before = dl->VtxBuffer.Size;
      const bool both = tp[0].live && tp[1].live;
      for (int c = 0; c < 2; ++c)
        if (tp[c].live) DrawOne(dl, fr, st, tp[c], both && c == 1 ? -kStackDy : 0, now);
      if (REXCVAR_GET(ufc3_trace_rules)) {
        const int key = both ? 3 : tp[0].live ? 1 : 2;
        if (last_trace_ != key) {
          REXLOG_INFO("[yc-ui] cards={}/{} vertices={} art={}", tp[0].live, tp[1].live,
                      dl->VtxBuffer.Size - before, !!st.tex);
          last_trace_ = key;
        }
      }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
  }

 private:
  static void DrawOne(ImDrawList* dl, const ufc3_pride_mu::Frame& fr, State& st, const Telop& tp, float dy,
                      std::chrono::steady_clock::time_point now) {
    const float t = std::chrono::duration<float>(now - tp.at).count();
    const float a = ufc3_pride_mu::Ease(t / 0.2f) * (1.0f - ufc3_pride_mu::Ease((t - (tp.secs - 0.3f)) / 0.3f));
    if (a <= 0) return;
    auto col = [a](int r, int g, int b, int al = 255) { return IM_COL32(r, g, b, int(al * a)); };
    if (st.tex) {
      const auto tex = reinterpret_cast<ImTextureID>(st.tex.get());
      auto image = [&](const ImVec4& c, float x, float y, float scale, ImU32 tint) {
        dl->AddImage(tex, fr.P(x, y), fr.P(x + c.z * scale, y + c.w * scale), {c.x / st.w, c.y / st.h},
                     {(c.x + c.z) / st.w, (c.y + c.w) / st.h}, tint);
      };
      const ImVec4 plate = st.cells.at("plate"), card = st.cells.at("card");
      image(plate, kCoinX - kCoinPx * kPlateScale, kCoinY - kCoinPy * kPlateScale + dy, kPlateScale,
            col(255, 255, 255));
      if (tp.kind)
        image(card, kCardX - card.z * kCardScale * 0.5f, kCardY - card.w * kCardScale * 0.5f + dy, kCardScale,
              tp.kind == 2 ? col(255, 60, 50) : col(255, 255, 255));
    } else {
      // No art: a plain dark bar behind the rows and a flat card.
      dl->AddRectFilled(fr.P(kCoinX - 70, 850 + dy), fr.P(kMeterRight + 30, 962 + dy), col(14, 14, 18, 215),
                        6 * fr.k);
      if (tp.kind)
        dl->AddRectFilled(fr.P(kCardX - 26, kCardY - 36 + dy), fr.P(kCardX + 26, kCardY + 36 + dy),
                          tp.kind == 2 ? col(214, 34, 30) : col(250, 206, 30), 4 * fr.k);
    }
    ImFont* font = ufc3_reveal::S().head ? ufc3_reveal::S().head : ImGui::GetFont();
    ufc3_pride_mu::TextStyle ts{font, kTextSize, 2, IM_COL32(250, 236, 60, 255)};
    ts.shadow = 2;
    const float max_w = tp.meter.empty() ? kTextMaxW : kMeterX - kMeterGap - kTextX;
    ufc3_pride_mu::Line(dl, fr, ts, kTextX, kRow1 + dy, 0, max_w, tp.name, a);
    ts.col = tp.kind == 2 ? IM_COL32(255, 96, 84, 255) : IM_COL32(236, 236, 236, 255);
    ufc3_pride_mu::Line(dl, fr, ts, kTextX, kRow2 + dy, 0, max_w, tp.line, a);
    if (tp.meter.empty()) return;
    // Meter: the right slot holds the 1st card, later cards fill leftwards.
    const int n = int(std::min<size_t>(tp.meter.size(), kMeterSlots));
    for (int i = 0; i < kMeterSlots; ++i) {
      const float x = kMeterX + i * (kSlotW + kSlotGap), y = kSlotTop + dy;
      const int card = kMeterSlots - 1 - i;
      const uint8_t kind = card < n ? tp.meter[card] : 0;
      const ImVec2 p0 = fr.P(x, y), p1 = fr.P(x + kSlotW, y + kSlotH);
      dl->AddRectFilled(p0, p1, kind == 1 ? col(250, 206, 30) : kind == 2 ? col(196, 28, 26) : col(30, 32, 38, 220),
                        3 * fr.k);
      dl->AddRect(p0, p1, kind ? col(20, 20, 20, 230) : col(96, 98, 106, 230), 3 * fr.k, 0,
                  std::max(1.0f, 1.5f * fr.k));
      if (!kind) continue;
      const char* g = kind == 1 ? "!" : "X";
      const float px = 28 * fr.k;
      const ImVec2 sz = font->CalcTextSizeA(px, FLT_MAX, 0, g);
      dl->AddText(font, px, {std::floor((p0.x + p1.x - sz.x) * 0.5f), std::floor((p0.y + p1.y - sz.y) * 0.5f)},
                  kind == 1 ? col(24, 20, 8) : col(255, 236, 230), g);
    }
  }
};

inline bool EnsureDialog(State& st) {
  if (st.posted.exchange(true)) return true;
  ufc3_reveal::State& rs = ufc3_reveal::S();
  if (!rs.post || !rs.drawer) {
    st.posted = false;
    return false;
  }
  rs.post([] {
    if (ufc3_reveal::S().drawer) new TelopDialog(ufc3_reveal::S().drawer);
    else S().posted = false;
  });
  return true;
}

// Game thread (rules.h YcBreak): show the telop for corner c's warning (card false) or card. Name = the
// corner's fighter as the game builds it (titles.h cache; built once via the titles screen's lookup when the cache has
// no entry: yc-card-1, Fedor 334 had none).
std::string Show(const PPCContext& ctx, uint8_t* base, int corner, const std::string& line, int kind,
                 const std::vector<uint8_t>& meter, float secs) {
  const int id = ufc3_titles::CornerId(base, corner);
  std::string name = ufc3_tscreen::NameOf(ctx, base, id);
  std::string log = fmt::format("id {} '{}'", id, name);
  if (name.empty()) name = corner ? "BLUE CORNER" : "RED CORNER";
  State& st = S();
  {
    std::lock_guard lock(st.m);
    if (!LoadArt(st)) log += " no art (text bar)";
    st.telop[corner & 1] = {ufc3_pride_mu::Upper(name), line, kind, meter, secs, true,
                            std::chrono::steady_clock::now()};
  }
  return EnsureDialog(st) ? log : log + " no drawer";
}

}  // namespace ufc3_yc_telop
