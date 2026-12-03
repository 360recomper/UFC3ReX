// ufc3 - game heap free-list check (--ufc3_heap_check, off by default). UFC-tests/postwin-crash/NOTES.md.
//
// Crash 11-30 20:51 (owner, post-win after a rematch): sub_8279CC60 (the game heap allocator, heap 21 'Cache') walked
// a free list whose link held data (0xA8BDE4D3) and read 0x36BC3538. Something wrote into a FREE block of heap 21
// (stale pointer / overrun); the allocator only notices at the next heap-21 allocation. This check finds the bad link
// before the allocator walks it, logs the block and the last owners of that memory (alloc/free history with LRs), and
// with --ufc3_heap_check_repair rebuilds the free list from the block chain so the game goes on.
//
// Heap layout (sub_8279D508 / sub_8279CC60 / sub_8279D1C0): entry table [0x833CEDF8], 44 bytes per heap, +0 start,
// +4 end. Blocks are 16-byte units from start; header 16 bytes: +0 next block index (low 28 bits, top 4 = flags),
// +4 previous block index, +8 free-list link (0 = in use; free blocks link to the next free block by index, ascending,
// the last one to the sentinel index (end - start) / 16), +12 heap id (byte at ptr-1). Block 0 is the list head.
// Lock: critical section at 0x833CCFD0 + id * 28.

#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_INT32(ufc3_heap_check, -1, "ufc3",
                     "Debug: check this game heap's free list at each of its allocations and frees (21 = 'Cache', the "
                     "11-30 post-win crash); on a bad link log the block and its last owners. -1 = off");
REXCVAR_DEFINE_BOOL(ufc3_heap_check_repair, false, "ufc3",
                    "With --ufc3_heap_check: after logging a bad free-list link, rebuild the free list from the block "
                    "chain (when the chain itself is intact) instead of letting the allocator crash");

REX_EXTERN(__imp__sub_8279D1C0);  // heap free(ptr), by the header's heap id
REX_EXTERN(__imp__RtlEnterCriticalSection);
REX_EXTERN(__imp__RtlLeaveCriticalSection);

namespace ufc3_heap_check {

constexpr uint32_t kTablePtr = 0x833CEDF8, kEntry = 44, kLocks = 0x833CCFD0, kLockSize = 28;

inline uint32_t L32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
inline void S32(uint8_t* base, uint32_t a, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + a, &v, 4);
}

struct Op {
  double t;
  uint32_t ptr, bytes, lr, tid;
  char what;  // 'a' alloc, 'f' free
};

struct State {
  std::mutex m;
  std::array<Op, 8192> ring{};
  uint64_t n = 0;
  uint32_t reports = 0;
  std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
};
inline State& St() {
  static State s;
  return s;
}

inline int32_t Target() { return REXCVAR_GET(ufc3_heap_check); }

inline bool Range(const uint8_t* base, uint32_t id, uint32_t& start, uint32_t& end) {
  const uint32_t table = L32(base, kTablePtr);
  if (!table || id > 63) return false;
  start = L32(base, table + id * kEntry);
  end = L32(base, table + id * kEntry + 4);
  return start && end > start;
}

inline uint32_t Tid() { return static_cast<uint32_t>(std::hash<std::thread::id>{}(std::this_thread::get_id())); }

inline void Record(char what, uint32_t ptr, uint32_t bytes, uint32_t lr) {
  State& s = St();
  std::lock_guard lk(s.m);
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.t0).count();
  s.ring[s.n % s.ring.size()] = {t, ptr, bytes, lr, Tid(), what};
  ++s.n;
}

// Payload size in bytes of the block whose payload starts at ptr (header at ptr-16), 0 if the header looks wrong.
inline uint32_t BlockBytes(const uint8_t* base, uint32_t start, uint32_t end, uint32_t ptr) {
  if (ptr < start + 16 || ptr >= end || ((ptr - start) & 15)) return 0;
  const uint32_t idx = (ptr - 16 - start) >> 4, next = L32(base, ptr - 16) & 0x0FFFFFFF;
  const uint32_t sentinel = (end - start) >> 4;
  return next > idx && next <= sentinel ? (next - idx) * 16 - 16 : 0;
}

// Walks the free list. Returns 0 when fine, else the index of the block whose +8 link is bad (prev = the block before).
inline uint32_t FindBadLink(const uint8_t* base, uint32_t start, uint32_t end, uint32_t& bad_link) {
  const uint32_t sentinel = (end - start) >> 4;
  uint32_t cur = 0, steps = 0;
  for (;;) {
    const uint32_t link = L32(base, start + cur * 16 + 8);
    if (link == sentinel) return 0;
    if (link <= cur || link > sentinel || ++steps > sentinel) {
      bad_link = link;
      return cur == 0 ? 0xFFFFFFFF : cur;  // 0xFFFFFFFF = the head itself
    }
    cur = link;
  }
}

// Rebuild the free list from the block chain (+0 next / +4 prev). Only when the chain is consistent. Returns blocks
// linked, or -1 if the chain is broken (then nothing is written).
inline int64_t Rebuild(uint8_t* base, uint32_t start, uint32_t end) {
  const uint32_t sentinel = (end - start) >> 4;
  std::vector<uint32_t> free_blocks;
  uint32_t cur = 0;
  for (uint32_t steps = 0;; ++steps) {
    const uint32_t next = L32(base, start + cur * 16) & 0x0FFFFFFF;
    if (next <= cur || next > sentinel || steps > sentinel) return -1;
    if (next == sentinel) break;
    if (L32(base, start + next * 16 + 4) != cur) return -1;
    if (L32(base, start + next * 16 + 8) != 0) free_blocks.push_back(next);
    cur = next;
  }
  uint32_t prev = 0;
  for (uint32_t b : free_blocks) {
    S32(base, start + prev * 16 + 8, b);
    prev = b;
  }
  S32(base, start + prev * 16 + 8, sentinel);
  return static_cast<int64_t>(free_blocks.size());
}

