// ufc3 - 4K fighter skin, step 1 (UFC-tests/engine-limits/SCOPE-4k.md): find the gate that refuses a 4096 skin.
// --ufc3_trace_texload logs the texture-from-memory loader sub_82391990 and its caller sub_82392168 (back-trace LR 0x823921CC; D3DX-style
// "create texture from DDS in memory", format switch 3/17/18, -449 checks): entry registers r3-r10, the caller's LR,
// the first words behind pointer arguments (a DDS header shows its height / width at +12 / +16), and the return
// code. Failures (negative return) are always logged while the cvar is on; other calls up to 400.
#pragma once

#include <atomic>
#include <mutex>
#include <unordered_set>
#include <cstdint>
#include <string>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "heap_trace.h"  // ufc3_heap_trace::Load32

REXCVAR_DEFINE_BOOL(ufc3_trace_texload, false, "ufc3",
                    "Log the game's texture-from-memory loader (sub_82391990 / sub_82392168): arguments, DDS "
                    "header words and return codes (4K skin gate hunt, SCOPE-4k.md)");

REXCVAR_DEFINE_BOOL(ufc3_tex_scratch_spill, true, "ufc3",
                    "4K fighter skins: when the texture loader's decode scratch (sub_82395C08, width x height x 4 bytes: "
                    "64 MB for a 4096 skin) does not fit its game heap, take it from physical memory instead "
                    "(SCOPE-4k.md); false = the original behaviour (the skin is refused, the fighter build crashes)");

REX_EXTERN(__imp__sub_82391990);
REX_EXTERN(__imp__sub_82392168);
REX_EXTERN(__imp__sub_8236E658);
REX_EXTERN(__imp__sub_8236DE90);
REX_EXTERN(__imp__sub_82285010);
REX_EXTERN(__imp__sub_822851C0);

namespace ufc3_texload_trace {

inline std::string Peek(uint8_t *base, uint32_t p) {
  if (p < 0x40000000u || p >= 0xA0000000u)
    return "";
  std::string s = fmt::format(" [{:08X}:", p);
  for (int i = 0; i < 8; ++i)
    s += fmt::format(" {:08X}", ufc3_heap_trace::Load32(base, p + 4 * i));
  return s + "]";
}

inline void Log(const char *fn, uint8_t *base, const uint32_t r[8], uint32_t lr, int32_t ret) {
  static std::atomic<int> n{0};
  if (ret >= 0 && n.fetch_add(1) >= 400)
    return;
  std::string args;
  for (int i = 0; i < 8; ++i)
    args += fmt::format(" r{}={:08X}", 3 + i, r[i]);
  std::string peeks;
  for (int i = 0; i < 8; ++i)
    peeks += Peek(base, r[i]);
  REXLOG_INFO("[texload] {} lr {:08X} ret {:08X} ({}){} |{}", fn, lr, uint32_t(ret), ret, args, peeks);
}

}  // namespace ufc3_texload_trace

extern "C" REX_FUNC(sub_82391990) {
  if (!REXCVAR_GET(ufc3_trace_texload)) {
    __imp__sub_82391990(ctx, base);
    return;
  }
  const uint32_t r[8] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                         ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32};
  const uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_82391990(ctx, base);
  ufc3_texload_trace::Log("sub_82391990", base, r, lr, ctx.r3.s32);
}

extern "C" REX_FUNC(sub_82392168) {
  if (!REXCVAR_GET(ufc3_trace_texload)) {
    __imp__sub_82392168(ctx, base);
    return;
  }
  const uint32_t r[8] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                         ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32};
  const uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_82392168(ctx, base);
  ufc3_texload_trace::Log("sub_82392168", base, r, lr, ctx.r3.s32);
}

// sub_8236E658(width, height, levels, ?, usage, format, ?, ?) = the texture create the loader calls (lr 0x82391DD4):
// 52-byte header from the game allocator, sub_8236DE90 (header + base / mip sizes into the caller's stack), then the
// base and mip data through sub_82285010 (physical). Returns the texture or 0 (-> loader E_OUTOFMEMORY 0x8007000E).
extern "C" REX_FUNC(sub_8236E658) {
  if (!REXCVAR_GET(ufc3_trace_texload)) {
    __imp__sub_8236E658(ctx, base);
    return;
  }
  const uint32_t r[8] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                         ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32};
  const uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_8236E658(ctx, base);
  if (r[0] > 2048 || r[1] > 2048 || ctx.r3.u32 == 0)
    REXLOG_INFO("[texload] create {}x{} levels {} r6 {:08X} usage {:08X} format {:08X} r9 {:08X} r10 {:08X} lr {:08X} "
                "-> {:08X}",
                r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], lr, ctx.r3.u32);
}

