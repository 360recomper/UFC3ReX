// ufc3 - career length (FINDINGS-career-length.md): ufc3_career_fights = 48 (stock) / 96 / 144 / 192.
//
// - The loader sub_822E79D8 copies DAT/careermode/career_param.bin into P (r3): P+20 = years (12), P+24 = fights a
//   year (4), P+4 = 9999. After it returns, years = fights / 4 is written into P+20 when the table is stock-shaped;
//   every "career over" reader (sub_82304878, sub_822D7770, ...) takes the year count from there. 48 = no write.
// - Year awards: sub_8230BBF8 writes year-1 slot records (44 B) into three arrays (O+12 / O+16 / O+20, 20 slots
//   each = 880 B, the save keeps those 20) and a u16 array (O+24, 20 slots), no bounds check (O = [[G+8]+8]).
//   With the setting above 80 fights (20 years) the arrays are swapped for 64-slot ones right after the constructor
//   sub_8230B5B8 built them, so every reader keeps working on years 21..48 unchanged. The game's own save and load
//   (sub_8230B100 / sub_8230B1B0) still move slots 0..19 (save format unchanged); slots 20..63 go to
//   <user_data_root>/career_extra/aw_<key>.awx (key = the career sidecar's block hash) and come back after the
//   loader. A year past the arrays' size never writes (the whole sub_8230BBF8 call is skipped).
// - The news object's sub_8230E970 is a plain getter indexed by class/row, not by year: nothing to guard.
// - Before fight 48 / 96 (setting above that): the career save package is copied to ufc3-career-backup/.
// - ufc3_test_career_jump = N (test only): the clock jumps to fight N once the career is loaded.

#pragma once

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "career_cap.h"
#include "ufc3_paths.h"

REXCVAR_DEFINE_INT32(ufc3_career_fights, 48, "ufc3",
                     "Career length in fights: 48 (stock), 96, 144 or 192 (others round to a multiple of 4, 48..192)");
REXCVAR_DEFINE_INT32(ufc3_test_career_jump, 0, "ufc3",
                     "Test only: when a career is loaded, set the clock to this fight number (1-based; 0 = off)");

REXCVAR_DEFINE_BOOL(ufc3_test_career_quickwin, false, "ufc3",
                    "Test only: in a career fight the player gets every rating at 100 and the opponent stands idle "
                    "(pad 1 with no input); see career_director.h sub_82309B50");

REX_EXTERN(sub_8279C6C8);
REX_EXTERN(sub_8279D358);
REX_EXTERN(sub_8279D3B0);
REX_EXTERN(sub_8279CF88);
REX_EXTERN(sub_8279DD90);
REX_EXTERN(sub_8230A6D8);  // one 44 B award record -> initial value

