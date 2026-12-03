// ufc3 - replay buffer overrun fix (post-win crash 11-30, UFC-tests/postwin-crash/NOTES.md).
//
// The instant-replay recorder (object built by sub_82CDCE98) records frames into a 12 MB heap-21 block (+1496 block,
// +1500 = block + 64 = frame data, +1508 = bytes written). At the end of a recording sub_82CDD538 appends the audio
// event log (up to 512 KB, sub_827D7F58) at +1500 + align32(+1508) with memcpy and NO bound check. After a long fight
// the frames fill the 12 MB, so the log lands on the next heap-21 blocks: their headers get 20-byte audio records
// ({frame, 4, hash, float, 0xFFFF}) and the next heap-21 allocation walks a bad free-list link and crashes
// (sub_8279CC60). Proven with --ufc3_heap_check=21 (pwc-hc1 / pwc-hc4b: damaged headers right after this block).
// The per-frame write (sub_82CDCE00) also checks its limit from block+64, so it can run 64 bytes past the end.
//
// Fix: (1) ask for the block with kTail extra bytes when heap 21 has room (the 0xC00000 limit and memset are unchanged,
// so the recorder behaves the same; the log just lands in the slack); if that fails, the original 12 MB request runs
// as before. (2) The log copy is clamped to the block's real end, so it can never write past it.

#pragma once

#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(ufc3_replay_tail_fix, true, "ufc3",
                    "Keep the replay recorder's end-of-recording audio log inside its 12 MB buffer (post-win crash "
                    "fix, 11-30); false = the original unchecked copy");

REX_EXTERN(__imp__sub_82EFCAC0);  // memcpy(dst, src, len)

namespace ufc3_replay_tail {

constexpr uint32_t kBlockBytes = 0xC00000;
constexpr uint32_t kTail = 0x80000 + 0x100;  // the audio log's own cap + the 64-byte frame overrun, rounded
constexpr uint32_t kAllocBytesLr = 0x82CDD040;   // sub_8279CF88(0xC00000)
constexpr uint32_t kAllocUnitsLr = 0x82CDD04C;   // sub_8279DD90(0xC0000 units)
constexpr uint32_t kLogCopyLr = 0x82CDD5DC;      // memcpy of the audio log in sub_82CDD538

inline bool On() { return REXCVAR_GET(ufc3_replay_tail_fix); }

// The replay block's allocation (called from the heap hooks in heap_trace.h): the padded size first, no spill.
// Returns true when it got the block (ctx.r3 = block); false = run the original request.
template <class Call>
inline bool TryPadded(PPCContext& ctx, uint32_t lr, uint32_t amount, uint32_t lr_want, uint32_t amount_want,
                      uint32_t extra, Call call) {
  if (lr != lr_want || amount != amount_want || !On()) return false;
  PPCContext a = ctx;
  a.r3.u64 = amount + extra;
  call(a);
  if (!a.r3.u32) {
    REXLOG_INFO("[replay] 12 MB replay block: no room for the tail slack, original request");
    return false;
  }
  static uint32_t n = 0;
  if (++n <= 20) REXLOG_INFO("[replay] 12 MB replay block with {} bytes tail slack at {:08X}", extra, a.r3.u32);
  ctx.r3.u64 = a.r3.u32;
  return true;
}

}  // namespace ufc3_replay_tail

extern "C" REX_FUNC(sub_82EFCAC0) {
  using namespace ufc3_replay_tail;
  if (uint32_t(ctx.lr) == kLogCopyLr && On()) {
    // r31 = the replay object (sub_82CDD538 keeps it there), r3 = destination inside its block.
    const uint32_t obj = ctx.r31.u32, dst = ctx.r3.u32, len = ctx.r5.u32;
    uint32_t blk;
    std::memcpy(&blk, base + obj + 1496, 4);
    blk = _byteswap_ulong(blk);
    uint32_t room = 0;
    if (blk) {
      uint32_t start, end;
      const uint8_t id = base[blk - 1];
      const uint32_t bytes = ufc3_heap_check::Range(base, id, start, end)
                                 ? ufc3_heap_check::BlockBytes(base, start, end, blk)
                                 : 0;
      const uint32_t cap = bytes >= kBlockBytes ? bytes : kBlockBytes;
      room = dst >= blk && dst - blk < cap ? cap - (dst - blk) : 0;
    }
    if (blk && dst + len > blk + kBlockBytes) {
      static uint32_t m = 0;
      if (++m <= 20)
        REXLOG_INFO("[replay] audio log copy ends {} bytes past the 12 MB (room {} incl. tail slack)",
                    dst + len - (blk + kBlockBytes), room);
    }
    if (len > room) {
      static uint32_t n = 0;
      if (++n <= 20)
        REXLOG_WARN("[replay] audio log copy clamped: {} bytes at {:08X}, room {} (block {:08X})", len, dst, room,
                    blk);
      ctx.r5.u64 = room;
    }
  }
  __imp__sub_82EFCAC0(ctx, base);
}
