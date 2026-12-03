// ufc3 - referee slot 502 (cut from the disc: no model, name pool "" / "CHARACTER") as a real UFC referee,
// when the mod pack brings his data (Big John McCarthy: chara/502/502.pac, names, fhei row, list pictures).
//
// How the exhibition venue/referee screen (vtable 0x82107DC0, the screen venues.h also hooks) handles referees
// (FINDINGS-ref-bigjohn.md section 2 + 2026-11-10 section):
// - Referee cursor at screen +1464. UFC list = 7 entries: 0 "Any", 1..6 = table 0x82107C38 {500, 501, 503, 504,
//   505, 506}; the table's 7th entry 507 (PRIDE) is cursor 7, used only on the PRIDE screen (forced there).
//   Input (sub_8299B9C0) steps the cursor and wraps it at 7.
// - Per cursor slot k = 0..7 the screen holds a name (UTF-16BE, 64 bytes at +952 + 64k, filled at enter by
//   sub_8299C4B0(screen, dst, ref id) from the generic.ytx name pool), a thumbnail texture record (+1468 + 8k,
//   exhRefThumb.pac ref%02d.dds) and a Bink clip ref%02d.bik (sub_8299B958(screen, k), element 461).
// - The strip of 9 thumbnails (sub_8299B720) shows slots (cursor + i - 4) mod 7.
// - The pick (sub_8299B848): cursor 0 = table[rand() % 6], else table[cursor - 1]. Confirm (sub_829C3180 and two
//   other paths) forces 507 in PRIDE and stores id * 100 in the match settings +0xA1D0.
//
// What this does on a UFC (not PRIDE) screen, only when active (see Active()):
// - The list gets an 8th entry, cursor 7 = ref 502: the input wrap is fixed after the stock handler (7 <-> 0 and
//   0 -> 7, via ufc3_ref::PostInput from venues.h's sub_8299B9C0 hook); slot 7's name (unused on a UFC screen) is
//   refilled from ref id 502; the strip is drawn mod 8 with our own thumbnail record for slot 7
//   (<mods>/DAT/menu/Textures/exh/ref502_thumb.dds, loaded and freed with the stock ones from venues.h's
//   sub_8299D070 / sub_8299CE00 hooks); clip 7 plays ref08.bik (<mods>/DAT/bik/ref08.bik). The menu stores only
//   the clip name's FNV-1 hash and finds the file through static_x.mpc /root/sys/movielist, so the pack's movielist
//   must list ref08.bik (tools/ref_bigjohn/movielist.py, make_overlay.py); without it the old clip stays.
// - The pick: cursor 7 = 502, "Any" = one of {500, 501, 503, 504, 505, 506, 502} (rand() % 7).
// PRIDE screens, other modes (event, career: fight records map 502 -> 500) and the random-ref pick outside this
// screen (sub_82309548) stay stock. Without the pack (no marker, or no 502 files) everything here passes through.
//
// Voice (Wwise state group `referee` 1A5D4923, FINDINGS-buffer-bigjohn.md): sub_82B44A28(obj, ref id) stores the
// index id - 500 (502 -> -1) and sub_82C4FC58(index) sets the state through sub_827D6F10(sound obj, 218, state):
// index 0..5 = the six UFC referees, PRIDE mode = pride_referee, anything else (502) = state 0 = no line. With the
// pack, ref 502 gets the state big_john_mccarthy (C5A4CD15), whose leaves tools/ref_bigjohn/ref_audio.py adds:
// Buffer's ref intro line (66F9183D) and his own voice (sound.pck bank 6D0564EC). The index at obj+548 stays -1
// (stock). sub_822CF4A0 also calls sub_82C4FC58 with a raw id (+1644, default 500): 502 there is mapped too.
//
// --ufc3_trace_referee logs the screen, the pick, wrap fixes and clip swaps.
// --ufc3_ref_test_start=502 (self-tests): the first UFC venue screen starts with the referee cursor on 502.

#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "mod_pack.h"

REXCVAR_DEFINE_BOOL(ufc3_ref_502, true, "ufc3",
                    "Referee 502 (mod pack: Big John McCarthy) on the exhibition referee list and in 'Any'");
