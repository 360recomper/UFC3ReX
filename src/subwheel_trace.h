// ufc3 - submission wheel strip trace (--ufc3_subwheel_trace), a diagnostic (SUBWHEEL-BARS-EXE).
//
// The submission bars are 2D quads (4 vertices, stride 20 = x y z u v) queued for the layer runner by
// sub_8277EA38(cmd, prim, count, stride, data) as command 84, then drawn by sub_8277E9E0 through BeginVertices.
// This logs, once per distinct caller chain, the guest return addresses (lr + 4 back-chain frames) and the
// first two vertices, so the code that lays the strips along the octagon can be found.

#pragma once

#include <cstring>
#include <mutex>
#include <set>
#include <tuple>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(ufc3_subwheel_trace, false, "ufc3",
                    "Diagnostic: log the callers of 2D quad draws (submission wheel strips)");

namespace ufc3_subwheel_trace {

inline std::mutex g_lock;
inline std::set<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> g_seen;

}  // namespace ufc3_subwheel_trace

REX_EXTERN(__imp__sub_8277EA38);
extern "C" REX_FUNC(sub_8277EA38) {
  if (REXCVAR_GET(ufc3_subwheel_trace) && ctx.r5.u32 == 4 && ctx.r6.u32 == 20 && ctx.r7.u32) {
    // Back chain: [sp] = caller's sp; the caller's saved lr sits at [that sp - 8].
    uint32_t lr[5] = {uint32_t(ctx.lr), 0, 0, 0, 0};
    uint32_t sp = ctx.r1.u32;
    for (int k = 1; k < 5 && sp; ++k) {
      sp = REX_LOAD_U32(sp);
      lr[k] = sp ? REX_LOAD_U32(sp - 8) : 0;
    }
    bool fresh;
    {
      std::lock_guard<std::mutex> g(ufc3_subwheel_trace::g_lock);
      fresh = ufc3_subwheel_trace::g_seen.emplace(lr[0], lr[1], lr[2], lr[3], lr[4]).second;
    }
    if (fresh) {
      const uint32_t d = ctx.r7.u32;
      auto f = [&](uint32_t ea) {
        const uint32_t u = REX_LOAD_U32(ea);
        float v;
        std::memcpy(&v, &u, 4);
        return v;
      };
      REXLOG_INFO("[subwheel] quad prim {} lr {:08X} < {:08X} < {:08X} < {:08X} < {:08X} cmd {:08X} "
                  "v0 {:.1f},{:.1f} uv {:.3f},{:.3f} v1 {:.1f},{:.1f}",
                  ctx.r4.u32, lr[0], lr[1], lr[2], lr[3], lr[4], ctx.r3.u32, f(d), f(d + 4), f(d + 12), f(d + 16),
                  f(d + 20), f(d + 24));
    }
  }
  __imp__sub_8277EA38(ctx, base);
}
