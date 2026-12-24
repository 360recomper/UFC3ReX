#include "fighter_memory.h"
#include <array>
#include <cstdlib>
#include <cstring>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

REXCVAR_DEFINE_INT32(ufc3_fighter_memory_mb, 0, "ufc3",
    "Per-corner physical graphics MiB (0 stock, 32/64/128 expanded, restart required)");
REXCVAR_DEFINE_INT32(ufc3_fighter_virtual_limit_mb, 0, "ufc3",
    "Optional ceiling on extra guest virtual backing in MiB (0 unlimited, restart required)");

namespace fighter_memory {
namespace {
using U = uint32_t;
constexpr U MiB = 1u << 20, audio = 21 * MiB, logical = 355 * MiB;
// UFC 2002 left only 29 physical pages for a 32-page stage request.
// Draw a small margin from the expanded remainder, never a fighter slot.
constexpr U stageExtraKiB = 1024;
constexpr U gameRows = 0x833cedf8, graphicsRows = 0x8335a8c0;
using Plan = std::array<U, 28>;
// Owned by guest boot. The guest table and backing have the same lifetime as
// the kernel memory object. Only route during this one construction call.
struct Layout {
  Plan cpu{}, gpu{};
  U slot = 0, physical = 0, gfx = 0, prefix = 0, bytes = 0;
  U arena = 0, first = 0, resume = 0;
  bool routing = false;
};
Layout layout;
U Read(const uint8_t* base, U addr) {
  U x;
  std::memcpy(&x, base + addr, sizeof(x));
  return __builtin_bswap32(x);
}
void Write(uint8_t* base, U addr, U v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + addr, &v, sizeof(v));
}
// Decode the sparse (index, KiB) tables like sub_82ED9930, without touching
// guest state. Verify the complete result again when the guest constructs it.
bool Decode(const uint8_t* base, U addr, U count, Plan& out) {
  out[27] = UINT32_MAX;
  for (U i = 0; i < count; ++i) {
    U index = Read(base, addr + 8*i);
    U size = Read(base, addr + 8*i + 4);
    if (index >= 27 || out[index] || size > 256*1024) return false;
    out[index] = size;
  }
  return true;
}
U Sum(const Plan& plan, U count) {
  U total = 0;
  for (U i = 0; i < count; ++i) total += plan[i];
  return total;
}
bool Inspect(const uint8_t* base, U p, Layout& l) {
  if (Read(base,p+8) != 28 || Read(base,p+20) != 205*MiB || Read(base,p+24) != 275*MiB ||
      !Decode(base,0x821625d0,26,l.cpu) || !Decode(base,0x821625d0+344,25,l.gpu)) return false;
  if (l.cpu[8] != audio/1024 || l.cpu[19] != 4480 || l.cpu[20] != 4480 ||
      l.gpu[17] != 47*1024 || l.gpu[19] != 14848 || l.gpu[20] != 14848) return false;
  l.gfx = (200 + 2*l.slot)*MiB;
  l.physical = 480*MiB - l.gfx;
  // Omit the physical prefix from the virtual allocation. For 128, splice
  // heap 8 out instead and continue at the exact same virtual cursor.
  l.prefix = l.slot == 128 ? audio : Sum(l.cpu,19)*1024;
  if (Sum(l.cpu,27) + 2*(16384-4480) + 49153 > logical/1024 ||
      Sum(l.gpu,27) + stageExtraKiB + 2*(l.slot*1024-14848) + 39937 > l.gfx/1024 ||
      l.prefix + 512 > l.physical) return false;
  l.bytes = logical - l.prefix;
  return true;
}
// After physical initialization a partial rollback would overlap active heaps.
void Require(bool ok, const char* check) {
  if (ok) return;
  REXLOG_ERROR("[s1mem] unsafe layout at {}. Stop before loading assets. Restart with stock settings.", check);
  std::abort();
}
void Patch(uint8_t* base, U addr, Plan& plan, U size) {
  for (U i = 0; i < 28; ++i) Require(Read(base,addr+4*i) == plan[i], "plan");
  plan[19] = plan[20] = size;
  Write(base,addr+76,size);
  Write(base,addr+80,size);
}
} // namespace

