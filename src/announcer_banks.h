// ufc3 - Bruce Buffer in the PRIDE flow's cage intros (UFC-JAPAN-BUFFER-BUILD, venue_<id>_cageentrance.txt
// "announcer buffer"; venue 91 UFC JAPAN).
//
// The sound manager picks its dialogue banks by the PRIDE rules byte 0x83574902 (1/2 = PRIDE), not by the venue:
// PRIDE loads Lenne's set (bank index 30 = 144611B9 structures, 31, and 32/33 pre-fight), UFC loads 3 = 1A5342A7
// (Buffer's structures), 4 = 44B2803A and 18-21. So in the PRIDE flow every Buffer event resolves to node 0.
//   - sub_827D5070 (walk/intro banks, state byte +0x34; runs while the fight loads): after state 3 queued the PRIDE set
//   (30/31), also request 3 + 4 (Buffer). 206 KB + 564 KB = 770 KB, under the stock UFC intro set (3/4/18-21 =
//   1061 KB). Stock unloads (sub_827D5430 at round start, sub_827D3C48) already list 3 and 4.
//   - sub_827D4820 (pre-fight intro banks, state byte +0x35): same for its state 0; not reached in quick fights.
//   - ResolveDialogueEvent at the PRIDE announcer (lr 82C3659C): Lenne's 10 cage-intro lines (caller 822A52C8) resolve
//   to 0 while bank 3 is loaded, so Buffer is heard alone. Her walk lines, EB206619 and the post-fight lines stay.
// Commentary stays PRIDE: at round start sub_827D5430 loads PRIDE 1/2 (73C2A355 705 KB) or UFC 24/25 (D8AB2D0F
// 1171 KB), but the commentary code (82B30000-82B3FFFF) picks its events by the same rules byte, so in the PRIDE flow it
// fires PRIDE-set events only; with 24/25 swapped in every line resolved to 0 (selftest jp-buf4). UFC-JAPAN-UFC-COMMENTARY.

#pragma once

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REX_EXTERN(__imp__sub_827D4820);  // sound manager: pre-fight intro banks
REX_EXTERN(__imp__sub_827D5070);  // sound manager: walk/intro banks
REX_EXTERN(sub_827D3438);         // request load of bank index r4 (mgr r3)
REX_EXTERN(sub_827D49D8);         // mgr r3 -> != 0 = this stage loads dialogue banks (sub_827D5070's own gate)

namespace ufc3_announcer {

constexpr uint32_t kRulesByte = 0x83574902;  // 0x83541FE0 + 0x32922: 1/2 = PRIDE rules
constexpr uint32_t kIntroLines[] = {0x32C983DD, 0xC65013BB, 0x0AF99BA5, 0x9BBC78C4, 0xC1D92C97,
                                    0x7C92B3CC, 0x7C92B3CF, 0x65DD0DA0, 0x65DD0DA1, 0x65DD0DA2};

inline uint32_t Load32(uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return _byteswap_ulong(v);
}

inline uint32_t g_mgr = 0;  // the sound manager seen by sub_827D5070 (for the loaded-bank test)

inline bool Active(uint8_t* base) {
  const uint8_t rules = base[kRulesByte];
  if (rules != 1 && rules != 2) return false;
  if (!ufc3_venues::CageEntranceActive(base)) return false;
  return ufc3_venues::CageCfg("announcer", "") == "buffer";
}

// sub_827D5070's own gate: != 0 = this stage loads dialogue banks.
inline bool DialogueStage(PPCContext& ctx, uint8_t* base, uint32_t mgr) {
  PPCContext c = ctx;
  c.r1.u64 = (ctx.r1.u32 - 0x400) & ~0xFull;
  c.r3.u64 = mgr;
  sub_827D49D8(c, base);
  return c.r3.u32 != 0;
}

inline void Request(PPCContext& ctx, uint8_t* base, uint32_t mgr, std::initializer_list<uint32_t> banks) {
  for (uint32_t i : banks) {
    PPCContext c = ctx;
    c.r1.u64 = (ctx.r1.u32 - 0x400) & ~0xFull;
    c.r3.u64 = mgr;
    c.r4.u64 = i;
    sub_827D3438(c, base);
  }
}

// Cheap first test for the resolve hook (no guest stack read, no call at other venues).
inline bool Eligible(uint8_t* base) { return g_mgr && Active(base); }

// Loaded-bank bitset (mgr+0x10, vtable +4 = test(bit)), as sub_827D3450 checks it.
inline bool Loaded(PPCContext& ctx, uint8_t* base, uint32_t mgr, uint32_t bit) {
  PPCContext c = ctx;
  c.r1.u64 = (ctx.r1.u32 - 0x400) & ~0xFull;
  c.r3.u64 = Load32(base, mgr + 0x10);
  c.r4.u64 = bit;
  const uint32_t target = Load32(base, Load32(base, c.r3.u32) + 4);
  c.ctr.u64 = target;
  {
    PPCContext& ctx = c;
    REX_CALL_INDIRECT_FUNC(target);
  }
  return c.r3.u32 != 0;
}

// Lenne's cage-intro line is muted only while Buffer's bank (3) really is loaded (a failed load keeps her voice).
inline bool SkipLine(PPCContext& ctx, uint8_t* base, uint32_t event, uint32_t caller) {
  if (caller != 0x822A52C8 || !Loaded(ctx, base, g_mgr, 3)) return false;
  for (uint32_t e : kIntroLines)
    if (e == event) return true;
  return false;
}

}  // namespace ufc3_announcer

extern "C" REX_FUNC(sub_827D4820) {
  namespace an = ufc3_announcer;
  const uint32_t mgr = ctx.r3.u32;
  const uint8_t state0 = base[mgr + 0x35];
  PPCContext saved = ctx;
  __imp__sub_827D4820(ctx, base);
  if (state0 != 0 || base[mgr + 0x35] != 1 || !an::Active(base)) return;
  const uint32_t r3 = ctx.r3.u32;
  an::Request(saved, base, mgr, {3, 4});
  ctx.r3.u64 = r3;
  REXLOG_INFO("[announcer] intro: + UFC banks 1A5342A7/44B2803A (Buffer) next to the PRIDE set");
}

extern "C" REX_FUNC(sub_827D5070) {
  namespace an = ufc3_announcer;
  const uint32_t mgr = ctx.r3.u32;
  const uint8_t state0 = base[mgr + 0x34];
  PPCContext saved = ctx;
  __imp__sub_827D5070(ctx, base);
  if (state0 != 3 || base[mgr + 0x34] != 4 || !an::Active(base)) return;
  const uint32_t r3 = ctx.r3.u32;
  if (!an::DialogueStage(saved, base, mgr)) return;   // the game skipped its dialogue banks here: add none either
  an::g_mgr = mgr;
  an::Request(saved, base, mgr, {3, 4});
  ctx.r3.u64 = r3;
  REXLOG_INFO("[announcer] walk/intro: + UFC banks 1A5342A7/44B2803A (Buffer) next to the PRIDE set");
}