REXCVAR_DEFINE_BOOL(ufc3_trace_referee, false, "ufc3", "Log the referee list, pick, wrap fixes and clips");
REXCVAR_DEFINE_INT32(ufc3_ref_test_start, 0, "ufc3",
                     "Self-tests: the first UFC venue screen starts with the referee cursor on this referee id (502)");

REX_EXTERN(__imp__sub_8299B848);  // referee id of the cursor
REX_EXTERN(__imp__sub_8299B720);  // referee thumbnail strip
REX_EXTERN(__imp__sub_8299B958);  // play ref%02d.bik for a list slot
REX_EXTERN(sub_8299B720);
REX_EXTERN(sub_8299B958);
REX_EXTERN(sub_8299C4B0);  // name of a referee id -> 64-byte UTF-16 buffer
REX_EXTERN(sub_827A87D0);  // rand()
REX_EXTERN(sub_82757F60);  // new texture object (96 bytes)
REX_EXTERN(sub_8277E068);  // record handle for a texture (out, handle table, texture)
REX_EXTERN(sub_8279C6C8);  // current texture memory pool
REX_EXTERN(sub_8279D358);  // set texture memory pool
REX_EXTERN(sub_82748FE0);  // deferred texture destroy (queue, texture)
REX_EXTERN(sub_822841B0);  // release a record's handle
REX_EXTERN(__imp__sub_82B44A28);  // fight scene: set the referee (obj, ref id) -> index at +548, voice state
REX_EXTERN(__imp__sub_82C4FC58);  // set the Wwise `referee` state from an index
REX_EXTERN(sub_827D6F10);         // game's SetState(sound obj, group index, state)

namespace ufc3_ref {

constexpr uint32_t kScreenVt = 0x82107DC0;
constexpr uint32_t kCount = 224, kCursor = 1464, kNames = 952, kRecs = 1468, kPhase = 208;
constexpr uint32_t kStockTable = 0x82107C38;   // {500, 501, 503, 504, 505, 506, 507}
constexpr uint32_t kStripElems = 0x82107CAC;   // 9 element ids of the strip
constexpr uint32_t kHandleTable = 0x833C82FC;  // [ ] = texture handle table
constexpr uint32_t kTexReleaser = 0x833C8104;  // [ ] = deferred texture destroy queue
constexpr int kStock = 7, kOurs = 8, kSlot = 7, kId = 502, kClip = 8;
constexpr const char* kThumbFile = "DAT/menu/Textures/exh/ref502_thumb.dds";
constexpr const char* kClipFile = "DAT/bik/ref08.bik";
constexpr const char* kPacFile = "DAT/chara/502/502.pac";
constexpr int kAny[7] = {500, 501, 503, 504, 505, 506, 502};
constexpr uint32_t kVoiceState = 0xC5A4CD15;   // FNV-1("big_john_mccarthy")
constexpr uint32_t kRefGroupIndex = 218;       // sub_82C4FC58's state group argument (`referee`)
constexpr uint32_t kSoundRoot = 0x833DFA84;    // [ ] + 72 = the sound object sub_82C4FC58 passes
constexpr uint32_t kPrideModeByte = 0x83541FE0 + 0x32922;   // 1 / 2 = PRIDE (sub_82C4FC58's own test)

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
inline void S32(uint8_t* base, uint32_t a, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + a, &v, 4);
}
inline bool Trace() { return REXCVAR_GET(ufc3_trace_referee); }
// The last referee pick on the venue screen (sub_8299B848): was the cursor on "Any"? venues.h's confirm reads it
// for the era venues' default referee (venues.txt default_ref).
inline uint32_t g_picks = 0;
inline bool g_pick_any = false;
inline int Mod(int a, int n) { return ((a % n) + n) % n; }

inline std::filesystem::path ModsRoot() { return rex::to_path(rex::cvar::GetFlagByName("mods_root")); }

// The pack marker plus all three files (model, thumbnail, clip): otherwise the list stays stock.
inline bool Active() {
  static int state = -1;
  if (state < 0) {
    state = 0;
    std::string why;
    if (!REXCVAR_GET(ufc3_ref_502)) why = "ufc3_ref_502 = false";
    else if (!ufc3_pack::Active()) why = "stock mode (no mod pack marker)";
    else
      for (const char* f : {kPacFile, kThumbFile, kClipFile})
        if (!std::filesystem::exists(ModsRoot() / f)) why += std::string(why.empty() ? "missing " : ", ") + f;
    state = why.empty() ? 1 : 0;
    REXLOG_INFO("[referee] slot 502 {}", state ? "on: 8-entry UFC referee list, in 'Any'" : "off (" + why + ")");
  }
  return state == 1;
}

