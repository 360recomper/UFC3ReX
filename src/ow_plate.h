// ufc3 - open weight on SELECT FIGHTER: the class plates and the OPEN WEIGHT tag (QUEUE OW-SELECT-PLATE).
//
// Host-drawn over the game like the career cards (career_reveal.h: same drawer, UI-thread poster and fonts), laid out
// on the approved mockup UFC-tests/open-weight/sheet_open_weight.jpg (1280x720 units, scaled into the 16:9 picture):
//   - per side, under its name bar: a slim plate 'LB  <CLASS>  RB' with a gold top line (side 0 in the rule set's
//     colour: UFC red, PRIDE blue; side 1 grey) and one pip per class (UFC 7: HW..BW, PRIDE 4: HW MW WW LW),
//     the open class gold;
//   - a gold OPEN WEIGHT tag on the title bar.
// Shown only while SELECT FIGHTER runs split for open weight (open_weight.h: g_class set, select frame ticking) and
// its own legend is up (nav 17; the strengths / help pages and the venue screen hide it). Reads nothing from game
// memory on the UI thread: open_weight.h publishes the state each select frame.

#pragma once

#include <atomic>
#include <chrono>
#include <string>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/ui/imgui_dialog.h>

#include "career_reveal.h"

REXCVAR_DEFINE_BOOL(ufc3_open_weight_plate, true, "ufc3",
                    "Open weight SELECT FIGHTER: draw each player's class plate (LB / RB + class pips) and the OPEN WEIGHT tag");

namespace ufc3_ow_plate {

// Published by the game thread (open_weight.h OnFrame / the legend hook in attire_pick.h).
inline std::atomic<int> g_cls[2] = {-1, -1};
inline std::atomic<bool> g_pride{false};
inline std::atomic<int> g_nav{-1};          // last SELECT FIGHTER legend nav (17 = the screen's own legend)
inline std::atomic<uint64_t> g_tick{0};     // GetTickCount64 of the last split select frame
inline std::atomic<bool> g_posted{false};   // a dialog is (being) made

inline const char* ClassName(int cls) {
  static const char* kName[7] = {"HEAVYWEIGHT", "LIGHT HEAVYWEIGHT", "MIDDLEWEIGHT", "WELTERWEIGHT",
                                 "LIGHTWEIGHT", "FEATHERWEIGHT", "BANTAMWEIGHT"};
  return cls >= 0 && cls < 7 ? kName[cls] : "";
}

// Pip index of a class in the rule set's order (UFC HW..BW; PRIDE HW MW WW LW), -1 if not in it.
inline int PipOf(int cls, bool pride) {
  static const int kPride[4] = {0, 2, 3, 4};
  if (!pride) return cls >= 0 && cls < 7 ? cls : -1;
  for (int i = 0; i < 4; ++i)
    if (kPride[i] == cls) return i;
  return -1;
}

inline bool Visible() {
  if (!REXCVAR_GET(ufc3_open_weight_plate) || g_cls[0] < 0 || g_cls[1] < 0 || g_nav != 17) return false;
  return GetTickCount64() - g_tick.load(std::memory_order_relaxed) < 1000;  // select frames stall while a 3D preview loads
}

// ---- drawing (UI thread) ---------------------------------------------------------------------------------------

struct Frame {  // the game's 16:9 picture inside the window, in 1280x720 units
  float x0, y0, k;
  ImVec2 P(float x, float y) const { return {x0 + x * k, y0 + y * k}; }
};

inline ImU32 Rgba(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }

inline void Text(ImDrawList* dl, ImFont* f, float size, ImVec2 c, ImU32 col, const char* s) {  // centred on c
  ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, s);
  dl->AddText(f, size, {std::floor(c.x - sz.x * 0.5f), std::floor(c.y - sz.y * 0.5f)}, col, s);
}

