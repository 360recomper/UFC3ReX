// ufc3 - vale tudo: the referee never sees a stall request (PT-VALETUDO-STANDUP / PT-VALETUDO-REF-LOOP,
// FINDINGS-valetudo-standup.md). The request [[character]+28388]+1264 is read by three referee steps: the reset
// sub_82CE6800, and the walk-over / gesture steps sub_82CBF820 and sub_82CC01E8 (they set the approach flag ref+30400).
// Each runs through CallStallHidden, which (stand-ups off) zeroes the request on the two fighters and on
// sub_82B7BAA8(match, 0) for that one call and puts it back after. Defined in rules.h; declared here because the
// trace headers that already hook the walk steps are included before it.
#pragma once

#include <cstdint>

#include <rex/ppc/func.h>

namespace ufc3_rules {
void CallStallHidden(PPCContext& ctx, uint8_t* base, void (*orig)(PPCContext&, uint8_t*));
}
