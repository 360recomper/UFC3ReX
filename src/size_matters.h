// ufc3 - size matters in open weight: a bigger man hits harder and is harder to take down than a smaller one.
//
// Only when the two fighters come from different weight classes; a normal same-class fight keeps the stock numbers.
// The class is the one of the bout's rules (PRIDE lightweight holds 135 to 155 lbs: no effect there under PRIDE rules).
// Only exhibition, tournament / Grand Prix and event bouts; career, title mode and the other modes stay stock.
// Per weight class between the two men, times ufc3_size_effect:
//   strike damage    bigger man +2.5 %, smaller man -2.5 %    gameplay_sliders.h zone damage hook
//   takedown attack  bigger man +1.25 %, smaller man -1.25 %  gameplay_sliders.h takedown contest hook (attack total only)
// So the smaller man loses what the bigger one gains, whichever corner they are in and whoever plays them.
// (The stock damage has a mild weight factor of its own on top: 155 lbs x0.925, 185 x1.0, 245 and up x1.15.)
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdlib>

REXCVAR_DEFINE_BOOL(ufc3_size_matters, true, "ufc3",
                    "Open weight: size matters, the bigger man hits harder (on/off; the strength is ufc3_size_effect)");
REXCVAR_DEFINE_DOUBLE(ufc3_size_effect, 1.0, "ufc3",
                      "Open weight: how much a weight class gap changes strike damage and takedowns, 0 = off, 1 = normal (0-2)");

namespace ufc3_size {

// Weight class ids, -1 = not on that page. UFC: 0 heavyweight .. 6 bantamweight. PRIDE: 0 heavyweight, 2 middleweight, 3 welterweight, 4 lightweight.
struct Body { int ufc = -1, pride = -1; };

inline Body Of(uint8_t* b, int id) {
  using namespace ufc3_titles;
  Body r;
  if (id >= 1500 && id < 2000) id -= 1500;
  if (id <= 0) return r;
  uint32_t word = id < 2000 ? g_class_word[id].load() : 0;
  if (!word) {
    const uint32_t db = L32(b, ufc3_titles::kDbPtr), table = db >= 0x10000 ? L32(b, db) : 0;
    const uint32_t n = table >= 0x10000 ? L32(b, table) : 0;
    if (n && n <= 4000)
      for (uint32_t i = 0; i < n && !word; ++i)
        if (const uint32_t rec = table + 16 + i * kRecSize; int(int16_t(L16(b, rec))) == id) word = L32(b, rec + 0x58);
  }
  if (!word) return r;
  if (const int c = (word >> 20) & 0x1F; c < 7) r.ufc = c;
  if (const int c = (word >> 15) & 0x1F; c == 0 || (c >= 2 && c <= 4)) r.pride = c;
  return r;
}

// How many weight classes x is above y (negative = below, 0 = same class or unknown), on the page of the bout's rules,
// else (a man who is not on that page) the other page. PRIDE classes sit on the UFC ladder: 205, 183 and 161 lbs = 1, 2 and 4 below heavyweight.
inline int ClassesAbove(const Body& x, const Body& y, bool pride) {
  constexpr int kPrideRung[] = {0, 0, 1, 2, 4};
  if ((x.ufc < 0 && x.pride < 0) || (y.ufc < 0 && y.pride < 0)) return 0;
  const bool p = x.pride >= 0 && y.pride >= 0, u = x.ufc >= 0 && y.ufc >= 0;
  if (u && !(p && pride)) return y.ufc - x.ufc;
  const auto rung = [&](const Body& a) { return a.pride >= 0 && (p || a.ufc < 0) ? kPrideRung[a.pride] : a.ufc; };
  return rung(y) - rung(x);
}

inline bool Mode(uint8_t* b) {
  const int m = ufc3_titles::GameMode(b);
  return m == ufc3_titles::kModeExhibition || m == 8 || m == 11;   // tournament, event
}

inline int FighterOn(uint8_t* b, int side) {
  if (!ufc3_quick::Readable(b, 0x83574A08, 4)) return -1;
  const uint32_t m = ufc3_sliders::L32(b, 0x83574A08);
  if (!m || !ufc3_quick::Readable(b, m + 380, 8)) return -1;
  for (int i = 0; i < 2; ++i) {
    const uint32_t ch = ufc3_sliders::L32(b, m + 380 + 4 * i);
    if (ch && ufc3_sliders::SideOf(b, ch) == side && ufc3_quick::Readable(b, ch + 1644, 4))
      return int(ufc3_sliders::L32(b, ch + 1644) / 100);
  }
  return -1;
}

constexpr double kStep[] = {0.025, 0.0125};   // per weight class, ufc3_sliders::SizeOf: strike damage, takedown attack

// Factor for what the fighter on side `actor` does to the other one.
inline double K(uint8_t* b, int actor, int what) {
  const double e = std::clamp(REXCVAR_GET(ufc3_size_effect), 0.0, 2.0);
  if (!REXCVAR_GET(ufc3_size_matters) || e <= 0 || actor < 0 || actor > 1 || !Mode(b)) return 1.0;
  const int a = FighterOn(b, actor), d = FighterOn(b, 1 - actor);
  if (a <= 0 || d <= 0 || a == d) return 1.0;
  static std::atomic<uint64_t> key{0};
  static std::atomic<int> above{0};               // weight classes red is above blue
  const int red = actor == 0 ? a : d, blue = actor == 0 ? d : a;
  const bool pride = b[ufc3_titles::kSettings + ufc3_titles::kRules + 2] == 1;
  const auto cls = [](int id) {   // an edited created fighter can change class between fights
    if (id >= 1500 && id < 2000) id -= 1500;
    return id < 2000 ? uint64_t(ufc3_titles::g_class_word[id].load() >> 15 & 0x3FF) : 0;
  };
  const uint64_t k = uint64_t(red & 0x3FFF) << 14 | uint64_t(blue & 0x3FFF) | uint64_t(pride) << 28 | cls(red) << 30 | cls(blue) << 40;
  if (key.load() != k) {
    const int n = ClassesAbove(Of(b, red), Of(b, blue), pride);
    above = n;
    key = k;
    if (n) REXLOG_INFO("[size] red {} is {} weight classes {} blue {}, {} rules, effect {}: strikes red x{:.3f} blue x{:.3f}, takedowns red x{:.4f} blue x{:.4f}",
                       red, std::abs(n), n > 0 ? "above" : "below", blue, pride ? "PRIDE" : "UFC", e,
                       1 + kStep[0] * e * n, 1 - kStep[0] * e * n, 1 + kStep[1] * e * n, 1 - kStep[1] * e * n);
  }
  return 1.0 + kStep[what] * e * (actor == 0 ? above.load() : -above.load());
}

inline const bool installed = (ufc3_sliders::g_size_k = &K, true);

}  // namespace ufc3_size
