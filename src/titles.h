// ufc3 - title belts: our own champions per promotion and weight class (FINDINGS-titles.md, steps 1-4).
//
// The disc keeps champions as static roster data (plpm in static_x.mpc), copied into each 416-byte fighter-info
// record by sub_82EDBBD8(db, id, out):
//   info+196 = plpm+0x58  bits 11-14: current UFC champion, value = class+1 (0 HW .. 6 BW)
//   info+140 = plpm+0x2C  title history code (1-7 former champion of one class, 8-39 combos / WEC / TUF / interim)
//   info+380 = plpm+0x10C bits 25-30: PRIDE title code = 8 * (GP winner) + t, t: 1 HW, 2 MW, 3 WW, 4 LW, 5 HW+MW,
//                         6 MW+WW, 7 WW+LW (class indices 0, 2, 3, 4; the select screen's own decode, sub_829A4D38)
// Nothing in exhibition counts title defenses, so our champions live in <user_data_root>/titles.json:
//
//   { "version": 1,
//     "ufc":   { "ww": { "champion_id": 5, "also_ids": [1001], "defenses": 2,
//                        "history": [ { "id": 79, "defenses": 0, "lost_to": 5, "end_type": 3, "date": "2026-11-13" } ] },
//                ... hw lhw mw ww lw fw bw },
//     "pride": { "hw": {...}, "mw": {...}, "ww": {...}, "lw": {...} },
//     "wec":   { "ww": {...}, "lw": {...}, "fw": {...}, "bw": {...} },
//     "strikeforce": { "hw": {...}, "lhw": {...}, "mw": {...}, "ww": {...}, "lw": {...} } }
//
// champion_id 0 = vacant. also_ids = alternate records of the same man (seeded from the disc: GSP 1001).
// A missing file is seeded from the in-memory roster DB (disc plpm + mod pack merges) on the first lookup. PRIDE:
// when several men carry a class, the record with the largest code is champion (GP winner, later multi-class code).
// WEC and STRIKEFORCE (WEC-SF 2, 11-22) have no disc data: a file without their block gets one seeded from their last
// real champions where the roster has that man in that UFC class (kExtraSeed), else vacant. A fighter may hold belts
// of several promotions (Aldo: UFC and WEC featherweight).
// Which belt a title fight is for = the venue's promotion (VenuePromo): PRIDE rules -> PRIDE, venue 69 -> WEC,
// venue 60 -> STRIKEFORCE, any other venue -> UFC. Superfight (champions of two promotions meet): the venue decides
// the belt again. Only that promotion's belt is on the line, a title fight when its champion is in the bout (AUTO) or
// when X on MATCH OPTIONS says YES; the other man's belt never changes hands. X can also name the belt itself (UFC /
// PRIDE / WEC / STRIKEFORCE, ExplicitPromo): then the venue has no say, and the venue and the fight rules stay as
// picked. A belt of the other class system (PRIDE's belt under UFC rules, or the reverse) needs both men in that
// class there. The walkout belt follows the venue with no code: the per-venue object path (venues.h) loads
// object/v69/020.pac (WEC belt) and object/v60/020.pac (STRIKEFORCE belt) at those venues; g_explicit_belt names a
// picked belt for it.
//
// 1. ufc3_titles (default on since 12-05; the cvar stays for tests): a post-hook on sub_82EDBBD8 rewrites +196 / +140 / +380 from the sidecar.
//    Skipped in career (mode 10) and the title modes (20 / 21, see kSkipModes), whose champions are their own.
// 2. ufc3_title_fight = off (default since 12-05) | champion | always (needs ufc3_titles): at exhibition match start
//    (sub_82230488, mode 3) the bout gets title rules: preset 2 (UFC, flags FC00) or 5 (PRIDE, FC80), the bout's
//    class, round count and round length kept, and ms+0x32978 / +0x3297C = 2 as event mode writes for a title bout
//    (sub_8234CEB0). "champion" = a 5-round bout (ufc3_rule_rounds 1-5 counts instead of the menu's) where a corner
//    holds that class's belt in the sidecar. Per fight, X on MATCH OPTIONS cycles NO / YES / UFC / PRIDE / WEC /
//    STRIKEFORCE, without the belts the weight class does not have (g_override 0 / 1 / kOverrideBelt + promo; back
//    to NO after the fight, like the per-fight CUSTOM MATCH RULES). Owner 12-05: a title fight happens only when the
//    player sets YES; the GAMEPLAY SETTINGS TITLES / TITLE FIGHTS rows are gone, so old saves' lines are ignored.
//    (champion / always still work from the command line: X then shows AUTO / YES.)
//    Stock (tfi-stock5r2, 11-21): MATCH OPTIONS 5 ROUNDS loads preset 2 itself (kind 2, flags FC00 = title bit), so
//    every stock 5-round exhibition is a title bout, and "interim" (+0x32938, below) when the picked fighter is not one
//    of the seven disc champions. With ufc3_titles on, a bout that is not one of our title fights loses the title bit
//    (kind 1, flag 0x400 off) and the interim marker: a 5-round non-title fight (StripTitle).
//    The old values are put back at the next match start (unless the menus rewrote them meanwhile), so nothing leaks
//    into the next fight.
//    Rules mixer (rules.h, main 76669b1): no fight over the round count. ApplyTitleRules writes the rule block once
//    at match start (5 rounds, 300 s, FC00, rule byte kept); the mixer never rewrites the block unless
//    ufc3_rule_rounds is 1-5 (then it sets +4 at fight load, after us, and wins). Round lengths come from its
//    RoundSeconds overrides. titles11-pride (ufc3_rules=pride): block stays preset 2 (kind 2, 5 rounds, FC00, byte 0
//    = UFC presentation), the mixer gives round 1 600 s (PRIDE 10-5-5 format, so 10-5-5-5-5) plus PRIDE ground
//    strikes / no elbows; title card, belt carrier and write-back as normal. titles11-default: 5 x 5:00.
// 3. Result write-back: while a title fight runs, the match phase dispatcher (sub_82CF1A18, bare_knuckle.h's hook)
//    calls OnMatchTick; once the fight is over (phase 200+ / 10000+), the end type ([0x83574A08]+14920) is set and
//    type + winner (+14928) have held for 1.5 s, the sidecar is updated: champion wins = defenses +1, challenger wins = new champion (old one to history),
//    no winner (draw / NC) = no change.
// 3b. Walkout. Stock reference (2026-11-13, titles-ev-stock2 vs titles-x1-title, UFC-tests/titles/walkout_sheet.jpg):
//    a stock event-mode title bout (mode 11, Cruz vs Bowles, Mandalay Bay) walks the champion out in his walkout shirt
//    (entrance acce command 0x802 on both corners, as in any PPV walkout) with a cornerman carrying the belt on his
//    shoulder; no belt on the fighter, no cap. Our exhibition title fight (the rule words above) gets the same from the
//    game itself: shirt 0x802 and the belt-carrying cornerman, which a non-title control lacks. Event mode adds one
//    thing before the walkouts: the "main event" spotlight showcase (cutscenes e1500_00xx), where the champion poses
//    with the belt on his waist (acce 0xC04 -> mask 0x4) and the challenger bare. Exhibition has no such showcase.
//    Fight Night venues (Red Rock, Palms) have no walkouts at all in either mode.
//    Belt carrier: the game gives the belt-carrying cornerman to the RED corner's walkout in any title bout, whatever
//    the champion data says (titles9-title: sidecar champion Condit blue -> carrier behind GSP red; titles-e1/e2:
//    Condit red gets it with either man as champion). FIX (ufc3_title_champion_red, default on): a blue-corner
//    champion swaps corner records with the challenger at match start, as in real UFC title bouts (champion in red).
//    The record carries the controller (+4), so the human keeps his fighter (titles10-champ-blue / -red).
//    An "always" title fight with no champion in it keeps stock: carrier with the red corner.
//    User 2026-11-13: the stock look (shirt + belt cornerman) is the target. User 2026-11-15: the belt-WORN walkout
//    (champion wearing the belt, WWE style) is dropped, not stock behaviour; its test code is removed (FINDINGS-titles.md).
// 3c. Setup screen: when WillBeTitleFight(red, blue, cls, promo) (the match-start decision, shared) says the bout gets
//    title rules, the exhibition venue/referee screen's header reads "HEAVYWEIGHT CHAMPIONSHIP" instead of "SELECT VENUE
//    & REFEREE" (PRIDE: "PRIDE <CLASS> CHAMPIONSHIP"): the shared header bar's text lookup for that screen answers our line
//    (OnVenueHeader, hook on sub_82B29CB0). Not a title fight / cvars off = the stock header.
// 3d. Tale of the tape header (PPV tale: "<CLASS> BOUT" or "<CLASS> CHAMPIONSHIP", textures totp_btbt / totp_btch):
//    its chooser sub_82D3DE28 asks sub_82B52258, which says championship when the rule flags carry the title bit
//    0x400 OR, in modes 3 (exhibition) and 12, when the round count +0x32924 is 5. A rules-mixer 5-round non-title
//    bout (ufc3_rule_rounds=5 on a 3-round block) said CHAMPIONSHIP (cmb-54/55/60/67-ufc-5, 11-21). With ufc3_titles on
//    in exhibition only the title bit counts (our title fights carry it, StripTitle clears it). The Fight Night tale
//    (hud_tailoftape_fn.pac, venues 51 / 69) has only BOUT textures (totu_btbt / totu_ftbt), so it says BOUT in any bout.
// 4. ufc3_titles_trace (default off): [titles] lines for the flags argument of the belt chooser sub_82C48198 (bit
//    0x200 = load a belt) with its caller, and the rule words at every match start.
//
// Eligible fighters (EligibleFighters(promo, cls), the menus' "set champion" picker). Weight class lives in the same
// plpm word as the champion bits, u32 +0x58 (= info +196):
//   bits 20-24 = UFC class (0 HW .. 6 BW; byte +0x59 high nibble; 31 = none: staff, refs, placeholders)
//   bits 15-19 = PRIDE class (0 HW, 2 MW, 3 WW, 4 LW; 31 = not in PRIDE lists, e.g. alts 1000/1002/1004 ...)
//   bits 8-10 = rule set (0 UFC record, 3 PRIDE record), bits 3-7 = place in the class list (sort key)
// The exhibition select screen (sub_829A80C8) builds its lists with sub_82EF6038(list, db, class, flags 63): ID
// ranges 1-299 + alts 1000-1014 (UFC page), 300-333 (ufc3_pride_id_end: up to 498) + alts 1015-1023 (PRIDE page),
// DLC 1300-1379 (installed ones), CAF 1200-1239 (save slots); per record it builds the info (sub_82EDBBD8), needs
// sub_82ED1790 (in use = plpm +2 bit 15, class < 7, unlocked) and keeps it when the class field of the list's rule
// set (list +40 set = PRIDE: bits 15-19, else bits 20-24) equals the class. Both pages show under either rule set, so
// UFC lists hold PRIDE records (PRIDE Gono 315 at UFC WW) and PRIDE lists hold UFC records with a PRIDE class (UFC
// Rampage 2 at PRIDE MW). There is no other PRIDE-eligible mark: PRIDE class 31 = not in PRIDE. Alts are kept (the
// screen shows them; FighterPick.alt / .pride_record tell them apart); the 1100-1199 title-mode versions, CAF
// slots, staff/NPCs and the "Dummy" DLC stubs are left out. Unlock state is not checked (the recomp runs
// ufc3_unlock_all). The belt's champion is always listed; DLC records the game never built (not installed) are not.
//
// For other code (career encounters later): ApplyTitleRules(base, pride), BeginTitleFight(...), RecordResult(...).