// Pad key: dark rounded key with white letters (the mockup's glyph). Returns its width in units.
inline float Key(ImDrawList* dl, ImFont* f, const Frame& fr, float x, float y, const char* label, bool right) {
  const float h = 22, fs = 13;
  float w = f->CalcTextSizeA(fs * fr.k, FLT_MAX, 0, label).x / fr.k + 12;
  if (right) x -= w;
  dl->AddRectFilled(fr.P(x, y), fr.P(x + w, y + h), Rgba(30, 30, 30), 6 * fr.k);
  dl->AddRect(fr.P(x, y), fr.P(x + w, y + h), Rgba(200, 200, 200), 6 * fr.k, 0, std::max(1.0f, fr.k));
  Text(dl, f, fs * fr.k, fr.P(x + w * 0.5f, y + h * 0.5f), Rgba(255, 255, 255), label);
  return w;
}

inline void Plate(ImDrawList* dl, ImFont* f, const Frame& fr, float x0, float x1, float y, int cls, bool pride, int side) {
  const float h = 30;
  ImU32 fill = side == 1 ? Rgba(70, 70, 70, 235) : (pride ? Rgba(12, 45, 125, 235) : Rgba(120, 10, 10, 235));
  ImVec2 q[4] = {fr.P(x0, y), fr.P(x1, y), fr.P(x1 - 10, y + h), fr.P(x0 + 10, y + h)};
  dl->AddConvexPolyFilled(q, 4, fill);
  dl->AddLine(fr.P(x0, y), fr.P(x1, y), Rgba(230, 190, 60), 2 * fr.k);
  Key(dl, f, fr, x0 + 14, y + 4, "LB", false);
  Key(dl, f, fr, x1 - 14, y + 4, "RB", true);
  float cx = (x0 + x1) * 0.5f;
  Text(dl, f, 19 * fr.k, fr.P(cx, y + 14), Rgba(255, 255, 255), ClassName(cls));
  const int n = pride ? 4 : 7, on = PipOf(cls, pride);
  for (int i = 0; i < n; ++i) {
    float px = cx + (float(i) - float(n - 1) * 0.5f) * 16;
    dl->AddRectFilled(fr.P(px - 6, y + h + 5), fr.P(px + 6, y + h + 8), i == on ? Rgba(230, 190, 60) : Rgba(110, 110, 110));
  }
}

inline void Tag(ImDrawList* dl, ImFont* f, const Frame& fr) {
  ImVec2 q[4] = {fr.P(860, 56), fr.P(1080, 56), fr.P(1070, 82), fr.P(850, 82)};
  dl->AddConvexPolyFilled(q, 4, Rgba(230, 190, 60));
  Text(dl, f, 20 * fr.k, fr.P(965, 69), Rgba(20, 20, 20), "OPEN WEIGHT");
}

class PlateDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit PlateDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}

 protected:
  void OnClose() override { g_posted = false; }

  void OnDraw(ImGuiIO& io) override {
    if (!Visible()) {
      Close();
      return;
    }
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (W < 16 || H < 16) return;
    Frame fr;
    fr.k = std::min(W / 1280.0f, H / 720.0f);
    fr.x0 = (W - 1280 * fr.k) * 0.5f;
    fr.y0 = (H - 720 * fr.k) * 0.5f;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({W, H});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##ow_plate", nullptr, flags)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImFont* f = ufc3_reveal::S().head ? ufc3_reveal::S().head : ImGui::GetFont();
      const bool pride = g_pride;
      Plate(dl, f, fr, 160, 515, 398, g_cls[0], pride, 0);
      Plate(dl, f, fr, 785, 1115, 398, g_cls[1], pride, 1);
      Tag(dl, f, fr);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
  }
};

// Game thread, each split select frame: publish the state, make the dialog when it should show.
inline void Publish(int cls0, int cls1, bool pride) {
  g_cls[0] = cls0;
  g_cls[1] = cls1;
  g_pride = pride;
  g_tick.store(GetTickCount64(), std::memory_order_relaxed);
  if (!Visible() || g_posted.exchange(true)) return;
  ufc3_reveal::State& st = ufc3_reveal::S();
  if (!st.post || !st.drawer) {
    g_posted = false;
    return;
  }
  REXLOG_INFO("[openweight] class plates on screen ({} {} / {} {})", cls0, ClassName(cls0), cls1, ClassName(cls1));
  st.post([] {
    if (ufc3_reveal::S().drawer) new PlateDialog(ufc3_reveal::S().drawer);
  });
}

inline void Hide() {
  g_cls[0] = g_cls[1] = -1;
}

}  // namespace ufc3_ow_plate
