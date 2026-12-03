// NOT BUILT since the main merge (bbf0910): main's quick_fight.h has its own ufc3_menu_walk (other step syntax),
// so this older driver is no longer included in main.cpp. Kept for reference only.
// ufc3 - menu walk (test only): drive the menus by scene name instead of by clock.
//
//   --ufc3_menu_walk="MAIN_MENU:DOWN;MAIN_MENU:A;GAME_MODE:DOWNx5;GAME_MODE:A;*:A"
//
// Until a scene whose script name starts with MAIN_MENU shows, the stand-in pad alternates A and START every 0.5 s
// (boot screens, title), as quick_fight.h does. Then the steps run in order. A step is "<scene>:<buttons>[x<n>]":
// it waits until the current scene's script name (flow [0x834458F8]+16, name at scene+136) starts with <scene>
// ("*" = any scene), then presses <buttons> ("A", "DOWN", "A+B", ...: A B X Y START BACK UP DOWN LEFT RIGHT LB RB)
// <n> times, ~100 ms each, at least ufc3_menu_walk_gap ms after the scene came up and after the previous press.
// "<scene>:wait<ms>" only waits. After the last step the pad is left alone (scripted / CPU fight).
// Every scene change and press is logged as "[walk] <s> s: ..." (seconds since launch).
// Off unless --ufc3_menu_walk is given; not used together with --ufc3_quick_fight.

#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <windows.h>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "bare_knuckle.h"  // ufc3_bk::g_on_pad / g_virtual_pad
#include "quick_fight.h"   // ufc3_quick::SceneName / Readable / L32 / S16 / Since

REXCVAR_DEFINE_STRING(ufc3_menu_walk, "", "ufc3",
                      "Test only: drive the menus by scene name, e.g. MAIN_MENU:DOWN;MAIN_MENU:A;*:A "
                      "(src/menu_walk.h); empty = off");
REXCVAR_DEFINE_INT32(ufc3_menu_walk_gap, 900, "ufc3", "Menu walk: ms between presses and after a scene change");