#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <windows.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "gameplay_sliders.h"  // ufc3_sliders::SkipCount (skip_trace counter of sub_82B52258, replaced here)
#include "pride_range.h"
#include "ufc3_paths.h"

REXCVAR_DEFINE_BOOL(ufc3_titles, true, "ufc3",
                    "Title belts: champions per promotion and weight class come from <user_data_root>/titles.json "
                    "(seeded from the disc roster); off = the disc champions (tests)");
REXCVAR_DEFINE_STRING(ufc3_title_fight, "off", "ufc3",
                      "Exhibition title fights (needs ufc3_titles): off (default: only when X on MATCH OPTIONS says "
                      "YES for that fight), champion (a 5-round bout with that class's champion in it) or always "
                      "(every bout). The result updates titles.json");
REXCVAR_DEFINE_BOOL(ufc3_title_champion_red, true, "ufc3",
                    "Title fights: a champion picked in the blue corner is moved to the red corner at match start "
                    "(as in real UFC title bouts). The game gives the belt-carrying cornerman to the red corner's "
                    "walkout in any title bout (titles-e1/e2), so this is what puts it behind our champion");
REXCVAR_DEFINE_STRING(ufc3_titles_selftest_ops, "", "ufc3",
                      "Test only (needs ufc3_titles): backend API calls run once, right after titles.json is loaded or "
                      "seeded, then ListBelts for both promotions is logged. ';'-separated: 'set ufc ww 79', "
                      "'vacate ufc lw', 'eligible pride mw' (logs EligibleFighters: count, ids, names)");
REXCVAR_DEFINE_BOOL(ufc3_titles_trace, false, "ufc3",
                    "Title belts: log the belt chooser's flags and caller and the rule words at each match start");

REX_EXTERN(__imp__sub_82EDBBD8);  // plpm record -> 416-byte fighter info
REX_EXTERN(__imp__sub_82230488);  // match start (rule block, per-mode setup)
REX_EXTERN(__imp__sub_82B29CB0);  // text manager lookup (hash -> UTF-16BE string)
REX_EXTERN(__imp__sub_82C48198);  // fighter accessory: belt chooser (flags bit 0x200)
REX_EXTERN(__imp__sub_82B52258);  // tale of the tape: championship header? (title bit, or 5 rounds in exhibition)

namespace ufc3_titles {

constexpr uint32_t kDbPtr = 0x83576FC8;        // [[ ]] -> roster table: u32 count, records of 276 bytes from +16
constexpr uint32_t kRecSize = 276;
constexpr uint32_t kModePtr = 0x83574A00;      // [ ] -> object; byte +12 = game mode (sub_82EE8980)
constexpr uint32_t kMatchPtr = 0x83574A08;     // [ ] -> match object
constexpr uint32_t kEndType = 14920, kEndReason = 14924, kWinner = 14928, kPhase = 15632;
constexpr uint32_t kSettings = 0x83541FE0;     // match settings; corner records at +0 / +20712 (id*100 + attire)
constexpr uint32_t kCorner = 20712;
constexpr uint32_t kRules = 0x32920;           // 14-byte rule block: u16 kind, u8 PRIDE, u8 class, u8 rounds, ...
constexpr uint32_t kTitleA = 0x32978, kTitleB = 0x3297C;  // event mode: 2 = title bout
// 16 bytes at +0x32930 written by the fighter/venue confirm screens (sub_829C2DB8, sub_829EE6F0): +0x32930 = GP belt
// (chooser loads 410), +0x32938 = INTERIM. They set +0x32938 = 1 when the rule flags already carry the title bit 0x400
// and the picked fighter is not one of the seven hard-coded disc champions (15 Cain, 57, 22, 5, 67, 130, 146), so
// JDS (84) as champion = interim. Goldberg's fight_type (sub_82C40EC8): title bit -> "title" (DCE0E62D), +0x32938 != 0
// -> "interim_title" (7E924E58); Buffer's intros (sub_82C35D98, sub_82C3E1D8, sub_82C40630) read it too.
constexpr uint32_t kInterim = 0x32938;
constexpr uint32_t kPresetTable = 0x8333BB20;  // sub_82EDA2F8's 34 presets of 14 bytes
constexpr int kPresetUfcTitle = 2, kPresetPrideTitle = 5;
constexpr int kModeExhibition = 3;
constexpr int kSkipModes[] = {10, 20, 21};     // career, and the two title modes (mode 20/21 pair in their screens)
constexpr int kClasses = 7;
constexpr const char* kClassKey[kClasses] = {"hw", "lhw", "mw", "ww", "lw", "fw", "bw"};
constexpr bool kPrideClass[kClasses] = {true, false, true, true, true, false, false};
enum Promo { kUfc = 0, kPride = 1, kWec = 2, kSf = 3 };
constexpr int kPromos = 4;
constexpr const char* kPromoKey[kPromos] = {"ufc", "pride", "wec", "strikeforce"};
constexpr const char* kPromoName[kPromos] = {"UFC", "PRIDE", "WEC", "STRIKEFORCE"};
// Belts per promotion: UFC all seven; PRIDE HW MW WW LW (its own class indices); WEC WW LW FW BW (the Zuffa-era WEC
// after 2008); STRIKEFORCE HW LHW MW WW LW.
constexpr bool kPromoClass[kPromos][kClasses] = {{true, true, true, true, true, true, true},
                                                  {true, false, true, true, true, false, false},
                                                  {false, false, false, true, true, true, true},
                                                  {true, true, true, true, true, false, false}};
// UFC-rules venues whose title fights are for another promotion's belt (venues.txt ids).
struct VenueBelt {
  int venue, promo;
};
constexpr VenueBelt kVenueBelts[] = {{69, kWec}, {60, kSf}};
// WEC / STRIKEFORCE seed: their last real champions, per class, first record that the roster has in that UFC class.
struct ExtraSeed {
  int promo, cls;
  int ids[2];
};
constexpr ExtraSeed kExtraSeed[] = {
    {kWec, 3, {79, 0}},     // WW Carlos Condit
    {kWec, 5, {130, 0}},    // FW Jose Aldo
    {kWec, 6, {146, 0}},    // BW Dominick Cruz
    {kSf, 0, {1314, 0}},    // HW Alistair Overeem (DLC)
    {kSf, 1, {6, 0}},       // LHW Dan Henderson
    {kSf, 2, {124, 0}},     // MW Jake Shields
    {kSf, 3, {1300, 0}},    // WW Nick Diaz (DLC)
};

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
inline bool Trace() { return REXCVAR_GET(ufc3_titles_trace); }
inline int GameMode(uint8_t* base) {
  uint32_t mo = L32(base, kModePtr);
  return mo ? int(base[mo + 12]) : -1;
}
inline bool SkippedMode(int mode) {
  for (int m : kSkipModes)
    if (m == mode) return true;
  return false;
}

// ---- sidecar data ----
struct Former {
  int id = 0, defenses = 0, lost_to = 0, end_type = 0;
  std::string date;
};
struct Belt {
  int champion_id = 0;            // 0 = vacant
  std::vector<int> also_ids;      // other records of the same champion
  int defenses = 0;
  std::string since;              // date the champion won it ("YYYY-MM-DD"; "disc" = seeded; "" = unknown / vacant)
  std::vector<Former> history;    // newest last
  bool Holds(int id) const {
    if (id <= 0) return false;
    if (id == champion_id) return true;
    return std::find(also_ids.begin(), also_ids.end(), id) != also_ids.end();
  }
  bool WasChampion(int id) const {
    for (auto& f : history)
      if (f.id == id) return true;
    return false;
  }
};
struct Table {
  Belt belt[kPromos][kClasses];
};

inline std::mutex g_mu;
inline std::atomic<uint32_t> g_revision{0};  // bumped on every change (Revision())
inline std::map<int, std::string> g_names;    // id -> "First Last", from fighter info the game builds (info +12 / +37)
inline Table g_table;
inline bool g_loaded = false;   // g_table holds the file (or a fresh seed)
inline bool g_failed = false;   // no file and no roster yet: try again later
inline uint32_t g_unseeded = 0; // promotions (bit per Promo) the loaded file had no block for: seeded once the roster is in
inline std::atomic<uint8_t*> g_base{nullptr};  // guest memory base (set by the fighter-info hook) for the API

inline std::filesystem::path FilePath() { return ufc3_paths::UserDataRoot() / "titles.json"; }

// ---- a small JSON reader / writer for this one format ----
struct JVal {
  enum Kind { kNull, kNum, kStr, kArr, kObj } kind = kNull;
  double num = 0;
  std::string str;
  std::vector<JVal> arr;
  std::vector<std::pair<std::string, JVal>> obj;
  const JVal* Get(const char* k) const {
    for (auto& p : obj)
      if (p.first == k) return &p.second;
    return nullptr;
  }
  int Int(const char* k, int def = 0) const {
    const JVal* v = Get(k);
    return v && v->kind == kNum ? int(v->num) : def;
  }
};
struct JParser {
  const std::string& s;
  size_t i = 0;
  bool ok = true;
  void Ws() {
    while (i < s.size() && std::isspace(uint8_t(s[i]))) ++i;
  }
  bool Eat(char c) {
    Ws();
    if (i < s.size() && s[i] == c) {
      ++i;
      return true;
    }
    return false;
  }
  JVal Parse() {
    JVal v;
    Ws();
    if (i >= s.size()) {
      ok = false;
      return v;
    }
    char c = s[i];
    if (c == '{') {
      ++i;
      v.kind = JVal::kObj;
      if (Eat('}')) return v;
      do {
        Ws();
        JVal k = Parse();
        if (k.kind != JVal::kStr || !Eat(':')) {
          ok = false;
          return v;
        }
        v.obj.emplace_back(k.str, Parse());
      } while (ok && Eat(','));
      if (!Eat('}')) ok = false;
    } else if (c == '[') {
      ++i;
      v.kind = JVal::kArr;
      if (Eat(']')) return v;
      do v.arr.push_back(Parse());
      while (ok && Eat(','));
      if (!Eat(']')) ok = false;
    } else if (c == '"') {
      ++i;
      v.kind = JVal::kStr;
      while (i < s.size() && s[i] != '"') {
        if (s[i] == '\\' && i + 1 < s.size()) ++i;
        v.str += s[i++];
      }
      if (i >= s.size()) ok = false;
      ++i;
    } else if (c == '-' || std::isdigit(uint8_t(c))) {
      size_t j = i;
      while (j < s.size() && (std::isdigit(uint8_t(s[j])) || s[j] == '-' || s[j] == '.' || s[j] == 'e' ||
                              s[j] == 'E' || s[j] == '+'))
        ++j;
      v.kind = JVal::kNum;
      v.num = std::atof(s.substr(i, j - i).c_str());
      i = j;
    } else if (s.compare(i, 4, "null") == 0) {
      i += 4;
    } else if (s.compare(i, 4, "true") == 0) {
      i += 4;
      v.kind = JVal::kNum;
      v.num = 1;
    } else if (s.compare(i, 5, "false") == 0) {
      i += 5;
      v.kind = JVal::kNum;
    } else {
      ok = false;
    }
    return v;
  }
};

inline bool ParseTable(const std::string& text, Table& t, uint32_t* missing = nullptr) {
  JParser p{text};
  JVal root = p.Parse();
  if (!p.ok || root.kind != JVal::kObj) return false;
  t = Table{};
  if (missing) *missing = 0;
  for (int pr = 0; pr < kPromos; ++pr) {
    const JVal* promo = root.Get(kPromoKey[pr]);
    if (!promo || promo->kind != JVal::kObj) {
      if (missing) *missing |= 1u << pr;
      continue;
    }
    for (int c = 0; c < kClasses; ++c) {
      const JVal* b = promo->Get(kClassKey[c]);
      if (!b || b->kind != JVal::kObj) continue;
      Belt& belt = t.belt[pr][c];
      belt.champion_id = b->Int("champion_id");
      belt.defenses = b->Int("defenses");
      if (const JVal* d = b->Get("since"); d && d->kind == JVal::kStr) belt.since = d->str;  // absent in v1 files
      if (const JVal* a = b->Get("also_ids"); a && a->kind == JVal::kArr)
        for (auto& x : a->arr)
          if (x.kind == JVal::kNum) belt.also_ids.push_back(int(x.num));
      if (const JVal* h = b->Get("history"); h && h->kind == JVal::kArr)
        for (auto& e : h->arr) {
          if (e.kind != JVal::kObj) continue;
          Former f;
          f.id = e.Int("id");
          f.defenses = e.Int("defenses");
          f.lost_to = e.Int("lost_to");
          f.end_type = e.Int("end_type");
          if (const JVal* d = e.Get("date"); d && d->kind == JVal::kStr) f.date = d->str;
          belt.history.push_back(f);
        }
    }
  }
  return true;
}

inline std::string WriteTable(const Table& t) {
  std::ostringstream o;
  o << "{\n  \"version\": 1";
  for (int pr = 0; pr < kPromos; ++pr) {
    o << ",\n  \"" << kPromoKey[pr] << "\": {";
    bool first = true;
    for (int c = 0; c < kClasses; ++c) {
      if (!kPromoClass[pr][c]) continue;
      const Belt& b = t.belt[pr][c];
      o << (first ? "\n" : ",\n") << "    \"" << kClassKey[c] << "\": { \"champion_id\": " << b.champion_id
        << ", \"also_ids\": [";
      for (size_t i = 0; i < b.also_ids.size(); ++i) o << (i ? ", " : "") << b.also_ids[i];
      o << "], \"defenses\": " << b.defenses << ", \"since\": \"" << b.since << "\", \"history\": [";
      for (size_t i = 0; i < b.history.size(); ++i) {
        const Former& f = b.history[i];
        o << (i ? ",\n" : "\n") << "        { \"id\": " << f.id << ", \"defenses\": " << f.defenses
          << ", \"lost_to\": " << f.lost_to << ", \"end_type\": " << f.end_type << ", \"date\": \"" << f.date
          << "\" }";
      }
      o << (b.history.empty() ? "] }" : " ] }");
      first = false;
    }
    o << "\n  }";
  }
  o << "\n}\n";
  return o.str();
}

inline bool SaveLocked() {
  std::error_code ec;
  auto path = FilePath();
  std::filesystem::create_directories(path.parent_path(), ec);
  auto tmp = path;
  tmp += ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << WriteTable(g_table);
    if (!f) return false;
  }
  std::filesystem::rename(tmp, path, ec);
  if (ec) {
    REXLOG_WARN("[titles] could not write {}: {}", path.string(), ec.message());
    return false;
  }
  if (REXCVAR_GET(ufc3_titles_trace)) {  // test runs drop userdata\: the file's text goes to the log too
    std::istringstream in(WriteTable(g_table));
    for (std::string line; std::getline(in, line);) REXLOG_INFO("[titles] json| {}", line);
  }
  return true;
}

