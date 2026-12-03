// ufc3 - log the game's heap failures (--ufc3_trace_heap).
//
// The game has its own heap manager: a table of 44-byte heap entries at
// [0x833CEDF8] (+0 start, +4 end, +28 name, +36 used and +40 peak, both in
// 16-byte units), a per-thread current heap (sub_8279C6C8), and the
// allocator sub_8279CF88(size, flags), which returns 0 when no free block in
// the current heap fits. operator new (sub_82220188) ends up there.
//
// With the trace on, every failed allocation is logged with the heap's
// name and fill level, and every fighter-model load (sub_82BCF1D8, the
// chara/<ID>/<ID>.pac loader) with the heap it loads into. This is how to
// see which budget a too-big mod model exceeds.

#pragma once

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(ufc3_trace_heap, false, "ufc3",
                    "Log failed game-heap allocations and fighter model loads");

REX_EXTERN(__imp__sub_8279CF88);  // heap alloc(size, flags) in the current heap
REX_EXTERN(__imp__sub_82BCF1D8);  // fighter model loader (vtable 0x82135BE8 slot 2)
REX_EXTERN(sub_8279C6C8);         // current heap id of this thread

namespace ufc3_heap_trace {

constexpr uint32_t kHeapTablePtr = 0x833CEDF8;
constexpr uint32_t kHeapEntry = 44;

inline uint32_t Load32(uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return _byteswap_ulong(v);
}

inline std::string HeapInfo(uint8_t* base, uint32_t id) {
  uint32_t table = Load32(base, kHeapTablePtr);
  if (!table || id > 64) return "?";
  uint32_t e = table + id * kHeapEntry;
  uint32_t start = Load32(base, e), end = Load32(base, e + 4);
  char name[9] = {};
  std::memcpy(name, base + e + 28, 8);
  for (char& c : name) {
    if (c && (c < 32 || c > 126)) c = '?';
  }
  return fmt::format("heap {} '{}' {:.2f} MB, used {:.2f} MB, peak {:.2f} MB", id, name,
                     (end - start) / 1048576.0, Load32(base, e + 36) * 16 / 1048576.0,
                     Load32(base, e + 40) * 16 / 1048576.0);
}

inline uint32_t CurrentHeap(PPCContext& ctx, uint8_t* base) {
  PPCContext c = ctx;
  sub_8279C6C8(c, base);
  return c.r3.u32;
}

}  // namespace ufc3_heap_trace

// ---- spill (the fight-start crash fix, UFC-tests/fightstart-crash/REPORT.md) ----
// Every game heap is a fixed slice of one arena, sized at boot from the table at 0x821625D0
// (heap 21, which also holds the fighters' acce.mpc archives, = 26.7 MB; heap 27 = the rest of the arena). When a block
// does not fit its heap the allocator returns 0 and most callers write through it (the 12 MB
// buffer that sub_82CDCE98 asks heap 21 for at the walkout -> fight change: memset of guest 0).
// With the spill on, a failed allocation is retried in the game heap with the most free room (the
// thread's current heap is switched around the retry and put back). The block header records the
// heap it really came from (byte at ptr-1, read by sub_8279CAF8), and the free path
// (sub_8279D1C0) frees by that header, so a spilled block frees normally. No heap is ever reset
// wholesale after boot (sub_8279D980 has one caller, the boot set-up), so a spilled block can't be
// wiped under its owner. Each spill logs one WARN line naming both heaps.
REXCVAR_DEFINE_BOOL(ufc3_heap_spill, true, "ufc3",
                    "When a game heap is full, place the allocation in the game heap with the most "
                    "free room instead of failing (fight-start crash fix, 11-30); "
                    "false = the original behaviour (the allocation fails)");

REX_EXTERN(__imp__sub_8279DD90);  // heap alloc(units of 16 bytes, flags) in the current heap
REX_EXTERN(__imp__sub_8279DF38);  // heap alloc aligned(size, align, flags) in the current heap
REX_EXTERN(sub_8279D358);         // set the current heap of this thread

