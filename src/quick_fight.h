// ufc3 - quick fight (test only): boot straight into one exhibition fight, no pad script.
//
//   --ufc3_quick_fight=red:260,blue:115,venue:mgm,ref:502,rules:ufc,class:hw,attire_red:0,attire_blue:1,intros:skip
//
// Keys (comma separated, any order; only red and blue are required):
//   red:<id> blue:<id>      select-screen record ids, any page (UFC / PRIDE / DLC / CAF); Fedor = 334 (his
//                           PRIDE-twin record, chara/260 model; 260 itself is on no page). A fighter not in the class
//                           list = ABORT logged, no presses, the game closes 10 s later.
//   class:<n|hw|lhw|mw|ww|lw|fw|bw>  bout weight class (PRIDE rules: hw/mw/ww/lw only, others = ABORT) (match options' row, settings +0x32923); the select
//                           screen lists that class, so both fighters must be in it (default: the game's)
//   rules:ufc|pride         ruleset (default ufc)
//   venue:<n|name>          an extra venue id from venues.txt (51..), a stage number (0-7, 20, 30) or a name:
//                           any msg redrock palms mandalay o2 bell mgm gym saitama (default: the screen's)
//   ref:<id>                referee 500-507 (502 = Big John, needs his mod files); default: the screen's
//   attire_red / attire_blue:0|1   main / alternate trunks (default: the select screen's rule); 2-8 = an extra attire
//                           (attire_counts.txt): the code gets engine attire 1 and the attire picker's slot says which
//                           real one it stands for (a raw 2 in the code crashed the fight load, CROCOP-ATTIRE2-CRASH)
//   pad:none|red|blue|both  corner pad 0 plays (default none = CPU vs CPU; red/blue + no input = idle-pad KO tests);
//                           both = red on pad 0, blue on pad 1 (connect pad 1 idle in the input script: an opponent
//                           that never moves, for strike look tests)
//   intros:skip|full        skip = A until the round starts; full = no presses after the venue screen
//                           (tale of the tape, walkouts, intros play as in a normal fight)
//   intro_tap:<s>           with intros:full, tap A every <s> seconds after the venue confirm, the way a player
//                           skips parts of the walkouts (tale-of-the-tape crash repro, FINDINGS-tot-crash.md)
//   intro_tap_phase:<s>     first of those taps <s> seconds after the confirm (default = intro_tap)
//   hold_venue:<s>          no presses for <s> seconds once the venue/referee screen is up (shots of that screen;
//                           "[quick] ... venue screen up" is logged when it opens)
//   hold_select:<s>         no presses for <s> seconds once SELECT FIGHTER is up (a --ufc3_test_pad_script step with
//                           until=select acts there, e.g. open weight flips); then the usual red/blue cursor check + A
//   hold_options:<s>        no presses for <s> seconds once MATCH OPTIONS is up (a test pad step with until=options
//                           acts there, e.g. the WEIGHT CLASS row's OPEN WEIGHT)
//   photo:freeze           at the round start, hand off to photo mode: 'enter' + 'freeze 1' in the photo
//                           command file (needs the native renderer; sets ufc3_photo_mode / _cmd_file if unset)
//   photo_delay:<s>         seconds after the round start for that hand-off (default 0.5)
//   exit:<s>                close the game <s> seconds after the round start (WM_CLOSE, as the harness does)
//   exit_end:<s>            close the game <s> seconds after the fight ends (stoppage or decision: match phase
//                           200+ / 10000+); default 15, -1 = keep the result screens
//   next:<venue|rematch>    a second fight in the same session (mat blood carry-over test, claude/venue-blood-clear):
//                           on the results menu (match phase 400+, +10 s) 'rematch' = A on REMATCH; a venue (same
//                           forms as venue:) = LEFT + A on SELECT FIGHTER (every 6 s until the select screen opens),
//                           then the same fighters / class at that venue. exit_end then counts from the second fight.
//                           A chain of several: next:20+75 (each '+' item one more fight, in order; claude/tipbar-hook:
//                           venue 75 -> stock 20 -> 75 in one session). An item -1 leaves that fight's venue to the
//                           screen's cursor (a hand pick: hold_venue + a test pad step with until=venue).
//
// How: the game's own menu flow runs, driven by a stand-in pad (A every 0.5 s, plus START until the main
// menu) while each choice is put in place where the game reads it:
// - Rules: on the RULE_SELECT scene (flow [0x834458F8]+16, script name at scene+136) one RIGHT = PRIDE, then A.
//   (sub_82A49370, which reads the UFC/PRIDE item and calls SetPRIDE, is not on the A path: hooking it did nothing.)
// - Fighters: the select screen's init (sub_829A80C8) starts each side's cursor on the fighter in the match
//   settings' corner record (0x83541FE0 + corner*20712, +0 = id*100 + attire) when that fighter is in the
//   class list. We write both records (and the class) just before the init, so the
//   screen opens on our two fighters and A picks them, preview, attire rule and all. The class list comes from
//   the bout's weight class byte (settings +0x32923, set by match options), which we set at the same moment.
// - Venue: just before the venue/referee confirm (sub_829C3180 via venues.h), the venue cursor (+804, or
//   venues.h's virtual cursor for an extra venue) is set to the requested entry, so the confirm's own
//   SetStage and venues.h's cage/ring swap run as for a picked venue.
// - Referee and attire: right after the confirm (it stored ref*100 at settings +0xA1D0, fighter codes at +0),
//   those fields get the requested values.
// - Round start = the round clock running: the match object's ([0x83574A08]) elapsed round time at +15832 counts up
//   (sub_82B7E270 adds the frame delta only while the round is live); the match phase (+15632) stays -1 from the load
//   through round 1 (101+ = round end, logged as a fallback).
// Each milestone is logged as "[quick] <s> s: ..." with seconds since process start.
//
// Off unless --ufc3_quick_fight is given (empty default): nothing here runs in normal play.

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <windows.h>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "bare_knuckle.h"  // ufc3_bk::g_on_pad / g_virtual_pad
#include "blood.h"         // ufc3_blood::g_paint_pause_until (the doctor visit's window)
#include "attire_pick.h"   // ufc3_attire::ForceExtra (attire_red/blue 2+)
#include "venues.h"        // ufc3_venues (extra venue list, confirm callbacks)
REXCVAR_DECLARE(bool, ufc3_test_career_quickwin);
#include "cutscene_60.h"   // ufc3_cs60::g_halved (walkouts / intros run at the halved frame rate)
#include "first_run_save.h"  // ufc3_first_run::g_state (menu walk boot presses)

REXCVAR_DEFINE_STRING(ufc3_quick_fight, "", "ufc3",
                      "Test only: boot straight into one exhibition fight, e.g. red:260,blue:115,venue:mgm,"
                      "ref:502,rules:ufc,class:hw,intros:skip (keys in src/quick_fight.h); empty = off");
REXCVAR_DEFINE_BOOL(ufc3_quick_fight_trace, false, "ufc3", "Quick fight: log every scene change, press and phase");

REXCVAR_DEFINE_STRING(ufc3_menu_walk, "", "ufc3",
                      "Test only: drive the menus by scene, e.g. A*!MAIN_MENU,sleep:2000,DOWN,log:x (steps in "
                      "src/quick_fight.h); empty = off");

REX_EXTERN(__imp__sub_829A80C8);  // select fighter screen: init (cursor from the corner records)