// ---- PRIDE code <-> classes ----
inline uint32_t PrideMask(uint32_t t) {  // t = code & 7 -> class bit mask (bits 0, 2, 3, 4)
  static constexpr uint32_t kMask[8] = {0, 1u << 0, 1u << 2, 1u << 3, 1u << 4, (1u << 0) | (1u << 2),
                                        (1u << 2) | (1u << 3), (1u << 3) | (1u << 4)};
  return kMask[t & 7];
}
inline int PrideT(uint32_t mask, int prefer) {  // class mask -> t; a mask with no code keeps only class `prefer`
  for (int t = 0; t < 8; ++t)
    if (PrideMask(uint32_t(t)) == mask) return t;
  if (prefer >= 0)
    for (int t = 1; t < 5; ++t)
      if (PrideMask(uint32_t(t)) == (1u << prefer)) return t;
  return 0;
}

// ---- seeding from the roster DB ----
// WEC / STRIKEFORCE belts of the promotions in `mask` from kExtraSeed: a candidate counts when the roster has the
// record in use and in that UFC class (plpm +0x58 bits 20-24), so a missing DLC man or another class leaves it vacant.
inline void SeedExtraLocked(uint8_t* base, uint32_t table, uint32_t n, uint32_t mask) {
  std::map<int, uint32_t> w58;
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t r = table + 16 + i * kRecSize;
    int id = int(int16_t(L16(base, r)));
    if (id > 0 && (L16(base, r + 2) & 0x8000)) w58[id] = L32(base, r + 0x58);
  }
  for (int pr = 0; pr < kPromos; ++pr) {
    if (!(mask & (1u << pr))) continue;
    for (int c = 0; c < kClasses; ++c) g_table.belt[pr][c] = Belt{};
    for (const ExtraSeed& s : kExtraSeed) {
      if (s.promo != pr) continue;
      for (int id : s.ids) {
        auto it = w58.find(id);
        if (id <= 0 || it == w58.end() || int((it->second >> 20) & 0x1F) != s.cls) continue;
        g_table.belt[pr][s.cls].champion_id = id;
        g_table.belt[pr][s.cls].since = "disc";
        break;
      }
    }
    for (int c = 0; c < kClasses; ++c)
      if (kPromoClass[pr][c])
        REXLOG_INFO("[titles]   {} {}: {}", kPromoKey[pr], kClassKey[c],
                    g_table.belt[pr][c].champion_id ? "champion " + std::to_string(g_table.belt[pr][c].champion_id)
                                                    : std::string("vacant"));
  }
}
// The file had no block for some promotions (written before WEC / STRIKEFORCE): seed those once the roster is in.
inline void SeedMissingLocked(uint8_t* base) {
  if (!g_unseeded || !base) return;
  uint32_t db = L32(base, kDbPtr);
  uint32_t table = db >= 0x10000 ? L32(base, db) : 0;
  uint32_t n = table >= 0x10000 ? L32(base, table) : 0;
  if (n == 0 || n > 4000) return;
  REXLOG_INFO("[titles] {} has no block for{}{}: seeded", FilePath().string(),
              (g_unseeded & (1u << kWec)) ? " wec" : "", (g_unseeded & (1u << kSf)) ? " strikeforce" : "");
  SeedExtraLocked(base, table, n, g_unseeded);
  g_unseeded = 0;
  SaveLocked();
  ++g_revision;
}

inline bool SeedLocked(uint8_t* base) {
  uint32_t db = L32(base, kDbPtr);  // [[0x83576FC8]]: pointer to {table*} (venues.h / attire_pick.h)
  uint32_t table = db >= 0x10000 ? L32(base, db) : 0;
  uint32_t n = table >= 0x10000 ? L32(base, table) : 0;
  if (n == 0 || n > 4000) {
    static bool warned = false;
    if (!warned) REXLOG_WARN("[titles] roster table not readable yet (db {:08X} table {:08X} n {}); seeding later", db, table, n);
    warned = true;
    return false;
  }
  std::vector<int> holders[2][kClasses];
  std::map<int, uint32_t> pcodes;  // PRIDE title code per record
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t r = table + 16 + i * kRecSize;
    int id = int(int16_t(L16(base, r)));
    if (id <= 0) continue;
    uint32_t champ = (L32(base, r + 0x58) >> 11) & 0xF;
    if (champ >= 1 && champ <= kClasses) holders[kUfc][champ - 1].push_back(id);
    uint32_t pcode = (L32(base, r + 0x10C) >> 25) & 0x3F;
    uint32_t mask = PrideMask(pcode & 7);
    if (mask) pcodes[id] = pcode;
    for (int c = 0; c < kClasses; ++c)
      if (mask & (1u << c)) holders[kPride][c].push_back(id);
  }
  g_table = Table{};
  for (int pr = 0; pr < 2; ++pr)
    for (int c = 0; c < kClasses; ++c) {
      auto& h = holders[pr][c];
      if (h.empty()) continue;
      std::sort(h.begin(), h.end());
      Belt& b = g_table.belt[pr][c];
      if (pr == kUfc) {
        b.champion_id = h[0];
        b.also_ids.assign(h.begin() + 1, h.end());
        b.since = "disc";
        continue;
      }
      // PRIDE: several men can carry a code for one class (Wanderlei 2, Henderson 6 / 14 for MW). The champion is the
      // record with the largest code (GP winners first, then the later multi-class codes); also_ids = the records with
      // the same class set (t = code & 7), i.e. the same man's other versions. The rest lose the mark.
      int best = h[0];
      for (int id : h)
        if (pcodes[id] > pcodes[best]) best = id;
      uint32_t t = pcodes[best] & 7;
      b.champion_id = best;
      b.since = "disc";
      for (int id : h) {
        if (id == best) continue;
        if ((pcodes[id] & 7) == t)
          b.also_ids.push_back(id);
        else
          REXLOG_INFO("[titles]   pride {}: {} (code {}) not seeded as champion; {} (code {}) holds it", kClassKey[c], id,
                      pcodes[id], best, pcodes[best]);
      }
    }
  REXLOG_INFO("[titles] seeded {} from the roster ({} records)", FilePath().string(), n);
  for (int pr = 0; pr < 2; ++pr)
    for (int c = 0; c < kClasses; ++c)
      if (g_table.belt[pr][c].champion_id)
        REXLOG_INFO("[titles]   {} {}: champion {} (+{} alt)", kPromoKey[pr], kClassKey[c],
                    g_table.belt[pr][c].champion_id, g_table.belt[pr][c].also_ids.size());
  SeedExtraLocked(base, table, n, (1u << kWec) | (1u << kSf));
  g_unseeded = 0;
  SaveLocked();
  return true;
}

