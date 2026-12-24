// PC startup for the PT5 guest. The three call sites live in config/functions.toml.
#pragma once

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include "first_run_save.h"
#include "ufc3_paths.h"

REXCVAR_DEFINE_BOOL(ufc3_pc_startup, true, "ufc3",
                    "Launcher Play: start at the opening movie and omit routine console notices");

namespace ufc3_boot {
inline std::atomic<bool> active{false};

inline bool StockIntro() {
  // Do not bypass the original sequence on overridden startup assets or a missing intro.
  const auto mods = rex::cvar::GetFlagByName("mods_root");
  std::error_code ec;
  if (!mods.empty()) {
    const auto dat = rex::to_path(mods) / "DAT";
    for (auto path : {"bik/logo_mov.bik", "mov/ufc_op.wmv", "menu/Dialogparam.dat"}) {
      if (std::filesystem::exists(dat / path, ec) || ec) return false;
    }
  }
  const auto root = ufc3_paths::GameDataRoot();
  if (root.empty()) return false;
  std::ifstream file(root / "DAT/mov/ufc_op.wmv", std::ios::binary | std::ios::ate);
  if (!file || file.tellg() != 43637691) return false;
  constexpr unsigned char asf[] = {0x30,0x26,0xb2,0x75,0x8e,0x66,0xcf,0x11,
                                   0xa6,0xd9,0x00,0xaa,0x00,0x62,0xce,0x6c};
  char header[sizeof(asf)];
  return file.seekg(0).read(header, sizeof(header)) && !std::memcmp(header, asf, sizeof(asf));
}

inline bool Notice(PPCRegister& id, PPCRegister& user, PPCRegister& options, uint32_t expected) {
  return active.load() && REXCVAR_GET(ufc3_pc_startup) &&
         id.u32 == expected && user.s32 == -1 && options.u32 == 0;
}
}  // namespace ufc3_boot

// Only the normal boot call. Type 0 chains to type 1 with the same continuation (3).
void ufc3_boot_movie(PPCRegister& type, PPCRegister& next) {
  char launcher[8]{};
  size_t length = 0;
  const bool play = getenv_s(&length, launcher, sizeof launcher, "UFC3_LAUNCHER") == 0 &&
                    length == 2 && launcher[0] == '1';
  const bool enable = type.u32 == 0 && next.u32 == 3 && REXCVAR_GET(ufc3_pc_startup) &&
                      play && ufc3_boot::StockIntro();
  ufc3_boot::active.store(enable);
  if (enable) type.s64 = 1;
}

// 7 -> 10, before device selection. No result is consumed by this OK-only notice.
bool ufc3_boot_icons(PPCRegister& id, PPCRegister& user, PPCRegister& options) {
  return ufc3_boot::Notice(id, user, options, 10099);
}

// The storage check has already selected the message. Keep 12027 (unavailable)
// and the first-run explanation. The guest still clears the handle and runs state 17.
bool ufc3_boot_replay(PPCRegister& id, PPCRegister& user, PPCRegister& options) {
  if (!ufc3_boot::Notice(id, user, options, 2026)) return false;
  using namespace ufc3_first_run;
  auto* base = REX_KERNEL_MEMORY()->virtual_membase();
  const auto sys = Load32(base, kSystemDataPtr);
  return sys && !(Load32(base, sys + kFlagsOffset) & 0x20);
}