inline bool IsScreen(uint8_t* base, uint32_t m) { return m && L32(base, m) == kScreenVt; }

// UFC screen in our 8-entry mode. PRIDE = 1 venue entry (venues.h's rolling window sets the count to 9 while it
// works on a PRIDE screen with extra venues, so its own flag is asked first).
inline bool VenuesPrideScreen(uint32_t m);   // venues.h
inline bool Ours(uint8_t* base, uint32_t m) {
  if (!IsScreen(base, m) || !Active()) return false;
  return !VenuesPrideScreen(m) && L32(base, m + kCount) != 1;
}

// vt[off](m, r4, r5, r6) on the screen object.
inline void CallVt(PPCContext& ctx, uint8_t* base, uint32_t m, uint32_t off, uint32_t r4, uint32_t r5, uint32_t r6) {
  PPCContext saved = ctx;
  ctx.r3.u64 = m;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  ctx.r6.s64 = int32_t(r6);
  ctx.ctr.u64 = L32(base, L32(base, m) + off);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  ctx = saved;
}

// ---- our thumbnail record ----
struct Thumb {
  uint32_t rec = 0, buf = 0, owner = 0;
  bool loaded = false;
};
inline Thumb g_thumb;

inline uint32_t ThumbRecord(uint8_t* base) {
  if (!g_thumb.rec) {
    g_thumb.rec = REX_KERNEL_MEMORY()->SystemHeapAlloc(8);
    if (g_thumb.rec) {
      S32(base, g_thumb.rec, 0xFFFF);
      S32(base, g_thumb.rec + 4, 0);
    }
  }
  return g_thumb.rec;
}

// After the stock loader's phase 2 -> 3 (its own textures in), as venues.h loads the venue pictures.
inline void LoadThumb(PPCContext& ctx, uint8_t* base, uint32_t m) {
  if (!Ours(base, m) || g_thumb.loaded || !ThumbRecord(base)) return;
  std::ifstream f(ModsRoot() / kThumbFile, std::ios::binary);
  std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (bytes.size() < 128 || std::memcmp(bytes.data(), "DDS ", 4) != 0) {
    REXLOG_WARN("[referee] {} unreadable", kThumbFile);
    return;
  }
  uint32_t buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(uint32_t(bytes.size()));
  if (!buf) return;
  std::memcpy(base + buf, bytes.data(), bytes.size());
  PPCContext c = ctx;
  c.r3.u64 = 0;
  sub_82757F60(c, base);
  uint32_t tex = c.r3.u32;
  if (!tex) {
    REX_KERNEL_MEMORY()->SystemHeapFree(buf);
    return;
  }
  c = ctx;
  c.r3.u64 = g_thumb.rec;
  c.r4.u64 = L32(base, kHandleTable);
  c.r5.u64 = tex;
  sub_8277E068(c, base);
  S32(base, g_thumb.rec + 4, tex);
  c = ctx;
  sub_8279C6C8(c, base);
  uint32_t old = c.r3.u32;
  c = ctx;
  c.r3.u64 = 27;
  sub_8279D358(c, base);
  {
    PPCContext saved = ctx;   // tex->vt[+12](tex, 0, data, size, 0, 1): the stock loader's call
    ctx.r3.u64 = tex;
    ctx.r4.u64 = 0;
    ctx.r5.u64 = buf;
    ctx.r6.u64 = bytes.size();
    ctx.r7.u64 = 0;
    ctx.r8.u64 = 1;
    ctx.ctr.u64 = L32(base, L32(base, tex) + 12);
    REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
    ctx = saved;
  }
  c = ctx;
  c.r3.u64 = old;
  sub_8279D358(c, base);
  g_thumb.buf = buf;
  g_thumb.loaded = true;
  g_thumb.owner = m;
  if (Trace())
    REXLOG_INFO("[referee] thumb @{:08X} = {:08X} {:08X} ({} bytes)", g_thumb.rec, L32(base, g_thumb.rec), tex,
                bytes.size());
}

