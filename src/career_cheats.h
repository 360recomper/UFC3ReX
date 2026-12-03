// ufc3 - opt-in cheat: career AUTO training always gets the top grade.
//
// How career training works (CAREER -> TRAINING, menu script CAR_TR):
//   - The career manager [0x8335D4A0] holds the training object T at +68 (sub_822FCD18, vtable 0x820105AC). T+28 is a
//     copy of careermode/career_training.bin from file offset 0x10: 14 session records of 26 halfwords, then the stat
//     gain tables.
//   - The PLAY OPTION screen has MANUAL (gotoInGame(TR_MANUAL), the mini-game) and AUTO (decideTrainingAuto() =
//     sub_82B0F4C8: T+4 = session id, T+8 = 1 = auto, T+12 = 1 if this session was done before, career state 400).
//   - State 400 runs T's start (sub_822FD7A0). Auto calls sub_822FCF38, which rolls the GRADE (T+16, 0 = best .. 3)
//     from the record's odds (halfwords 0-3, or 4-7 when T+12) and sets the SCORE (T+20) to the record's score for
//     that grade (halfwords 23-25: 700 / 500 / 250; grade 3 = 0). Stock odds are 0/0/100/0 for every session, so AUTO
//     is always grade 2.
//   - State 402 runs T's finish (sub_822FD8F0 -> sub_822FD550): each attribute and skill rises by
//     gain[stat][session][grade] (sub_822FD048, e.g. 4/3/2/1 for a session's main stat; a smaller table once T+12).
//
// With ufc3_career_auto_training the auto roll answers grade 0 and that grade's score, so AUTO gives the same stat
// rises as the best manual result. The game's own tables decide the gains (repeat sessions still use the smaller
// table) and nothing is written to the save that a real top grade wouldn't write.

#pragma once

#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(ufc3_career_auto_training, false, "ufc3",
                    "Career: AUTO training always gets the top grade (the same stat rises as the best manual result)");

REX_EXTERN(__imp__sub_822FCF38);  // career auto training: roll the grade (T+16) and score (T+20)

namespace ufc3_career_cheats {

inline int16_t Load16(uint8_t* base, uint32_t addr) {
  uint16_t v;
  std::memcpy(&v, base + addr, 2);
  return static_cast<int16_t>(_byteswap_ushort(v));
}

inline void Store32(uint8_t* base, uint32_t addr, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + addr, &v, 4);
}

inline uint32_t Load32(uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return _byteswap_ulong(v);
}

}  // namespace ufc3_career_cheats

extern "C" REX_FUNC(sub_822FCF38) {
  const uint32_t t = ctx.r3.u32;
  __imp__sub_822FCF38(ctx, base);
  if (!REXCVAR_GET(ufc3_career_auto_training) || !t) return;
  using namespace ufc3_career_cheats;
  const uint32_t id = Load32(base, t + 4);
  if (id >= 14) return;
  const uint32_t rolled = Load32(base, t + 16);
  const int16_t score = Load16(base, t + 2 * (id * 26 + 37));  // grade 0's score, as the game reads it
  Store32(base, t + 16, 0);
  Store32(base, t + 20, static_cast<uint32_t>(static_cast<int32_t>(score)));
  REXLOG_INFO("[career] auto training session {} (repeat {}): grade {} -> 0, score {}", id, Load32(base, t + 12),
              rolled, score);
}