namespace ufc3_quick {

constexpr uint32_t kSettings = 0x83541FE0;  // match settings; corner records at +0 / +20712
constexpr uint32_t kCorner = 20712;
constexpr uint32_t kRefField = 41424;       // +0xA1D0: referee id * 100
constexpr uint32_t kFlowPtr = 0x834458F8;   // flow / mode object; +16 = current scene
constexpr uint32_t kMatchPtr = 0x83574A08;  // match object; +15632 = phase (-1 = live fight)
constexpr uint32_t kMatchPhase = 15632;
constexpr uint32_t kRuleBlock = 0x32920;     // 14-byte rule preset (+2 = PRIDE)
constexpr uint32_t kClassByte = 0x32923;     // weight class of the bout (match options; select screen +3484)
constexpr uint32_t kSelectVt = 0x82108DB0;
constexpr uint32_t kVenueVt = 0x82107DC0;
constexpr uint32_t kUfcTable = 0x82107C54;  // venue cursor 1..8 -> stage
constexpr uint32_t kVenueSel = 804, kVenueCount = 224;
constexpr uint16_t kA = 0x1000, kStart = 0x0010;

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
inline void S32(uint8_t* base, uint32_t a, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + a, &v, 4);
}
inline uint16_t L16(uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, base + a, 2);
  return _byteswap_ushort(v);
}
inline void S16(uint8_t* base, uint32_t a, uint16_t v) {
  v = _byteswap_ushort(v);
  std::memcpy(base + a, &v, 2);
}
// Readable: same answers as one VirtualQuery per call, but positive answers are cached (2026-11-13, netplay stage 2).
// VirtualQuery over the big committed guest regions costs ~1-3 ms per call (the kernel walks the region's pages to size it);
// Tick() runs it several times on every user-0 pad read, which was ~10 ms of the laptop's game thread per frame in
// quick-fight runs (FINDINGS-netplay-stage2.md 2c). A cached hit must lie inside a region VirtualQuery reported committed and
// readable, be younger than 250 ms, and still be readable in the guest page table (BaseHeap::QueryRangeAccess, no system
// call), so memory the game frees is never answered from the cache. "Not readable" is never cached.
inline bool GuestPagesReadable(uint32_t a, uint32_t n) {
  auto* mem = rex::system::kernel_memory();
  auto* heap = mem ? mem->LookupHeap(a) : nullptr;
  if (!heap || n == 0) return false;
  return heap->QueryRangeAccess(a, a + n - 1) != rex::memory::PageAccess::kNoAccess;
}
inline bool Readable(uint8_t* base, uint32_t a, uint32_t n) {
  if (a < 0x10000) return false;
  struct Hit {
    uint8_t* lo = nullptr;
    uint8_t* hi = nullptr;
    uint64_t at = 0;
  };
  static thread_local Hit hits[4];
  static thread_local unsigned next = 0;
  uint8_t* p = base + a;
  const uint64_t now = GetTickCount64();
  for (const Hit& h : hits)
    if (h.lo && p >= h.lo && p + n <= h.hi && now - h.at < 250 && GuestPagesReadable(a, n)) return true;
  MEMORY_BASIC_INFORMATION mi;
  if (!VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
  if (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
  uint8_t* lo = static_cast<uint8_t*>(mi.BaseAddress);
  uint8_t* hi = lo + mi.RegionSize;
  if (hi < p + n) return false;
  hits[next++ & 3] = {lo, hi, now};
  return true;
}

// Seconds since the process started (the launch), for the timing lines.
inline double Since() {
  FILETIME c, e, k, u, now;
  if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0;
  GetSystemTimeAsFileTime(&now);
  auto q = [](const FILETIME& f) { return (uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
  return double(q(now) - q(c)) / 1e7;
}

struct Spec {
  bool on = false;
  int red = -1, blue = -1;
  int cls = -1;
  int pride = -1;          // -1 = the game's choice
  int venue_id = -1;       // extra venue id (venues.txt)
  int stage = -1;          // stock stage
  bool venue_any = false;  // cursor 0
  int ref = -1;
  int attire[2] = {-1, -1};
  int pad = -1;            // corner pad 0 plays, -1 = none
  bool intros_full = false;
  double intro_tap = 0;     // with intros_full: A every this many seconds after the confirm (0 = none)
  double intro_tap_phase = -1;
  double hold_venue = 0;    // seconds without presses once the venue screen is up
  double hold_select = 0;   // seconds without presses once SELECT FIGHTER is up (a --ufc3_test_pad_script acts there)
  double hold_options = 0;  // seconds without presses once MATCH OPTIONS is up (a --ufc3_test_pad_script acts there)
  bool photo = false;
  double photo_delay = 0.5;
  double exit_after = -1;
  double exit_end = 15;    // close this long after the fight ends (stoppage / decision phases); <0 = never
  // next:<venue|rematch> (test, claude/venue-blood-clear): a second fight in the same session from the results screen.
  int next = 0;            // 0 none, 1 rematch (A on REMATCH), 2 SELECT FIGHTER (LEFT, A) then the same picks at next_*
  int next_venue_id = -1, next_stage = -1;
  bool next_any = false;
  struct NextItem { int kind, venue_id, stage; bool any; };
  std::vector<NextItem> next_chain;   // every next:<a+b+...> item in order (kind as `next`)
};

inline int ClassOf(const std::string& v) {
  static const char* kNames[] = {"hw", "lhw", "mw", "ww", "lw", "fw", "bw"};
  for (int i = 0; i < 7; ++i)
    if (v == kNames[i]) return i;
  return std::atoi(v.c_str());
}

inline bool StageOf(const std::string& v, int& stage, bool& any) {
  struct N { const char* n; int s; };
  static const N kNames[] = {{"msg", 0}, {"redrock", 1}, {"palms", 2}, {"mandalay", 3}, {"o2", 5},
                             {"bell", 6}, {"mgm", 7}, {"saitama", 20}, {"gym", 30}};
  if (v == "any") { any = true; return true; }
  for (const N& n : kNames)
    if (v == n.n) { stage = n.s; return true; }
  return false;
}

inline const Spec& Get() {
  static Spec spec = [] {  // not const: next:<venue> swaps the venue in for the second fight
    Spec s;
    const std::string& text = REXCVAR_GET(ufc3_quick_fight);
    if (text.empty()) return s;
    std::stringstream in(text);
    std::string item;
    while (std::getline(in, item, ',')) {
      auto colon = item.find(':');
      if (colon == std::string::npos) colon = item.find('=');
      if (colon == std::string::npos) { REXLOG_WARN("[quick] ignored '{}'", item); continue; }
      std::string k = item.substr(0, colon), v = item.substr(colon + 1);
      for (auto& ch : v) ch = char(std::tolower(uint8_t(ch)));
      int n = std::atoi(v.c_str());
      if (k == "red") s.red = n;
      else if (k == "blue") s.blue = n;
      else if (k == "class") s.cls = ClassOf(v);
      else if (k == "rules") s.pride = v == "pride" ? 1 : 0;
      else if (k == "venue") {
        if (!StageOf(v, s.stage, s.venue_any)) {
          if (n >= 40) s.venue_id = n;  // venues.txt ids are 51+; stock stages are 0-30
          else s.stage = n;
        }
      } else if (k == "ref") s.ref = n;
      else if (k == "attire_red") s.attire[0] = n;
      else if (k == "attire_blue") s.attire[1] = n;
      else if (k == "pad") s.pad = v == "red" ? 0 : v == "blue" ? 1 : v == "both" ? 2 : -1;
      else if (k == "intros") s.intros_full = v == "full";
      else if (k == "intro_tap") s.intro_tap = std::atof(v.c_str());
      else if (k == "intro_tap_phase") s.intro_tap_phase = std::atof(v.c_str());
      else if (k == "hold_venue") s.hold_venue = std::atof(v.c_str());
      else if (k == "hold_select") s.hold_select = std::atof(v.c_str());
      else if (k == "hold_options") s.hold_options = std::atof(v.c_str());
      else if (k == "photo") s.photo = v == "freeze";
      else if (k == "photo_delay") s.photo_delay = std::atof(v.c_str());
      else if (k == "exit") s.exit_after = std::atof(v.c_str());
      else if (k == "exit_end") s.exit_end = std::atof(v.c_str());
      else if (k == "next") {
        std::stringstream chain(v);
        std::string one;
        while (std::getline(chain, one, '+')) {
          Spec::NextItem it{2, -1, -1, false};
          if (one == "rematch") it.kind = 1;
          else if (!StageOf(one, it.stage, it.any)) {
            int m = std::atoi(one.c_str());
            if (m >= 40) it.venue_id = m;
            else it.stage = m;
          }
          s.next_chain.push_back(it);
        }
        if (!s.next_chain.empty()) {
          s.next = s.next_chain[0].kind;
          s.next_venue_id = s.next_chain[0].venue_id;
          s.next_stage = s.next_chain[0].stage;
          s.next_any = s.next_chain[0].any;
        }
      }
      else REXLOG_WARN("[quick] unknown key '{}'", k);
    }
    s.on = s.red > 0 && s.blue > 0;
    // A venues.txt id below 40 is still an extra venue if the list has it.
    if (s.on && s.stage >= 0 && s.venue_id < 0)
      for (const auto& vv : ufc3_venues::Venues())
        if (vv.id == s.stage && s.stage > 30) { s.venue_id = s.stage; s.stage = -1; }
    REXLOG_INFO("[quick] {}: red {} blue {} class {} rules {} venue {} stage {} ref {} attire {}/{} pad {} "
                "intros {} photo {} exit {}",
                s.on ? "ON" : "OFF (red and blue are required)", s.red, s.blue, s.cls,
                s.pride < 0 ? "game" : s.pride ? "pride" : "ufc", s.venue_id, s.venue_any ? -2 : s.stage, s.ref,
                s.attire[0], s.attire[1], s.pad, s.intros_full ? "full" : "skip", s.photo, s.exit_after);
    return s;
  }();
  return spec;
}
inline bool On() { return !REXCVAR_GET(ufc3_quick_fight).empty() && Get().on; }
inline bool Trace() { return REXCVAR_GET(ufc3_quick_fight_trace); }

// ---- progress ----
struct Progress {
  bool main_menu = false;   // a scene named MAIN_MENU seen (or a later step)
  bool rules = false;
  bool select = false;
  bool confirmed = false;   // venue/referee confirmed
  uint64_t confirmed_at = 0;
  bool match = false;
  bool intro_phase = false; // a non-live phase seen in this match
  bool fight = false;
  double fight_at = 0;
  bool timer_started = false;  // photo / exit timer thread
  std::atomic<bool> exit_sent{false};
  uint32_t scene = 0, scene_vt = 0, phase = 0xFFFFFFFE;
  bool halved = false;
  uint32_t select_m = 0;    // select screen (init hook), checked until the venue screen confirms
  bool venue_seen = false;
  uint64_t venue_seen_at = 0;
  bool picks_ok = false, aborted = false;
  uint64_t aborted_at = 0;
  uint64_t match_at = 0;
  uint64_t select_at = 0;
  uint64_t picks_at = 0;    // both select cursors on the wanted fighters (hold_select counts from here)
  bool clk_seen = false;    // round clock (match +15832, elapsed, counts up)
  float clk_prev = 0;
  int clk_up = 0;
  uint32_t clk_paused = 0, clk_round = 0;
  uint64_t clk_log = 0;
  bool rule_right = false;
  bool ended = false;
  uint64_t ended_at = 0;
  uint64_t rule_seen_at = 0, rule_slot = 0;
  uint64_t options_seen_at = 0;
  uint64_t first_poll = 0;
  uint32_t bump = 0;        // added to the packet number on every change of the injected buttons
  uint16_t last_inject = 0;
  // next:<...> chain: results screen seen (match phase 400-499 after the fight ended), chain done, waiting for the new match.
  uint64_t results_at = 0;
  bool chained = false, wait_new = false;
  size_t chain_n = 0;       // next:<...> items done
  uint64_t chain_at = 0;
};
inline Progress g;

// A select-list entry (416 bytes: decoded fighter record, id at +396) is matched by id only. Ids are the select
// screen's record ids: Fedor's exhibition entry is his PRIDE-twin record 334 (loads chara/260); 260 is on no page.
inline bool EntryIs(uint8_t* base, uint32_t e, int32_t want) {
  if (!Readable(base, e, 416)) return false;
  return int32_t(L32(base, e + 396)) == want;
}

inline void Mark(const char* what) { REXLOG_INFO("[quick] {:.1f} s: {}", Since(), what); }

// Match phases that end the fight (200-399 / 500-599 round end, 10000+ stoppage). A doctor visit also passes through one
// (its cutscene, DOCTOR-STOPPAGE-ENDS 12-06: exit_end fired at the visit while the fight went on), so it only counts once
// the visit window (ufc3_blood::g_paint_pause_until, set at the visit roll) is over.
inline bool EndPhase(int32_t ph) {
  if (ph >= 400 && ph < 500) return true;  // results screen: the fight is over whatever a visit window says
  if (!((ph >= 200 && ph < 400) || (ph >= 500 && ph < 600) || ph >= 10000)) return false;  // (doc-on2: the visit is not 200-399 only)
  return static_cast<int64_t>(GetTickCount64()) >= ufc3_blood::g_paint_pause_until.load();
}
inline void MarkEnded(uint64_t now, int32_t ph) {
  g.ended = true;
  g.ended_at = now;
  Mark(ph >= 10000 ? "fight over (stoppage, phase 10000+)" : "fight over (end phase 200-399 / 500-599)");
}

inline std::string SceneName(uint8_t* base, uint32_t scene) {
  if (!Readable(base, scene + 136, 64)) return {};
  std::string s;
  for (uint32_t i = 0; i < 40; ++i) {
    char ch = char(base[scene + 136 + i]);
    if (!ch) break;
    if (ch < 0x20 || ch > 0x7E) return {};
    s += ch;
  }
  return s;
}

inline void PhotoHandOff() {
  std::string file = rex::cvar::GetFlagByName("ufc3_photo_cmd_file");
  if (file.empty()) {
    REXLOG_WARN("[quick] photo:freeze: no ufc3_photo_cmd_file");
    return;
  }
  std::ofstream f(rex::to_path(file), std::ios::trunc);
  f << "enter\nfreeze 1\n";
  Mark("photo hand-off: enter + freeze 1 written to the photo command file");
}

inline BOOL CALLBACK CloseOurs(HWND w, LPARAM) {
  DWORD pid = 0;
  GetWindowThreadProcessId(w, &pid);
  if (pid == GetCurrentProcessId() && IsWindowVisible(w)) PostMessageW(w, WM_CLOSE, 0, 0);
  return TRUE;
}

// Scene / match watch and the stand-in pad's buttons for this poll.
inline uint16_t Tick(uint8_t* base) {
  const Spec& s = Get();
  const uint64_t now = GetTickCount64();
  if (!g.first_poll) {
    g.first_poll = now;
    Mark("first pad poll");
    if (s.on && s.photo) {
      if (rex::cvar::GetFlagByName("ufc3_photo_mode") != "true") rex::cvar::SetFlagByName("ufc3_photo_mode", "true");
      if (rex::cvar::GetFlagByName("ufc3_photo_dev") != "true") rex::cvar::SetFlagByName("ufc3_photo_dev", "true");  // command file = dev extra
      if (rex::cvar::GetFlagByName("ufc3_photo_cmd_file").empty()) {
        auto f = rex::filesystem::GetExecutableFolder() / "quick_fight_photo.txt";
        { std::ofstream(f, std::ios::trunc); }
        rex::cvar::SetFlagByName("ufc3_photo_cmd_file", rex::path_to_utf8(f));
      }
    }
  }
  // Current scene.
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t scene = (flow && Readable(base, flow + 16, 4)) ? L32(base, flow + 16) : 0;
  uint32_t vt = (scene && Readable(base, scene, 4)) ? L32(base, scene) : 0;
  if (scene != g.scene || vt != g.scene_vt) {
    g.scene = scene;
    g.scene_vt = vt;
    std::string name = scene ? SceneName(base, scene) : std::string();
    if (name.rfind("MAIN_MENU", 0) == 0 && !g.main_menu) {
      g.main_menu = true;
      Mark("main menu");
    }
    if (Trace())
      REXLOG_INFO("[quick] {:.1f} s: scene {:08X} vt {:08X} '{}'", Since(), scene, vt, name);
  }
  // Fight loading, then round start: the walkouts, tale of the tape and intros run at the halved frame rate
  // (ufc3_cs60::g_halved, cutscene_60.h); the live round runs at the full rate. The match phase (+15632) stays -1
  // from the load through round 1 (100+ = round end, 10000+ = stoppage), so it only marks the end.
  uint32_t match = L32(base, kMatchPtr);
  bool match_ok = match && Readable(base, match + kMatchPhase, 4);
  if (match_ok && g.wait_new) {  // next:<...>: the old match's end phases are not the new fight's
    if (L32(base, match + kMatchPhase) == 0xFFFFFFFF) {
      g.wait_new = false;
      Mark("next fight: new match up (phase -1)");
    } else {
      match_ok = false;
    }
  }
  if (match_ok) {
    if (!g.match) {
      g.match = true;
      g.match_at = now;
      Mark("match object up (fight loading)");
    }
    uint32_t phase = L32(base, match + kMatchPhase);
    if (phase != g.phase) {
      if (Trace()) REXLOG_INFO("[quick] {:.1f} s: match phase {}", Since(), int32_t(phase));
      g.phase = phase;
      const int32_t ph = int32_t(phase);
      if (!g.ended && EndPhase(ph)) MarkEnded(now, ph);
      if (g.ended && !g.results_at && ph >= 400 && ph < 500) {
        g.results_at = now;
        Mark("results screen (phase 400+)");
      }
      if (phase != 0xFFFFFFFF && !g.fight) {
        g.fight = true;
        g.fight_at = Since();
        Mark("ROUND START not seen; round end phase reached");
      }
    }
    // A phase seen inside a doctor visit's window (the visit's cutscene) is held back; if it is still an end phase once the
    // window is over, the fight did end there.
    if (!g.ended && EndPhase(int32_t(g.phase))) MarkEnded(now, int32_t(g.phase));
    bool halved = ufc3_cs60::g_halved;
    if (halved != g.halved) {
      g.halved = halved;
      if (Trace()) REXLOG_INFO("[quick] {:.1f} s: frame rate {}", Since(), halved ? "halved (cutscene)" : "full");
    }
    // Round clock: match+15832 is the round's elapsed time, counting UP. The match update sub_82B7E270 adds the frame
    // delta (0x833C80B8+56) to it every frame while match+712 == 0, no settle type is set (+14920) and the mode's
    // vt+92 check is 0, i.e. only while the round runs (the HUD timer and the "N seconds left" events read it).
    // +732 = round number. Round start = it moving up while the phase is -1 (two polls in a row, so a one-off write
    // is not taken for the clock).
    if (Readable(base, match + 15840, 4)) {
      uint32_t w = L32(base, match + 15832);
      float el;
      std::memcpy(&el, &w, 4);
      const uint32_t paused = L32(base, match + 712), round = L32(base, match + 732);
      if (Trace() && (paused != g.clk_paused || round != g.clk_round || !g.clk_seen)) {
        REXLOG_INFO("[quick] {:.1f} s: match +712 {} round(+732) {} elapsed(+15832) {} frame delta {}", Since(),
                    int32_t(paused), int32_t(round), el, [&] {
                      uint32_t d = L32(base, 0x833C80B8 + 56);
                      float f;
                      std::memcpy(&f, &d, 4);
                      return f;
                    }());
      }
      g.clk_paused = paused;
      g.clk_round = round;
      if (Trace() && g.clk_seen && el != g.clk_prev && now - g.clk_log >= 1000) {
        g.clk_log = now;
        REXLOG_INFO("[quick] {:.1f} s: elapsed(+15832) {} (+712 {}, phase {})", Since(), el, int32_t(paused),
                    int32_t(phase));
      }
      if (g.clk_seen && phase == 0xFFFFFFFF && el > g.clk_prev && std::isfinite(el)) {
        if (++g.clk_up >= 2 && !g.fight) {
          g.fight = true;
          g.fight_at = Since();
          REXLOG_INFO("[quick] round start at {:.1f} s: round {} clock running (elapsed +15832 = {})", g.fight_at,
                      int32_t(round), el);
        }
      } else if (el != g.clk_prev || !g.clk_seen) {
        g.clk_up = 0;
      }
      g.clk_prev = el;
      g.clk_seen = true;
    }
  }
  if (!s.on) return 0;
  if (g.ended && s.next && g.chain_n < s.next_chain.size()) {
    // next:<...>: the results menu (SELECT FIGHTER / REMATCH (default) / EXIT) takes input ~8 s after phase 400
    // (the stats panel fades in over the arena first). Rematch: one A at 10 s. Select fighter: see the cycle below.
    if (!g.results_at) return 0;
    const uint64_t t = now - g.results_at;
    if (t < 10000) return 0;
    Spec& sm = const_cast<Spec&>(s);
    const Spec::NextItem item = s.next_chain[g.chain_n];
    sm.next = item.kind;
    if (s.next == 1 && t < 10100) return kA;
    if (s.next == 2) {
      sm.venue_id = item.venue_id;
      sm.stage = item.stage;
      sm.venue_any = item.any;
    }
    g.chained = true;
    ++g.chain_n;
    g.results_at = 0;
    g.wait_new = true;
    g.chain_at = now;
    g.select = g.venue_seen = g.picks_ok = g.confirmed = g.match = g.fight = g.timer_started = g.ended = false;
    g.select_m = 0;
    g.confirmed_at = g.ended_at = g.match_at = 0;
    g.venue_seen_at = 0;   // hold_venue holds every fight's venue screen
    g.fight_at = 0;
    g.clk_seen = false;
    g.clk_up = 0;
    char line[160];
    std::snprintf(line, sizeof line, "next fight: %s (venue id %d, stage %d)", s.next == 1 ? "REMATCH" : "SELECT FIGHTER",
                  s.venue_id, s.stage);
    Mark(line);
    return 0;
  }
  if (g.ended && s.exit_end >= 0 && (!s.next || g.chain_n >= s.next_chain.size()) && !g.exit_sent && now - g.ended_at >= uint64_t(s.exit_end * 1000)) {
    g.exit_sent = true;
    Mark("exit_end: closing the game after the fight");
    rex::FlushLogging();
    EnumWindows(CloseOurs, 0);
  }
  if (g.ended) return 0;
  if (g.fight) {
    // photo:freeze and exit:N run on their own timer thread: once photo mode is on, it takes pad 0 and this poll stops.
    if (!g.timer_started && (s.photo || s.exit_after >= 0)) {
      g.timer_started = true;
      std::thread([fight_at = g.fight_at] {
        const Spec& sp = Get();
        auto wait_until = [&](double t) {
          while (Since() - fight_at < t) Sleep(50);
        };
        if (sp.photo) {
          wait_until(sp.photo_delay);
          PhotoHandOff();
        }
        if (sp.exit_after >= 0) {
          wait_until(sp.exit_after);
          if (!g.exit_sent.exchange(true)) {
            Mark("exit: closing the game");
            rex::FlushLogging();
            EnumWindows(CloseOurs, 0);
          }
        }
      }).detach();
    }
    return 0;
  }
  if (g.aborted) {
    if (!g.exit_sent && now - g.aborted_at >= 10000) {
      g.exit_sent = true;
      Mark("ABORT: closing the game");
      rex::FlushLogging();
      EnumWindows(CloseOurs, 0);
    }
    return 0;
  }
  // hold_venue: leave the venue/referee screen up for a while (no presses) before the confirm.
  if (s.hold_venue > 0 && g.venue_seen_at && !g.confirmed && now - g.venue_seen_at < uint64_t(s.hold_venue * 1000))
    return 0;
  if (g.confirmed && s.intros_full) {
    if (s.intro_tap <= 0 || !g.confirmed_at || g.fight) return 0;
    const double phase = s.intro_tap_phase >= 0 ? s.intro_tap_phase : s.intro_tap;
    const double since = (now - g.confirmed_at) / 1000.0 - phase;
    if (since < 0) return 0;
    return std::fmod(since, s.intro_tap) < 0.1 ? kA : 0;
  }
  // next:<venue>: LEFT (SELECT FIGHTER) then A 1.5 s later, every 6 s, until the select screen's init runs. No other
  // presses here: a stray A on the results menu would be REMATCH.
  if (g.chained && s.next == 2 && !g.select) {
    const uint64_t c = (now - g.chain_at) % 6000;
    if (c < 100) return 0x0004;
    if (c >= 1500 && c < 1600) return kA;
    return 0;
  }
  // A human corner (pad:red/blue) must stay idle in the round: if the round start was not seen 60 s after the
  // fight load began, stop pressing anyway.
  if (s.pad >= 0 && g.match && now - g.match_at > 60000) return 0;
  // hold_select: SELECT FIGHTER belongs to the test pad script for a while; the id check below starts after it.
  const uint64_t select_hold = uint64_t(s.hold_select * 1000);
  if (g.select_m && !g.venue_seen && !g.picks_ok && now - g.select_at < select_hold) return 0;
  // On SELECT FIGHTER, A only while both cursors sit on the wanted ids (list entry +396), never by position.
  if (g.select_m && !g.venue_seen && !g.picks_ok) {
    int32_t id[2];
    bool ok[2];
    for (int side = 0; side < 2; ++side) {
      uint32_t m = g.select_m;
      uint32_t list = L32(base, m + (L32(base, m + side * 1612 + 1816) + 864) * 4);
      int32_t idx = int32_t(L32(base, m + (side ? 1856 : 244)));
      uint32_t arr = list ? L32(base, list) : 0;
      uint32_t e = arr + uint32_t(idx) * 416;
      bool good = arr && idx >= 0 && Readable(base, e, 416);
      id[side] = good ? int32_t(L32(base, e + 396)) : -1;
      ok[side] = good && EntryIs(base, e, side ? s.blue : s.red);
    }
    if (ok[0] && ok[1]) {
      g.picks_ok = true;
      g.picks_at = now;
      char line[128];
      std::snprintf(line, sizeof line, "select cursors checked: red=%d blue=%d", id[0], id[1]);
      Mark(line);
    } else {
      if (now - g.select_at > 8000 + select_hold) {
        g.aborted = true;
        g.aborted_at = now;
        char line[160];
        std::snprintf(line, sizeof line, "ABORT: select cursors red=%d blue=%d, wanted red=%d blue=%d (not in this class list?); "
                      "no more presses, closing in 10 s", id[0], id[1], s.red, s.blue);
        Mark(line);
      }
      return 0;
    }
  }
  if (s.hold_select > 0 && g.select_m && g.picks_ok && !g.venue_seen && now - g.picks_at < uint64_t(s.hold_select * 1000))
    return 0;
  // RULE_SELECT: RIGHT = PRIDE (UFC is the default item), held through one press slot 1.5 s after the screen came
  // up; the A presses wait until 1 s after it.
  if (s.pride == 1 && g.scene && SceneName(base, g.scene) == "RULE_SELECT") {
    if (!g.rule_seen_at) g.rule_seen_at = now;
    uint64_t t = now - g.first_poll, slot = t / 500;
    if (!g.rule_right && now - g.rule_seen_at >= 1500 && t % 500 < 100) {
      g.rule_right = true;
      g.rule_slot = slot;
      Mark("rules: RIGHT on RULE_SELECT (PRIDE)");
    }
    if (g.rule_right && slot == g.rule_slot) return t % 500 < 100 ? 0x0008 : 0;
    if (!g.rule_right || slot < g.rule_slot + 2) return 0;
  }
  // hold_options: MATCH OPTIONS (script-less scene, vtable 0x8210D6D0) belongs to the test pad script for a while.
  if (s.hold_options > 0 && g.scene && L32(base, g.scene) == 0x8210D6D0 && !g.select) {
    if (!g.options_seen_at) {
      g.options_seen_at = now;
      Mark("MATCH OPTIONS up (hold_options)");
    }
    if (now - g.options_seen_at < uint64_t(s.hold_options * 1000)) return 0;
  }
  // ... and MATCH RULES opened from it (Y: OFFLINE_OPTION, vtable 0x8211DD10) inside that window (rvt-qf 11-30: the A
  // presses stored and closed it 1.3 s after Y).
  if (s.hold_options > 0 && g.options_seen_at && g.scene && L32(base, g.scene) == 0x8211DD10 && !g.select &&
      now - g.options_seen_at < uint64_t(s.hold_options * 1000))
    return 0;
  // A press of ~100 ms every 500 ms; before the main menu every other press is START (title screen).
  uint64_t t = now - g.first_poll;
  uint64_t slot = t / 500;
  if (t % 500 >= 100) return 0;
  if (!g.main_menu && !g.rules && !g.select && (slot & 1)) return kStart;
  return kA;
}

// ---- menu walk (test only, --ufc3_menu_walk) ----
// Boots like the quick fight (A / START every 0.5 s) until a MAIN_MENU scene, then runs the steps (comma list):
//   A B X Y START BACK UP DOWN LEFT RIGHT LB RB LS RS   one press (held 2 pad polls / 250 ms, released 2 polls / 750 ms)
//   A*!NAME / B*NAME ...                    press the button (released ~1 s between) until the scene name does not start / starts
//                                           with NAME (a dialog on top of a scene takes the press without a scene
//                                           change, so "A*!MAIN_MENU" closes the notice boxes, then picks the item)
//   wait:NAME                               until the scene name starts with NAME (60 s at most)
//   sleep:<ms>                              pause
//   log:<text>                              "[menu] look <text>" (harness: --on-log "[menu] look" for shots)
//   exit                                    close the game
// Every scene change is logged as "[menu] <s> s: scene '<name>'".
namespace menu_walk {
struct Step {
  uint16_t button = 0;
  int kind = 0;   // 0 press, 1 press until !NAME, 2 press until NAME, 3 wait NAME, 4 sleep, 5 log, 6 exit
  std::string text;
  int ms = 0;
};
inline uint16_t Button(const std::string& b) {
  static const std::pair<const char*, uint16_t> kB[] = {{"A", 0x1000}, {"B", 0x2000}, {"X", 0x4000}, {"Y", 0x8000},
                                                        {"START", 0x10}, {"BACK", 0x20}, {"UP", 0x1}, {"DOWN", 0x2},
                                                        {"LEFT", 0x4}, {"RIGHT", 0x8},
                                                        {"LB", 0x100}, {"RB", 0x200}, {"LS", 0x40}, {"RS", 0x80}};
  for (auto& [n, v] : kB)
    if (b == n) return v;
  return 0;
}
inline const std::vector<Step>& Steps() {
  static const std::vector<Step> steps = [] {
    std::vector<Step> out;
    std::stringstream in(REXCVAR_GET(ufc3_menu_walk));
    std::string t;
    while (std::getline(in, t, ',')) {
      Step st;
      auto star = t.find('*');
      if (t.rfind("wait:", 0) == 0) { st.kind = 3; st.text = t.substr(5); }
      else if (t.rfind("sleep:", 0) == 0) { st.kind = 4; st.ms = std::atoi(t.c_str() + 6); }
      else if (t.rfind("log:", 0) == 0) { st.kind = 5; st.text = t.substr(4); }
      else if (t == "exit") st.kind = 6;
      else if (star != std::string::npos) {
        st.button = Button(t.substr(0, star));
        std::string rest = t.substr(star + 1);
        st.kind = (!rest.empty() && rest[0] == '!') ? 1 : 2;
        st.text = st.kind == 1 ? rest.substr(1) : rest;
      } else st.button = Button(t);
      if (st.kind <= 2 && !st.button) { REXLOG_WARN("[menu] ignored step '{}'", t); continue; }
      out.push_back(st);
    }
    REXLOG_INFO("[menu] walk: {} steps", out.size());
    return out;
  }();
  return steps;
}
inline bool On() { return !REXCVAR_GET(ufc3_menu_walk).empty(); }
struct State {
  bool main_menu = false;
  size_t step = 0;
  uint64_t first = 0, step_at = 0, press_at = 0;
  int presses = 0;
  uint32_t scene = 0, vt = 0;
  std::string name;
  bool exited = false;
  int fr_state = -2;
  bool pressing = false;
  int on_polls = 0, off_polls = 0;
  uint64_t off_at = 0;
};
inline State w;

inline void LogUnlockState(uint8_t* base) {
  uint32_t sys = L32(base, 0x83577434);
  if (!sys) return;
  REXLOG_INFO("[menu] save state: Ultimate mask sys+0x1909C = {:02X}, Title Defense word sys+0x118D4 = {:08X}",
              base[sys + 0x1909C], L32(base, sys + 0x118D4));
}

// Menu screens read the pad only every few frames (100 ms presses were missed about half the time): hold 250 ms.
constexpr uint64_t kHold = 250;

inline uint16_t Tick(uint8_t* base) {
  const uint64_t now = GetTickCount64();
  if (!w.first) w.first = w.step_at = now;
  uint32_t flow = L32(base, kFlowPtr);
  uint32_t scene = (flow && Readable(base, flow + 16, 4)) ? L32(base, flow + 16) : 0;
  uint32_t vt = (scene && Readable(base, scene, 4)) ? L32(base, scene) : 0;
  if (scene != w.scene || vt != w.vt) {
    w.scene = scene;
    w.vt = vt;
    w.name = scene ? SceneName(base, scene) : std::string();
    REXLOG_INFO("[menu] {:.1f} s: scene '{}'", Since(), w.name);
    if (!w.main_menu && w.name.rfind("MAIN_MENU", 0) == 0) {
      w.main_menu = true;
      w.step_at = now;
      REXLOG_INFO("[menu] {:.1f} s: main menu", Since());
      LogUnlockState(base);
    }
  }
  if (!w.main_menu) {
    // Boot: until the first-run prompts (sub_82975280 state 15+: replay notice, grappling choice, tutorial question,
    // all answered by A on their defaults) the presses cycle START, UP, A: title screen, the storage notice and the
    // "create a new save game?" box (NO is the default there; UP = YES). After that only A.
    const int fr = ufc3_first_run::g_state.load(std::memory_order_relaxed);
    if (fr != w.fr_state) {
      w.fr_state = fr;
      REXLOG_INFO("[menu] {:.1f} s: first-run state {}", Since(), fr);
    }
    uint64_t t = now - w.first;
    if (t % 500 >= 100) return 0;
    if (fr >= 15) return 0x1000;
    static const uint16_t kCycle[3] = {0x10, 0x1, 0x1000};
    return kCycle[(t / 500) % 3];
  }
  const auto& steps = Steps();
  if (w.step >= steps.size()) return 0;
  const Step& st = steps[w.step];
  auto next = [&] {
    ++w.step;
    w.step_at = now;
    w.presses = 0;
    w.pressing = false;
    w.off_polls = 0;
  };
  const bool starts = w.name.rfind(st.text, 0) == 0;
  switch (st.kind) {
    case 0:
    case 1:
    case 2: {
      // One press = held for at least 2 pad polls and kHold ms, then released for 2 polls and 750 ms (menus poll
      // the pad only a few times a second and irregularly: a press timed only by the clock was often never seen).
      if (st.kind != 0 && !w.pressing) {
        const bool done = st.kind == 1 ? !starts : starts;
        if (done) {
          REXLOG_INFO("[menu] {:.1f} s: '{}' after {} presses", Since(), w.name, w.presses);
          next();
          return 0;
        }
        if (w.presses >= 40) {
          REXLOG_WARN("[menu] step {} gave up", w.step);
          next();
          return 0;
        }
      }
      if (!w.pressing && w.off_polls == 0) {   // start a press
        w.pressing = true;
        w.on_polls = 0;
        w.press_at = now;
        ++w.presses;
      }
      if (w.pressing) {
        if (++w.on_polls <= 2 || now - w.press_at < kHold) return st.button;
        w.pressing = false;
        w.off_polls = 0;
        w.off_at = now;
      }
      if (++w.off_polls >= 2 && now - w.off_at >= (st.kind == 0 ? 750u : 950u)) {
        w.off_polls = 0;
        if (st.kind == 0) next();
      }
      return 0;
    }
    case 3:
      if (starts || now - w.step_at > 60000) {
        REXLOG_INFO("[menu] {:.1f} s: wait '{}' {}", Since(), st.text, starts ? "done" : "TIMED OUT");
        next();
      }
      return 0;
    case 4:
      if (now - w.step_at >= uint64_t(st.ms)) next();
      return 0;
    case 5:
      REXLOG_INFO("[menu] look {} ({:.1f} s, scene '{}')", st.text, Since(), w.name);
      LogUnlockState(base);
      next();
      return 0;
    case 6:
      if (!w.exited) {
        w.exited = true;
        REXLOG_INFO("[menu] exit");
        rex::FlushLogging();
        EnumWindows(CloseOurs, 0);
      }
      return 0;
  }
  return 0;
}
}  // namespace menu_walk

// Pad listener (bare_knuckle.h's XamInputGetState hook): pad 0 gets the stand-in presses on top of its own.
inline void (*g_prev_pad)(uint8_t*, uint32_t, uint32_t) = nullptr;
inline void OnPad(uint8_t* base, uint32_t user, uint32_t state) {
  if (g_prev_pad) g_prev_pad(base, user, state);
  if (user == 1 && On() && Get().pad == 2) {  // pad:both: pad 1 repeats pad 0's stand-in presses (player 2 confirms)
    S16(base, state + 4, uint16_t(L16(base, state + 4) | g.last_inject));
    S32(base, state, L32(base, state) + g.bump);
    return;
  }
  if (user != 0) return;
  const bool walk = !On() && menu_walk::On();
  if (!On() && !walk) {  // --ufc3_quick_fight_trace alone: milestones of a scripted run, for timing comparisons
    if (Trace()) Tick(base);
    return;
  }
  uint16_t add = walk ? menu_walk::Tick(base) : Tick(base);
  if (add != g.last_inject) {
    if (Trace() && add) REXLOG_INFO("[quick] {:.1f} s: press {:04X} (scene vt {:08X})", Since(), add, g.scene_vt);
    g.last_inject = add;
    ++g.bump;
  }
  S16(base, state + 4, uint16_t(L16(base, state + 4) | add));
  S32(base, state, L32(base, state) + g.bump);  // new packet number whenever our buttons change
}
// No pad 0 connected (plain launch, no controller): stand in for one.
inline bool VirtualPad(uint8_t* base, uint32_t user, uint32_t state) {
  const bool idle_blue = user == 1 && ((On() && Get().pad == 2) ||  // pad:both: an idle pad 1 for blue
                                       REXCVAR_GET(ufc3_test_career_quickwin));  // career quickwin: idle opponent
  if (!idle_blue && (user != 0 || (!On() && !menu_walk::On()))) return false;
  std::memset(base + state, 0, 16);
  S32(base, state, 1);
  return true;
}
inline const bool kPadHook = (g_prev_pad = ufc3_bk::g_on_pad, ufc3_bk::g_on_pad = &OnPad,
                              ufc3_bk::g_virtual_pad = &VirtualPad, true);

// vt[off](obj, r4) -> r3
inline uint32_t CallVt(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t off, uint32_t r4) {
  PPCContext saved = ctx;
  ctx.r3.u64 = obj;
  ctx.r4.u64 = r4;
  ctx.ctr.u64 = L32(base, L32(base, obj) + off);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  uint32_t r = ctx.r3.u32;
  ctx = saved;
  return r;
}

// ---- venue / referee confirm (sub_829C3180, called every frame of the venue screen; it acts on A) ----
constexpr uint32_t kRefSentinel = 0x7FFFFFF1;
inline uint32_t g_ref_saved = 0;
inline bool g_warned = false;

inline void BeforeConfirm(PPCContext& ctx, uint8_t* base) {
  if (!On() || g.confirmed) return;
  g.venue_seen = true;
  if (!g.venue_seen_at) {
    g.venue_seen_at = GetTickCount64();
    Mark("venue screen up");
  }
  const Spec& s = Get();
  // A real confirm stores ref*100 here: a sentinel tells AfterConfirm whether this call confirmed.
  g_ref_saved = L32(base, kSettings + kRefField);
  S32(base, kSettings + kRefField, kRefSentinel);
  if (s.venue_id < 0 && s.stage < 0 && !s.venue_any) return;
  uint32_t m = CallVt(ctx, base, ctx.r3.u32, 84, 0);  // the venue screen (sub_829C3180's own call)
  auto warn = [](const std::string& w) {
    if (!g_warned) REXLOG_WARN("[quick] {}", w);
    g_warned = true;
  };
  if (!m || !Readable(base, m, 1600) || L32(base, m) != kVenueVt) {
    warn("venue confirm: not the venue screen, venue left as picked");
    return;
  }
  // Stock slot of the requested stage (UFC list: cursor k = table[k-1], 0 = Any; PRIDE: cursor 0).
  const bool pride_list = L32(base, m + kVenueCount) == 1 || (ufc3_venues::Ours(m) && ufc3_venues::g_screen.pride);
  int slot = s.venue_any ? 0 : -1, venue = -1;
  if (s.venue_id >= 0) {
    const auto& vs = ufc3_venues::Venues();
    for (int i = 0; i < int(vs.size()); ++i)
      if (vs[i].id == s.venue_id) venue = i;
    if (venue < 0) return warn("venue " + std::to_string(s.venue_id) + " is not in venues.txt");
  } else if (s.stage >= 0) {
    if (pride_list) slot = 0;
    const bool shortList = L32(base, m + kVenueCount) == 6;
    const auto table = shortList ? kUfcTable + 32 : kUfcTable;
    for (int k = 1; k < (shortList ? 6 : 9) && !pride_list; ++k)
      if (int(L32(base, table + (k - 1) * 4)) == s.stage) slot = k;
    if(!pride_list) REXLOG_INFO("[quick] screen={} target={} slot={}",L32(base,m+kVenueCount),s.stage,slot);
    if (slot < 0) return warn("stage " + std::to_string(s.stage) + " is not on this venue list");
  }
  if (ufc3_venues::Ours(m)) {
    auto& sc = ufc3_venues::g_screen;
    int k = -1;
    for (int i = 0; i < int(sc.list.size()); ++i)
      if (venue >= 0 ? sc.list[i].venue == venue : (sc.list[i].venue < 0 && sc.list[i].slot == slot)) k = i;
    if (k < 0) return warn("venue not on the screen's list");
    sc.v = sc.v_in = k;
    sc.g_in = sc.list[k].slot;
    S32(base, m + kVenueSel, uint32_t(sc.list[k].slot));
  } else if (venue >= 0) {
    return warn("extra venue " + std::to_string(s.venue_id) + " asked, but the screen has no extra list");
  } else {
    S32(base, m + kVenueSel, uint32_t(slot));
  }
}

inline void AfterConfirm(PPCContext&, uint8_t* base) {
  if (!On() || g.confirmed) return;
  if (L32(base, kSettings + kRefField) == kRefSentinel) {  // no confirm this frame
    S32(base, kSettings + kRefField, g_ref_saved);
    return;
  }
  const Spec& s = Get();
  g.confirmed = true;
  g.confirmed_at = GetTickCount64();
  if (s.ref > 0) S32(base, kSettings + kRefField, uint32_t(s.ref) * 100);
  // An extra attire (2+) takes engine value 1 and the picker's slot for that model says which real one it is. A
  // mirror match with an extra on either side: red = engine 0, blue = engine 1, each slot set to its own attire.
  const uint32_t code0 = L32(base, kSettings), code1 = L32(base, kSettings + kCorner);
  const bool mirror = int32_t(code0) > 0 && code0 / 100 == code1 / 100 && (s.attire[0] >= 2 || s.attire[1] >= 2);
  for (int c = 0; c < 2; ++c) {
    uint32_t rec = kSettings + c * kCorner;
    uint32_t code = L32(base, rec);
    if (s.attire[c] < 0 || int32_t(code) <= 0) continue;
    if (ufc3_attire::g_force_real[c].load() >= 0) continue;  // the select screen already landed it
    uint32_t engine = uint32_t(s.attire[c]);
    if (mirror || engine >= 2) {
      uint32_t slot = mirror ? uint32_t(c) : 1;
      if (!ufc3_attire::ForceExtra(base, code / 100, slot, engine)) continue;  // not listed: the code stays as picked
      engine = slot;
    }
    S32(base, rec, code / 100 * 100 + engine);
  }
  uint32_t stage = L32(base, kSettings + 0x32914);
  std::string extra = ufc3_venues::g_active >= 0 ? " + " + ufc3_venues::Venues()[ufc3_venues::g_active].name : "";
  char line[240];
  std::snprintf(line, sizeof line, "venue/referee confirmed: red=%d blue=%d (codes %d %d), stage %u%s, ref %u, rules %s",
                int(L32(base, kSettings)) / 100, int(L32(base, kSettings + kCorner)) / 100,
                int(L32(base, kSettings)), int(L32(base, kSettings + kCorner)), stage, extra.c_str(),
                L32(base, kSettings + kRefField) / 100, base[kSettings + 0x32922] == 1 ? "PRIDE" : "UFC");
  Mark(line);
  if (!g.picks_ok) {
    g.aborted = true;
    g.aborted_at = GetTickCount64();
    Mark("ABORT: the confirmed fighters are not the wanted ones; no more presses");
  }
}
inline const bool kConfirmHook = (ufc3_venues::g_before_confirm = &BeforeConfirm,
                                  ufc3_venues::g_after_confirm = &AfterConfirm, true);

}  // namespace ufc3_quick

REX_EXTERN(__imp__sub_829A0B58);
REX_EXTERN(sub_82EF5488);  // list: entry count of a category
REX_EXTERN(sub_82EF54E8);  // list: first index of a category
REX_EXTERN(sub_82EF5718);  // list: first entry (416 bytes each, id at +396) of a category

namespace ufc3_quick {
// Other features' select init (offline, no quick fight): before = corner records / class still writable, after = the
// cursors are set (legend_fights.h).
inline void (*g_on_select_init)(uint8_t* base, uint32_t m, bool after) = nullptr;
}  // namespace ufc3_quick

// Select fighter init: our fighters in the corner records (and our class) just before the screen reads them.
extern "C" REX_FUNC(sub_829A80C8) {
  using namespace ufc3_quick;
  uint32_t m = ctx.r3.u32;
  const bool on = On();
  const uint32_t mode = L32(base, m + 3504);
  const bool online = mode == 3 || mode == 4 || mode == 5;
  const bool other = !on && !online && g_on_select_init;
  if (other) g_on_select_init(base, m, false);
  if (on && !online) {
    const Spec& s = Get();
    // Match the select cursors checked above: 0 red, 1 blue. Extras (2+) and mirror matches: the select screen lands each side on its real attire, like an L3 pick, so the
    // models it loads are the ones the fight reuses (setting the slots only at the confirm left the preloaded ones).
    for (int c = 0; c < 2; ++c)
      ufc3_attire::g_force_real[c] = (s.attire[c] >= 0 && (s.red == s.blue || s.attire[c] >= 2)) ? s.attire[c] : -1;
    S32(base, kSettings, uint32_t(s.red) * 100 + uint32_t(std::clamp(s.attire[0], 0, 1)));  // engine 0/1 only (extras: AfterConfirm)
    S32(base, kSettings + kCorner, uint32_t(s.blue) * 100 + uint32_t(std::clamp(s.attire[1], 0, 1)));
    if (s.pad >= 0) {  // which corner pad 0 plays (-1 = CPU): read by the select screen and the confirm
      S32(base, kSettings + 4, s.pad == 0 || s.pad == 2 ? 0 : 0xFFFFFFFF);
      S32(base, kSettings + kCorner + 4, s.pad == 1 ? 0 : s.pad == 2 ? 1 : 0xFFFFFFFF);
    }
    if (Trace()) {
      std::string rules;
      for (uint32_t i = 0; i < 14; ++i) rules += fmt::format(" {:02X}", base[kSettings + kRuleBlock + i]);
      REXLOG_INFO("[quick] select init {:08X} vt {:08X}: mode {} list {} class byte {} -> {}, rule block{}", m, L32(base, m), mode,
                  int32_t(L32(base, m + 208)), base[kSettings + kClassByte], s.cls, rules);
    }
    // PRIDE has 4 classes only (HW, MW, WW, LW: 0/2/3/4, titles.h PickClass): class lhw/fw/bw under PRIDE rules
    // froze the select screen (music1121-c319: no frames, hang trace). Leave the game's class alone and abort.
    const bool no_pride_class = s.pride == 1 && (s.cls == 1 || s.cls == 5 || s.cls == 6);
    if (no_pride_class && !g.aborted) {
      g.aborted = true;
      g.aborted_at = GetTickCount64();
      Mark("ABORT: that class does not exist under PRIDE rules (PRIDE classes: hw, mw, ww, lw); "
           "no more presses, closing in 10 s");
    }
    if (s.cls >= 0 && !no_pride_class) base[kSettings + kClassByte] = uint8_t(s.cls);
  }
  __imp__sub_829A80C8(ctx, base);
  ufc3_ow::g_land_id[0] = on && !online ? Get().red : -1;  // an open-weight flip lands on the wanted fighter
  ufc3_ow::g_land_id[1] = on && !online ? Get().blue : -1;
  ufc3_ow::AfterInit(ctx, base, m);  // open weight: side 1 gets its own class list (open_weight.h)
  if (other) g_on_select_init(base, m, true);
  if (on && !online) {
    g.select = true;
    g.select_m = m;
    g.select_at = GetTickCount64();
    char line[160];
    std::snprintf(line, sizeof line, "select fighter: class %d, cursors at list %d / %d (wanted %d / %d)",
                  int(L16(base, m + 3484)), int32_t(L32(base, m + 244)), int32_t(L32(base, m + 1856)),
                  Get().red, Get().blue);
    Mark(line);
  }
}

// The select screen's id search (sub_829A0B58(screen, side, id) -> list index or -1) skips the class list's last
// category (4: the second list, where e.g. Fedor 260 sits in HW). For the quick fight it also searches that one.
extern "C" REX_FUNC(sub_829A0B58) {
  using namespace ufc3_quick;
  const uint32_t m = ctx.r3.u32, side = ctx.r4.u32;
  const int32_t id = ctx.r5.s32;
  PPCContext saved = ctx;
  __imp__sub_829A0B58(ctx, base);
  if (ctx.r3.s32 != -1 || !On() || side > 1 || (id != Get().red && id != Get().blue)) return;
  const uint32_t result_lr = ctx.lr;
  uint32_t list = L32(base, m + (L32(base, m + side * 1612 + 1816) + 864) * 4);
  if (!list) return;
  // Categories 0..4 (the game skips 4), by id or by model.
  for (uint32_t cat = 0; cat < 5 && ctx.r3.s32 == -1; ++cat) {
    PPCContext c = saved;
    c.r3.u64 = list; c.r4.u64 = cat;
    sub_82EF5488(c, base);
    int32_t count = c.r3.s32;
    c = saved; c.r3.u64 = list; c.r4.u64 = cat;
    sub_82EF54E8(c, base);
    int32_t first = c.r3.s32;
    uint32_t arr = L32(base, list);
    for (int32_t i = 0; arr && first >= 0 && i < count && i < 4096; ++i)
      if (EntryIs(base, arr + uint32_t(first + i) * 416, id)) {
        ctx.r3.s64 = first + i;
        REXLOG_INFO("[quick] side {} wants {}: list entry {} (id {}, category {})", side, id, first + i,
                    int32_t(L32(base, arr + uint32_t(first + i) * 416 + 396)), cat);
        break;
      }
  }
  ctx.lr = result_lr;
}