namespace ufc3_career_len {

namespace cc = ufc3_career;

constexpr uint32_t kStockSlots = 20, kBigSlots = 64, kRec = 44, kGen = 0x8335D4A0;
constexpr int kExpandAbove = 80;  // fights; 20 years fit the stock arrays

struct State {
  uint32_t big_obj = 0;      // the history object whose arrays were swapped (0 = none)
  bool jump_done = false;
  bool warned_skip = false;
  uint32_t aw_key_pending_valid = 0;
  uint64_t aw_key = 0;
  int copied_at = -1;
  int pending_copy = -1;  // n0 whose copy waits for the save that follows the advance
};
inline State& G() {
  static State s;
  return s;
}

inline int Fights() {
  int v = REXCVAR_GET(ufc3_career_fights);
  if (v <= 48) return 48;
  v = (v + 2) / 4 * 4;
  return std::min(v, 192);
}

inline uint32_t Clock(uint8_t* base) {
  uint32_t g = cc::L32(base, kGen);
  return g ? cc::L32(base, g + 8) : 0;
}
inline uint32_t HistObj(uint8_t* base) {
  uint32_t c = Clock(base);
  return c ? cc::L32(base, c + 8) : 0;
}

// ---- 1. years --------------------------------------------------------------------------------------------------

// After sub_822E79D8 (r3 = P). Also re-arms the test jump for the career that is starting.
inline void AfterLoader(PPCContext&, uint8_t* base, uint32_t p) {
  G().jump_done = false;
  G().copied_at = -1;
  G().pending_copy = -1;
  int fights = Fights();
  if (fights == 48 || !p) return;
  if (cc::L32(base, p + 4) != 9999 || cc::L32(base, p + 24) != 4) {
    REXLOG_WARN("[career] length: career_param is not stock-shaped; ufc3_career_fights ignored");
    return;
  }
  cc::S32(base, p + 20, uint32_t(fights / 4));
  REXLOG_INFO("[career] length: {} fights ({} years)", fights, fights / 4);
}

// ---- 2. year awards past the stock arrays ----------------------------------------------------------------------

inline uint32_t HeapAlloc(PPCContext& ctx, uint8_t* base, uint32_t size) {
  PPCContext c = ctx;
  sub_8279C6C8(c, base);
  uint32_t saved = c.r3.u32;
  c = ctx;
  c.r3.u64 = 6;
  sub_8279D358(c, base);
  c = ctx;
  sub_8279D3B0(c, base);
  bool big = c.r3.s32 != 0;  // the game's own two-way allocation (same size either way)
  c = ctx;
  c.r4.s64 = 2;
  if (big) {
    c.r3.u64 = size;
    sub_8279CF88(c, base);
  } else {
    c.r3.u64 = (size + 15) / 16;
    sub_8279DD90(c, base);
  }
  uint32_t p = c.r3.u32;
  c = ctx;
  c.r3.u64 = saved;
  sub_8279D358(c, base);
  return p;
}

inline void InitSlots(PPCContext& ctx, uint8_t* base, uint32_t o, uint32_t from) {
  for (uint32_t arr = 12; arr <= 20; arr += 4) {
    uint32_t a = cc::L32(base, o + arr);
    for (uint32_t k = from; k < kBigSlots; ++k) {
      PPCContext c = ctx;
      c.r3.u64 = a + k * kRec;
      sub_8230A6D8(c, base);
    }
  }
  uint32_t w = cc::L32(base, o + 24);
  for (uint32_t k = from; k < kBigSlots; ++k) cc::S16(base, w + k * 2, 0xFFFF);
}

// After sub_8230B5B8 (o = the object it built).
inline void AfterHistoryCtor(PPCContext& ctx, uint8_t* base, uint32_t o) {
  State& s = G();
  s.big_obj = 0;
  if (!o || Fights() <= kExpandAbove) return;
  uint32_t a[3], w;
  for (auto& x : a) {
    x = HeapAlloc(ctx, base, kBigSlots * kRec);
    if (!x) return;
    std::memset(base + x, 0, kBigSlots * kRec);
  }
  w = HeapAlloc(ctx, base, kBigSlots * 2);
  if (!w) return;
  std::memset(base + w, 0, kBigSlots * 2);
  for (int i = 0; i < 3; ++i) cc::S32(base, o + 12 + 4 * i, a[i]);
  cc::S32(base, o + 24, w);
  InitSlots(ctx, base, o, 0);
  s.big_obj = o;
  REXLOG_INFO("[career] length: year awards hold {} years", kBigSlots);
}

// Before sub_8230BBF8 (r3 = the history object). True = skip the call: the year is past the arrays.
inline bool BeforeAwards(PPCContext& ctx, uint8_t* base) {
  uint32_t o = ctx.r3.u32, c = Clock(base);
  if (!o || !c) return false;
  int32_t idx = int32_t(cc::L32(base, c + 172)) - 1;
  uint32_t cap = (o == G().big_obj) ? kBigSlots : kStockSlots;
  if (idx < int32_t(cap)) return false;
  base[o + 32] = 0;  // the original's first store (flag byte)
  if (!G().warned_skip) {
    G().warned_skip = true;
    REXLOG_WARN("[career] year {} awards not recorded: the arrays hold {} years", idx + 1, cap);
  }
  return true;
}

inline std::filesystem::path AwardPath(uint64_t key) {
  char name[40];
  std::snprintf(name, sizeof name, "aw_%016llx.awx", static_cast<unsigned long long>(key));
  return cc::SidecarDir() / name;
}

// After the career save writer (the key is the hash of the block as it went to disk, as the CEX1 sidecar's).
inline void SaveAwards(uint8_t* base, uint32_t obj) {
  uint32_t o = G().big_obj;
  if (!o || o != HistObj(base)) return;
  uint32_t d = cc::L32(base, obj + 56);
  if (!d) return;
  std::vector<uint8_t> out = {'A', 'W', 'X', '1', 0, 0, 0, uint8_t(kBigSlots)};
  for (int i = 0; i < 3; ++i) {
    uint32_t a = cc::L32(base, o + 12 + 4 * i);
    out.insert(out.end(), base + a + kStockSlots * kRec, base + a + kBigSlots * kRec);
  }
  uint32_t w = cc::L32(base, o + 24);
  out.insert(out.end(), base + w + kStockSlots * 2, base + w + kBigSlots * 2);
  std::error_code ec;
  std::filesystem::create_directories(cc::SidecarDir(), ec);
  auto path = AwardPath(cc::SaveKey(base, d));
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
  std::vector<std::filesystem::directory_entry> files;
  for (auto& de : std::filesystem::directory_iterator(cc::SidecarDir(), ec))
    if (de.is_regular_file() && de.path().extension() == ".awx") files.push_back(de);
  if (int(files.size()) > cc::kKeepSidecars) {
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return a.last_write_time() > b.last_write_time(); });
    for (size_t i = cc::kKeepSidecars; i < files.size(); ++i) std::filesystem::remove(files[i].path(), ec);
  }
  REXLOG_INFO("[career] save: year awards past {} -> {}", kStockSlots, path.string());
}