namespace ufc3_walk {

struct Step {
  std::string scene;   // prefix, "*" = any
  uint16_t buttons = 0;
  int count = 1;
  int wait_ms = 0;     // "wait<ms>" step
};

inline uint16_t Button(const std::string& b) {
  static const std::pair<const char*, uint16_t> kNames[] = {
      {"UP", 0x0001},    {"DOWN", 0x0002}, {"LEFT", 0x0004}, {"RIGHT", 0x0008}, {"START", 0x0010},
      {"BACK", 0x0020},  {"LB", 0x0100},   {"RB", 0x0200},   {"A", 0x1000},     {"B", 0x2000},
      {"X", 0x4000},     {"Y", 0x8000}};
  for (auto& [n, v] : kNames)
    if (b == n) return v;
  return 0;
}

inline std::vector<Step> Parse(const std::string& text) {
  std::vector<Step> steps;
  size_t i = 0;
  while (i < text.size()) {
    size_t j = text.find(';', i);
    if (j == std::string::npos) j = text.size();
    std::string item = text.substr(i, j - i);
    i = j + 1;
    size_t c = item.rfind(':');
    if (c == std::string::npos || c == 0) continue;
    Step s;
    s.scene = item.substr(0, c);
    std::string act = item.substr(c + 1);
    if (act.rfind("wait", 0) == 0) {
      s.wait_ms = std::atoi(act.c_str() + 4);
    } else {
      size_t x = act.rfind('x');
      if (x != std::string::npos && x + 1 < act.size() && std::isdigit(uint8_t(act[x + 1]))) {
        s.count = std::max(1, std::atoi(act.c_str() + x + 1));
        act = act.substr(0, x);
      }
      size_t k = 0;
      while (k <= act.size()) {
        size_t p = act.find('+', k);
        if (p == std::string::npos) p = act.size();
        s.buttons |= Button(act.substr(k, p - k));
        k = p + 1;
      }
      if (!s.buttons) {
        REXLOG_WARN("[walk] step '{}': no known button", item);
        continue;
      }
    }
    steps.push_back(s);
  }
  return steps;
}

struct State {
  bool parsed = false;
  std::vector<Step> steps;
  size_t step = 0;
  int done_in_step = 0;
  bool main_menu = false;
  uint64_t first_poll = 0, scene_at = 0, last_press = 0, press_until = 0, wait_from = 0;
  uint16_t pressing = 0, last_inject = 0;
  uint32_t scene = 0, scene_vt = 0, bump = 0;
  std::string name;
  bool finished_logged = false;
};
inline State g;

inline bool On() { return !REXCVAR_GET(ufc3_menu_walk).empty(); }

inline uint16_t Tick(uint8_t* base) {
  using namespace ufc3_quick;
  const uint64_t now = GetTickCount64();
  if (!g.parsed) {
    g.parsed = true;
    g.steps = Parse(REXCVAR_GET(ufc3_menu_walk));
    REXLOG_INFO("[walk] {} steps", g.steps.size());
  }
  if (!g.first_poll) g.first_poll = now;
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t scene = (flow && Readable(base, flow + 16, 4)) ? L32(base, flow + 16) : 0;
  uint32_t vt = (scene && Readable(base, scene, 4)) ? L32(base, scene) : 0;
  if (scene != g.scene || vt != g.scene_vt) {
    g.scene = scene;
    g.scene_vt = vt;
    g.name = scene ? SceneName(base, scene) : std::string();
    g.scene_at = now;
    REXLOG_INFO("[walk] {:.1f} s: scene '{}' (vt {:08X})", Since(), g.name, vt);
    if (g.name.rfind("MAIN_MENU", 0) == 0 && !g.main_menu) {
      g.main_menu = true;
      REXLOG_INFO("[walk] {:.1f} s: main menu", Since());
    }
  }
  if (g.pressing) {
    if (now < g.press_until) return g.pressing;
    g.pressing = 0;
    g.last_press = now;
  }
  if (!g.main_menu) {  // boot: A and START in turn, 100 ms every 500 ms
    uint64_t t = now - g.first_poll, slot = t / 500;
    if (t % 500 >= 100) return 0;
    return (slot & 1) ? 0x0010 : 0x1000;
  }
  if (g.step >= g.steps.size()) {
    if (!g.finished_logged) {
      g.finished_logged = true;
      REXLOG_INFO("[walk] {:.1f} s: all steps done (scene '{}')", Since(), g.name);
    }
    return 0;
  }
  const Step& s = g.steps[g.step];
  if (s.scene != "*" && g.name.rfind(s.scene, 0) != 0) return 0;
  const uint64_t gap = uint64_t(std::max(100, int(REXCVAR_GET(ufc3_menu_walk_gap))));
  if (now - g.scene_at < gap || now - g.last_press < gap) return 0;
  if (s.wait_ms) {
    if (!g.wait_from) g.wait_from = now;
    if (now - g.wait_from < uint64_t(s.wait_ms)) return 0;
    g.wait_from = 0;
    REXLOG_INFO("[walk] {:.1f} s: step {} waited {} ms on '{}'", Since(), g.step, s.wait_ms, g.name);
    ++g.step;
    g.last_press = now;
    return 0;
  }
  g.pressing = s.buttons;
  g.press_until = now + 100;
  REXLOG_INFO("[walk] {:.1f} s: step {} press {:04X} ({}/{}) on '{}'", Since(), g.step, s.buttons,
              g.done_in_step + 1, s.count, g.name);
  if (++g.done_in_step >= s.count) {
    g.done_in_step = 0;
    ++g.step;
  }
  return g.pressing;
}

inline void (*g_prev_pad)(uint8_t*, uint32_t, uint32_t) = nullptr;
inline bool (*g_prev_virtual)(uint8_t*, uint32_t, uint32_t) = nullptr;
inline void OnPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (g_prev_pad) g_prev_pad(base, user, state);
  if (user != 0 || !On()) return;
  using namespace ufc3_quick;
  uint16_t add = Tick(base);
  if (add != g.last_inject) {
    g.last_inject = add;
    ++g.bump;
  }
  S16(base, state + 4, uint16_t(L16(base, state + 4) | add));
  S32(base, state, L32(base, state) + g.bump);
}
inline bool VirtualPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (g_prev_virtual && g_prev_virtual(base, user, state)) return true;
  if (user != 0 || !On()) return false;
  std::memset(base + state, 0, 16);
  ufc3_quick::S32(base, state, 1);
  return true;
}
inline const bool kPadHook = (g_prev_pad = ufc3_bk::g_on_pad, g_prev_virtual = ufc3_bk::g_virtual_pad,
                              ufc3_bk::g_on_pad = &OnPad, ufc3_bk::g_virtual_pad = &VirtualPad, true);

}  // namespace ufc3_walk