// Loads the file once (seeding it when missing). Caller holds g_mu.
inline bool EnsureLoadedLocked(uint8_t* base) {
  if (g_loaded) {
    SeedMissingLocked(base);
    return true;
  }
  std::ifstream f(FilePath(), std::ios::binary);
  if (f) {
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();  // the seed below renames titles.json.tmp over this file: an open handle makes that "Access is denied"
    uint32_t missing = 0;
    if (ParseTable(text, g_table, &missing)) {
      g_loaded = true;
      g_unseeded = missing & ((1u << kWec) | (1u << kSf));   // a missing UFC / PRIDE block stays vacant (as before)
      REXLOG_INFO("[titles] loaded {}", FilePath().string());
      SeedMissingLocked(base);
      return true;
    }
    REXLOG_WARN("[titles] {} is not valid; titles stay as on the disc until it is fixed", FilePath().string());
    g_loaded = false;
    g_failed = true;
    return false;
  }
  if (base && SeedLocked(base)) {
    g_loaded = true;
    return true;
  }
  return false;
}

// ---- step 1: fighter-info patch ----
inline void RecordNameLocked(uint8_t* base, int id, uint32_t out) {
  if (g_names.count(id)) return;
  auto str = [&](uint32_t a, size_t n) { return std::string(reinterpret_cast<char*>(base + a), strnlen(reinterpret_cast<char*>(base + a), n)); };
  // info +12 / +37 / +62 (25 chars) and +87 (32): name strings from plpm +8 / +12 / +16 / +20 (sub_82EDBBD8).
  std::string f12 = str(out + 12, 25), f37 = str(out + 37, 25), f62 = str(out + 62, 25), f87 = str(out + 87, 32);
  // titles-b5a: +12 first name, +37 empty on every logged record (middle name?), +62 last name, +87 nickname.
  std::string name;
  for (const std::string* part : {&f12, &f37, &f62})
    if (!part->empty()) name += (name.empty() ? "" : " ") + *part;
  g_names[id] = name;
  if (Trace() && g_names.size() <= 40)
    REXLOG_INFO("[titles] name id {}: '{}' (fields '{}' '{}' '{}' '{}')", id, name, f12, f37, f62, f87);
}
// Names are kept in every mode (the roster builder sub_8234C280 and the select-list builder sub_82EF6038 build the
// info of every record, so the cache is full once the roster is built); the belt patch below skips career / titles.
inline void RecordName(uint8_t* base, int id, uint32_t out) {
  std::lock_guard<std::mutex> lk(g_mu);
  RecordNameLocked(base, id, out);
}
inline void PatchInfo(uint8_t* base, int id, uint32_t out) {
  std::lock_guard<std::mutex> lk(g_mu);
  RecordNameLocked(base, id, out);
  if (g_failed || !EnsureLoadedLocked(base)) return;
  uint32_t w196 = L32(base, out + 196), w140 = L32(base, out + 140), w380 = L32(base, out + 380);
  // UFC: the champion bits, then "former champion" (+140 one-class code) for a dethroned champion.
  uint32_t stock = (w196 >> 11) & 0xF;
  int now = -1;
  for (int c = 0; c < kClasses && now < 0; ++c)
    if (g_table.belt[kUfc][c].Holds(id)) now = c;
  uint32_t n196 = (w196 & ~(0xFu << 11)) | (now >= 0 ? uint32_t(now + 1) << 11 : 0);
  uint32_t n140 = w140;
  if (now < 0 && w140 == 0) {
    int was = (stock >= 1 && stock <= kClasses) ? int(stock) - 1 : -1;
    for (int c = 0; c < kClasses && was < 0; ++c)
      if (g_table.belt[kUfc][c].WasChampion(id)) was = c;
    if (was >= 0) n140 = uint32_t(was + 1);
  }
  // PRIDE: class set from the code, minus belts held by someone else, plus belts this man holds.
  uint32_t code = (w380 >> 25) & 0x3F;
  uint32_t mask = PrideMask(code & 7), nmask = 0;
  int prefer = -1;
  for (int c = 0; c < kClasses; ++c) {
    if (!kPrideClass[c]) continue;
    if (g_table.belt[kPride][c].Holds(id)) {
      nmask |= 1u << c;
      prefer = c;
    }
  }
  (void)mask;  // the sidecar is the whole truth for PRIDE belts (seeded from these codes)
  uint32_t ncode = (code & ~7u) | uint32_t(PrideT(nmask, prefer));
  uint32_t n380 = (w380 & ~(0x3Fu << 25)) | (ncode << 25);
  if (n196 != w196) S32(base, out + 196, n196);
  if (n140 != w140) S32(base, out + 140, n140);
  if (n380 != w380) S32(base, out + 380, n380);
  if (Trace() && (n196 != w196 || n140 != w140 || n380 != w380)) {
    static std::atomic<int> lines{0};
    if (lines.fetch_add(1) < 400)
      REXLOG_INFO("[titles] info id {}: ufc champ {} -> {}, former code {} -> {}, pride code {} -> {}", id, stock,
                  (n196 >> 11) & 0xF, w140, n140, code, ncode);
  }
}

// ---- step 2: title rules ----
struct Fight {
  bool active = false;      // the current match is one of our title fights
  bool committed = false;
  int promo = kUfc, cls = 0, red = 0, blue = 0;
  uint32_t last_type = 0, last_winner = 0xFFFFFFFF;
  uint64_t stable_since = 0;
};
inline Fight g_fight;
struct Saved {
  bool valid = false;
  uint8_t rules_before[14], rules_after[14];
  uint32_t a_before, b_before;
};
inline Saved g_saved;

// ---- belt carrier corner ----
// The game gives the belt-carrying cornerman to the red corner's walkout in any title bout (step 3b); a blue-corner
// champion is moved to red at match start (ufc3_title_champion_red).
inline int g_belt_corner = -1;            // champion's corner in this match (-1 none)

inline int CornerId(uint8_t* base, int corner) { return int(L32(base, kSettings + corner * kCorner) / 100); }

// Puts title rules into the match settings: preset 2 (UFC) or 5 (PRIDE), the bout's class byte kept, and the event
// mode title words. Saves what was there for RestoreRules. Callable from other modes' setup code (career later).
inline void SaveRules(uint8_t* base) {
  if (g_saved.valid) return;
  std::memcpy(g_saved.rules_before, base + kSettings + kRules, 14);
  g_saved.a_before = L32(base, kSettings + kTitleA);
  g_saved.b_before = L32(base, kSettings + kTitleB);
}
// Our belts are always the undisputed title, and a bout that is not ours is no title at all (the game's interim
// marker comes from its own champion list).
inline void ClearInterim(uint8_t* base, const char* why) {
  if (!L32(base, kSettings + kInterim)) return;
  REXLOG_INFO("[titles] interim marker +32938 was {}: cleared ({})", L32(base, kSettings + kInterim), why);
  S32(base, kSettings + kInterim, 0);
}
inline void ApplyTitleRules(uint8_t* base, bool pride) {
  uint8_t* rules = base + kSettings + kRules;
  SaveRules(base);
  ClearInterim(base, "undisputed title");
  uint8_t cls = rules[3], rounds = rules[4], secs[2] = {rules[10], rules[11]};
  std::memcpy(rules, base + kPresetTable + 14 * (pride ? kPresetPrideTitle : kPresetUfcTitle), 14);
  rules[3] = cls;
  if (rounds >= 1 && rounds <= 5) rules[4] = rounds;   // the player's round count (YES / always on a 3-round bout)
  if (secs[0] | secs[1]) rules[10] = secs[0], rules[11] = secs[1];
  S32(base, kSettings + kTitleA, 2);
  S32(base, kSettings + kTitleB, 2);
  std::memcpy(g_saved.rules_after, rules, 14);
  g_saved.valid = true;
}
// Not one of our title fights: a stock 5-round block (preset 2 / 5, title bit 0x400) becomes a non-title bout of the
// same length (kind 1, as the non-title presets), and no interim marker.
inline void StripTitle(uint8_t* base) {
  uint8_t* rules = base + kSettings + kRules;
  ClearInterim(base, "no title fight");
  const uint16_t flags = L16(base, kSettings + kRules + 12);
  if (!(flags & 0x400)) return;
  SaveRules(base);
  const uint16_t nf = flags & ~0x400;
  rules[12] = uint8_t(nf >> 8);
  rules[13] = uint8_t(nf);
  if (L16(base, kSettings + kRules) == 2) rules[0] = 0, rules[1] = 1;
  std::memcpy(g_saved.rules_after, rules, 14);
  g_saved.valid = true;
  REXLOG_INFO("[titles] {}-round bout is no title fight: title bit cleared (flags {:04X} -> {:04X})", rules[4], flags, nf);
}
// Puts back what ApplyTitleRules replaced, unless the menus have written the block since.
inline void RestoreRules(uint8_t* base) {
  g_belt_corner = -1;
  if (!g_saved.valid) return;
  uint8_t* rules = base + kSettings + kRules;
  bool untouched = std::memcmp(rules, g_saved.rules_after, 14) == 0;
  if (untouched) std::memcpy(rules, g_saved.rules_before, 14);
  if (L32(base, kSettings + kTitleA) == 2) S32(base, kSettings + kTitleA, g_saved.a_before);
  if (L32(base, kSettings + kTitleB) == 2) S32(base, kSettings + kTitleB, g_saved.b_before);
  // The block keeps our title bit until this point, so the confirm screens of this (non-title?) fight may have set the
  // interim marker from it: clear it, it never belongs to an exhibition fight.
  if (L32(base, kSettings + kInterim)) S32(base, kSettings + kInterim, 0);
  if (Trace())
    REXLOG_INFO("[titles] rules restored (block {}), title words -> {} {}", untouched ? "put back" : "kept: menus rewrote it",
                g_saved.a_before, g_saved.b_before);
  g_saved.valid = false;
}

// Marks the current match as a title fight for the result write-back.
inline void BeginTitleFight(int promo, int cls, int red, int blue) {
  g_fight = Fight{};
  g_fight.active = true;
  g_fight.promo = promo;
  g_fight.cls = cls;
  g_fight.red = red;
  g_fight.blue = blue;
}

