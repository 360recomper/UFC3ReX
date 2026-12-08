#pragma once

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "gameplay_sliders.h"

REXCVAR_DEFINE_INT32(ufc3_judging, 1, "ufc3",
                     "Judging, read at every fight start: 1 fair (default since 12-05), 0 stock");
REXCVAR_DEFINE_BOOL(ufc3_judging_log, false, "ufc3", "Log stock and fair judging for the next fight");

REX_EXTERN(__imp__sub_82B6EA28);
REX_EXTERN(__imp__sub_82B6EBA0);
REX_EXTERN(__imp__sub_82B6EDB8);
REX_EXTERN(__imp__sub_82B85B10);

namespace ufc3_judging {

constexpr uint32_t kJudgeObject = 0x8344AC80;
constexpr uint32_t kJudgingTables = 0x835329A4;
constexpr uint32_t kGuestZero = 0x82139DDC, kGuestOne = 0x8217AB68;
constexpr uint32_t kResultDisabled = 0x83541EC1;
constexpr uint32_t kScheduledRounds = 0x83574904;
constexpr uint32_t kExtraRounds = 0x83574905;
constexpr uint32_t kRoundCloseReturn = 0x82B6FC14;
constexpr uint32_t kJudgeStride = 412;
constexpr uint32_t kProfileOffset = 408;
constexpr auto kLandingWindow = std::chrono::seconds(1);
// Event 1 = a knockdown the fight goes on from (proven 12-02, jfair-ufc-ev1 shot 001); event 2 only fires at the finish.
constexpr unsigned kKnockdown = 1, kDamage = 3, kStrikeAttempt = 4;
constexpr unsigned kJudges = 4, kRounds = 10;
// Indexed by event ID (1 knockdown x1.5, 3 damage x2, 4 strike attempt x0.5; 12 is unmapped, stays stock). The native event routine converts the resulting points to integers.
constexpr std::array<double, 14> kScale = {
    1, 1.5, 1, 2, 0.5, 1, 1, 1, 1, 1, 1, 1, 1, 1,
};

using Clock = std::chrono::steady_clock;
using Pair = std::array<int32_t, 2>;               // red, blue
using Slots = std::array<std::array<int32_t, 4>, 2>;
using EventPoints = std::array<int32_t, kJudges>;

struct Attempt {
  Clock::time_point when{};
  double scale = 0;
  EventPoints stock{};
  bool pending = false;
};

struct Round {
  std::array<Slots, kJudges> stock_slots{}, fair_slots{};
  std::array<Pair, kJudges> stock_cards{}, fair_cards{};
  std::array<bool, kJudges> scored{};
  std::array<bool, 2> knockdown{};
};

struct Fight {
  uint64_t id = 0;
  uint32_t object = 0, judge_count = 0, mode = 0;
  bool fair = false, log = false, ending = false;
  std::array<Attempt, 2> attempts{};
  std::array<Round, kRounds> rounds{};
  unsigned pending_round = 0;
};

inline Fight g_fight;
inline uint64_t g_next_id = 0;
inline std::atomic<bool> g_active{false};
// PRIDE yellow cards (rules.h) run only in a PRIDE-judged fight under FAIR judging (owner 12-05: JUDGING STOCK = the
// untouched stock game). Snapshot at fight start, so a menu change mid-fight can't half-apply.
inline std::atomic<bool> g_cards{false};
// rules.h: the cards' penalties, applied to the final totals right before a decision (result routine, no stoppage).
inline void (*g_decision_hook)(PPCContext& ctx, uint8_t* base) = nullptr;
// The result routine can call the round scorer and the round-end stat event.
inline std::recursive_mutex g_mutex;

class StatEventLock {
 public:
  StatEventLock() : lock_(g_mutex, std::defer_lock) {
    if (g_active.load(std::memory_order_acquire)) lock_.lock();
  }
  bool Locked() const { return lock_.owns_lock(); }

