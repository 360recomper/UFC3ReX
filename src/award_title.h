// ufc3 - the award title after an Event Mode replay always ends.
//
// Awards menu (FIGHT / KNOCKOUT / SUBMISSION OF THE NIGHT): the title covers the load, sub_82CEDEA0 hides it, the clips
// play, then sub_82CEE268 shows it once more for 2 s and the match closes. Those 2 s are a frame countdown (+92 = 2 x the
// frame rate, minus the frame-rate block's ticks per frame) that ends only when it is exactly 0.0. The console steps whole
// ticks, so it lands on 0. adaptive_step.h writes fractional ticks for a slow frame (and for high frame rates): the
// countdown then passes 0 without meeting it and the title stays for good. Here: at or below 0 is the end.

#pragma once

#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(ufc3_award_title_fix, true, "ufc3",
                    "End the award title after an Event Mode award replay when its 2 seconds are over; false = the "
                    "original exact-zero check, which can miss");

REX_EXTERN(__imp__sub_82CEE268);
extern "C" REX_FUNC(sub_82CEE268) {
  if (REXCVAR_GET(ufc3_cs60_trace)) ufc3_cs60_trace::g_calls[468].fetch_add(1, std::memory_order_relaxed);
  constexpr uint32_t kStep = 88, kLeft = 92;  // step: 0 start, 1 title up, 2 close the match
  const uint32_t self = ctx.r3.u32;
  __imp__sub_82CEE268(ctx, base);
  if (REX_LOAD_U32(self + kStep) != 1 || !REXCVAR_GET(ufc3_award_title_fix)) return;
  const uint32_t raw = REX_LOAD_U32(self + kLeft);
  float left;
  std::memcpy(&left, &raw, 4);
  if (left > 0.0f) return;
  REX_STORE_U32(self + kStep, 2);
  REXLOG_INFO("[award] title over, countdown passed zero at {:.3f}", left);
}