inline std::string Today() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
  localtime_s(&tm, &t);
  char b[16];
  std::strftime(b, sizeof b, "%Y-%m-%d", &tm);
  return b;
}

// ---- step 3: results ----
// winner_corner 0 = red, 1 = blue, anything else = no winner (draw / no contest): no change.
inline void RecordResult(int promo, int cls, int red, int blue, int winner_corner, int end_type) {
  if (promo < 0 || promo >= kPromos || cls < 0 || cls >= kClasses) return;
  std::lock_guard<std::mutex> lk(g_mu);
  if (!EnsureLoadedLocked(nullptr)) return;
  Belt& b = g_table.belt[promo][cls];
  if (winner_corner != 0 && winner_corner != 1) {
    REXLOG_INFO("[titles] {} {} title fight {} vs {}: no winner (end type {}), belt stays with {}", kPromoKey[promo],
                kClassKey[cls], red, blue, end_type, b.champion_id);
    return;
  }
  int win = winner_corner == 0 ? red : blue, lose = winner_corner == 0 ? blue : red;
  if (b.Holds(win)) {
    ++b.defenses;
    REXLOG_INFO("[titles] {} {}: champion {} defends against {} (end type {}), defenses {}", kPromoKey[promo],
                kClassKey[cls], win, lose, end_type, b.defenses);
  } else {
    if (b.champion_id) {
      // A YES title fight between two challengers: the champion lost the belt without fighting. History records
      // that like a belt set by hand (lost_to 0, end_type 0), not as a loss to the winner.
      const bool fought = b.Holds(lose);
      Former f;
      f.id = b.champion_id;
      f.defenses = b.defenses;
      f.lost_to = fought ? win : 0;
      f.end_type = fought ? end_type : 0;
      f.date = Today();
      b.history.push_back(f);
    }
    REXLOG_INFO("[titles] {} {}: NEW CHAMPION {} beats {} (end type {}); old champion {} ({} defenses) to history",
                kPromoKey[promo], kClassKey[cls], win, lose, end_type, b.champion_id, b.defenses);
    b.champion_id = win;
    b.also_ids.clear();
    b.defenses = 0;
    b.since = Today();
  }
  SaveLocked();
  ++g_revision;
}

// Called every match-flow frame (bare_knuckle.h's sub_82CF1A18 hook).
inline void OnMatchTickImpl(uint8_t* base) {
  if (!g_fight.active || g_fight.committed) return;
  uint32_t m = L32(base, kMatchPtr);
  if (m < 0x10000) return;
  uint32_t type = L32(base, m + kEndType), winner = L32(base, m + kWinner);
  uint64_t now = GetTickCount64();
  if (type != g_fight.last_type || winner != g_fight.last_winner) {
    if (Trace())
      REXLOG_INFO("[titles] result fields: end type {} reason {} winner {} phase {}", int32_t(type),
                  int32_t(L32(base, m + kEndReason)), int32_t(winner), int32_t(L32(base, m + kPhase)));
    g_fight.last_type = type;
    g_fight.last_winner = winner;
    g_fight.stable_since = now;
    return;
  }
  // Commit once the fight is over (stoppage 10000+, end phases 200-399 / 500-599, as quick_fight.h reads them) and
  // type + winner have held for 1.5 s (a stale result from the last fight never sits in those phases).
  int32_t ph = int32_t(L32(base, m + kPhase));
  bool over = (ph >= 200 && ph < 400) || (ph >= 500 && ph < 600) || ph >= 10000;
  if (type == 0 || !over || now - g_fight.stable_since < 1500) return;
  g_fight.committed = true;
  RecordResult(g_fight.promo, g_fight.cls, g_fight.red, g_fight.blue, int(int32_t(winner)), int(type));
}

inline void TraceRules(uint8_t* base, const char* when, int mode) {
  if (!Trace()) return;
  uint8_t* r = base + kSettings + kRules;
  REXLOG_INFO("[titles] {} (mode {}): +32920 kind {} +32922 pride {} class {} rounds {} secs {} flags {:04X} | "
              "+32978 {} +3297C {} | +32930 {} {} {} {} | red {} blue {}",
              when, mode, L16(base, kSettings + kRules), r[2], r[3], r[4], L16(base, kSettings + kRules + 10),
              L16(base, kSettings + kRules + 12), int32_t(L32(base, kSettings + kTitleA)),
              int32_t(L32(base, kSettings + kTitleB)), L32(base, kSettings + 0x32930), L32(base, kSettings + 0x32934),
              L32(base, kSettings + 0x32938), L32(base, kSettings + 0x3293C), CornerId(base, 0), CornerId(base, 1));
}

inline int TitleFightSetting() {
  const std::string& s = REXCVAR_GET(ufc3_title_fight);
  if (s == "always") return 2;
  if (s == "champion") return 1;
  return 0;
}

// Per-fight choice (X on MATCH OPTIONS, game_menus.h): 0 = the setting (NO with the default ufc3_title_fight off),
// 1 YES = title fight, 2 NO = none (no longer on the X cycle, kept for the API), kOverrideBelt + promo = title fight
// for that promotion's belt at any venue.
// g_override_used: a match started with it, so the menus put it back to 0 once the fight is over.
inline std::atomic<int> g_override{0};
inline std::atomic<bool> g_override_used{false};
// belt_consent.h: the venue header asks for a second accept; dirty = look the header text up again (titles_screen.h).
inline std::atomic<bool> g_belt_prompt{false}, g_belt_header_dirty{false};
constexpr const char* kBeltPrompt = "REPLACE CHAMPION?  A: YES  B: NO";
constexpr int kOverrideBelt = 3;
constexpr const char* kOverrideName[3] = {"AUTO", "YES", "NO"};
// The X legend's word: 0 reads NO unless a test cvar turned automatic title fights on.
inline const char* OverrideLabel(int v) {
  if (v >= kOverrideBelt) return kPromoName[(v - kOverrideBelt) % kPromos];
  return v == 0 && TitleFightSetting() == 0 ? "NO" : kOverrideName[v % 3];
}
// The promotion X named for this fight; -1 = none (NO, or YES = by the venue).
inline int ExplicitPromo() {
  const int v = g_override.load();
  return v >= kOverrideBelt && v < kOverrideBelt + kPromos ? v - kOverrideBelt : -1;
}
// The named belt of the title fight in progress, for the belt props (venues.h): -1 = none, the venue's belt. Set at
// match start once the bout is a title fight, kept through the walkouts, the winner's belt and a REMATCH, cleared by
// the next match start or when the menus are back (game_menus.h).
inline std::atomic<int> g_explicit_belt{-1};
// Can X offer this promotion's belt? cls -1 = not known yet (RANDOM / OPEN WEIGHT): any class of the rule set will do.
inline bool PromoFits(int promo, int cls, bool pride_rules) {
  if (promo < 0 || promo >= kPromos) return false;
  if (cls >= 0) return cls < kClasses && kPromoClass[promo][cls];
  for (int c = 0; c < kClasses; ++c)
    if ((!pride_rules || kPrideClass[c]) && kPromoClass[promo][c]) return true;
  return false;
}

// The bout's round count: the rules mixer's ufc3_rule_rounds (1-5) wins over the menu's (rules.h writes it at fight
// load, after the match start), else the rule block.
inline int BoutRounds(uint8_t* base) {
  int n = std::atoi(rex::cvar::GetFlagByName("ufc3_rule_rounds").c_str());
  if (n >= 1 && n <= 5) return n;
  return base ? base[kSettings + kRules + 4] : 0;
}

// The bout's class: the rule block's, except an open-weight bout (OPEN WEIGHT leaves the block on HW) whose two picks
// both came from one class: that class's belt, not HW's. A cross-class pick is no title fight (WillBeTitleFight).
inline int BoutClass(int block_cls) {
  int c = ufc3_ow::SameClass();
  return c >= 0 && c < kClasses ? c : block_cls;
}

inline int PickClass(uint32_t w58, int promo) {  // plpm +0x58: UFC class bits 20-24, PRIDE class bits 15-19 (31 = none)
  return int(promo == kPride ? (w58 >> 15) & 0x1F : (w58 >> 20) & 0x1F);
}
// A record's own class (plpm +0x58, see PickClass) on that rule set's page; -1 = no record / no class there.
inline int RecordClass(uint8_t* base, int id, int promo) {
  uint32_t db = L32(base, kDbPtr);
  uint32_t table = db >= 0x10000 ? L32(base, db) : 0;
  uint32_t n = table >= 0x10000 ? L32(base, table) : 0;
  if (n == 0 || n > 4000 || id <= 0) return -1;
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t r = table + 16 + i * kRecSize;
    if (int(int16_t(L16(base, r))) != id) continue;
    int c = PickClass(L32(base, r + 0x58), promo);
    return c < kClasses ? c : -1;
  }
  return -1;
}
// The class word (info +196) of every fighter the game has built info for, 0 = not seen: it also covers created
// fighters, who may have no roster record for RecordClass.
inline std::atomic<uint32_t> g_class_word[2000];
inline int FighterClass(uint8_t* base, int id, int promo) {
  if (id >= 1500 && id < 2000) id -= 1500;   // sub_82EDBBD8's alias range
  if (const uint32_t w = id > 0 && id < 2000 ? g_class_word[id].load() : 0) {
    const int c = PickClass(w, promo);
    return c < kClasses ? c : -1;
  }
  return RecordClass(base, id, promo);
}
// Tournament Mode with OPEN WEIGHT (tour_ow.h): the tournament stores HW as its class, so each bout is billed at the
// heavier fighter's own class instead (class byte 0 HW .. 6 BW: the lower one). Tournaments never get title rules
// (the match-start hook below is exhibition only). Logs once per bout (when = "before" / "after" the stock setup).
inline void TourBillBout(uint8_t* base, const char* when) {
  if (!ufc3_ow::g_tour_on || GameMode(base) != 8) return;
  if (when[0] == 'b') {   // the bracket so far (CPU-vs-CPU sim winners moved on): match: id / id
    uint32_t tour = L32(base, ufc3_ow::kTourPtr);
    std::string ids;
    for (int m = 0; tour && m < 15; ++m) {
      const int32_t x = int32_t(L32(base, tour + 1924 + m * 264)), y = int32_t(L32(base, tour + 2040 + m * 264));
      if (x > 0 || y > 0) ids += fmt::format(" {}:{}/{}", m, x, y);
    }
    REXLOG_INFO("[tourfight] bracket at match start:{}", ids);
  }
  uint8_t* r = base + kSettings + kRules;
  const int promo = r[2] ? kPride : kUfc, red = CornerId(base, 0), blue = CornerId(base, 1);
  const int a = RecordClass(base, red, promo), b = RecordClass(base, blue, promo);
  if (a < 0 || b < 0) {
    REXLOG_INFO("[tourfight] {}: {} {}({}) vs {}({}): class unknown, byte {} kept", when, kPromoKey[promo], red, a, blue,
                b, r[3]);
    return;
  }
  const uint8_t c = uint8_t(a < b ? a : b);
  REXLOG_INFO("[tourfight] {}: {} {} {} vs {} {}: bout billed at {} (class byte was {}){}", when, kPromoKey[promo], red,
              kClassKey[a], blue, kClassKey[b], kClassKey[c], r[3], a != b ? ", cross-class, no title" : "");
  r[3] = c;
}