namespace ufc3_heap_trace {

constexpr uint32_t kHeapCountAddr = 0x833CE2F4;  // number of heap entries (28)

inline uint32_t HeapCount(uint8_t* base) { return std::min<uint32_t>(Load32(base, kHeapCountAddr), 64); }

inline uint64_t HeapFree(uint8_t* base, uint32_t id) {
  uint32_t table = Load32(base, kHeapTablePtr);
  if (!table) return 0;
  uint32_t e = table + id * kHeapEntry;
  uint32_t start = Load32(base, e), end = Load32(base, e + 4);
  if (end <= start) return 0;
  uint64_t size = end - start, used = uint64_t(Load32(base, e + 36)) * 16;
  return used < size ? size - used : 0;
}

inline void SetCurrentHeap(PPCContext& ctx, uint8_t* base, uint32_t id) {
  PPCContext c = ctx;
  c.r3.u64 = id;
  sub_8279D358(c, base);
}

// The allocator's own internal calls (sub_8279DF38 -> sub_8279DD90, ...) are retried at the outer call.
inline bool InternalCaller(uint32_t lr) { return lr >= 0x8279C000 && lr < 0x8279F000; }

struct SpillStats {
  std::mutex m;
  uint32_t count = 0;
  uint64_t bytes = 0;
};
inline SpillStats& Spills() {
  static SpillStats s;
  return s;
}

// `call` runs the allocator on a copy of `in` (the original arguments). Returns the new block or 0.
template <class Call>
inline uint32_t SpillRetry(const PPCContext& in, uint8_t* base, uint32_t bytes, uint32_t lr, const char* fn,
                           Call call) {
  thread_local int depth = 0;
  if (depth || InternalCaller(lr)) return 0;
  ++depth;
  PPCContext probe = in;
  const uint32_t home = CurrentHeap(probe, base);
  const uint32_t n = HeapCount(base);
  // Candidates: every other heap whose free room covers the block plus 2 MB, most free first.
  uint32_t order[64];
  uint32_t m = 0;
  for (uint32_t id = 0; id < n; ++id)
    if (id != home && HeapFree(base, id) >= uint64_t(bytes) + (2u << 20)) order[m++] = id;
  std::sort(order, order + m, [&](uint32_t a, uint32_t b) { return HeapFree(base, a) > HeapFree(base, b); });
  uint32_t got = 0, used_heap = 0;
  for (uint32_t i = 0; i < m && i < 3 && !got; ++i) {
    PPCContext c = in;
    SetCurrentHeap(c, base, order[i]);
    PPCContext a = in;
    call(a);
    got = a.r3.u32;
    used_heap = order[i];
    PPCContext r = in;
    SetCurrentHeap(r, base, home);
  }
  --depth;
  SpillStats& s = Spills();
  std::lock_guard lk(s.m);
  if (got) {
    ++s.count;
    s.bytes += bytes;
    if (s.count <= 50 || (s.count & (s.count - 1)) == 0)
      REXLOG_WARN("[heap] {} full: {:.2f} MB ({} bytes, {} lr {:08X}) placed in {} at {:08X} "
                  "(spill {}, {:.2f} MB so far)",
                  HeapInfo(base, home), bytes / 1048576.0, bytes, fn, lr, HeapInfo(base, used_heap), got,
                  s.count, s.bytes / 1048576.0);
  } else {
    REXLOG_WARN("[heap] {} full and no other heap had room: {:.2f} MB ({} bytes, {} lr {:08X}) failed",
                HeapInfo(base, home), bytes / 1048576.0, bytes, fn, lr);
  }
  return got;
}

}  // namespace ufc3_heap_trace

#include "heap_check.h"  // --ufc3_heap_check (post-win crash debug, off by default)
#include "replay_tail.h"  // replay buffer tail slack + log copy clamp (post-win crash fix)