// Before the career save loader: the key of the block it will read.
inline void ArmAwards(uint8_t* base, uint32_t obj) {
  State& s = G();
  s.aw_key_pending_valid = 0;
  uint32_t d = cc::LoadBlock(base, obj);
  if (!d) return;
  s.aw_key = cc::SaveKey(base, d);
  s.aw_key_pending_valid = 1;
}

// After the loader: slots 20.. back from the sidecar (missing file = empty years).
inline void LoadAwards(PPCContext& ctx, uint8_t* base) {
  State& s = G();
  uint32_t o = s.big_obj;
  if (!o || o != HistObj(base)) return;
  InitSlots(ctx, base, o, kStockSlots);
  if (!s.aw_key_pending_valid) return;
  s.aw_key_pending_valid = 0;
  std::vector<uint8_t> f = cc::ReadFile(AwardPath(s.aw_key));
  const size_t per = size_t(kBigSlots - kStockSlots), need = 8 + per * (3 * kRec + 2);
  if (f.size() != need || std::memcmp(f.data(), "AWX1", 4) || f[7] != kBigSlots) {
    REXLOG_INFO("[career] load: no year awards past {} for this save ({})", kStockSlots, f.empty() ? "no file" : "bad file");
    return;
  }
  size_t off = 8;
  for (int i = 0; i < 3; ++i) {
    uint32_t a = cc::L32(base, o + 12 + 4 * i);
    std::memcpy(base + a + kStockSlots * kRec, &f[off], per * kRec);
    off += per * kRec;
  }
  uint32_t w = cc::L32(base, o + 24);
  std::memcpy(base + w + kStockSlots * 2, &f[off], per * 2);
  REXLOG_INFO("[career] load: year awards past {} restored", kStockSlots);
}

// ---- 3. test jump ----------------------------------------------------------------------------------------------