// The title-fight decision of the match-start hook, without side effects, so the setup screen (venue header below)
// and the match start always agree: true when an exhibition bout red vs blue (record ids) in class cls (0 HW .. 6 BW)
// of promo (kUfc / kPride) gets title rules under the current cvars. The caller checks the game mode (exhibition).
// why = the reason when not; warn = that reason is a setup problem (cvars / no table), not just a non-title bout.
inline bool WillBeTitleFight(int red, int blue, int cls, int promo, uint8_t* base = nullptr, std::string* why = nullptr,
                             bool* warn = nullptr, int* champ_out = nullptr) {
  auto no = [&](bool w, const std::string& r) {
    if (why) *why = r;
    if (warn) *warn = w;
    return false;
  };
  const int over = g_override.load();
  const int setting = over == 1 || over >= kOverrideBelt ? 2 : over == 2 ? 0 : TitleFightSetting();
  if (!REXCVAR_GET(ufc3_titles)) return no(false, "ufc3_titles is off: stock rules");
  if (over == 2) return no(false, "TITLE FIGHT: NO for this fight");
  if (!setting) return no(false, "ufc3_title_fight is off");
  if (promo < 0 || promo >= kPromos) return no(false, "no promotion");
  if (ufc3_ow::CrossClass())
    return no(false, std::string("open weight: ") + kClassKey[ufc3_ow::g_class[0] % kClasses] + " vs " +
                         kClassKey[ufc3_ow::g_class[1] % kClasses] + " is a cross-class bout: no title fight");
  if (cls < 0 || cls >= kClasses || !kPromoClass[promo][cls])
    return no(false, "class " + std::to_string(cls) + " has no " + kPromoKey[promo] + " belt: no title fight");
  bool champ_in;
  int champ;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!EnsureLoadedLocked(base))
      return no(true, "no champion table (titles.json not loaded or seeded): no title fight");
    const Belt& b = g_table.belt[promo][cls];
    champ_in = b.Holds(red) || b.Holds(blue);
    champ = b.champion_id;
  }
  if (champ_out) *champ_out = champ;
  // The match was booked on the current rules page. A named belt changes only the title owner.
  if (base && over >= kOverrideBelt && (promo == kPride) != (base[kSettings + kRules + 2] == 1)) {
    const int page = base[kSettings + kRules + 2] == 1 ? kPride : kUfc;
    for (int id : {red, blue})
      if (id != champ && FighterClass(base, id, page) != cls)
        return no(false, "Fighter outside the selected division");
  }
  if (setting == 1 && !champ_in)
    return no(false, std::string(kPromoKey[promo]) + " " + kClassKey[cls] + ": " + std::to_string(red) + " vs " +
                         std::to_string(blue) + ", champion " + std::to_string(champ) + " not in the fight: no title fight");
  if (setting == 1 && BoutRounds(base) != 5)
    return no(false, std::to_string(BoutRounds(base)) + "-round bout: a champion's fight is a title fight at 5 rounds "
                     "(X on MATCH OPTIONS: TITLE FIGHT YES)");
  return true;
}

// ---- backend API for a Titles screen (menus/UI session) and its cvar / data bindings ----
// Everything here takes g_mu; ids are roster record ids, promo kUfc / kPride, cls 0 HW .. 6 BW (PRIDE: 0, 2, 3, 4).
// Fighter info is patched each time the game builds it (sub_82EDBBD8), so a change shows wherever the game rebuilds
// the record (select screen, next fight); Revision() goes up on every change so a screen knows to refresh its lists.
struct BeltView {
  bool valid = false;
  int champion_id = 0;            // 0 = vacant
  std::vector<int> also_ids;
  int defenses = 0;
  std::string since;
  std::vector<Former> history;    // oldest first
};
inline uint32_t Revision() { return g_revision.load(); }
inline bool ValidBelt(int promo, int cls) {
  return promo >= 0 && promo < kPromos && cls >= 0 && cls < kClasses && kPromoClass[promo][cls];
}
inline BeltView GetBelt(int promo, int cls) {
  BeltView v;
  if (!ValidBelt(promo, cls)) return v;
  std::lock_guard<std::mutex> lk(g_mu);
  if (!EnsureLoadedLocked(nullptr)) return v;   // not loaded / seeded yet (seeding needs the roster in memory)
  const Belt& b = g_table.belt[promo][cls];
  v.valid = true;
  v.champion_id = b.champion_id;
  v.also_ids = b.also_ids;
  v.defenses = b.defenses;
  v.since = b.since;
  v.history = b.history;
  return v;
}
// New champion by decision of the player: the old one (if any) goes to history (lost_to 0, end_type 0 = set by hand).
inline bool SetChampion(int promo, int cls, int id) {
  if (!ValidBelt(promo, cls) || id <= 0) return false;
  std::lock_guard<std::mutex> lk(g_mu);
  if (!EnsureLoadedLocked(nullptr)) return false;
  Belt& b = g_table.belt[promo][cls];
  if (b.Holds(id)) return true;
  if (b.champion_id) b.history.push_back(Former{b.champion_id, b.defenses, 0, 0, Today()});
  b.champion_id = id;
  b.also_ids.clear();
  b.defenses = 0;
  b.since = Today();
  REXLOG_INFO("[titles] {} {}: champion set to {}", kPromoKey[promo], kClassKey[cls], id);
  bool ok = SaveLocked();
  ++g_revision;
  return ok;
}
inline bool Vacate(int promo, int cls) {
  if (!ValidBelt(promo, cls)) return false;
  std::lock_guard<std::mutex> lk(g_mu);
  if (!EnsureLoadedLocked(nullptr)) return false;
  Belt& b = g_table.belt[promo][cls];
  if (!b.champion_id) return true;
  b.history.push_back(Former{b.champion_id, b.defenses, 0, 0, Today()});
  REXLOG_INFO("[titles] {} {}: {} vacated ({} defenses)", kPromoKey[promo], kClassKey[cls], b.champion_id, b.defenses);
  b.champion_id = 0;
  b.also_ids.clear();
  b.defenses = 0;
  b.since.clear();
  bool ok = SaveLocked();
  ++g_revision;
  return ok;
}
// One row per belt of a promotion, ready for a list screen (LDB_BOARD / LDB_TITLE rows).
constexpr const char* kClassName[kClasses] = {"HEAVYWEIGHT", "LIGHT HEAVYWEIGHT", "MIDDLEWEIGHT", "WELTERWEIGHT",
                                              "LIGHTWEIGHT", "FEATHERWEIGHT", "BANTAMWEIGHT"};
struct BeltRow {
  int promo = kUfc, cls = 0;
  const char* promo_key = "";     // "ufc" / "pride"
  const char* class_key = "";     // "ww"
  const char* class_name = "";    // "WELTERWEIGHT" (PRIDE: the same names for its classes 0, 2, 3, 4)
  int champion_id = 0;            // 0 = vacant
  std::string champion_name;      // "" when vacant or the game has not built that fighter's info yet this session
  int defenses = 0;
  std::string since;              // date won, "disc" for a seeded belt, "" unknown / vacant
};
inline std::vector<BeltRow> ListBelts(int promo) {
  std::vector<BeltRow> rows;
  if (promo < 0 || promo >= kPromos) return rows;
  std::lock_guard<std::mutex> lk(g_mu);
  if (!EnsureLoadedLocked(nullptr)) return rows;
  for (int c = 0; c < kClasses; ++c) {
    if (!ValidBelt(promo, c)) continue;
    const Belt& b = g_table.belt[promo][c];
    BeltRow r;
    r.promo = promo;
    r.cls = c;
    r.promo_key = kPromoKey[promo];
    r.class_key = kClassKey[c];
    r.class_name = kClassName[c];
    r.champion_id = b.champion_id;
    if (b.champion_id) {
      auto it = g_names.find(b.champion_id);
      if (it != g_names.end()) r.champion_name = it->second;
    }
    r.defenses = b.defenses;
    r.since = b.since;
    rows.push_back(std::move(r));
  }
  return rows;
}
inline std::string FighterName(int id) {
  std::lock_guard<std::mutex> lk(g_mu);
  auto it = g_names.find(id);
  return it == g_names.end() ? std::string() : it->second;
}

// Fighters who can hold a belt: what the exhibition select screen lists for that rule set and class (see the header
// comment "Eligible fighters"). Sorted by name (then id); the belt's current champion always in. Call it once the
// roster is built (boot): names come from the fighter info the game builds.
struct FighterPick {
  int id = 0;
  std::string name;               // "First Last" as the game builds it ("" only if the game has not built it yet)
  bool alt = false;               // a second version of a man on the same page (1000-1023: GSP 1001, PRIDE Wanderlei 1021)
  bool pride_record = false;      // a PRIDE-page record (300-498, 1015-1023), e.g. PRIDE Wanderlei 319 next to UFC's 20
  bool dlc = false;               // 1300-1379
};
inline bool PickRange(int id) {  // sub_82EF6038's ID ranges (flags 63, as the exhibition select screen builds them)
  return (id >= 1 && id < 300) || (id >= 1000 && id < 1024) || (id >= 300 && id < int(ufc3_pride::End())) ||
         (id >= 1300 && id < 1380);
}
inline std::vector<FighterPick> EligibleFighters(int promo, int cls) {
  std::vector<FighterPick> out;
  if (!ValidBelt(promo, cls)) return out;
  uint8_t* base = g_base.load();
  if (!base) return out;
  uint32_t db = L32(base, kDbPtr);
  uint32_t table = db >= 0x10000 ? L32(base, db) : 0;
  uint32_t n = table >= 0x10000 ? L32(base, table) : 0;
  if (n == 0 || n > 4000) return out;
  std::lock_guard<std::mutex> lk(g_mu);
  // The champion is always listed (even a record set by hand outside the lists); his also_ids only when the class
  // filter lists them (the seed's also_ids include the hidden 1100+ title-mode versions and GSP's MW 1001).
  int champ = EnsureLoadedLocked(base) ? g_table.belt[promo][cls].champion_id : 0;
  std::vector<bool> seen(2000, false);
  auto add = [&](int id) {
    if (id <= 0 || id >= 2000 || seen[id]) return;
    seen[id] = true;
    FighterPick p;
    p.id = id;
    auto it = g_names.find(id);
    if (it != g_names.end()) p.name = it->second;
    p.alt = id >= 1000 && id < 1024;
    p.pride_record = (id >= 300 && id < 500) || (id >= 1015 && id < 1024);
    p.dlc = id >= 1300 && id < 1380;
    out.push_back(std::move(p));
  };
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t r = table + 16 + i * kRecSize;
    int id = int(int16_t(L16(base, r)));
    if (!PickRange(id)) continue;
    if (!(L16(base, r + 2) & 0x8000)) continue;          // plpm +2 bit 15 = record in use (info +4, sub_82ED1790)
    if (PickClass(L32(base, r + 0x58), promo) != cls) continue;
    auto it = g_names.find(id);
    // "Dummy F Dummy L" / empty names = placeholders. A DLC record the game never built info for is not installed
    // (the roster builder skips it: titles12-eligible2, 1315-1379), so it is left out too.
    if (it == g_names.end() ? (id >= 1300 && id < 1380) : (it->second.empty() || it->second.rfind("Dummy", 0) == 0))
      continue;
    add(id);
  }
  if (champ > 0 && champ < 2000 && !seen[champ]) add(champ);
  auto lower = [](std::string s) {
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
  };
  std::sort(out.begin(), out.end(), [&](const FighterPick& a, const FighterPick& b) {
    std::string x = lower(a.name), y = lower(b.name);
    if (x.empty() != y.empty()) return y.empty();       // unnamed (not built yet) last
    return x != y ? x < y : a.id < b.id;
  });
  return out;
}