extern "C" REX_FUNC(sub_8279CF88) {
  using namespace ufc3_heap_trace;
  uint32_t size = ctx.r3.u32, lr = uint32_t(ctx.lr);
  if (ufc3_heap_check::Target() >= 0) ufc3_heap_check::BeforeAlloc(ctx, base, CurrentHeap(ctx, base));
  if (ufc3_replay_tail::TryPadded(ctx, lr, size, ufc3_replay_tail::kAllocBytesLr, ufc3_replay_tail::kBlockBytes,
                                  ufc3_replay_tail::kTail, [&](PPCContext& a) { __imp__sub_8279CF88(a, base); })) {
    ufc3_heap_check::AfterAlloc(base, ctx.r3.u32, lr);
    return;
  }
  const PPCContext in = ctx;
  bool trace = REXCVAR_GET(ufc3_trace_heap);
  uint32_t heap = trace ? CurrentHeap(ctx, base) : 0;
  __imp__sub_8279CF88(ctx, base);
  if (trace && ctx.r3.u32 == 0) {
    static uint32_t n = 0;
    if (++n <= 200) {
      REXLOG_WARN("[heap] alloc of {:.2f} MB ({} bytes) failed in {} (lr {:08X})",
                  size / 1048576.0, size, HeapInfo(base, heap), lr);
    }
  }
  if (ctx.r3.u32 == 0 && size && REXCVAR_GET(ufc3_heap_spill)) {
    uint32_t got = SpillRetry(in, base, size, lr, "alloc",
                              [&](PPCContext& a) { __imp__sub_8279CF88(a, base); });
    if (got) ctx.r3.u64 = got;
  }
  if (!InternalCaller(lr)) ufc3_heap_check::AfterAlloc(base, ctx.r3.u32, lr);
}

extern "C" REX_FUNC(sub_8279DD90) {
  using namespace ufc3_heap_trace;
  const PPCContext in = ctx;
  const uint32_t units = ctx.r3.u32, lr = uint32_t(ctx.lr);
  // Every unit allocation reaches sub_8279CC60 (the free-list walk) through here; sub_8279CF88 walks it itself.
  if (ufc3_heap_check::Target() >= 0) ufc3_heap_check::BeforeAlloc(ctx, base, CurrentHeap(ctx, base));
  if (ufc3_replay_tail::TryPadded(ctx, lr, units, ufc3_replay_tail::kAllocUnitsLr,
                                  ufc3_replay_tail::kBlockBytes / 16, ufc3_replay_tail::kTail / 16,
                                  [&](PPCContext& a) { __imp__sub_8279DD90(a, base); })) {
    ufc3_heap_check::AfterAlloc(base, ctx.r3.u32, lr);
    return;
  }
  __imp__sub_8279DD90(ctx, base);
  if (ctx.r3.u32 == 0 && units && REXCVAR_GET(ufc3_heap_spill)) {
    uint32_t got = SpillRetry(in, base, units * 16, lr, "alloc_units",
                              [&](PPCContext& a) { __imp__sub_8279DD90(a, base); });
    if (got) ctx.r3.u64 = got;
  }
  if (!InternalCaller(lr)) ufc3_heap_check::AfterAlloc(base, ctx.r3.u32, lr);
}

extern "C" REX_FUNC(sub_8279DF38) {
  using namespace ufc3_heap_trace;
  const PPCContext in = ctx;
  const uint32_t size = ctx.r3.u32, lr = uint32_t(ctx.lr);
  __imp__sub_8279DF38(ctx, base);
  if (ctx.r3.u32 == 0 && size && REXCVAR_GET(ufc3_heap_spill)) {
    uint32_t got = SpillRetry(in, base, size + in.r4.u32, lr, "alloc_aligned",
                              [&](PPCContext& a) { __imp__sub_8279DF38(a, base); });
    if (got) ctx.r3.u64 = got;
  }
  if (!InternalCaller(lr)) ufc3_heap_check::AfterAlloc(base, ctx.r3.u32, lr);
}

extern "C" REX_FUNC(sub_82BCF1D8) {
  using namespace ufc3_heap_trace;
  if (REXCVAR_GET(ufc3_trace_heap)) {
    uint32_t self = ctx.r3.u32;
    REXLOG_INFO("[heap] fighter model load: id {} (raw {}), loader {:08X}, {}", ctx.r4.s32 / 100,
                ctx.r4.s32, self, HeapInfo(base, Load32(base, self + 40)));
  }
  __imp__sub_82BCF1D8(ctx, base);
}