 private:
  std::unique_lock<std::recursive_mutex> lock_;
};

// A PRIDE yellow card's penalty written into the native slots (rules.h YcPenalty): the logged models take it too, so
// their check against the native slots stays exact.
inline void Penalty(unsigned round, unsigned corner, unsigned judge, int32_t points) {
  const StatEventLock lock;
  if (!lock.Locked() || !g_fight.object || round >= kRounds || corner >= 2 || judge >= kJudges) return;
  g_fight.rounds[round].stock_slots[judge][corner][0] -= points;
  g_fight.rounds[round].fair_slots[judge][corner][0] -= points;
  if (g_fight.log)
    REXLOG_INFO("[judge] F{} R{} J{} {} penalty -{} (yellow card)", g_fight.id, round + 1, judge + 1,
                corner == 0 ? "red" : "blue", points);
}

inline uint32_t Read32(const uint8_t* base, uint32_t address) {
  const auto* p = base + address;
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

inline int16_t Read16(const uint8_t* base, uint32_t address) {
  const auto* p = base + address;
  return std::bit_cast<int16_t>(static_cast<uint16_t>((uint16_t(p[0]) << 8) | p[1]));
}

inline int32_t ReadSigned(const uint8_t* base, uint32_t address) {
  return std::bit_cast<int32_t>(Read32(base, address));
}

inline float ReadFloat(const uint8_t* base, uint32_t address) {
  return std::bit_cast<float>(Read32(base, address));
}

inline void Write32(uint8_t* base, uint32_t address, uint32_t value) {
  for (unsigned i = 0; i < 4; ++i) base[address + i] = static_cast<uint8_t>(value >> (24 - 8 * i));
}

inline const char* Corner(unsigned corner) { return corner == 0 ? "red" : "blue"; }

inline int32_t Truncate(float value) {
  constexpr auto low = (std::numeric_limits<int32_t>::min)();
  constexpr auto high = (std::numeric_limits<int32_t>::max)();
  if (std::isnan(value) || double(value) < low) return low;
  if (double(value) >= high) return high;
  return static_cast<int32_t>(value);
}

inline int32_t Points(unsigned event, int minimum, float weighted_range, double scale, float zero, float one) {
  // Match the generated fmuls -> fmadds -> optional round-up -> fctiwz sequence.
  float value = static_cast<float>(std::fma(double(weighted_range), scale, double(minimum)));
  if (event == kDamage && float(double(value) - double(float(Truncate(value)))) > zero) {
    value = static_cast<float>(double(value) + double(one));
  }
  return Truncate(value);
}

inline void LogEvent(unsigned round, unsigned corner, unsigned event, const EventPoints& stock,
                     const EventPoints& fair, const char* action) {
  REXLOG_INFO("[judge] F{} event R{} {} id={} stock=[{},{},{},{}] fair=[{},{},{},{}] {}",
              g_fight.id, round + 1, Corner(corner), event, stock[0], stock[1], stock[2], stock[3],
              fair[0], fair[1], fair[2], fair[3], action);
}

inline void DropAttempt(unsigned corner, const char* reason) {
  auto& attempt = g_fight.attempts[corner];
  if (!attempt.pending) return;
  if (g_fight.log) {
    LogEvent(g_fight.pending_round, corner, kStrikeAttempt, attempt.stock, {}, reason);
  }
  attempt = {};
}

inline void FlushAttempts(const char* reason) {
  DropAttempt(0, reason);
  DropAttempt(1, reason);
}

inline void CloseTracking() {
  g_fight = {};
  g_cards.store(false, std::memory_order_release);
  g_active.store(false, std::memory_order_release);
}

inline void ScoreEvent(const uint8_t* base, uint32_t table, uint32_t rows, unsigned round,
                       unsigned corner, unsigned event, double stock_scale, double fair_scale,
                       EventPoints& stock_points, EventPoints& fair_points, bool stock, bool fair) {
  const unsigned mode = Read32(base, table + 72);
  const auto row = Read32(base, table + 36) + 24 * (2 * event + mode);
  const unsigned slot = Read32(base, row);
  if (slot >= 4) return;
  const int minimum = Read16(base, row + 4);
  const int range = Read16(base, row + 6) - minimum;
  const auto weights = Read32(base, table + 40);
  const float zero = ReadFloat(base, kGuestZero);
  const float one = ReadFloat(base, kGuestOne);
  auto& card = g_fight.rounds[round];
  for (unsigned j = 0; j < g_fight.judge_count; ++j) {
    const unsigned profile = Read32(base, rows + j * kJudgeStride + kProfileOffset);
    const float weight = ReadFloat(base, weights + 16 * (2 * profile + mode) + 4 * slot);
    const float weighted_range = static_cast<float>(double(range) * double(weight));
    if (stock) {
      stock_points[j] = Points(event, minimum, weighted_range, stock_scale, zero, one);
      card.stock_slots[j][corner][slot] += stock_points[j];
    }
    if (fair) {
      fair_points[j] = Points(event, minimum, weighted_range, fair_scale, zero, one);
      card.fair_slots[j][corner][slot] += fair_points[j];
    }
  }
}

// Keep this call and the original event call under one StatEventLock in rules.h.
inline bool OnStatEvent(PPCContext& ctx, uint8_t* base) {
  const auto object = ctx.r3.u32;
  const unsigned corner = ctx.r4.u32, event = ctx.r5.u32;
  if (object != g_fight.object || !object || corner >= 2 || event >= kScale.size()) return true;
  const auto table = Read32(base, kJudgingTables);
  const auto rows = Read32(base, object + 8);
  const unsigned round = Read32(base, object + 12);
  if (round >= kRounds || !table || !rows || Read32(base, object + 288) == 0) {
    if (g_fight.log) LogEvent(round, corner, event, {}, {}, "ignored");
    return true;
  }

  if (round != g_fight.pending_round) {
    FlushAttempts("dropped miss (round advanced)");
    g_fight.pending_round = round;
  }
  const auto now = Clock::now();
  for (unsigned c = 0; c < 2; ++c) {
    const auto& attempt = g_fight.attempts[c];
    if (attempt.pending && now - attempt.when > kLandingWindow) DropAttempt(c, "dropped miss (expired)");
  }

  const double scale = ctx.f1.f64;
  if (event == kKnockdown) g_fight.rounds[round].knockdown[corner] = true;
  auto& attempt = g_fight.attempts[corner];
  if (event == kDamage && scale > 0 && attempt.pending) {
    const double landed_scale = attempt.scale * kScale[kStrikeAttempt];
    if (g_fight.log) {
      EventPoints unused{}, landed{};
      ScoreEvent(base, table, rows, round, corner, kStrikeAttempt, attempt.scale, landed_scale,
                 unused, landed, false, true);
      LogEvent(round, corner, kStrikeAttempt, attempt.stock, landed, "paid landed");
    }
    if (g_fight.fair) {
      // The judge scorer has no side effects besides adding points. Use the damage call's live stack.
      PPCContext landed = ctx;
      landed.r5.u64 = kStrikeAttempt;
      landed.f1.f64 = landed_scale;
      __imp__sub_82B6EDB8(landed, base);
    }
    attempt = {};
  }

  EventPoints stock_points{}, fair_points{};
  if (g_fight.log) {
    ScoreEvent(base, table, rows, round, corner, event, scale, scale * kScale[event],
               stock_points, fair_points, true, event != kStrikeAttempt);
  }
  if (event == kStrikeAttempt) {
    DropAttempt(corner, "dropped miss (superseded)");
    attempt = {now, scale, stock_points, true};
    if (g_fight.log) LogEvent(round, corner, event, stock_points, {}, "pending");
    if (g_fight.fair) {
      ctx.r3.u64 = 0;  // The original always returns zero.
      return false;
    }
  } else {
    if (g_fight.log) LogEvent(round, corner, event, stock_points, fair_points, "scored");
    if (g_fight.fair && kScale[event] != 1) ctx.f1.f64 = scale * kScale[event];
  }
  return true;
}

inline Pair RoundCard(const uint8_t* base, uint32_t table, const Slots& slots) {
  const unsigned mode = Read32(base, table + 72);
  constexpr uint32_t band_offsets[] = {48, 60};
  for (unsigned group = 0; group < 2; ++group) {
    const unsigned slot = group * 2;
    const int64_t red = int64_t(slots[0][slot]) + slots[0][slot + 1];
    const int64_t blue = int64_t(slots[1][slot]) + slots[1][slot + 1];
    const auto margin = red > blue ? red - blue : blue - red;
    const auto bands = Read32(base, table + band_offsets[group]);
    const auto count = Read32(base, table + band_offsets[group] + 4);
    Pair card{10, 10};
    bool matched = false;
    for (unsigned i = 0; i < count; ++i) {
      const auto band = bands + 8 * (2 * i + mode);
      const int low = Read16(base, band), high = Read16(base, band + 2);
      if (margin < low || (high != -1 && margin > high)) continue;
      const auto winner = Read16(base, band + 4), loser = Read16(base, band + 6);
      card = red > blue ? Pair{winner, loser} : Pair{loser, winner};
      matched = true;  // The guest scans the full table, using the last matching band.
    }
    if (matched) return card;
  }
  return {10, 10};
}

inline Pair KnockdownCard(Pair card, const Round& round) {
  for (unsigned c = 0; c < 2; ++c) {
    const unsigned other = 1 - c;
    if (round.knockdown[c] && !round.knockdown[other] && card[c] == 10 && card[other] == 9) card[other] = 8;
  }
  return card;
}

inline int DecisionCode(unsigned red, unsigned blue) {
  // Rows and columns are red and blue vote counts from 0 to 3.
  constexpr int codes[4][4] = {{6, 8, 4, 3}, {7, 9, 5, 10}, {1, 2, 10, 10}, {0, 10, 10, 10}};
  return codes[red][blue];
}

inline const char* DecisionName(unsigned code) {
  constexpr const char* names[] = {"red-unanimous", "red-majority", "red-split", "blue-unanimous",
                                   "blue-majority", "blue-split", "draw-unanimous", "draw-majority",
                                   "draw-majority", "draw-split", "undecided"};
  return code <= 10 ? names[code] : "unknown";
}

inline std::string DecisionSet(unsigned mask) {
  std::string result;
  for (unsigned code = 0; code <= 10; ++code) {
    if ((mask & (1u << code)) == 0) continue;
    if (!result.empty()) result += '|';
    result += fmt::format("{}({})", DecisionName(code), code);
  }
  return result.empty() ? "unavailable" : result;
}

inline void LogResult(uint8_t* base, uint32_t match, int result_corner) {
  std::array<Slots, kJudges> stock{}, fair{};
  int last_closed = -1;
  for (unsigned r = 0; r < kRounds; ++r) {
    const auto& round = g_fight.rounds[r];
    if (round.scored[0]) last_closed = static_cast<int>(r);
    for (unsigned j = 0; j < g_fight.judge_count; ++j) {
      for (unsigned c = 0; c < 2; ++c) {
        for (unsigned s = 0; s < 4; ++s) {
          stock[j][c][s] += round.stock_slots[j][c][s];
          fair[j][c][s] += round.fair_slots[j][c][s];
        }
      }
    }
  }
  const unsigned total_rounds = base[kScheduledRounds] + base[kExtraRounds];
  const bool extra = base[kExtraRounds] && last_closed + 1 == static_cast<int>(total_rounds);
  unsigned stock_red = 0, stock_blue = 0, stock_ties = 0;
  unsigned fair_red = 0, fair_blue = 0, fair_ties = 0;
  for (unsigned j = 0; j < g_fight.judge_count; ++j) {
    Pair stock_total{}, fair_total{};
    if (g_fight.mode == 1) {
      for (unsigned c = 0; c < 2; ++c) {
        for (unsigned s = 0; s < 4; ++s) {
          stock_total[c] += stock[j][c][s];
          fair_total[c] += fair[j][c][s];
        }
      }
    } else {
      for (unsigned r = 0; r < kRounds; ++r) {
        const auto& round = g_fight.rounds[r];
        if (!round.scored[j] || (extra && r != static_cast<unsigned>(last_closed))) continue;
        for (unsigned c = 0; c < 2; ++c) {
          stock_total[c] += round.stock_cards[j][c];
          fair_total[c] += round.fair_cards[j][c];
        }
      }
    }
    for (unsigned c = 0; c < 2; ++c) {
      REXLOG_INFO("[judge] F{} total J{} {} stock-slots=[{},{},{},{}] fair-slots=[{},{},{},{}] "
                  "stock-score={} fair-score={}",
                  g_fight.id, j + 1, Corner(c), stock[j][c][0], stock[j][c][1], stock[j][c][2], stock[j][c][3],
                  fair[j][c][0], fair[j][c][1], fair[j][c][2], fair[j][c][3], stock_total[c], fair_total[c]);
    }
    if (j >= 3) continue;  // Judge 4 is neutral and informational.
    stock_red += stock_total[0] > stock_total[1];
    stock_blue += stock_total[0] < stock_total[1];
    stock_ties += stock_total[0] == stock_total[1];
    fair_red += fair_total[0] > fair_total[1];
    fair_blue += fair_total[0] < fair_total[1];
    fair_ties += fair_total[0] == fair_total[1];
  }
  const auto native_code = Read32(base, match + 14944);
  const auto winner = Read32(base, match + 14928);
  if (result_corner >= 0) {
    const char* stoppage = winner < 2 ? (winner == 0 ? "red-stoppage" : "blue-stoppage") : "other-stoppage";
    REXLOG_INFO("[judge] F{} end stock={} fair={} native-code={} basis=stoppage",
                g_fight.id, stoppage, stoppage, native_code);
    return;
  }

  unsigned stock_mask = 0, fair_mask = 0;
  if (last_closed >= 0 && g_fight.judge_count >= 3) {
    // PRIDE tie votes are random. Enumerate their possible outcomes without making an RNG call.
    const unsigned stock_flips = g_fight.mode == 1 ? stock_ties : 0;
    const unsigned fair_flips = g_fight.mode == 1 ? fair_ties : 0;
    for (unsigned red = 0; red <= stock_flips; ++red)
      stock_mask |= 1u << DecisionCode(stock_red + red, stock_blue + stock_flips - red);
    for (unsigned red = 0; red <= fair_flips; ++red)
      fair_mask |= 1u << DecisionCode(fair_red + red, fair_blue + fair_flips - red);
  }
  const bool native_matches = native_code <= 10 &&
      ((g_fight.fair ? fair_mask : stock_mask) & (1u << native_code));
  const auto active_model = g_fight.fair ? fair_mask : stock_mask;
  if (native_code <= 10) (g_fight.fair ? fair_mask : stock_mask) = 1u << native_code;
  REXLOG_INFO("[judge] F{} end stock={} fair={} native={}({}) basis={} model-active={}{}",
              g_fight.id, DecisionSet(stock_mask), DecisionSet(fair_mask), DecisionName(native_code), native_code,
              extra && g_fight.mode == 0 ? "extension-card" : "observed-rounds",
              DecisionSet(active_model),
              native_matches ? "" : " native-differs");
}

}  // namespace ufc3_judging

extern "C" REX_FUNC(sub_82B6EA28) {
  using namespace ufc3_judging;
  ufc3_sliders::SkipCount(0x82B6EA28);
  const bool fair = REXCVAR_GET(ufc3_judging) == 1, log = REXCVAR_GET(ufc3_judging_log);
  g_cards.store(false, std::memory_order_release);
  if (!fair && !log && !g_active.load(std::memory_order_acquire)) return __imp__sub_82B6EA28(ctx, base);
  const auto object = ctx.r3.u32;
  if (!object || object != Read32(base, kJudgeObject)) return __imp__sub_82B6EA28(ctx, base);

  const std::lock_guard lock(g_mutex);
  FlushAttempts("dropped miss (fight reset)");
  if (g_fight.log) REXLOG_INFO("[judge] F{} abandoned", g_fight.id);
  CloseTracking();
  __imp__sub_82B6EA28(ctx, base);
  if ((!fair && !log) || ctx.r3.u32 != 1 || !Read32(base, object + 8)) return;
  const auto judges = Read32(base, object + 4), mode = Read32(base, object);
  if (judges == 0 || judges > kJudges || mode > 1) return;
  g_fight.id = ++g_next_id;
  g_fight.object = object;
  g_fight.judge_count = judges;
  g_fight.mode = mode;
  g_fight.fair = fair;
  g_fight.log = log;
  g_active.store(true, std::memory_order_release);
  g_cards.store(fair && mode == 1, std::memory_order_release);
  if (log) REXLOG_INFO("[judge] F{} start rules={} active={}", g_fight.id, mode ? "PRIDE" : "UFC",
                       fair ? "fair" : "stock");
}

extern "C" REX_FUNC(sub_82B6EBA0) {
  using namespace ufc3_judging;
  ufc3_sliders::SkipCount(0x82B6EBA0);
  const StatEventLock lock;
  if (!lock.Locked() || ctx.r3.u32 != g_fight.object || !g_fight.object)
    return __imp__sub_82B6EBA0(ctx, base);
  const auto object = ctx.r3.u32, judge = ctx.r4.u32, output = ctx.r5.u32;
  const auto round_index = ctx.r6.s32 == -1 ? ReadSigned(base, object + 12) : ctx.r6.s32;
  const bool closing = ctx.lr == kRoundCloseReturn;
  __imp__sub_82B6EBA0(ctx, base);
  if (ctx.r3.s32 != 0 || round_index < 0 || round_index >= int(kRounds) || judge >= g_fight.judge_count) return;
  auto& round = g_fight.rounds[round_index];
  Pair actual{ReadSigned(base, output), ReadSigned(base, output + 4)};
  if (g_fight.fair && g_fight.mode == 0) {
    const auto adjusted = KnockdownCard(actual, round);
    if (adjusted != actual) {
      Write32(base, output, adjusted[0]);
      Write32(base, output + 4, adjusted[1]);
      actual = adjusted;
    }
  }
  if (!g_fight.log || !closing || round.scored[judge]) return;
  if (g_fight.pending_round == static_cast<unsigned>(round_index)) FlushAttempts("dropped miss (round end)");
  const auto table = Read32(base, kJudgingTables);
  const auto stock = RoundCard(base, table, round.stock_slots[judge]);
  auto fair = RoundCard(base, table, round.fair_slots[judge]);
  if (g_fight.mode == 0) fair = KnockdownCard(fair, round);
  round.stock_cards[judge] = stock;
  round.fair_cards[judge] = fair;
  round.scored[judge] = true;
  const auto rows = Read32(base, object + 8);
  const auto& expected_slots = g_fight.fair ? round.fair_slots[judge] : round.stock_slots[judge];
  const auto slot_block = rows + judge * kJudgeStride + 32 * round_index;
  bool slots_match = true;
  for (unsigned c = 0; c < 2; ++c)
    for (unsigned s = 0; s < 4; ++s)
      slots_match &= expected_slots[c][s] == ReadSigned(base, slot_block + 16 * c + 4 * s);
  REXLOG_INFO("[judge] F{} round R{} J{} stock={}-{} fair={}-{} native={}-{} kd={}/{} check={}",
              g_fight.id, round_index + 1, judge + 1, stock[0], stock[1], fair[0], fair[1], actual[0], actual[1],
              round.knockdown[0] ? 1 : 0, round.knockdown[1] ? 1 : 0,
              slots_match && actual == (g_fight.fair ? fair : stock) ? "ok" : "mismatch");
}

extern "C" REX_FUNC(sub_82B85B10) {
  using namespace ufc3_judging;
  ufc3_sliders::SkipCount(0x82B85B10);
  const StatEventLock lock;
  if (!lock.Locked() || !g_fight.object || g_fight.ending || base[kResultDisabled] == 1 ||
      g_fight.object != Read32(base, kJudgeObject))
    return __imp__sub_82B85B10(ctx, base);
  const auto match = ctx.r3.u32;
  const int result_corner = ctx.r4.s32;
  g_fight.ending = true;
  if (result_corner < 0 && g_decision_hook) g_decision_hook(ctx, base);
  __imp__sub_82B85B10(ctx, base);
  FlushAttempts("dropped miss (fight end)");
  if (g_fight.log) LogResult(base, match, result_corner);
  CloseTracking();
}