inline void Report(uint8_t* base, uint32_t id, uint32_t start, uint32_t end, uint32_t bad, uint32_t link,
                   const char* when) {
  State& s = St();
  const uint32_t blk = bad == 0xFFFFFFFF ? start : start + bad * 16;
  {
    std::lock_guard lk(s.m);
    if (++s.reports > 20) return;
    REXLOG_ERROR("[heapchk] heap {} ({:08X}-{:08X}) bad free-list link {:08X} in block {:08X} ({}): header {:08X} "
                 "{:08X} {:08X} {:08X}, then {:08X} {:08X} {:08X} {:08X}",
                 id, start, end, link, blk, when, L32(base, blk), L32(base, blk + 4), L32(base, blk + 8),
                 L32(base, blk + 12), L32(base, blk + 16), L32(base, blk + 20), L32(base, blk + 24),
                 L32(base, blk + 28));
    // Every recorded alloc/free whose payload covered the damaged header word: the memory's last owners.
    const uint32_t hit = blk + 8;
    const uint64_t first = s.n > s.ring.size() ? s.n - s.ring.size() : 0;
    int shown = 0;
    for (uint64_t i = s.n; i-- > first && shown < 24;) {
      const Op& o = s.ring[i % s.ring.size()];
      if (o.ptr <= hit && hit < o.ptr + o.bytes) {
        REXLOG_ERROR("[heapchk]   {:.3f} s {} {:08X} ({} bytes) lr {:08X} thread {:08X}", o.t,
                     o.what == 'a' ? "alloc" : "free ", o.ptr, o.bytes, o.lr, o.tid);
        ++shown;
      }
    }
    if (!shown) REXLOG_ERROR("[heapchk]   no recorded alloc/free covers {:08X} ({} ops recorded)", hit, s.n);
    // Blocks ending just below the damaged header (an overrun from the block before it).
    int near_shown = 0;
    for (uint64_t i = s.n; i-- > first && near_shown < 8;) {
      const Op& o = s.ring[i % s.ring.size()];
      const uint32_t o_end = o.ptr + o.bytes;
      if (o.bytes && o_end <= blk && blk - o_end < 256) {
        REXLOG_ERROR("[heapchk]   neighbour {:.3f} s {} {:08X} ({} bytes, ends {} bytes below) lr {:08X} thread {:08X}",
                     o.t, o.what == 'a' ? "alloc" : "free ", o.ptr, o.bytes, blk - o_end, o.lr, o.tid);
        ++near_shown;
      }
    }
  }
  if (REXCVAR_GET(ufc3_heap_check_repair)) {
    const int64_t r = Rebuild(base, start, end);
    if (r >= 0)
      REXLOG_ERROR("[heapchk] heap {}: free list rebuilt from the block chain ({} free blocks)", id, r);
    else
      REXLOG_ERROR("[heapchk] heap {}: block chain broken too, not repaired", id);
  }
}

// Check heap id under its own lock (recursive; the calling thread is about to take it anyway).
inline void Check(PPCContext& ctx, uint8_t* base, uint32_t id, const char* when) {
  uint32_t start, end;
  if (!Range(base, id, start, end)) return;
  PPCContext c = ctx;
  c.r3.u64 = kLocks + id * kLockSize;
  __imp__RtlEnterCriticalSection(c, base);
  uint32_t link = 0;
  const uint32_t bad = FindBadLink(base, start, end, link);
  if (bad) Report(base, id, start, end, bad, link, when);
  c = ctx;
  c.r3.u64 = kLocks + id * kLockSize;
  __imp__RtlLeaveCriticalSection(c, base);
}

// Alloc hooks (heap_trace.h): before the call, if this thread allocates in the checked heap.
inline void BeforeAlloc(PPCContext& ctx, uint8_t* base, uint32_t current_heap) {
  const int32_t t = Target();
  if (t >= 0 && current_heap == static_cast<uint32_t>(t)) Check(ctx, base, current_heap, "before alloc");
}
// After the call: record the new block when it is in the checked heap.
inline void AfterAlloc(uint8_t* base, uint32_t ptr, uint32_t lr) {
  const int32_t t = Target();
  if (t < 0 || !ptr || base[ptr - 1] != static_cast<uint8_t>(t)) return;
  uint32_t start, end;
  if (!Range(base, static_cast<uint32_t>(t), start, end)) return;
  Record('a', ptr, BlockBytes(base, start, end, ptr), lr);
}

}  // namespace ufc3_heap_check

extern "C" REX_FUNC(sub_8279D1C0) {
  using namespace ufc3_heap_check;
  const int32_t t = Target();
  const uint32_t ptr = ctx.r3.u32, lr = uint32_t(ctx.lr);
  if (t < 0 || !ptr || base[ptr - 1] != static_cast<uint8_t>(t)) {
    __imp__sub_8279D1C0(ctx, base);
    return;
  }
  const uint32_t id = static_cast<uint32_t>(t);
  uint32_t start = 0, end = 0;
  const uint32_t bytes = Range(base, id, start, end) ? BlockBytes(base, start, end, ptr) : 0;
  Check(ctx, base, id, "before free");
  Record('f', ptr, bytes, lr);
  __imp__sub_8279D1C0(ctx, base);
}