// Title-fight setting: 0 off, 1 champion, 2 always (the ufc3_title_fight cvar).
inline int GetTitleFightSetting() { return TitleFightSetting(); }
inline bool SetTitleFightSetting(int v) {
  static constexpr const char* kNames[3] = {"off", "champion", "always"};
  if (v < 0 || v > 2) return false;
  return rex::cvar::SetFlagByName("ufc3_title_fight", kNames[v]);
}

// Test only: ufc3_titles_selftest_ops, run once after the table is first loaded (the API without any screen).
inline int PromoOf(const std::string& k) {
  for (int pr = 0; pr < kPromos; ++pr)
    if (k == kPromoKey[pr]) return pr;
  return k == "sf" ? kSf : -1;
}
inline int ClassOf(const std::string& k) {
  for (int c = 0; c < kClasses; ++c)
    if (k == kClassKey[c]) return c;
  return -1;
}
// The eligible lists need names, so the ops wait until every record EligibleFighters can list has been built once
// (the roster builder does that at boot), or 4000 fighter-info builds after loading, whichever comes first.
inline bool NamesReady(uint8_t* base, int& have, int& want, std::string* missing = nullptr) {
  have = want = 0;
  uint32_t db = L32(base, kDbPtr);
  uint32_t table = db >= 0x10000 ? L32(base, db) : 0;
  uint32_t n = table >= 0x10000 ? L32(base, table) : 0;
  if (n == 0 || n > 4000) return false;
  std::lock_guard<std::mutex> lk(g_mu);
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t r = table + 16 + i * kRecSize;
    int id = int(int16_t(L16(base, r)));
    if (!PickRange(id) || !(L16(base, r + 2) & 0x8000) || (id >= 1300 && id < 1380)) continue;  // DLC: only if installed
    ++want;
    if (g_names.count(id)) ++have;
    else if (missing && missing->size() < 300) *missing += fmt::format(" {}", id);
  }
  return have == want;
}
inline void RunSelftestOps(uint8_t* base, bool force = false) {
  static std::atomic<bool> done{false};
  static std::atomic<int> waited{0};
  const std::string& ops = REXCVAR_GET(ufc3_titles_selftest_ops);
  if (ops.empty() || done.load()) return;
  int have = 0, want = 0;
  bool ready = NamesReady(base, have, want);
  if (!ready && !force && waited.fetch_add(1) < 4000) return;
  if (done.exchange(true)) return;
  std::string missing;
  if (!ready) NamesReady(base, have, want, &missing);
  REXLOG_INFO("[titles] selftest: names {} of {} listable records{}{}", have, want, missing.empty() ? "" : "; no name yet:",
              missing);
  std::stringstream all(ops);
  std::string op;
  while (std::getline(all, op, ';')) {
    std::stringstream in(op);
    std::string verb, pk, ck;
    int id = 0;
    in >> verb >> pk >> ck >> id;
    if (verb.empty()) continue;
    int pr = PromoOf(pk), c = ClassOf(ck);
    if (verb == "eligible") {
      std::vector<FighterPick> list = EligibleFighters(pr, c);
      BeltView v = GetBelt(pr, c);
      bool champ_in = !v.champion_id;
      std::string line;
      for (const FighterPick& p : list) {
        if (p.id == v.champion_id) champ_in = true;
        line += fmt::format("{}{} '{}'{}{}{}", line.empty() ? "" : ", ", p.id, p.name, p.alt ? " alt" : "",
                            p.pride_record ? " pride" : "", p.dlc ? " dlc" : "");
      }
      REXLOG_INFO("[titles] selftest eligible {} {}: {} fighters, champion {} {}: {}", pk, ck, list.size(),
                  v.champion_id, champ_in ? "listed" : "MISSING", line);
      continue;
    }
    bool ok = false;
    if (verb == "set") ok = SetChampion(pr, c, id);
    else if (verb == "vacate") ok = Vacate(pr, c);
    REXLOG_INFO("[titles] selftest op '{}': {} (revision {})", op, ok ? "ok" : "FAILED", Revision());
  }
  for (int pr = 0; pr < kPromos; ++pr)
    for (const BeltRow& r : ListBelts(pr))
      REXLOG_INFO("[titles] selftest row {} {} '{}': champion {} '{}' defenses {} since '{}'", r.promo_key,
                  r.class_key, r.class_name, r.champion_id, r.champion_name, r.defenses, r.since);
  BeltView v = GetBelt(kUfc, ClassOf("ww"));
  REXLOG_INFO("[titles] selftest GetBelt ufc ww: valid {} champion {} history {} ({} on file)", v.valid,
              v.champion_id, v.history.size(), FilePath().string());
}

// ---- setup screen: "<CLASS> CHAMPIONSHIP" in the venue screen's header ----
// The exhibition venue/referee screen is the first setup screen after both fighters are picked. Its red header bar is
// the shared screen-header object (sub_82940588(header, scene hash)): it maps the scene to a text hash, the venue
// screen's being E736ED75 "SELECT VENUE & REFEREE ", looks the text up with sub_82B29CB0(text manager, hash, 0)
// (call returning to 0x8294114C), copies it into its own 128-char buffer (+140, hash kept at +136) and sets its
// widget, only when the hash changes. (The venue screen's own text slot 5, set by its enter sub_8299C678 with the same
// hash, is not what the header shows: titles13 first try, no change.)
// When WillBeTitleFight says the bout gets title rules, that one lookup answers our UTF-16BE line instead, so the
// header shows it in the game's header font. Any other lookup, or no title fight / cvars off = the stock text.
constexpr uint32_t kVenueHeaderHash = 0xE736ED75;
constexpr uint32_t kHeaderLookupLr = 0x8294114C;
constexpr uint32_t kHeaderChars = 96;   // the header copies at most 128
inline uint32_t g_header_buf = 0;

// The header fits about 34 characters at its stock glyph width and squeezes longer text to fit (titles13-setup-title2:
// "SELECT VENUE & REFEREE - HEAVYWEIGHT CHAMPIONSHIP" came out condensed), so the line replaces the screen title (the
// ARENA / REFEREE labels still name the columns) and stays at most 31: "LIGHT HEAVYWEIGHT CHAMPIONSHIP",
// "PRIDE MIDDLEWEIGHT CHAMPIONSHIP". Same wording as the VS card of a title bout.
// A belt named with X always shows its promotion; the four STRIKEFORCE lines too long for that say TITLE instead.
inline std::string SetupLine(int promo, int cls, bool named = false) {
  std::string line = std::string(kClassName[cls]) + " CHAMPIONSHIP";
  if (named) {
    std::string whole = std::string(kPromoName[promo]) + " " + line;
    return whole.size() <= 34 ? whole : std::string(kPromoName[promo]) + " " + kClassName[cls] + " TITLE";
  }
  if (promo == kUfc) return line;
  std::string full = std::string(kPromoName[promo]) + " " + line;   // PRIDE / WEC always fit; STRIKEFORCE when it fits
  return full.size() <= 34 ? full : line;
}

// The promotion whose belt a title fight is for (see the header comment): PRIDE rules -> PRIDE, else the venue's
// (kVenueBelts), else UFC. The venue is the one venues.h made active at its confirm (exhibition / career pick).
inline int ActiveVenueId() {
  const int a = ufc3_venues::g_active;
  const auto& vs = ufc3_venues::Venues();
  return a >= 0 && a < int(vs.size()) ? vs[a].id : 0;
}
inline int VenuePromo(bool pride_rules) {
  if (pride_rules) return kPride;
  const int id = ActiveVenueId();
  for (const VenueBelt& v : kVenueBelts)
    if (v.venue == id) return v.promo;
  return kUfc;
}

// The exhibition bout in the match settings and the belt it is for, shared by the venue header and the match start.
// The belt named with X, else the venue's. venue_known = false on the venue screen itself (venues.h's g_active is still
// the last fight's): a UFC-rules bout then takes the first of UFC / WEC / STRIKEFORCE whose title fight it would be.
struct TitleBout {
  bool title = false, warn = false, named = false;
  int promo = kUfc, cls = 0, red = 0, blue = 0, champ = 0;
  std::string why;
};
inline TitleBout ResolveBout(uint8_t* base, bool venue_known) {
  const uint8_t* r = base + kSettings + kRules;
  const bool pride = r[2] == 1;
  const int pick = ExplicitPromo();
  TitleBout t;
  t.named = pick >= 0;
  t.promo = t.named ? pick : venue_known ? VenuePromo(pride) : pride ? kPride : kUfc;
  t.cls = BoutClass(r[3]);
  t.red = CornerId(base, 0);
  t.blue = CornerId(base, 1);
  t.title = WillBeTitleFight(t.red, t.blue, t.cls, t.promo, base, &t.why, &t.warn, &t.champ);
  if (!t.title && !t.named && !venue_known && !pride)
    for (int pr : {kWec, kSf}) {
      int champ = 0;
      if (WillBeTitleFight(t.red, t.blue, t.cls, pr, base, nullptr, nullptr, &champ)) {
        t.title = true;
        t.promo = pr;
        t.champ = champ;
        break;
      }
    }
  return t;
}