inline void FreeThumb(PPCContext& ctx, uint8_t* base, uint32_t m) {
  if (!g_thumb.loaded || g_thumb.owner != m) return;
  PPCContext c = ctx;
  c.r3.u64 = L32(base, kTexReleaser);
  c.r4.u64 = L32(base, g_thumb.rec + 4);
  sub_82748FE0(c, base);
  c = ctx;
  c.r3.u64 = g_thumb.rec;
  sub_822841B0(c, base);
  S32(base, g_thumb.rec, 0xFFFF);
  S32(base, g_thumb.rec + 4, 0);
  if (g_thumb.buf) REX_KERNEL_MEMORY()->SystemHeapFree(g_thumb.buf);
  g_thumb.buf = 0;
  g_thumb.loaded = false;
  g_thumb.owner = 0;
  if (Trace()) REXLOG_INFO("[referee] thumb released {:08X}", m);
}

inline void ShowCursorEntry(PPCContext& ctx, uint8_t* base, uint32_t m) {
  uint32_t c = L32(base, m + kCursor);
  for (uint32_t el : {3u, 8u}) CallVt(ctx, base, m, 124, el, m + kNames + 64 * c, 0);   // name elements
  PPCContext k = ctx;
  k.r3.u64 = m;
  sub_8299B720(k, base);
  k = ctx;
  k.r3.u64 = m;
  k.r4.u64 = c;
  sub_8299B958(k, base);
}

// After the screen's enter (sub_8299C678): slot 7's name = ref 502's; test start; ref08 if the cursor sits on 7.
inline void Enter(PPCContext& ctx, uint8_t* base, uint32_t m) {
  if (!Ours(base, m)) return;
  PPCContext c = ctx;
  c.r3.u64 = m;
  c.r4.u64 = m + kNames + 64 * kSlot;
  c.r5.u64 = kId;
  sub_8299C4B0(c, base);
  static bool test_used = false;
  bool redraw = L32(base, m + kCursor) == kSlot;
  if (REXCVAR_GET(ufc3_ref_test_start) == kId && !test_used) {
    test_used = true;
    S32(base, m + kCursor, kSlot);
    redraw = true;
    REXLOG_INFO("[referee] test start: referee cursor on {}", kId);
  }
  if (redraw) ShowCursorEntry(ctx, base, m);
  if (Trace()) {
    std::string name;
    for (int i = 0; i < 31; ++i) {
      char ch = char(base[m + kNames + 64 * kSlot + 2 * i + 1]);
      if (!ch) break;
      name += ch;
    }
    REXLOG_INFO("[referee] screen {:08X}: 8 UFC entries, slot 7 = '{}', cursor {}", m, name, L32(base, m + kCursor));
  }
}

// Restore from a remembered cursor (sub_8299C188) set the strip and names but not the clip.
inline void Restored(PPCContext& ctx, uint8_t* base, uint32_t m) {
  if (Ours(base, m) && L32(base, m + kCursor) == kSlot) {
    PPCContext k = ctx;
    k.r3.u64 = m;
    k.r4.u64 = kSlot;
    sub_8299B958(k, base);
  }
}

inline uint32_t PreInput(uint8_t* base, uint32_t m) { return IsScreen(base, m) ? L32(base, m + kCursor) : 0; }

// The stock handler wraps the referee cursor at 7: with 8 entries 6 -> 0 means 6 -> 7, 7 -> 1 means 7 -> 0 and
// 0 -> 6 means 0 -> 7. The end-of-scroll redraw reads the cursor later, so fixing it here is enough.
inline void PostInput(uint8_t* base, uint32_t m, uint32_t c0) {
  if (!Ours(base, m)) return;
  uint32_t c1 = L32(base, m + kCursor), fixed = c1;
  if (c0 == 6 && c1 == 0) fixed = 7;
  else if (c0 == 7 && c1 == 1) fixed = 0;
  else if (c0 == 0 && c1 == 6) fixed = 7;
  if (fixed != c1) S32(base, m + kCursor, fixed);
  if (c0 != c1 && Trace()) REXLOG_INFO("[referee] cursor {} -> {}{}", c0, fixed, fixed != c1 ? " (wrap fixed)" : "");
}