inline void ApplyJump(uint8_t* base, bool always) {
  int n = REXCVAR_GET(ufc3_test_career_jump);
  if (n <= 0) return;
  State& s = G();
  if (!always && s.jump_done) return;
  uint32_t c = Clock(base);
  if (!c) return;
  uint32_t year = uint32_t(n - 1) / 4, fight = uint32_t(n - 1) % 4;
  cc::S32(base, c + 172, year);
  cc::S32(base, c + 168, fight);
  s.jump_done = true;
  REXLOG_INFO("[career] test jump to fight {} (year {})", n, year);
}

// Before the "career over" check / the warnings: a new career (no save load) gets its jump here.
inline void BeforeClockReader(PPCContext&, uint8_t* base) { ApplyJump(base, false); }

// After the career save loader: the clock is the save's, jump over it.
inline void AfterCareerLoad(PPCContext& ctx, uint8_t* base) {
  LoadAwards(ctx, base);
  ApplyJump(base, true);
}

// ---- 4. safety copy before fight 48 / 96 -------------------------------------------------------------------------

// After the clock advance (sub_822E1430): the next fight is 48 or 96 of a longer career.
inline void DoCopy(int n0);
// After a save package was committed: the copy waits for the save written after fight 47's result (the state to
// restore for replaying fight 48), not the one that came before it.
inline void OnSaveCommitted(const std::filesystem::path& dir) {
  if (G().pending_copy < 0) return;
  std::error_code ec;
  bool career = false;
  for (auto& file : std::filesystem::directory_iterator(dir, ec)) {
    std::string nm = file.path().filename().string();
    for (auto& ch : nm) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    if (nm.rfind("CARO", 0) == 0) career = true;
  }
  if (!career) return;
  int n0 = G().pending_copy;
  G().pending_copy = -1;
  DoCopy(n0);
}

inline void AfterAdvance(PPCContext&, uint8_t* base) {
  int fights = Fights();
  if (fights <= 48) return;
  uint32_t c = Clock(base);
  if (!c) return;
  int n0 = int(cc::L32(base, c + 172)) * 4 + int(cc::L32(base, c + 168));
  if ((n0 != 47 && n0 != 95) || n0 + 1 >= fights || G().copied_at == n0) return;
  G().copied_at = n0;
  G().pending_copy = n0;
  ufc3_paths::g_save_committed_hook = &OnSaveCommitted;
}

inline void DoCopy(int n0) {
  namespace fs = std::filesystem;
  std::error_code ec;
  int copied = 0;
  char stamp[32];
  std::time_t t = std::time(nullptr);
  std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&t));
  for (auto& x : fs::directory_iterator(ufc3_paths::UserDataRoot(), ec)) {
    if (!x.is_directory()) continue;
    for (auto& title : fs::directory_iterator(x.path(), ec)) {
      fs::path saves = title.path() / "00000001";
      if (!fs::is_directory(saves, ec)) continue;
      for (auto& pkg : fs::directory_iterator(saves, ec)) {
        if (!pkg.is_directory()) continue;
        bool career = false;
        for (auto& file : fs::directory_iterator(pkg.path(), ec)) {
          std::string nm = file.path().filename().string();
          for (auto& ch : nm) ch = char(std::toupper(static_cast<unsigned char>(ch)));
          if (nm.rfind("CARO", 0) == 0) career = true;
        }
        if (!career) continue;
        fs::path dst = title.path() / "ufc3-career-backup" /
                       (pkg.path().filename().string() + "-before-fight-" + std::to_string(n0 + 1) + "-" + stamp);
        fs::create_directories(dst, ec);
        fs::copy(pkg.path(), dst, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec) REXLOG_WARN("[career] safety copy of {} failed: {}", pkg.path().string(), ec.message());
        else {
          ++copied;
          REXLOG_INFO("[career] safety copy before fight {}: {}", n0 + 1, dst.string());
        }
      }
    }
  }
  if (!copied) REXLOG_WARN("[career] safety copy before fight {}: no career save folder found", n0 + 1);
}

}  // namespace ufc3_career_len
