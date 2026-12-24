#pragma once
// Optional bridge only for played Event title bouts: the result goes to the same titles.json history as an Exhibition
// title fight (defense, new champion, vacant belt, two challengers; draw / NC = no change). Native title selection and
// simulation stay in the game. Never seat a champion before the bout, change the card or move pads.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

REXCVAR_DEFINE_BOOL(ufc3_event_defenses, true, "ufc3",
                    "Record played Event title fights in this profile's titles.json, as Exhibition does "
                    "(needs ufc3_titles and ufc3_event_options); off = native Event result only");
namespace ufc3_event_defense {
// ---- the booked belt, shared by the walkout and the result ----
struct Booking {
  int promo = 0, cls = 0, red = 0, blue = 0;
};
// A belt picked for this bout on the card wins (card_belts.h). Otherwise the promotion comes from the card's
// presentation byte (1 = PRIDE, also the Brazil venues 75-80), then its venue
// (69 WEC, 60 STRIKEFORCE), else UFC. The fight rules never matter: PRIDE rules in the octagon are for the UFC belt.
// The venue is the live card's own pick: without one this is a stock card, and venues.h's g_active may still be the
// last Exhibition's.
inline Booking Resolve(uint8_t* b) {
  using namespace ufc3_titles;
  Booking k;
  k.promo = kUfc;
  if (ufc3_event::bout.live && ufc3_event::bout.belt >= 0) {
    k.promo = ufc3_event::bout.belt;
  } else if (b[ufc3_event::kBlock + 2] == 1) {
    k.promo = kPride;
  } else if (ufc3_event::bout.live) {
    for (const VenueBelt& vb : kVenueBelts)
      if (vb.venue == ufc3_event::bout.pick.arena) k.promo = vb.promo;
  }
  k.cls = b[ufc3_event::kBlock + 3];
  k.red = CornerId(b, 0);
  k.blue = CornerId(b, 1);
  return k;
}
// Why a booked title keeps only its native result; nullptr = its result counts for the belt.
inline const char* NativeOnly(uint8_t* b, const Booking& k) {
  using namespace ufc3_titles;
  if (!(L16(b, ufc3_event::kBlock + 12) & 0x400)) return "no title bit";
  if (!ValidBelt(k.promo, k.cls)) return "no such belt";
  if (k.red <= 0 || k.blue <= 0 || k.red == k.blue || k.red >= 2000 || k.blue >= 2000) return "unsupported corners";
  if (L32(b, kSettings + kInterim)) return "interim title";
  // Division eligibility follows the page used for booking. The belt owns the result only.
  const int page = b[ufc3_event::kBlock + 2] == 1 ? kPride : kUfc;
  if (RecordClass(b, k.red, page) != k.cls || RecordClass(b, k.blue, page) != k.cls) return "division mismatch";
  return nullptr;
}

// Presentation only. The red walk's native e110 / e2140 scripts use selector
// 5 for the escort take. sub_822BF268 uses the scene's explicit +132 override
// before the title bit. Index zero selects 300/310/320 (no OBJ(1020)) instead
// of 301/311/321 (carrier). No changes to the match, title log or other scenes.
inline auto previousWalk = ufc3_skip_trace::g_cutscene_list_hook;
inline void EventWalk(uint8_t* b, uint32_t obj) {
  if (previousWalk) previousWalk(b, obj);
  using namespace ufc3_titles;
  if (!obj || !REXCVAR_GET(ufc3_titles) || GameMode(b) != 11) return;
  const auto block = ufc3_event::kBlock;
  if (L16(b, block) != 2 || !(L16(b, block + 12) & 0x400)) return;
  const auto n = L32(b, obj + 12), rows = L32(b, obj + 24);
  if (!n || n > 64 || rows > 0xffffffffu - n * 136 ||
      !ufc3_quick::Readable(b, rows, n * 136)) return;
  bool checked = false;
  for (uint32_t i = 0; i < n; ++i) {
    const auto row = rows + 136 * i, scene = L32(b, row);
    if ((scene != 110 && scene != 2140) || int32_t(L32(b, row + 132)) >= 0) continue;
    if (!checked) {
      const auto k = Resolve(b);
      if (k.red <= 0 || k.blue <= 0 || k.red == k.blue) return;
      // GetBelt calls EnsureLoadedLocked(nullptr): it never seeds from the roster here.
      const auto belt = GetBelt(k.promo, k.cls);
      if (!belt.valid || k.red == belt.champion_id ||
          std::find(belt.also_ids.begin(), belt.also_ids.end(), k.red) != belt.also_ids.end()) return;
      checked = true;
      REXLOG_INFO("[event-title] no carrier for non-champion red {} vs {} ({} holder {}, scene {})", k.red, k.blue,
                  kPromoKey[k.promo], belt.champion_id, scene);
    }
    S32(b, row + 132, 0);
  }
}
inline const bool walkInstalled = (ufc3_skip_trace::g_cutscene_list_hook = &EventWalk, true);

// ---- result ----
struct Pending {
  Booking bout;
  bool armed = false;    // waiting for this bout's round clock
  float elapsed = -1;    // last clock sample, -1 = none yet
  int rises = 0;
};
inline Pending pending;
inline bool owns = false;
inline void Clear() {
  if (owns) {
    ufc3_titles::g_fight = {};
    ufc3_titles::g_belt_corner = -1;
  }
  owns = false;
  pending = {};
}
// Every Event bout (title or not) and every release of the card comes through here, so the last bout's observer is
// always dropped first.
inline void Begin(uint8_t* b, bool title) {
  using namespace ufc3_titles;
  Clear();
  if (!title || !REXCVAR_GET(ufc3_event_defenses) || !REXCVAR_GET(ufc3_titles)) return;
  const auto k = Resolve(b);
  if (const char* why = NativeOnly(b, k)) {
    REXLOG_INFO("[event-title] {} class {} {} vs {}: {}, native result only", kPromoKey[k.promo], k.cls, k.red, k.blue,
                why);
    return;
  }
  int holder = 0, corner = -1;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!EnsureLoadedLocked(b)) {
      REXLOG_WARN("[event-title] no champion table (titles.json not loaded or seeded), native result only");
      return;
    }
    const Belt& belt = g_table.belt[k.promo][k.cls];
    holder = belt.champion_id;
    corner = belt.Holds(k.red) ? 0 : belt.Holds(k.blue) ? 1 : -1;
  }
  // As in Exhibition a vacant belt or two challengers is still a title fight: RecordResult crowns the winner.
  g_belt_corner = corner;
  owns = true;
  pending.bout = k;
  pending.armed = true;
  REXLOG_INFO("[event-title] {} {} title: {} vs {} (holder {}, {})", kPromoKey[k.promo], kClassKey[k.cls], k.red,
              k.blue, holder, corner == 0 ? "red" : corner == 1 ? "blue" : holder ? "not in the bout" : "vacant");
}
// A card announces both corners before offering SKIP FIGHT. Only arm the
// existing result observer once this exact bout has a running round clock.
inline void Tick(uint8_t* b) {
  using namespace ufc3_titles;
  if (!owns) return;
  if (!REXCVAR_GET(ufc3_event_defenses) || !REXCVAR_GET(ufc3_titles)) {
    Clear();
    return;
  }
  const auto& k = pending.bout;
  if (!pending.armed) {
    // Observing: other corners in the settings mean this bout is gone, its result can't count any more.
    if (g_fight.active && !g_fight.committed && (CornerId(b, 0) != k.red || CornerId(b, 1) != k.blue)) {
      REXLOG_INFO("[event-title] corners changed before a result, observer dropped");
      Clear();
    }
    return;
  }
  if (!ufc3_bk::InMatch()) return;
  const auto m = L32(b, kMatchPtr);
  if (m < 0x10000 || !ufc3_quick::Readable(b, m, 15840) || L32(b, m + kPhase) != 0xffffffffu ||
      L32(b, m + kEndType) != 0)
    return;
  const auto bits = L32(b, m + 15832);
  float elapsed;
  std::memcpy(&elapsed, &bits, 4);
  if (!std::isfinite(elapsed) || elapsed < 0) return;
  // The first sample is only the baseline: it may be the last bout's stopped clock.
  if (pending.elapsed >= 0) {
    if (elapsed > pending.elapsed)
      ++pending.rises;
    else if (elapsed < pending.elapsed)
      pending.rises = 0;
  }
  pending.elapsed = elapsed;
  if (pending.rises < 2) return;
  const auto now = Resolve(b);
  if (now.promo != k.promo || now.cls != k.cls || now.red != k.red || now.blue != k.blue) {
    REXLOG_INFO("[event-title] live bout is not the booked one, native result only");
    Clear();
    return;
  }
  pending.armed = false;
  BeginTitleFight(k.promo, k.cls, k.red, k.blue);
  REXLOG_INFO("[event-title] live round, result observer active");
}
inline const bool install = (ufc3_event::on_defense = &Begin, ufc3_event::on_tick = &Tick, true);
}  // namespace ufc3_event_defense