// Ref 502: the `referee` state = big_john_mccarthy, as sub_82C4FC58 does for the stock referees.
inline void SetVoiceState(PPCContext& ctx, uint8_t* base, const char* from) {
  uint8_t mode = base[kPrideModeByte];
  uint32_t root = L32(base, kSoundRoot);
  if (mode == 1 || mode == 2 || !root || !L32(base, root + 72)) {
    REXLOG_INFO("[referee] 502 voice state not set from {} (PRIDE mode {} / no sound object)", from, mode);
    return;
  }
  PPCContext c = ctx;
  c.r3.u64 = L32(base, root + 72);
  c.r4.u64 = kRefGroupIndex;
  c.r5.u64 = kVoiceState;
  sub_827D6F10(c, base);
  REXLOG_INFO("[referee] 502 voice: state referee = big_john_mccarthy ({:08X}) from {}", kVoiceState, from);
}

}  // namespace ufc3_ref

// Fight scene: the referee id. 502 -> stock index -1 (state 0), then our state.
extern "C" REX_FUNC(sub_82B44A28) {
  using namespace ufc3_ref;
  uint32_t id = ctx.r4.u32;
  __imp__sub_82B44A28(ctx, base);
  if (Trace()) REXLOG_INFO("[referee] fight scene referee {}", id);
  if (id == uint32_t(kId) && Active()) SetVoiceState(ctx, base, "sub_82B44A28");
}

// The state from an index; sub_822CF4A0 passes a raw referee id (500 when it has none).
extern "C" REX_FUNC(sub_82C4FC58) {
  using namespace ufc3_ref;
  uint32_t v = ctx.r3.u32;
  if (Trace()) REXLOG_INFO("[referee] state from {} (lr {:08X})", int32_t(v), uint32_t(ctx.lr));
  if (v == uint32_t(kId) && Active()) return SetVoiceState(ctx, base, "sub_82C4FC58");
  __imp__sub_82C4FC58(ctx, base);
}

// The referee id of the cursor: our 8-entry list on a UFC screen.
extern "C" REX_FUNC(sub_8299B848) {
  using namespace ufc3_ref;
  uint32_t m = ctx.r3.u32;
  if (IsScreen(base, m)) {
    g_pick_any = L32(base, m + kCursor) == 0;
    ++g_picks;
  }
  if (!Ours(base, m)) return __imp__sub_8299B848(ctx, base);
  int c = int(L32(base, m + kCursor));
  int id;
  if (c == 0) {
    PPCContext k = ctx;
    sub_827A87D0(k, base);
    id = kAny[k.r3.u32 % 7];
  } else if (c == kSlot) {
    id = kId;
  } else {
    id = int(L32(base, kStockTable + 4 * (c - 1)));
  }
  if (Trace()) REXLOG_INFO("[referee] pick: cursor {} -> {}", c, id);
  ctx.r3.u64 = uint32_t(id);
}

// The thumbnail strip, mod 8, slot 7 = our record (same calls as the stock function).
extern "C" REX_FUNC(sub_8299B720) {
  using namespace ufc3_ref;
  uint32_t m = ctx.r3.u32;
  if (!Ours(base, m) || !ThumbRecord(base)) return __imp__sub_8299B720(ctx, base);
  int c = int(L32(base, m + kCursor));
  auto rec = [&](int k) { return k == kSlot ? g_thumb.rec : m + kRecs + 8 * uint32_t(k); };
  for (int i = 0; i < 9; ++i) {
    uint32_t r = rec(Mod(c + i - 4, kOurs));
    CallVt(ctx, base, m, 232, L32(base, kStripElems + 4 * i), r, 0xFFFFFFFF);
    if (i == 3) CallVt(ctx, base, m, 232, 495, r, 0xFFFFFFFF);
    if (i == 5) CallVt(ctx, base, m, 232, 496, r, 0xFFFFFFFF);
  }
  CallVt(ctx, base, m, 232, 494, rec(c), 0xFFFFFFFF);
}

// Clip of a list slot: slot 7 on a UFC screen = ref08.bik.
extern "C" REX_FUNC(sub_8299B958) {
  using namespace ufc3_ref;
  if (Ours(base, ctx.r3.u32) && ctx.r4.u32 == uint32_t(kSlot)) {
    ctx.r4.u64 = kClip;
    if (Trace()) REXLOG_INFO("[referee] clip ref{:02d}.bik", kClip);
  }
  __imp__sub_8299B958(ctx, base);
}