// After the header's lookup of the venue screen text: r3 = our line's buffer when the bout will be a title fight.
// Other screens' text overrides through the same hook (titles_screen.h: the Titles screen's labels). Called after
// the stock lookup with the key hash; it may replace r3 (the UTF-16BE string).
inline void (*g_text_override)(PPCContext& ctx, uint8_t* base, uint32_t hash) = nullptr;
// Match start, before the stock code (game_menus.h: per-fight CUSTOM MATCH RULES end on a rematch).
inline void (*g_on_match_start)(uint8_t* base) = nullptr;

inline void OnVenueHeader(PPCContext& ctx, uint8_t* base) {
  if (!REXCVAR_GET(ufc3_titles)) return;
  const int mode = GameMode(base);
  if (mode != kModeExhibition) {
    if (Trace()) REXLOG_INFO("[titles] venue header: mode {}: stock (not exhibition)", mode);
    return;
  }
  const TitleBout bout = ResolveBout(base, false);
  const int promo = bout.promo, cls = bout.cls, red = bout.red, blue = bout.blue;
  if (!bout.title && !g_belt_prompt) {
    if (Trace() || bout.named)
      REXLOG_INFO("[titles] venue header: mode {} {} class {} {} vs {}: stock ({})", mode, kPromoKey[promo], cls, red,
                  blue, bout.why);
    return;
  }
  if (!g_header_buf) g_header_buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(kHeaderChars * 2);
  if (!g_header_buf) return;
  std::string line = g_belt_prompt ? std::string(kBeltPrompt) : SetupLine(promo, cls, bout.named);
  if (line.size() >= kHeaderChars) line.resize(kHeaderChars - 1);
  for (size_t i = 0; i <= line.size(); ++i) {
    base[g_header_buf + i * 2] = 0;
    base[g_header_buf + i * 2 + 1] = i < line.size() ? uint8_t(line[i]) : 0;
  }
  ctx.r3.u64 = g_header_buf;
  REXLOG_INFO("[titles] venue header: '{}' ({} vs {}, {} {})", line, red, blue, kPromoKey[promo], kClassKey[cls]);
}

}  // namespace ufc3_titles

// Called from bare_knuckle.h's match-flow hook (declared there; main.cpp is the one unit that includes both).
void ufc3_titles_OnMatchTick(uint8_t* base) { ufc3_titles::OnMatchTickImpl(base); }

// Step 1: fighter info built from plpm.
extern "C" REX_FUNC(sub_82EDBBD8) {
  int id = int(ctx.r4.s32);
  uint32_t out = ctx.r5.u32;
  __imp__sub_82EDBBD8(ctx, base);
  if (!REXCVAR_GET(ufc3_titles) || ctx.r3.u32 == 0 || out < 0x10000) return;
  ufc3_titles::g_base.store(base);
  if (id >= 1500 && id < 2000) id -= 1500;  // the function's own alias range
  if (ufc3_titles::SkippedMode(ufc3_titles::GameMode(base))) {
    ufc3_titles::RecordName(base, id, out);
    return;
  }
  if (id > 0 && id < 2000) ufc3_titles::g_class_word[id] = ufc3_titles::L32(base, out + 196);
  ufc3_titles::PatchInfo(base, id, out);
  if (ufc3_titles::g_loaded) ufc3_titles::RunSelftestOps(base);
}

// Step 2 + trace: match start.
extern "C" REX_FUNC(sub_82230488) {
  using namespace ufc3_titles;
  struct TaleSync {                   // on every return: the venue tale header follows the final title decision
    uint8_t* b;
    ~TaleSync() { ufc3_venues::SyncTaleTitle(b); }
  } tale_sync{base};
  g_explicit_belt = -1;               // any mode: the last fight's named belt
  RestoreRules(base);                 // a title fight before this one: no leak
  ufc3_ow::BillBout(base);            // open weight: the bout's class = the heavier pick's
  TourBillBout(base, "before");       // the same for an open-weight tournament bout
  if (g_on_match_start) g_on_match_start(base);
  g_fight = Fight{};
  __imp__sub_82230488(ctx, base);
  TourBillBout(base, "after");        // in case the stock setup copied the tournament's HW back in
  int mode = GameMode(base);
  if (REXCVAR_GET(ufc3_titles) && g_loaded) RunSelftestOps(base, true);  // at the latest here
  TraceRules(base, "match start", mode);
  if (Trace() && REXCVAR_GET(ufc3_titles))
    for (int pr = 0; pr < kPromos; ++pr)
      for (const BeltRow& r : ListBelts(pr))
        REXLOG_INFO("[titles] row {} {} '{}': champion {} '{}' defenses {} since '{}'", r.promo_key, r.class_key,
                    r.class_name, r.champion_id, r.champion_name, r.defenses, r.since);
  if (mode != kModeExhibition || !REXCVAR_GET(ufc3_titles)) return;   // titles off: the stock rules, interim and all
  if (g_override) {
    g_override_used = true;
    REXLOG_INFO("[titles] TITLE FIGHT {} for this fight (X on MATCH OPTIONS)", OverrideLabel(g_override.load()));
  }
  const TitleBout bout = ResolveBout(base, true);
  const int promo = bout.promo, cls = bout.cls;
  int red = bout.red, blue = bout.blue;
  if (bout.named || (promo != kUfc && promo != kPride))
    REXLOG_INFO("[titles] venue {}: {} belt{}", ActiveVenueId(), kPromoName[promo], bout.named ? " (named with X)" : "");
  if (!bout.title) {
    if (bout.warn) REXLOG_WARN("[titles] {}", bout.why);
    else REXLOG_INFO("[titles] {}", bout.why);
    if (!bout.warn) StripTitle(base);   // no champion table (warn): leave the stock block alone
    TraceRules(base, "no title", mode);
    return;
  }
  ApplyTitleRules(base, base[kSettings + kRules + 2] == 1);   // by the bout's rules: a named belt never changes them
  BeginTitleFight(promo, cls, red, blue);
  if (bout.named) g_explicit_belt = promo;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    const Belt& b = g_table.belt[promo][cls];
    g_belt_corner = b.Holds(red) ? 0 : b.Holds(blue) ? 1 : -1;
  }
  // The belt carrier walks with the red corner whatever the champion data says (titles9-title, titles-e1/e2), so a
  // blue-corner champion swaps corners with the challenger. The corner records hold everything per corner (fighter
  // code, attire, controller at +4, accessory mask, the fighter-info copy), so the human keeps his fighter.
  if (g_belt_corner == 1 && REXCVAR_GET(ufc3_title_champion_red)) {
    std::vector<uint8_t> tmp(base + kSettings, base + kSettings + kCorner);
    std::memmove(base + kSettings, base + kSettings + kCorner, kCorner);
    std::memcpy(base + kSettings + kCorner, tmp.data(), kCorner);
    std::swap(red, blue);
    g_belt_corner = 0;
    BeginTitleFight(promo, cls, red, blue);
    REXLOG_INFO("[titles] champion {} moved to the red corner (challenger {} blue)", red, blue);
  }
  REXLOG_INFO("[titles] {} {} TITLE FIGHT: {} vs {} (champion {})", kPromoKey[promo], kClassKey[cls], red, blue,
              bout.champ);
  TraceRules(base, "title rules applied", mode);
}

// Step 3c: text lookup (sub_82B29CB0(text manager, hash, 0) -> UTF-16BE string), ~950 callers: only the screen
// header's lookup of the venue screen title is looked at.
extern "C" REX_FUNC(sub_82B29CB0) {
  const uint32_t lr = static_cast<uint32_t>(ctx.lr), hash = ctx.r4.u32;
  __imp__sub_82B29CB0(ctx, base);
  if (lr == ufc3_titles::kHeaderLookupLr && hash == ufc3_titles::kVenueHeaderHash) ufc3_titles::OnVenueHeader(ctx, base);
  if (ufc3_titles::g_text_override) ufc3_titles::g_text_override(ctx, base, hash);
}

// Step 3d: tale of the tape header. Stock answer kept unless ufc3_titles is on in exhibition, where a 5-round bout is
// not a title fight by itself: only the title bit counts.
extern "C" REX_FUNC(sub_82B52258) {
  using namespace ufc3_titles;
  ufc3_sliders::SkipCount(0x82B52258);
  __imp__sub_82B52258(ctx, base);
  if (!REXCVAR_GET(ufc3_titles) || GameMode(base) != kModeExhibition) return;
  const uint32_t stock = ctx.r3.u32, title = (L16(base, kSettings + kRules + 12) & 0x400) ? 1 : 0;
  if (stock == title) return;
  ctx.r3.u64 = title;
  static std::atomic<int> lines{0};
  if (lines.fetch_add(1) < 20)
    REXLOG_INFO("[titles] tale header: {}-round bout, no title bit -> BOUT, not CHAMPIONSHIP",
                base[kSettings + kRules + 4]);
}

// Step 4: belt chooser trace.
extern "C" REX_FUNC(sub_82C48198) {
  if (ufc3_titles::Trace()) {
    static std::atomic<int> lines{0};
    if (lines.fetch_add(1) < 200)
      REXLOG_INFO("[titles] belt chooser obj {:08X} flags {:08X} (0x200 {}) a {:08X} b {:08X} from {:08X} mode {}",
                  ctx.r3.u32, ctx.r4.u32, (ctx.r4.u32 & 0x200) ? "SET" : "clear", ctx.r5.u32, ctx.r6.u32,
                  uint32_t(ctx.lr), ufc3_titles::GameMode(base));
  }
  __imp__sub_82C48198(ctx, base);
}

#include "championship.h"

namespace ufc3_tscreen { inline std::string NameOf(const PPCContext&,uint8_t*,int); }
namespace ufc3_titles {
inline void CycleBelt(int cls,int dir) {
 const int promo=ufc3_championship::Step(ExplicitPromo(),cls,dir);
 g_override=promo<0?0:kOverrideBelt+promo;
 g_override_used=false;
}
inline std::string ShortBelt(int p,int cls,const PPCContext& ctx,uint8_t* base) {
 if(!ValidBelt(p,cls))return "NON-TITLE";
 auto view=GetBelt(p,cls);
 std::string holder;
 if(view.valid){
   if(!view.champion_id)holder="VACANT";
   else{
     holder=ufc3_tscreen::NameOf(ctx,base,view.champion_id);
     const auto pos=holder.find_last_of(' ');
     if(pos!=std::string::npos)holder.erase(0,pos+1);
     for(char& x:holder)if(x>='a'&&x<='z')x-='a'-'A';
   }
 }
 std::string label=kPromoName[p];
 if(!holder.empty())label+=" - "+holder;
 if(label.size()>28)label=label.substr(0,25)+"...";
 return label;
}
inline std::string BeltLabel(int cls,const PPCContext& ctx,uint8_t* base){
 if(g_override.load()==1)return "VENUE TITLE";
 return ShortBelt(ExplicitPromo(),cls,ctx,base);
}
}
