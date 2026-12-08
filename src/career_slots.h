// ufc3 - roster careers for fighters past the 30th of a class list (FINDINGS-career-analysis.md 8d).
//
// CAROLIST (guest buffer [0x8357745C]) keeps 30 roster-career slots per weight class: status byte at
// buf+64+c*0x7280+k (2/3 = empty), 976 B record at buf+96+c*0x7280+k*976 (+4 = fighter ID as the save wrote it), and
// each CAROc file 30 matching career blocks. The stock select screen uses the fighter's class-list POSITION as the
// slot: the ACTIVE CAREER test sub_822EB0A0(career, class, pos) reads status[pos], and the screen's last step
// (sub_8298C8D0 state 4 -> 5) writes career+16 = pos. The pack's class lists run up to 50 fighters, so position 30+
// read the next bytes ("ACTIVE CAREER", "overwrite?") and the save of slot 30+ is refused ("may be corrupted").
//
// Here the slot is found by fighter instead: a fighter's career is the slot whose record holds his ID; a new career
// takes slot = position when that one is free (every stock case: same slot as before), else the highest free slot.
// Everything after the select screen (save, load, CONTINUE, the load list, the 30-slot scanners) already works by
// slot number, so the file layout stays stock and v1.3.0 saves load unchanged. Limit: 30 saved roster careers per
// class at once (a class with no free slot keeps the stock path).

#pragma once

#include <cstdint>
#include <string>

#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "career_cap.h"

REX_EXTERN(__imp__sub_822EB0A0);
REX_EXTERN(__imp__sub_8298BA10);
REX_EXTERN(__imp__sub_8298C8D0);
REX_EXTERN(sub_829A0EA8);  // select screen, side (-1 = shared) -> list object slot
REX_EXTERN(sub_82A77658);  // list object -> first 416 B entry (fighter ID at +396)

