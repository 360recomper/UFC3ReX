// ufc3 - career test drive (TEST ONLY, --ufc3_career_test_drive, default off): pad-0 presses keyed to career events, so a
// self-test can go on past its first career fight without wall-clock script timings (those drift with the build, the
// fight length and the PC: runs desk-proof2/3, ufc-lap-director-proof2).
//
// It starts at the new career's difficulty screen (DOWN, A; then A for the energy box after it) and its first career menu (the new career's offer list, under the call-out: +8 s A = the first offer, UP =
// YES on its NO-preselected confirmation, A), then, from the career director's hooks:
//   result          A every 3.5 s through the result screens (EVT_RSLT, PLAYER_RSLT) until the career menu;
//   career menu     (first CAR_ACTION after a result) +9 s A = SCHEDULE FIGHT, +12.5 s A = the first offer (a fill-in
//                   offer's confirmation opens on NO), +14 s UP = YES, +15 s A;
//   CAR_EVENT_DLG   "upcoming event": DOWN = SIMULATE, A;
//   CAR_ACTION      after the event boxes: A = FIGHT NOW ("proceed to the event?" opens on NO), UP, A;
//   CAR_EVT_IF      the fight card: A = MY FIGHT.
// During the fight: A every 15 s (walkouts and the ring intro wait for one; idle pad otherwise, or the autopilot). Presses are held until the game polled pad 0
// twice and 250 ms passed (menus read the pad every few frames), through bare_knuckle.h's pad hook (needs pad 0
// connected: the input_script's "pad 0").

#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "bare_knuckle.h"

REXCVAR_DEFINE_BOOL(ufc3_career_test_drive, false, "ufc3",
                    "TEST ONLY: after the first career fight, press through results, SCHEDULE FIGHT, the event boxes and "
                    "MY FIGHT on career events (src/career_test_drive.h)");