// sub_8236DE90: texture header + sizes; stack args at caller sp +116 / +124 point to the base / mip byte counts.
extern "C" REX_FUNC(sub_8236DE90) {
  if (!REXCVAR_GET(ufc3_trace_texload)) {
    __imp__sub_8236DE90(ctx, base);
    return;
  }
  const uint32_t r[8] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                         ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32};
  const uint32_t sp = ctx.r1.u32;
  const uint32_t pbase = ufc3_heap_trace::Load32(base, sp + 116), pmip = ufc3_heap_trace::Load32(base, sp + 124);
  __imp__sub_8236DE90(ctx, base);
  if (r[1] > 2048 || r[2] > 2048)
    REXLOG_INFO("[texload] header r3 {:08X} {}x{} levels {} r7 {:08X} r8 {:08X} r9 {:08X} r10 {:08X} -> ret {:08X} "
                "base bytes {:08X} mip bytes {:08X}",
                r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], ctx.r3.u32,
                pbase ? ufc3_heap_trace::Load32(base, pbase) : 0, pmip ? ufc3_heap_trace::Load32(base, pmip) : 0);
}


// ---- 4K skin gate (job 3). Found with the trace above (runs fe4k_trace1-3): the loader sub_82391990 returns
// E_OUTOFMEMORY because sub_82395C08 (DDS decode into a 32-bit work image) asks sub_82285010 for width x height x 4
// bytes in game heap byte 0x81 (flags 0x24810000, call at 0x82395E9C): 16 MB for a 2048 skin fits, 64 MB for 4096 does
// not, and no physical request is ever made. Fix: only when that call fails, retry in physical memory (flags
// 0xBC800000, the texture-data path: the game heap's physical window, and above it with --ufc3_physical_spill) and
// remember the block; sub_822851C0 frees remembered blocks with the same physical flags. Nothing changes for any
// allocation that succeeds today.
namespace ufc3_tex_scratch {
constexpr uint32_t kScratchLr = 0x82395EA0;
constexpr uint32_t kPhysFlags = 0xBC800000u;
inline std::mutex g_mutex;
inline std::unordered_set<uint32_t> g_blocks;
inline std::atomic<bool> g_any{false};
}  // namespace ufc3_tex_scratch

// sub_82285010(size, flags): the game's allocator front (flags bit 31: physical sub_82284EB8; else heap byte 0x93 /
// 0x97 / 0x8C -> sub_823C76C8, other -> the game heap sub_82284758).
extern "C" REX_FUNC(sub_82285010) {
  const uint32_t size = ctx.r3.u32, flags = ctx.r4.u32, lr = uint32_t(ctx.lr);
  __imp__sub_82285010(ctx, base);
  if (ctx.r3.u32 == 0 && lr == ufc3_tex_scratch::kScratchLr && REXCVAR_GET(ufc3_tex_scratch_spill)) {
    ctx.r3.u64 = size;
    ctx.r4.u64 = ufc3_tex_scratch::kPhysFlags;
    __imp__sub_82285010(ctx, base);
    if (ctx.r3.u32) {
      std::lock_guard lock(ufc3_tex_scratch::g_mutex);
      ufc3_tex_scratch::g_blocks.insert(ctx.r3.u32);
      ufc3_tex_scratch::g_any.store(true);
    }
    REXLOG_INFO("[texload] decode scratch {:.2f} MB did not fit heap flags {:08X}: physical -> {:08X}",
                size / 1048576.0, flags, ctx.r3.u32);
  }
  if (REXCVAR_GET(ufc3_trace_texload) && size >= (4u << 20))
    REXLOG_INFO("[texload] alloc {:08X} ({:.2f} MB) flags {:08X} lr {:08X} -> {:08X}", size, size / 1048576.0, flags,
                lr, ctx.r3.u32);
}

// sub_822851C0(ptr, flags): the matching free; blocks taken by the retry above go back with their physical flags.
extern "C" REX_FUNC(sub_822851C0) {
  if (ufc3_tex_scratch::g_any.load(std::memory_order_relaxed) && ctx.r3.u32) {
    std::lock_guard lock(ufc3_tex_scratch::g_mutex);
    if (ufc3_tex_scratch::g_blocks.erase(ctx.r3.u32)) {
      ctx.r4.u64 = ufc3_tex_scratch::kPhysFlags;
      ufc3_tex_scratch::g_any.store(!ufc3_tex_scratch::g_blocks.empty());
    }
  }
  __imp__sub_822851C0(ctx, base);
}