namespace ufc3_career_slots {

namespace cc = ufc3_career;

constexpr uint32_t kListPtr = 0x8357745C;  // -> CAROLIST buffer
constexpr uint32_t kClassStride = 0x7280, kRec = 976;
constexpr int kSlots = 30;

inline thread_local uint32_t g_screen = 0;  // select screen whose hook is running

inline uint32_t StatusAt(uint32_t buf, uint32_t c, int k) { return buf + 64 + c * kClassStride + uint32_t(k); }
inline uint32_t RecordAt(uint32_t buf, uint32_t c, int k) { return buf + 96 + c * kClassStride + uint32_t(k) * kRec; }
inline bool Used(uint8_t* base, uint32_t buf, uint32_t c, int k) {
  uint8_t s = base[StatusAt(buf, c, k)];
  return s != 2 && s != 3;  // sub_822EB0A0's test
}
// The save's record ID (sub_822EA928): IDs outside 1500..1999 are stored + 1500.
inline bool Holds(uint8_t* base, uint32_t buf, uint32_t c, int k, int32_t id) {
  int32_t r = int32_t(cc::L32(base, RecordAt(buf, c, k) + 4));
  return r == ((id >= 1500 && id < 2000) ? id : id + 1500);
}
inline bool Full(uint8_t* base, uint32_t buf, uint32_t c) {
  for (int k = 0; k < kSlots; ++k)
    if (!Used(base, buf, c, k)) return false;
  return true;
}

// Fighter ID at list position pos of the select screen's shared list (0 = none).
inline int32_t ScreenId(PPCContext& ctx, uint8_t* base, uint32_t screen, int32_t pos) {
  if (!screen || pos < 0 || pos > 200) return 0;
  PPCContext c = ctx;
  c.r3.u64 = screen;
  c.r4.s64 = -1;
  sub_829A0EA8(c, base);
  uint32_t slot = c.r3.u32;
  if (!slot || !cc::L32(base, slot)) return 0;
  c = ctx;
  c.r3.u64 = cc::L32(base, slot);
  sub_82A77658(c, base);
  uint32_t arr = c.r3.u32;
  return arr ? int32_t(cc::L32(base, arr + uint32_t(pos) * 416 + 396)) : 0;
}

// The fighter's slot in class c: his existing career, else (create) a free slot, position first. -1 = none.
inline int SlotFor(uint8_t* base, uint32_t buf, uint32_t c, int32_t id, int32_t pos, bool create) {
  for (int k = 0; k < kSlots; ++k)
    if (Used(base, buf, c, k) && Holds(base, buf, c, k, id)) return k;
  if (!create) return -1;
  if (pos >= 0 && pos < kSlots && !Used(base, buf, c, pos)) return pos;
  for (int k = kSlots - 1; k >= 0; --k)
    if (!Used(base, buf, c, k)) return k;
  return -1;
}

// ACTIVE CAREER test (career r3, class r4, position r5) -> r3 = 1 when the fighter has a roster career.
inline bool ExistsTest(PPCContext& ctx, uint8_t* base) {
  uint32_t buf = cc::L32(base, kListPtr), c = ctx.r4.u32;
  int32_t pos = ctx.r5.s32;
  if (!g_screen || !buf || c > 6) return false;
  int32_t id = ScreenId(ctx, base, g_screen, pos);
  if (id <= 0) return false;
  int k = SlotFor(base, buf, c, id, pos, false);
  if (k < 0 && Full(base, buf, c)) return false;  // no slot to give him: the stock test (and its overwrite prompt)
  static thread_local int32_t last_c = -1, last_pos = -1, last_k = -2;
  if (int32_t(c) != last_c || pos != last_pos || k != last_k) {
    last_c = int32_t(c), last_pos = pos, last_k = k;
    REXLOG_INFO("[career] slots: class {} pos {} id {} -> {}", c, pos, id,
                k < 0 ? std::string("no career") : "career in slot " + std::to_string(k));
  }
  ctx.r3.u64 = k >= 0 ? 1 : 0;
  return true;
}

// After the select screen's step 4 -> 5 (career+16 = position): the fighter's own slot instead.
inline void AfterSelectStep(PPCContext& ctx, uint8_t* base, uint32_t screen, uint32_t state_before) {
  if (state_before != 4 || cc::L32(base, screen + 4552) != 5) return;
  uint32_t mgr = cc::L32(base, cc::kCareerMgr), buf = cc::L32(base, kListPtr);
  uint32_t obj = mgr ? cc::L32(base, mgr + 240) : 0;
  if (!obj || !buf || cc::L32(base, obj + 28) != 1) return;  // 1 = roster career
  uint32_t c = cc::L16(base, obj + 18), sub = cc::L32(base, screen + 3448);
  if (c > 6) return;
  int16_t was = int16_t(cc::L16(base, obj + 16));  // the position the step just wrote ([screen+4576])
  int32_t pos = was, id = ScreenId(ctx, base, screen, pos);
  if (sub && int32_t(cc::L32(base, sub + 20)) != pos)
    REXLOG_WARN("[career] slots: screen position {} != committed {}", int32_t(cc::L32(base, sub + 20)), pos);
  if (id <= 0) {
    REXLOG_WARN("[career] slots: class {} pos {}: no fighter ID, slot {} kept", c, pos, was);
    return;
  }
  int k = SlotFor(base, buf, c, id, pos, true);
  if (k < 0) {
    REXLOG_WARN("[career] slots: class {} has no free roster-career slot (30 in use); {} keeps slot {}", c, id, was);
    return;
  }
  cc::S16(base, obj + 16, uint16_t(k));
  REXLOG_INFO("[career] slots: roster career class {} pos {} id {} -> slot {}{}", c, pos, id, k,
              Used(base, buf, c, k) ? " (his career)" : " (free)");
}

}  // namespace ufc3_career_slots

extern "C" REX_FUNC(sub_822EB0A0) {
  if (!ufc3_career_slots::ExistsTest(ctx, base)) __imp__sub_822EB0A0(ctx, base);
}

extern "C" REX_FUNC(sub_8298BA10) {
  const uint32_t prev = ufc3_career_slots::g_screen;
  ufc3_career_slots::g_screen = ctx.r3.u32;
  __imp__sub_8298BA10(ctx, base);
  ufc3_career_slots::g_screen = prev;
}

extern "C" REX_FUNC(sub_8298C8D0) {
  const uint32_t screen = ctx.r3.u32, prev = ufc3_career_slots::g_screen;
  const uint32_t state = screen ? ufc3_career::L32(base, screen + 4552) : 0;
  ufc3_career_slots::g_screen = screen;
  __imp__sub_8298C8D0(ctx, base);
  ufc3_career_slots::g_screen = prev;
  if (screen) ufc3_career_slots::AfterSelectStep(ctx, base, screen, state);
}