namespace ufc3_career_drive {

constexpr uint16_t kA = 0x1000, kB = 0x2000, kUp = 0x1, kDown = 0x2, kLB = 0x0100, kRB = 0x0200;
enum Mode { kOff, kFirst, kResults, kHub, kEvents, kFight };

struct Press {
  double at;  // seconds since start-up
  uint16_t buttons;
};

struct State {
  std::mutex m;
  std::deque<Press> queue;
  Mode mode = kOff;
  double last_action = -100, last_card = -100, hub_at = -100, last_down = -100;
  // the press being held
  uint16_t down = 0;
  int polls = 0;
  double down_at = 0;
  uint32_t bump = 0;
};
inline State& S() {
  static State s;
  return s;
}
inline double Now() {
  static const auto t0 = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}
inline bool On() { return REXCVAR_GET(ufc3_career_test_drive); }

inline const char* Name(uint16_t b) { return b == kA ? "A" : b == kB ? "B" : b == kUp ? "UP" : b == kDown ? "DOWN" : b == kLB ? "LB" : b == kRB ? "RB" : "?"; }

// Caller holds the lock.
inline void Add(State& s, double delay, uint16_t b) { s.queue.push_back({Now() + delay, b}); }

// The first CAR_ACTION of the session: a new career opens on its offer list.
// SCHEDULE FIGHT, then flip through the first offer's fight-information pages (RB x3, LB x3: they read the
// opponent's history, which crashed on a legend before 10291d3), then the offer, UP + A = YES on a fill-in box, and B
// out of the empty SCHEDULE FIGHT screen a scheduled fill-in fight leaves.
inline void HubPresses(State& s) {
  Add(s, 9.0, kA);
  for (int i = 0; i < 3; ++i) Add(s, 11.0 + i, kRB);
  for (int i = 0; i < 3; ++i) Add(s, 14.0 + i, kLB);
  Add(s, 17.5, kA);
  Add(s, 19.0, kUp);
  Add(s, 20.0, kA);
  Add(s, 27.0, kB);
}

// The new career's first career menu (CAREER MAIN MENU, cursor on SCHEDULE FIGHT, the call-out on top) takes the same
// presses as the menu after a fight: A = SCHEDULE FIGHT, A = the first offer (any regular offer holds the encounter
// under the test cvar), UP + A = YES on a fill-in offer's NO-preselected confirmation. An upcoming-event box clears
// what is left.
inline void OnFirstMenu(State& s) {
  s.queue.clear();
  s.mode = kHub;
  s.hub_at = Now();
  HubPresses(s);
  REXLOG_INFO("[drive] first career menu: SCHEDULE FIGHT, first offer, YES");
}

inline void OnResult() {
  if (!On()) return;
  State& s = S();
  std::lock_guard lock(s.m);
  s.queue.clear();
  s.mode = kResults;
  for (int i = 0; i < 14; ++i) Add(s, 3.0 + 3.5 * i, kA);
  REXLOG_INFO("[drive] result: A every 3.5 s through the result screens");
}

// From the director's scene hook (sub_82A3FA88 wrapper).
inline void OnScene(uint32_t id) {
  if (!On()) return;
  constexpr uint32_t kAction = 0x8391AD15, kEventDlg = 0xC64C3603, kEvtIf = 0x586CFD98;
  State& s = S();
  std::lock_guard lock(s.m);
  const double now = Now();
  if (s.mode == kOff) {
    if (id == 0xA2574508) {  // CAR_STRT_DIFF: DOWN + A (difficulty), and again for a NO-preselected box after it
      s.queue.clear();
      // DOWN, A = the difficulty; then A for the boxes after it (the energy setting box opens on DEFAULT). The first
      // career menu clears what is left.
      // ("can't change the difficulty later, proceed?" opens on NO: UP + A).
      Add(s, 2.5, kDown);
      Add(s, 3.3, kA);
      // UP + A pairs: a box that opens late (busy desktop, b1-roster-new: the single UP came before it, then every A
      // hit NO) still gets YES; an UP before it only moves the list cursor, and the A after it opens the box.
      for (int i = 0; i < 5; ++i) {
        Add(s, 5.5 + 2.5 * i, kUp);
        Add(s, 6.3 + 2.5 * i, kA);
      }
      for (int i = 0; i < 4; ++i) Add(s, 19.5 + 3.5 * i, kA);
      REXLOG_INFO("[drive] difficulty: DOWN, A, UP + A pairs, then A for the boxes after it");
      return;
    }
    if (id == 0x8391AD15) {
      s.last_action = now;
      OnFirstMenu(s);
    }
    return;
  }
  if (id == kAction) {
    if (now - s.last_action < 4) return;  // the menu is set up twice in a row
    s.last_action = now;
    if (s.mode == kResults) {
      s.queue.clear();
      s.mode = kHub;
      s.hub_at = now;
      HubPresses(s);
      REXLOG_INFO("[drive] career menu: SCHEDULE FIGHT, first offer, YES");
    } else if (s.mode == kEvents || (s.mode == kHub && now - s.hub_at > 26)) {  // the list re-fires the menu scene
      s.queue.clear();
      // The menu now starts on FIGHT NOW: A opens "proceed to the event?" on NO, UP + A = YES. (UP first wrapped to
      // QUIT: run desk-final19.)
      Add(s, 2.5, kA);
      Add(s, 4.0, kUp);
      Add(s, 5.0, kA);
      REXLOG_INFO("[drive] career menu after the offer: FIGHT NOW, YES");
    }
  } else if (id == kEventDlg && (s.mode == kHub || s.mode == kEvents || s.mode == kFight)) {
    // (also while kFight: a box that opens after the card scene dropped us there; the queued MY FIGHT presses go)
    s.mode = kEvents;
    s.queue.clear();
    // The box takes input a moment after its scene (at native 3x presses at +1.5/+2.2 were lost and it sat on WATCH:
    // desk-legend-play1, ufc-lap-director-final10), so later, and once more; the next box or menu clears the rest.
    Add(s, 2.5, kDown);
    Add(s, 3.3, kA);
    Add(s, 7.0, kDown);
    Add(s, 7.8, kA);
    REXLOG_INFO("[drive] upcoming event box: SIMULATE");
  } else if (id == kEvtIf && (s.mode == kHub || s.mode == kEvents || s.mode == kFight)) {
    if (now - s.last_card < 10) return;
    s.last_card = now;
    s.queue.clear();
    s.mode = kFight;
    // The last upcoming-event box can close by itself straight into the fight card, so a DOWN meant for it lands
    // here and moves the cursor off MY FIGHT (run desk-final28 watched the undercard): UP first in that case.
    if (now - s.last_down < 3.0) {
      Add(s, 2.0, kUp);
      REXLOG_INFO("[drive] fight card right after a DOWN: UP back to MY FIGHT");
    }
    Add(s, 3.5, kA);
    // Then A every 15 s (the old scripts' cadence): the walkouts and ring intro wait for a press here. Cleared by the
    // fight result, or re-armed by the next card scene (a watched event's card while still in kFight).
    for (int i = 1; i <= 48; ++i) Add(s, 3.5 + 15.0 * i, kA);
    REXLOG_INFO("[drive] fight card: MY FIGHT");
  }
}

// bare_knuckle.h pad hook.
inline void (*g_prev_pad)(uint8_t*, uint32_t, uint32_t) = nullptr;
inline void OnPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (g_prev_pad) g_prev_pad(base, user, state);
  if (user != 0 || !On()) return;
  State& s = S();
  uint16_t add = 0;
  {
    std::lock_guard lock(s.m);
    const double now = Now();
    if (s.down) {
      ++s.polls;
      if (s.polls >= 2 && now - s.down_at >= 0.25) {
        s.down = 0;
      } else {
        add = s.down;
      }
    } else if (!s.queue.empty() && s.queue.front().at <= now) {
      s.down = s.queue.front().buttons;
      if (s.down == kDown) s.last_down = now;
      s.queue.pop_front();
      s.polls = 0;
      s.down_at = now;
      add = s.down;
      ++s.bump;
      REXLOG_INFO("[drive] press {}", Name(s.down));
    }
  }
  if (!add) return;
  uint16_t b = uint16_t(base[state + 4] << 8 | base[state + 5]) | add;
  base[state + 4] = uint8_t(b >> 8);
  base[state + 5] = uint8_t(b);
  uint32_t pkt = (uint32_t(base[state]) << 24 | uint32_t(base[state + 1]) << 16 | uint32_t(base[state + 2]) << 8 |
                  base[state + 3]) + s.bump;
  base[state] = uint8_t(pkt >> 24);
  base[state + 1] = uint8_t(pkt >> 16);
  base[state + 2] = uint8_t(pkt >> 8);
  base[state + 3] = uint8_t(pkt);
}
inline const bool kPadHook = (g_prev_pad = ufc3_bk::g_on_pad, ufc3_bk::g_on_pad = &OnPad, true);

}  // namespace ufc3_career_drive