void Prepare(uint8_t* base, U p) {
  Layout l;
  l.slot = REXCVAR_GET(ufc3_fighter_memory_mb);
  if (!l.slot) return;
  Require(!layout.arena, "duplicate boot");
  if ((l.slot != 32 && l.slot != 64 && l.slot != 128) || !Inspect(base,p,l)) {
    REXLOG_WARN("[s1mem] unsupported request or layout, keeping stock");
    return;
  }
  const int cap = REXCVAR_GET(ufc3_fighter_virtual_limit_mb);
  auto* heap = rex::system::kernel_memory()->LookupHeap(0x40000000u);
  using namespace rex::memory;
  const U commit = (l.bytes + 65535u) & ~65535u;
  if (!heap || (cap > 0 && commit > uint64_t(cap)*MiB) ||
      !heap->Alloc(commit,65536,kMemoryAllocationReserve|kMemoryAllocationCommit,
                   kMemoryProtectRead|kMemoryProtectWrite,false,&l.arena) || !l.arena) {
    REXLOG_WARN("[s1mem] virtual backing unavailable ({} KiB), keeping stock", commit/1024);
    return;
  }
  Require(l.arena >= 0x40000000 && uint64_t(l.arena)+commit <= 0x80000000, "virtual range");
  layout = l;
  Write(base,p+20,l.gfx);
  Write(base,p+24,l.physical);
  REXLOG_INFO("[s1mem] profile {} physical {}+{} MiB virtual {:08X} {} KiB",
              l.slot,l.physical/MiB,l.gfx/MiB,l.arena,commit/1024);
}

void Game(uint8_t* base, U first, U end, U addr, U count) {
  auto& l = layout;
  if (!l.arena) return;
  Require(count == 28 && first >= 0xa0000000 && end > first && end <= 0xc0000000 &&
          end-first >= l.prefix && end-first <= l.physical && !(first&15), "physical game range");
  l.first = first;
  Patch(base,addr,l.cpu,16384);
  l.routing = true;
}
void Route(U index, uint64_t& start, uint64_t& cursor, uint64_t& words) {
  auto& l = layout;
  if (!l.routing) return;
  if (index == (l.slot == 128 ? 0u : 19u)) {
    Require(cursor == l.first+(index ? l.prefix : 0), "prefix");
    start = cursor = l.arena;
    words = (l.bytes-512)/4;
  }
  if (l.slot == 128 && index == 8) {
    l.resume = U(cursor);
    cursor = l.first;
  }
  if (l.slot == 128 && index == 9) {
    Require(cursor == l.first+audio && l.resume, "audio cursor");
    cursor = l.resume;
  }
}
void ConfirmGame(uint8_t* base) {
  auto& l = layout;
  if (!l.arena) return;
  l.routing = false;
  U table = Read(base,gameRows);
  Require(table != 0, "game table");
  U v = l.arena, p = l.first;
  for (U i = 0; i < 28; ++i) {
    U row = table+44*i, lo = Read(base,row), hi = Read(base,row+4);
    U& next = (l.slot == 128 ? i == 8 : i < 19) ? p : v;
    Require(lo == next && hi >= lo && (i==27 ? hi == l.arena+l.bytes-512 : hi-lo == l.cpu[i]*1024), "game row");
    next = hi;
  }
  U lo = Read(base,table+44*8);
  auto* mem = rex::system::kernel_memory();
  U phys = mem->GetPhysicalAddress(lo);
  Require(phys <= 512*MiB-audio && mem->GetPhysicalAddress(lo+audio-1) == phys+audio-1, "audio translation");
  REXLOG_INFO("[s1mem] game rows verified, corners 16 MiB, heap 8 {:08X} physical {:08X} 21 MiB",lo,phys);
}
void Graphics(uint8_t* base, U addr) {
  auto& l = layout;
  if (!l.arena) return;
  U size = Read(base,graphicsRows-32);
  Require(Read(base,graphicsRows-28)==28 && size <= l.gfx && size >= l.gfx-MiB, "graphics window");
  Patch(base,addr,l.gpu,l.slot*1024);
  l.gpu[17] += stageExtraKiB;
  Write(base,addr+17*4,l.gpu[17]);
}
void ConfirmGraphics(uint8_t* base) {
  auto& l = layout;
  if (!l.arena) return;
  U end = 0;
  for (U i=0; i<28; ++i) {
    U row = graphicsRows+64*i, lo = Read(base,row+4), hi = Read(base,row+8);
    if (!l.gpu[i] && !lo && !hi) continue; // unassigned window
    Require(hi >= lo && hi <= 512*MiB && (!end || lo == end) &&
            (i==27 ? hi-lo >= 39*MiB : hi-lo == l.gpu[i]*1024), "graphics row");
    end = hi;
  }
  REXLOG_INFO("[s1mem] graphics rows verified, corners {} MiB, stage {} KiB, end {:08X}", l.slot,l.gpu[17],end);
}
} // namespace fighter_memory
