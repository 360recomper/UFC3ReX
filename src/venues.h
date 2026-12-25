#include "brazil_wrap.h"
// ufc3 - extra exhibition venues: an existing arena with a mod's cage mat or
// ring canvas (and mat logos) swapped in.
//
// How the game picks a venue (found 2026-10-20):
// - The match settings ([0x83541FE0], the block the whole game reads) hold the
//   stage number at +0x32914, a variant at +0x32918 and the cage/ring model
//   index at +0x3291C. SetStage (sub_82ED9C08(settings, stage, variant, oct))
//   decides everything by the stage number's range: 0-19 UFC cage
//   (octagon_00), 20-29 PRIDE ring (octagon_02), 30-39 small cage
//   (octagon_01), 40-49 gym. oct = 16 means "from the range".
// - The arena is stage/<stage*100+variant>.pac; the cage or ring is
//   stage/octagon_<oct>.pac and its mat logos stage/<stage*100>_00_octlogo.tex
//   (sub_82C42DB0 formats both from the strings at 0x82139FE4 / 0x82139FC8,
//   read through the pointer table at 0x83335808: [0] and [1] the cage/ring
//   name, [2] the logo name; the strings themselves are read-only).
//   The variant is 0 everywhere on the disc and other code builds lookup keys
//   from stage*100+variant ("%04d", "%04d_logos"), so it is left alone here.
// - The exhibition venue screen (vtable 0x82107DB0..) is a 9-slot carousel:
//   item count at +224 (9 UFC, 1 PRIDE, 6 other), 64-byte UTF-16BE names at
//   +228, the cursor at +804, then 8-byte thumbnail and picture records at
//   +808 / +880. The cursor maps to a stage through the table at 0x82107C54
//   (sub_8299C410; PRIDE is always stage 20). The records fill the object up
//   to the next field, so the list cannot grow in place.
//
// What this does, driven by <mods_root>/DAT/stage/venues.txt:
// - The venue screen gets the extra entries as a rolling window: while the
//   screen draws (sub_8299B5F0) or reads input (sub_8299B9C0), the 9 slots
//   around the cursor are filled from a longer virtual list, then the stock
//   slots are put back, so the screen's own teardown sees only its own data.
//   A new entry shows its base arena's pictures and its own name.
// - Confirming an extra entry (sub_829C3180 and the two other venue confirm
//   paths) sets the base arena's stage as usual and marks the venue active.
//   Any later SetStage with another stage clears it.
// - While a venue is active and the stage is its base arena, the cage/ring
//   loader reads stage/octagon_<oct>_v<id>.pac and stage/<stage>_<id>_octlogo.tex
//   instead of the stock files (each only if venues.txt says the venue has one).
// - If DAT/stage/<base*100>_v<id>.pac exists, the arena loader (sub_82CC71D8, format "stage/%04d.pac"
//   at 0x82142DFC) reads that copy of the base arena for the venue instead (own banner textures etc.);
//   the stage number and every key built from it stay the base arena's.
// - The PRIDE screen ignores all input in its handler (sub_8299B9C0 resets
//   the cursors and returns while the mode object at [0x834458F8] answers
//   "PRIDE" through its vfunc +36: venue and referee are fixed there). With
//   extra PRIDE venues, that one call answers "not PRIDE" for the handler
//   only (the object's vtable pointer points at a copy whose +36 entry is
//   sub_82F654C8, "return 0", during the call), so the stock list code runs:
//   cursor move, scroll animations, name and strip update, as on the UFC
//   list, with the stock keys for stepping and for the arena/referee
//   columns (UP/DOWN and stick up/down step, LEFT/RIGHT switch columns). In
//   the referee column the PRIDE referee stays: a referee step is taken back.
//   The entry's name is written into the slot the screen shows and left
//   there: the screen's text node keeps the buffer's address and reads it
//   when it draws, after the handler.
//
// venues.txt, one venue per line ('#' starts a comment):
//   <id 1-99> <ufc|pride> <base stage> <has octagon 0/1> <logo id, 0 = stock> <NAME ...>
//   default_ref <id> <referee 500-507>   (optional, UFC venues: referee "Any" = this referee at the venue, e.g. the
//                                         era venues 51 / 54 = 502 Big John; picking a referee by name still works.
//                                         Older builds skip the line: it does not start with a number.)

#pragma once
namespace ufc3_vt { inline bool Active(); inline bool Available(); inline bool ExtraRing(int); inline bool Historic(int); inline bool OrdinaryExhibition(uint8_t*); }

#include "pride_lighting_active.h"
#include "pride_rope.h"
#include "decision.h"
#include <algorithm>
#include <cctype>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <random>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "bare_knuckle.h"   // ufc3_bk::g_on_pad
#include "referee_mod.h"   // referee slot 502 (calls from the screen hooks below)
#include "native/ufc_photo.h"   // g_ufc_reel_start_ms (reel-time layer skip)

REXCVAR_DEFINE_BOOL(ufc3_extra_venues, true, "ufc3",
                    "Add the venues from <mods_root>/DAT/stage/venues.txt to the exhibition venue list");
REXCVAR_DEFINE_BOOL(ufc3_trace_venues, false, "ufc3",
                    "Log venue screen moves, venue confirms, SetStage calls and cage/ring loads");
REXCVAR_DEFINE_BOOL(ufc3_pride_matchup_overlay, true, "ufc3",
                    "PRIDE venues 56-58: PS2-style matchup lines (katakana, romaji, style, flag) instead of the plates "
                    "(src/pride_matchup.h)");
REXCVAR_DEFINE_INT32(ufc3_venue_test_start, 0, "ufc3",
                     "Self-tests: the first time the UFC venue screen opens, its cursor starts on this extra venue id (-N: stock stage N)");
REXCVAR_DEFINE_STRING(ufc3_venue_test_seq, "", "ufc3",
                      "Self-tests: comma list of venue ids (-N: stock stage N); the k-th time the UFC venue screen opens, its cursor starts on entry k");

REX_EXTERN(__imp__sub_8299C678);  // venue screen: enter (fills the list)
REX_EXTERN(__imp__sub_8299B9C0);  // venue screen: input
REX_EXTERN(__imp__sub_8299B5F0);  // venue screen: thumbnail strip + picture
REX_EXTERN(__imp__sub_8299C188);  // venue screen: restore cursor from a stage
REX_EXTERN(__imp__sub_8299C410);  // venue screen: stage of the cursor
REX_EXTERN(__imp__sub_8299B8C8);  // venue screen: cursor on "Any"?
REX_EXTERN(__imp__sub_829C3180);  // exhibition: confirm venue/referee
REX_EXTERN(__imp__sub_82A76CD8);  // other venue confirm path
REX_EXTERN(__imp__sub_82A1DA50);  // other venue confirm path
REX_EXTERN(__imp__sub_82ED9C08);  // SetStage(settings, stage, variant, oct)
REX_EXTERN(__imp__sub_82C42DB0);  // cage/ring loader (octagon object, oct index)
REX_EXTERN(__imp__sub_82CC71D8);  // arena loader (formats "stage/%04d.pac" from stage*100+variant)
REX_EXTERN(__imp__sub_827A37A0);  // string format (used everywhere; only the arena and object formats are swapped)
REX_EXTERN(sub_8299B5F0);         // the hook below (redraws the strip with our records)

namespace ufc3_venues {

constexpr uint32_t kSettings = 0x83541FE0;
constexpr uint32_t kStage = kSettings + 0x32914;
constexpr uint32_t kUfcTable = 0x82107C54;   // stage of cursor 1..8 (UFC list)
constexpr uint32_t kFmtTable = 0x83335808;   // -> cage/ring name x2, mat-logo name (.data)
constexpr uint32_t kFmtRoom = 32;
constexpr uint32_t kArenaFmt = 0x82142DFC;   // "stage/%04d.pac" (.rdata; one code reference, in sub_82CC71D8)
constexpr uint32_t kModePtr = 0x834458F8;   // mode object; vfunc +36 = "venue/referee fixed" (PRIDE)
constexpr uint32_t kReturnZero = 0x82F654C8;  // sub_82F654C8: li r3,0; blr
constexpr uint32_t kVtableCopy = 64;          // vtable entries copied

constexpr uint32_t kCount = 224, kNames = 228, kSel = 804, kThumbs = 808, kPics = 880;
constexpr int kSlots = 9, kNameBytes = 64, kRecBytes = 8;

struct Venue {
  int id = 0;
  bool pride = false;
  int base = 0;
  bool octagon = false;
  int logo = 0;
  std::string name;
  bool art[3] = {};   // venue_<id>_thumb.dds / venue_<id>_picture.dds in DAT/stage
  bool arena = false;             // own copy of the base arena: stage/<base*100>_v<id>.pac in DAT/stage
  bool walkouts = false;          // venue_<id>_walkouts.txt in DAT/stage: entrances even on a Fight Night arena
  int area = -1;                  // fight_area: venue_<id>_area.txt in DAT/stage -> cage/ring model index (see below)
  bool no_walkouts = false;       // venue_<id>_nowalk.txt in DAT/stage: no entrances even on a walkout arena
  int default_ref = 0;            // "default_ref <id> <ref>" line: the referee "Any" stands for at this venue (0 = random)
  bool ring_scenes = false;       // venue_<id>_ringscenes.txt in DAT/stage: UFC flow plays the PRIDE ring scene files
  bool ring_entrance = false;     // venue_<id>_ringentrance.txt: full UFC entrance in a ring (PRIDE in-ring takes)
  bool cage_entrance = false;     // venue_<id>_cageentrance.txt (PRIDE-flow venue in a cage): UFC cage-door entry + intro takes
  std::map<std::string, std::string> cage_cfg;   //   its "<key> <value>" lines (groups/rules/splice/crew): beat the cvars
  std::string record_label;       // venue_<id>_recordlabel.txt: fighter card "PRIDE RECORD:" label (src/venue_text.h)
  float fence_scale = 0;          // venue_<id>_fence.txt "scale <s>": smaller/larger octagon fence (see CageFence below)
  float fence_size = 0;           //   "size <units>" / "prism <s>" / "line <units>": one limit on its own (beats scale),
  float fence_prism = 0;          //   e.g. the octagon fitted inside the Strikeforce hexagon: size 358, prism 0.7655,
  float fence_line = 0;           //   line 357.79
  int fence_walls = 8;            //   "walls 6": six-wall hexagon fence (src/hex_cage.h; Strikeforce: walls 6, size 358,
                                  //   line 384.03)
  struct TakeShift { int scene; float dx, dz; };
  std::vector<TakeShift> take_shift;  //   "take <scene> <dx> <dz>": cutscene takes of that scene moved by dx/dz while the
                                      //   fence is shrunk (in-cage warm-up takes staged on the stock 435 fence line)
};

// ---- fight_area per venue (claude/ring-cage-swap, FINDINGS-ring-cage-swap.md) ----
// venue_<id>_area.txt in DAT/stage holds one word: ring (octagon_02), ring_low (octagon_03, floor-level ring for
// the UFC Gym), cage (octagon_00) or cage_small (octagon_01). The venue then fights in that cage/ring whatever its
// base arena; without the file the base stage decides as before. VenueOct() is the model index the venue loads.
inline int AreaOct(const std::string& w) {
  if (w == "ring") return 2;
  if (w == "ring_low") return 3;
  if (w == "cage") return 0;
  if (w == "cage_small") return 1;
  return -1;
}
inline int OctOf(int stage);
inline constexpr int kJapan97 = 91;
inline constexpr int kJapanLook = 51;   // its UFC graphics and movies are the UFC 1999 ones
inline int VenueOct(const Venue& v) { return v.area >= 0 ? v.area : OctOf(v.base); }
inline int ReadVenueArea(const std::filesystem::path& dir, int id) {
  char b[64];
  std::snprintf(b, sizeof b, "venue_%02d_area.txt", id);
  std::ifstream f(pt6::input(dir / b));
  std::string w;
  if (!f || !(f >> w)) return -1;
  int o = AreaOct(w);
  if (o < 0) REXLOG_WARN("[venues] {}: unknown fight area '{}' (ring, ring_low, cage, cage_small)", b, w);
  return o;
}
// ---- end fight_area per venue ----

inline uint32_t Load32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
inline void Store32(uint8_t* base, uint32_t a, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + a, &v, 4);
}

// A copy of the mode object's vtable whose +36 entry returns 0, made once per real vtable.
inline uint32_t FakeModeVtable(uint8_t* base, uint32_t real_vt) {
  static uint32_t made_for = 0, fake = 0;
  if (real_vt == made_for && fake) return fake;
  if (!fake) fake = REX_KERNEL_MEMORY()->SystemHeapAlloc(kVtableCopy * 4);
  if (!fake) return 0;
  std::memcpy(base + fake, base + real_vt, kVtableCopy * 4);
  Store32(base, fake + 36, kReturnZero);
  made_for = real_vt;
  return fake;
}

// Cage/ring model index of a stage, as SetStage picks it.
inline int OctOf(int stage) {
  if (stage >= 20 && stage <= 29) return 2;
  if (stage >= 30 && stage <= 39) return 1;
  return 0;
}

inline std::string OctFile(const Venue& v) {
  char b[64];
  std::snprintf(b, sizeof b, "octagon_%02d_v%02d.pac", VenueOct(v), v.id);
  return b;
}
inline std::string ArenaFile(const Venue& v) {
  char b[64];
  std::snprintf(b, sizeof b, "%04d_v%02d.pac", v.base * 100, v.id);
  return b;
}
inline std::string ArtFile(const Venue& v, int k) {
  char b[64];
  std::snprintf(b, sizeof b, "venue_%02d_%s.dds", v.id, k==2 ? "official" : (k ? "picture" : "thumb"));
  return b;
}
inline std::filesystem::path StageDir() {
  return std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "stage";
}
inline std::string LogoFile(const Venue& v) {
  char b[64];
  std::snprintf(b, sizeof b, "%04d_%02d_octlogo.tex", v.base * 100, v.logo);
  return b;
}

inline const std::vector<Venue>& Venues() {
  static std::vector<Venue> list;
  static bool loaded = false;
  if (loaded) return list;
  loaded = true;
  std::string enabled = rex::cvar::GetFlagByName("mods_enabled");
  std::string mods = rex::cvar::GetFlagByName("mods_root");
  if (!REXCVAR_GET(ufc3_extra_venues) || enabled == "false" || mods.empty()) return list;
  auto dir = std::filesystem::path(mods) / "DAT" / "stage";
  std::ifstream f(dir / "venues.txt");
  if (!f) return list;
  std::string line;
  std::vector<std::pair<int, int>> default_refs;
  while (std::getline(f, line)) {
    auto hash = line.find('#');
    if (hash != std::string::npos) line.resize(hash);
    std::istringstream in(line);
    {
      std::istringstream key(line);
      std::string word;
      int vid = 0, ref = 0;
      if ((key >> word) && word == "default_ref") {
        if ((key >> vid >> ref) && ref >= 500 && ref <= 507) default_refs.emplace_back(vid, ref);
        else REXLOG_WARN("[venues] bad line in venues.txt: '{}'", line);
        continue;
      }
    }
    Venue v;
    std::string mode;
    int oct = 0;
    if (!(in >> v.id >> mode >> v.base >> oct >> v.logo)) continue;
    std::getline(in >> std::ws, v.name);
    while (!v.name.empty() && (v.name.back() == '\r' || v.name.back() == ' ')) v.name.pop_back();
    v.pride = mode == "pride";
    // UFC JAPAN 1997 stands on the Saitama stage but is a UFC show: UFC list, UFC rules, gloves, voices and commentary.
    // Packs up to 1.4 list it as "pride", so the engine decides and no new pack is needed.
    if (v.id == kJapan97 && v.base == 20) v.pride = false;
    v.octagon = oct != 0;
    v.area = ReadVenueArea(dir, v.id);   // fight_area: a PRIDE venue may then sit on any base arena
    {
      char b[64];
      std::snprintf(b, sizeof b, "venue_%02d_nowalk.txt", v.id);
      v.no_walkouts = pt6::exists(dir / b);   // entrances off (ring venues: the UFC entrance is cage-staged)
    }
    if (v.id < 1 || v.id > 99 || v.name.empty() || (v.area < 0 && v.pride != (OctOf(v.base) == 2))) {
      REXLOG_WARN("[venues] bad line in venues.txt: '{}'", line);
      continue;
    }
    if (v.octagon && !pt6::exists(dir / OctFile(v))) {
      REXLOG_WARN("[venues] {}: {} missing, using the stock cage/ring", v.name, OctFile(v));
      v.octagon = false;
    }
    if (v.logo && !pt6::exists(dir / LogoFile(v))) {
      REXLOG_WARN("[venues] {}: {} missing, using the stock mat logos", v.name, LogoFile(v));
      v.logo = 0;
    }
    if (v.name.size() > 31) v.name.resize(31);
    for (int k = 0; k < 3; ++k) v.art[k] = (k<2 || (v.id>=77 && v.id<=80)) && pt6::exists(dir / ArtFile(v, k));
    v.arena = pt6::exists(dir / ArenaFile(v));
    {
      char b[64];
      std::snprintf(b, sizeof b, "venue_%02d_walkouts.txt", v.id);
      v.walkouts = pt6::exists(dir / b);
    }
    {   // ring scenes (claude/ring-venue-scenes): UFC presentation with the PRIDE ring takes, see RingSceneFile()
      char b[64];
      std::snprintf(b, sizeof b, "venue_%02d_ringscenes.txt", v.id);
      v.ring_scenes = !v.pride && pt6::exists(dir / b);
      if (v.ring_scenes) REXLOG_INFO("[venues] {}: ring scenes (PRIDE ring takes in the UFC presentation)", v.name);
      std::snprintf(b, sizeof b, "venue_%02d_ringentrance.txt", v.id);   // claude/ring-entrance-poles
      v.ring_entrance = v.ring_scenes && pt6::exists(dir / b);
      if (v.ring_entrance) REXLOG_INFO("[venues] {}: ring entrance (PRIDE in-ring entrance takes)", v.name);
      std::snprintf(b, sizeof b, "venue_%02d_cageentrance.txt", v.id);   // PRIDE-OCT-ENTRANCE
      v.cage_entrance = v.pride && pt6::exists(dir / b);
      if (v.cage_entrance) REXLOG_INFO("[venues] {}: cage entrance (UFC cage-door entry + intro takes in the PRIDE flow)", v.name);
      if (v.cage_entrance) {   // UFC-JAPAN-PRESENTATION: per-venue set, "<key> <value>" ("off" = empty value)
        std::ifstream cf(pt6::input(dir / b));
        std::string cl;
        while (std::getline(cf, cl)) {
          std::istringstream ci(cl);
          std::string key, val;
          if (!(ci >> key >> val) || key == "cage") continue;   // "cage entrance" = the marker line
          if (key != "groups" && key != "rules" && key != "splice" && key != "crew" && key != "announcer") {
            REXLOG_WARN("[venues] {}: unknown key '{}' (groups, rules, splice, crew, announcer)", b, key);
            continue;
          }
          v.cage_cfg[key] = val == "off" ? "" : val;
          REXLOG_INFO("[venues] {}: cage entrance {} = '{}'", v.name, key, v.cage_cfg[key]);
        }
      }
    }
    {   // cage fence size (claude/wec-cage): "scale <s>", 0.5-1.2, for a cage mesh scaled by s in x/z (WEC 25 ft = 0.8229);
        // or one limit per line: "size <u>" (stock 435), "prism <s>", "line <u>" (stock 465), each 0.5-1.2 of stock
        // (the Strikeforce hexagon's fitted octagon: size 358, prism 0.7655, line 357.79)
      char b[64];
      std::snprintf(b, sizeof b, "venue_%02d_fence.txt", v.id);
      std::ifstream ff(pt6::input(dir / b));
      std::string word;
      float s = 0;
      bool bad = false;
      while (ff && (ff >> word >> s)) {
        if (word == "take") {    // "take <scene> <dx> <dz>"
          float dx = 0, dz = 0;
          if (ff >> dx >> dz && s >= 0 && std::fabs(dx) <= 300 && std::fabs(dz) <= 300)
            v.take_shift.push_back({int(s), dx, dz});
          else bad = true;
          continue;
        }
        if (word == "walls") {   // 8 = octagon, 6 = hexagon
          if (s == 6 || s == 8) v.fence_walls = int(s);
          else bad = true;
          continue;
        }
        float r = word == "size" ? s / 435.0f : word == "line" ? s / 465.0f : s;
        float* dst = word == "scale" ? &v.fence_scale : word == "size" ? &v.fence_size
                   : word == "prism" ? &v.fence_prism : word == "line" ? &v.fence_line : nullptr;
        if (dst && r >= 0.5f && r <= 1.2f) *dst = s;
        else bad = true;
      }
      if (bad) {
        REXLOG_WARN("[venues] {}: {} wants 'scale|prism <0.5-1.2>' / 'size|line <units>', stock fence kept", v.name, b);
        v.fence_scale = v.fence_size = v.fence_prism = v.fence_line = 0;
        v.fence_walls = 8;
        v.take_shift.clear();
      } else if (v.fence_scale > 0 || v.fence_size > 0 || v.fence_prism > 0 || v.fence_line > 0) {
        REXLOG_INFO("[venues] {}: cage fence scale {:.4f} size {:.2f} prism {:.4f} line {:.2f} (0 = from scale), {} walls",
                    v.name, v.fence_scale, v.fence_size, v.fence_prism, v.fence_line, v.fence_walls);
      }
    }
    {   // fighter card record label (claude/venue-record-label): one line, plain ASCII, at most 13 characters (the
        // stock "PRIDE RECORD:" slot); anything else is ignored and the card keeps the stock text
      char b[64];
      std::snprintf(b, sizeof b, "venue_%02d_recordlabel.txt", v.id);
      std::ifstream lf(pt6::input(dir / b));
      std::string s;
      if (lf && std::getline(lf, s)) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        bool ok = !s.empty() && s.size() <= 13 &&
                  std::all_of(s.begin(), s.end(), [](char c) { return uint8_t(c) >= 0x20 && uint8_t(c) < 0x7F; });
        if (ok) {
          v.record_label = s;
          REXLOG_INFO("[venues] {}: fighter card record label '{}'", v.name, s);
        } else {
          REXLOG_WARN("[venues] {}: {} not 1-13 plain ASCII characters, stock label kept", v.name, b);
        }
      }
    }
    REXLOG_INFO("[venues] {} = stage {} ({}){}{}{}{}{}{}", v.name, v.base, v.pride ? "PRIDE" : "UFC",
                v.walkouts ? " + walkouts" : "", v.arena ? " + " + ArenaFile(v) : "",
                v.octagon ? " + " + OctFile(v) : "", v.logo ? " + " + LogoFile(v) : "",
                v.art[0] ? " + " + ArtFile(v, 0) : "", v.art[1] ? " + " + ArtFile(v, 1) : "");
    list.push_back(v);
  }
  for (auto [vid, ref] : default_refs) {
    auto it = std::find_if(list.begin(), list.end(), [vid = vid](const Venue& v) { return v.id == vid; });
    if (it == list.end()) {   // PRIDE venues too (UFC-JAPAN-PRESENTATION: venue 91 = a UFC referee, see DefaultRef)
      REXLOG_WARN("[venues] default_ref {} {}: no venue {}", vid, ref, vid);
      continue;
    }
    it->default_ref = ref;
    REXLOG_INFO("[venues] {}: referee 'Any' = {}", it->name, ref);
  }
  return list;
}

// The venue screen in use and its virtual list.
struct Entry {
  int slot = 0;     // stock slot whose pictures (and, for stock entries, name) it shows
  int venue = -1;   // index into Venues(), -1 = a stock entry
};

struct Screen {
  uint32_t m = 0;   // guest object, 0 = none
  bool pride = false;
  std::vector<Entry> list;
  int v = 0;        // virtual cursor
  // rolling window
  bool laid_out = false;
  uint8_t names[kSlots * kNameBytes];
  uint8_t stock_names[kSlots * kNameBytes];   // the screen's own names, as Enter found them
  bool saved_names = false;
  uint32_t vt_ref_field = 0;
  uint8_t vt_ref_saved[64]{};
  uint32_t count = 0, sel = 0;
  // inside the input handler
  bool in_input = false;
  int g_in = 0, v_in = 0;
};

inline Screen g_screen;
inline std::atomic<uint64_t> g_pride_input_ms{0};   // last PRIDE-list input call (GetTickCount64)
inline int g_confirm_depth = 0;
inline uint32_t g_confirm_sets = 0;   // SetStage calls inside a confirm (the confirm functions run every frame)
inline bool g_pending_set = false;
inline int g_pending = -1;   // venue picked by the confirm in progress
inline int g_active = -1;    // venue whose cage/ring is loaded for its base stage
inline bool g_bout_done = false;  // a BOUT intro was started for this fight (cleared by the HUD loader at fight load)
inline int g_bout_stage = 0;      // fighter reels: 0 none yet, 1 red reel started, 2 blue reel started, 3 done
// Career fights (career_director.h): a special fight may be staged in an extra venue. The director sets
// g_career_pick at every career fight setup, before the game's SetStage: a venue index (its base stage must be the
// stage set), or kCareerNone to drop a venue left from the last career fight. g_career_active marks a g_active
// that came from the career, which lifts the exhibition-only gates for it (HUD pack, movies, transition) but
// never forces walkouts (v1: the career keeps its own entrance flow).
constexpr int kCareerUntouched = -1, kCareerNone = -2;
inline int g_career_pick = kCareerUntouched;
inline bool g_career_active = false;
inline bool g_event_active = false;
// Card presentation can differ from the physical stage and from the rules.
// A stock Saitama Event (20) has no extra venue directory.
inline int g_event_opening_venue = 0;
inline void (*g_event_film)(const char* clip) = nullptr;   // event_cover.h
inline void (*g_event_scene)() = nullptr;
inline void (*g_event_setup)(PPCContext&, uint8_t*) = nullptr;
// Other modes' venue pick (tour_ow.h: PRIDE OPEN WEIGHT tournament bouts in a PRIDE GP arena): asked at a SetStage
// outside a venue confirm and a career pick; a venue index whose base is that stage, or -1 = the game's own stage.
// The venue counts as a career one (g_career_active: no forced walkouts, the exhibition-only gates lifted).
inline int (*g_stage_pick)(uint8_t* base, int stage) = nullptr;
// Other modes' stage swap (tour_arena.h: the tournament's picked arena): asked before every SetStage outside a venue
// confirm and a career pick; returns the stage to set instead, or -1 = keep the game's.
inline int (*g_stage_retarget)(uint8_t* base, int stage) = nullptr;
inline int VenueIndex(int id);

inline bool Trace() { return REXCVAR_GET(ufc3_trace_venues); }
}  // namespace ufc3_venues
inline bool ufc3_ref::VenuesPrideScreen(uint32_t m) {
  return ufc3_venues::g_screen.m == m && ufc3_venues::g_screen.pride;
}
namespace ufc3_venues {

inline int Mod(int a, int n) { return ((a % n) + n) % n; }
inline int Norm9(int d) {   // slot delta -> -4..4
  d = Mod(d, kSlots);
  return d > 4 ? d - kSlots : d;
}

inline bool Ours(uint32_t m) { return m && g_screen.m == m && !g_screen.list.empty(); }

inline int CurV(uint8_t* base) {
  Screen& s = g_screen;
  if (!s.in_input) return s.v;
  int g = int(Load32(base, s.m + kSel));
  return Mod(s.v_in + Norm9(g - s.g_in), int(s.list.size()));
}

inline void PutName(uint8_t* base, uint32_t dst, const std::string& name) {
  std::memset(base + dst, 0, kNameBytes);
  for (size_t i = 0; i < name.size() && i < 31; ++i) base[dst + i * 2 + 1] = uint8_t(name[i]);
}

// Fill the 9 name slots so that slot (g+d) names virtual entry (v+d), d = -4..4. Thumbnails and pictures
// are not copied: the screen's elements keep the ADDRESS of a record (FINDINGS-venue-pictures.md, proven
// by the vpic1 trace), so the vt+232 hook below hands each element the right record's address instead.
inline void Layout(uint8_t* base, int g, int v) {
  Screen& s = g_screen;
  if (!s.laid_out) {
    std::memcpy(s.names, base + s.m + kNames, sizeof s.names);
    s.count = Load32(base, s.m + kCount);
    s.sel = Load32(base, s.m + kSel);
    s.laid_out = true;
  }
  int n = int(s.list.size());
  for (int d = -4; d <= 4; ++d) {
    int slot = Mod(g + d, kSlots);
    const Entry& e = s.list[Mod(v + d, n)];
    uint32_t m = s.m;
    if (e.venue < 0)
      std::memcpy(base + m + kNames + slot * kNameBytes, s.stock_names + e.slot * kNameBytes, kNameBytes);
    else
      PutName(base, m + kNames + slot * kNameBytes, Venues()[e.venue].name);
  }
  Store32(base, s.m + kCount, kSlots);
}

inline void Restore(uint8_t* base) {
  Screen& s = g_screen;
  if (!s.laid_out) return;
  std::memcpy(base + s.m + kNames, s.names, sizeof s.names);
  Store32(base, s.m + kCount, s.count);
  s.laid_out = false;
}

// Build the virtual list after the screen filled its own.
inline void Enter(uint8_t* base, uint32_t m) {
  Screen& s = g_screen;
  s = Screen{};
  g_pride_input_ms.store(0);
  const auto& venues = Venues();
  if (venues.empty()) return;
  uint32_t count = Load32(base, m + kCount);
  // 9 = UFC list (3 rounds), 6 = UFC list of a 5-round bout (Any + stages 3,7,0,6,5 from 0x82107C74: the stock
  // screen drops stages 2, 1 and 30 then), 1 = PRIDE (Saitama only)
  if (count != 9 && count != 6 && count != 1) return;
  s.m = m;
  s.pride = count == 1;
  std::memcpy(s.stock_names, base + m + kNames, sizeof s.stock_names);
  s.saved_names = true;
  for (uint32_t i = 0; i < count; ++i) s.list.push_back({int(i), -1});
  for (int i = 0; i < int(venues.size()); ++i) {
    const Venue& v = venues[i];
    if (v.pride != s.pride) continue;
    if ((v.id == 77 || ufc3_vt::ExtraRing(i)) &&
        ufc3_vt::OrdinaryExhibition(base) && ufc3_vt::Available()) continue;
    int slot = -1;
    if (s.pride) {
      slot = 0;
    } else {
      // career camp gyms 31-36 (AKA, ATT, Black House, Wolfslair, Sityodtong, Jackson's) are not on the list:
      // they sit on the UFC Gym's slot (30); the stage comes from the venue itself (sub_8299C410 hook below)
      const int list_stage = (v.base > 30 && v.base <= 39) ? 30 : v.base;
      for (int k = 1; k < 9; ++k)
        if (int(Load32(base, kUfcTable + (k - 1) * 4)) == list_stage) slot = k;
      // 5-round list: a base arena it leaves out shows slot 1's pictures (only without own art); the stage comes
      // from the venue itself (sub_8299C410 hook below)
      if (slot >= int(count)) slot = 1;
      if (v.id == kJapan97 && slot < 0) slot = 1;   // Saitama has no UFC slot either; own art and name are shown
    }
    if (slot < 0) {
      REXLOG_WARN("[venues] {}: stage {} is not on the UFC venue list", v.name, v.base);
      continue;
    }
    s.list.push_back({slot, i});
  }
  if (int(s.list.size()) == int(count)) {   // nothing for this list
    s = Screen{};
    return;
  }
  if (s.pride && ufc3_vt::Active()) {
    const int brazil = VenueIndex(77);
    if (brazil >= 0) {
      s.list = {{0, brazil}};
      // Keep the same eligibility test here and in the PRIDE Exhibition filter.
      for (int id : {75, 76, 78, 79, 80}) {
        const int i = VenueIndex(id);
        if (ufc3_vt::ExtraRing(i)) s.list.push_back({0, i});
      }
    }
  }
  if (s.pride && Trace()) {
    std::string ids;
    for (const auto &entry : s.list) ids += fmt::format(" {}",entry.venue < 0 ? 20 : venues[entry.venue].id);
    REXLOG_INFO("[vt] ring list{}",ids);
  }
  s.v = s.pride ? 0 : int(Load32(base, m + kSel));
  if (s.v >= int(s.list.size())) s.v = 0;
  // Coming back to the screen after picking an extra venue: point at it.
  if (g_active >= 0 && !ufc3_vt::Active()) {
    for (int k = 0; k < int(s.list.size()); ++k)
      if (s.list[k].venue == g_active && s.list[k].slot == int(Load32(base, m + kSel)) ) s.v = k;
  }
  // Self-tests (--ufc3_venue_test_start): start on that extra venue once, so a script needs only A.
  // --ufc3_venue_test_seq "51,-2,51": one entry per visit of the UFC venue screen (in-match venue changes too).
  static bool test_start_used = false;
  int seq_id = 0;
  if (!s.pride) {
    static int visit = 0;
    std::string seq = REXCVAR_GET(ufc3_venue_test_seq);
    int k = 0;
    size_t a = 0;
    while (!seq.empty() && a <= seq.size()) {
      size_t b = seq.find(',', a);
      if (b == std::string::npos) b = seq.size();
      if (k == visit) { seq_id = std::atoi(seq.substr(a, b - a).c_str()); break; }
      ++k;
      a = b + 1;
    }
    if (!seq.empty()) {
      ++visit;
      test_start_used = false;
    }
  }
  if (int id = seq_id ? seq_id : REXCVAR_GET(ufc3_venue_test_start); id > 0 && !s.pride && !test_start_used) {
    for (int k = 0; k < int(s.list.size()); ++k)
      if (s.list[k].venue >= 0 && venues[s.list[k].venue].id == id) {
        s.v = k;
        Store32(base, m + kSel, uint32_t(s.list[k].slot));
        test_start_used = true;
        REXLOG_INFO("[venues] test start: cursor on {}", venues[s.list[k].venue].name);
      }
  } else if (id < 0 && !s.pride && !test_start_used) {   // -N: the stock arena of stage N (N >= 1)
    for (int k = 0; k < int(s.list.size()); ++k)
      if (s.list[k].venue < 0 && s.list[k].slot >= 1 && s.list[k].slot < 9 &&
          int(Load32(base, kUfcTable + uint32_t(s.list[k].slot - 1) * 4)) == -id) {
        s.v = k;
        Store32(base, m + kSel, uint32_t(s.list[k].slot));
        test_start_used = true;
        REXLOG_INFO("[venues] test start: cursor on stock stage {}", -id);
        break;
      }
  }
  if (Trace()) REXLOG_INFO("[venues] screen {:08X}: {} entries ({}), cursor {}", m, s.list.size(),
                           s.pride ? "PRIDE" : "UFC", s.v);
}

// Guest copies of a venue's two file-name formats (cage/ring, logos), made once.
inline uint32_t GuestFormats(uint8_t* base, int venue) {
  static std::vector<uint32_t> made;
  if (made.size() < Venues().size()) made.resize(Venues().size(), 0);
  if (!made[venue]) {
    const Venue& v = Venues()[venue];
    uint32_t g = REX_KERNEL_MEMORY()->SystemHeapAlloc(2 * kFmtRoom);
    if (!g) return 0;
    std::memset(base + g, 0, 2 * kFmtRoom);
    std::snprintf(reinterpret_cast<char*>(base + g), kFmtRoom, "stage/octagon_%%02d_v%02d.pac", v.id);
    std::snprintf(reinterpret_cast<char*>(base + g + kFmtRoom), kFmtRoom, "stage/%%04d_%02d_octlogo.tex", v.logo);
    made[venue] = g;
  }
  return made[venue];
}

// Writes the entry under the cursor into the name slot the screen shows (kSel's slot) and keeps
// it there: the screen reads that text after the handler returns, so restoring the stock name
// at once showed SAITAMA SUPER ARENA for every PRIDE entry.
inline void ShowCurrentName(uint8_t* base) {
  Screen& s = g_screen;
  if (!Ours(s.m) || s.laid_out) return;
  if (s.saved_names) std::memcpy(base + s.m + kNames, s.stock_names, sizeof s.stock_names);
  const Entry& e = s.list[s.v];
  uint32_t slot = s.pride ? 0 : uint32_t(e.slot);
  uint32_t dst = s.m + kNames + slot * kNameBytes;
  if (e.venue >= 0)
    PutName(base, dst, Venues()[e.venue].name);
  else if (s.saved_names)
    std::memcpy(base + dst, s.stock_names + e.slot * kNameBytes, kNameBytes);
}

inline void ShowBrazilThumb(PPCContext&, uint8_t*, uint32_t);
// Update just the menu preview slot while leaving the fixed PRIDE confirm path intact.
inline void ShowBrazilOfficial(PPCContext& ctx, uint8_t* base, uint32_t m) {
  if (!Ours(m) || !ufc3_vt::Active() || !g_screen.pride) return;
  const Entry& entry=g_screen.list[g_screen.v];
  if (entry.venue<0) return;
  const auto& venue=Venues()[entry.venue];
  const bool extra=ufc3_vt::Historic(entry.venue);
  const uint32_t old=Load32(base,m+ufc3_ref::kCursor);
  if(old>7) return;
  uint32_t preview=7;
  const char* label=nullptr;
  if(venue.id==77 && venue.default_ref==504) {preview=4; label="IVC BRASIL";}
  if(extra && venue.id==78 && venue.default_ref==500) {preview=1; label="RUI MOURA";}
  if(extra && venue.id==79 && venue.default_ref==507) {preview=7; label="ALDO REIS";}
  if(extra && venue.id==80 && venue.default_ref==506) {preview=6; label="BETO LIMA";}
  const uint32_t field=m+ufc3_ref::kNames+preview*64;
  // The UI reads this buffer after the input handler returns. Restore on
  // navigation, before displaying the next official (slot 7 is shared).
  if(g_screen.vt_ref_field) {
    std::memcpy(base+g_screen.vt_ref_field,g_screen.vt_ref_saved,64);
    g_screen.vt_ref_field=0;
  }
  if(label) {
    g_screen.vt_ref_field=field;
    std::memcpy(g_screen.vt_ref_saved,base+field,64);
    PutName(base,field,label);
  }
  Store32(base,m+ufc3_ref::kCursor,preview);
  ufc3_ref::ShowCursorEntry(ctx,base,m);
  if (label) ShowBrazilThumb(ctx,base,m);
  Store32(base,m+ufc3_ref::kCursor,old);
  if (Trace()) REXLOG_INFO("[vt] official preview {}",preview);
}
// ---- own thumbnail + picture per extra venue ----
// Each venue with art gets two records of its own ({u32 handle, u32 texture}, as the screen's), made once
// per session; the textures are loaded when the screen's loader finishes its own (sub_8299D070 phase 2 -> 3)
// and destroyed with the screen (sub_8299CE00), the same calls as the stock ones.
constexpr uint32_t kHandleTable = 0x833C82FC;   // [ ] = texture handle table (sub_8277E068)
constexpr uint32_t kTexReleaser = 0x833C8104;   // [ ] = deferred texture destroy queue (sub_82748FE0)
struct OwnArt {
  uint32_t rec[3] = {};   // guest records: thumb, picture
  uint32_t buf[3] = {};   // guest copies of the DDS files (kept until teardown)
  bool loaded[3] = {};
};
inline std::vector<OwnArt> g_art;
inline uint32_t g_art_owner = 0;   // screen whose loader filled them
inline bool g_redirect = false;    // inside our sub_8299B5F0 call
inline bool g_hold_referee = false;  // PRIDE list input in the referee column: no referee scroll

inline void MakeRecords(uint8_t* base) {
  const auto& venues = Venues();
  if (g_art.size() < venues.size()) g_art.resize(venues.size());
  for (size_t i = 0; i < venues.size(); ++i)
    for (int k = 0; k < 3; ++k)
      if (venues[i].art[k] && !g_art[i].rec[k]) {
        uint32_t r = REX_KERNEL_MEMORY()->SystemHeapAlloc(kRecBytes);
        if (!r) continue;
        Store32(base, r, 0xFFFF);
        Store32(base, r + 4, 0);
        g_art[i].rec[k] = r;
      }
}

// Use the two native center thumbnail elements. Leave all stock records intact.
inline void ShowBrazilThumb(PPCContext& ctx, uint8_t* base, uint32_t m) {
  if (!Ours(m) || !ufc3_vt::Active() || !g_screen.pride) return;
  int i=g_screen.list[g_screen.v].venue;
  if (i<0 || i>=int(g_art.size()) || !g_art[i].loaded[2]) return;
  auto& v=Venues()[i];
  if (!((v.id==77 && v.default_ref==504) || (v.id==78 && v.default_ref==500) ||
        (v.id==79 && v.default_ref==507) || (v.id==80 && v.default_ref==506))) return;
  const uint32_t rec=g_art[i].rec[2];
  ufc3_ref::CallVt(ctx,base,m,232,Load32(base,ufc3_ref::kStripElems+16),rec,0xFFFFFFFF);
  ufc3_ref::CallVt(ctx,base,m,232,494,rec,0xFFFFFFFF);
  if (Trace()) REXLOG_INFO("[vt] official portrait v{} -> {:08X}",v.id,rec);
}

inline uint32_t OwnRecord(int venue, bool pic) {
  if (venue < 0 || venue >= int(g_art.size())) return 0;
  return g_art[venue].rec[pic ? 1 : 0];
}

}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_8299C678) {
  uint32_t m = ctx.r3.u32;
  if (ufc3_venues::Trace())
    REXLOG_INFO("[venues] pics enter {:08X} phase={} count={}", m, ufc3_venues::Load32(base, m + 208),
                ufc3_venues::Load32(base, m + ufc3_venues::kCount));
  __imp__sub_8299C678(ctx, base);
  ufc3_venues::Enter(base, m);
  ufc3_venues::ShowCurrentName(base);
  if (ufc3_venues::Ours(m)) {
    // The screen drew its strip before our list existed: draw it again so every element holds the
    // address of the record its entry shows (the cursor may sit on an extra venue).
    ufc3_venues::MakeRecords(base);
    PPCContext c = ctx;
    c.r3.u64 = m;
    sub_8299B5F0(c, base);
  }
  ufc3_ref::Enter(ctx, base, m);
  ufc3_venues::ShowBrazilOfficial(ctx,base,m);
}

// --ufc3_trace_venues: every element id of the screen's scene (layer 0, object 0, as sub_828F84C8 reads
// it: [scene+36] -> [+16][0] = obj; [obj+16]+4 = id table {+24 count, +28 {u32 n, u16* nodes}[]};
// nodes at [obj+12], 316 bytes each), with each node's bytes, once per screen and again in the referee column.
inline void TraceSceneNodes(uint8_t* base, uint32_t m) {
  using namespace ufc3_venues;
  static uint32_t done_for = 0, done_col1 = 0, col1_frames = 0;
  col1_frames = Load32(base, m + 220) == 1 ? col1_frames + 1 : 0;
  bool col1 = col1_frames >= 40;   // referee column, its switch animation done
  if (done_for == m && (!col1 || done_col1 == m)) return;
  if (col1) done_col1 = m;
  done_for = m;
  uint32_t scene = Load32(base, m + 172);
  uint32_t layer = scene ? Load32(base, scene + 36) : 0;
  uint32_t objs = layer ? Load32(base, layer + 16) : 0;
  uint32_t obj = (layer && Load32(base, layer + 12) > 0 && objs) ? Load32(base, objs) : 0;
  uint32_t t1 = obj ? Load32(base, obj + 16) : 0;
  uint32_t t = t1 ? Load32(base, t1 + 4) : 0;
  uint32_t nodes = obj ? Load32(base, obj + 12) : 0;
  if (!t || !nodes) {
    REXLOG_INFO("[venues] scene {:08X}: no id table", m);
    return;
  }
  uint32_t n = Load32(base, t + 24), arr = Load32(base, t + 28);
  REXLOG_INFO("[venues] scene {:08X} obj {:08X}: {} ids, nodes {:08X}", m, obj, n, nodes);
  // every node by index (each starts with its object's address), whatever its id
  for (uint32_t i = 0; i < 1024 && Load32(base, nodes + i * 316) == obj; ++i) {
    std::string hex;
    char b[12];
    for (uint32_t o = 0; o < 316; o += 4) {
      std::snprintf(b, sizeof b, "%08X ", Load32(base, nodes + i * 316 + o));
      hex += b;
    }
    REXLOG_INFO("[venues] node idx {} col {}: {}", i, Load32(base, m + 220), hex);
  }
  for (uint32_t id = 0; id < n && id < 4096; ++id) {
    uint32_t cnt = Load32(base, arr + 8 * id), list = Load32(base, arr + 8 * id + 4);
    for (uint32_t j = 0; j < cnt && j < 8; ++j) {
      int16_t idx = int16_t((base[list + 2 * j] << 8) | base[list + 2 * j + 1]);
      uint32_t node = nodes + uint32_t(idx) * 316;
      std::string hex;
      char b[12];
      for (uint32_t o = 0; o < 316; o += 4) {
        std::snprintf(b, sizeof b, "%08X ", Load32(base, node + o));
        hex += b;
      }
      REXLOG_INFO("[venues] node id {} #{} idx {} @{:08X}: {}", id, j, idx, node, hex);
    }
  }
}

// Venue screen state for --ufc3_trace_venues: logged when it changes.
inline void TraceInput(uint8_t* base, uint32_t m, const char* when) {
  using namespace ufc3_venues;
  static uint32_t last[6] = {};
  uint32_t now[6] = {m, Load32(base, m + 136), Load32(base, m + 220), Load32(base, m + kCount),
                     Load32(base, m + kSel), Load32(base, m + 1544)};
  if (std::memcmp(now, last, sizeof now) == 0) return;
  std::memcpy(last, now, sizeof now);
  REXLOG_INFO("[venues] input {} {:08X}: +136={} column={} count={} sel={} anim={} ours={}", when, m,
              now[1], now[2], now[3], now[4], int32_t(now[5]), Ours(m));
}

inline void TracePicsAfterInput(uint8_t* base, uint32_t m);

extern "C" REX_FUNC(sub_8299B9C0) {
  using namespace ufc3_venues;
  uint32_t m = ctx.r3.u32;
  if (Trace()) TraceInput(base, m, "pre");
  if (Trace() && Load32(base, m + 208) == 4) TraceSceneNodes(base, m);
  const uint32_t ref0 = ufc3_ref::PreInput(base, m);
  if (!Ours(m)) {
    __imp__sub_8299B9C0(ctx, base);
    ufc3_ref::PostInput(base, m, ref0);
    return;
  }
  Screen& s = g_screen;
  int g0 = int(Load32(base, m + kSel));
  Layout(base, g0, s.v);
  s.in_input = true;
  s.g_in = g0;
  s.v_in = s.v;
  // PRIDE: the stock list code instead of the handler's "fixed in PRIDE" exit (see the top).
  uint32_t mode = 0, mode_vt = 0;
  if (s.pride && s.list.size() > 1) {
    g_pride_input_ms.store(GetTickCount64());
    mode = Load32(base, kModePtr);
    mode_vt = mode ? Load32(base, mode) : 0;
    uint32_t fake = mode_vt ? FakeModeVtable(base, mode_vt) : 0;
    if (fake) Store32(base, mode, fake);
    else mode = 0;
  }
  // PRIDE keeps its referee: a step in the referee column is taken back (referee and its
  // animation counter as they were, so the end-of-step redraw never runs) and its strip scroll
  // (scr_up_r / scr_dwn_r) is not played: started and never reset, it left a second referee
  // thumbnail standing above the referee icon.
  const bool referee_column = mode && Load32(base, m + 220) != 0;
  const uint32_t referee = Load32(base, m + 1464), anim = Load32(base, m + 1544);
  g_hold_referee = referee_column;
  __imp__sub_8299B9C0(ctx, base);
  g_hold_referee = false;
  if (referee_column && Load32(base, m + 1464) != referee) {
    Store32(base, m + 1464, referee);
    Store32(base, m + 1544, anim);
    if (Trace()) REXLOG_INFO("[venues] PRIDE list: referee step taken back");
  }
  if (mode && Load32(base, mode) != mode_vt) Store32(base, mode, mode_vt);
  if (!Ours(m)) return;   // the screen went away inside
  ufc3_ref::PostInput(base, m, ref0);
  int g1 = int(Load32(base, m + kSel));
  s.v = Mod(s.v + Norm9(g1 - g0), int(s.list.size()));
  s.in_input = false;
  Restore(base);
  Store32(base, m + kSel, s.pride ? 0 : uint32_t(s.list[s.v].slot));
  ShowCurrentName(base);
  if (g1 != g0) ShowBrazilOfficial(ctx,base,m);
  if (g1 != g0 && Trace()) {
    TracePicsAfterInput(base, m);
    const Entry& e = s.list[s.v];
    REXLOG_INFO("[venues] cursor -> {} ({})", s.v,
                e.venue >= 0 ? Venues()[e.venue].name : "stock slot " + std::to_string(e.slot));
  }
}

extern "C" REX_FUNC(sub_8299B5F0) {
  using namespace ufc3_venues;
  uint32_t m = ctx.r3.u32;
  if (!Ours(m)) return __imp__sub_8299B5F0(ctx, base);
  Screen& s = g_screen;
  if (s.in_input) {   // called by the input handler: follow its cursor
    int g = int(Load32(base, m + kSel));
    Layout(base, g, CurV(base));
    g_redirect = true;
    __imp__sub_8299B5F0(ctx, base);
    g_redirect = false;
    return;
  }
  Layout(base, int(Load32(base, m + kSel)), s.v);
  g_redirect = true;
  __imp__sub_8299B5F0(ctx, base);
  g_redirect = false;
  Restore(base);
}

extern "C" REX_FUNC(sub_8299C188) {
  using namespace ufc3_venues;
  uint32_t m = ctx.r3.u32;
  __imp__sub_8299C188(ctx, base);
  ufc3_ref::Restored(ctx, base, m);
  if (Ours(m) && !g_screen.in_input) {
    g_screen.v = g_screen.pride ? 0 : int(Load32(base, m + kSel));
    if (g_screen.v >= int(g_screen.list.size())) g_screen.v = 0;
    ShowCurrentName(base);
    PPCContext c = ctx;
    c.r3.u64 = m;
    sub_8299B5F0(c, base);
  }
}

// The stage of the cursor (and "is it Any?") as the stock list would answer
// for the entry's base slot; a confirm in progress notes the extra venue.
// "Any" on the UFC list: the stock game draws only from its own arenas. The first time a confirm reads the cursor
// while it sits on "Any", one entry is drawn from the whole list (stock arenas and extra venues alike, "Any" itself
// left out) and the cursor stands on it until the confirm returns, so the confirm treats it exactly as a pick of
// that entry (stage, venue, default referee). VenueConfirm puts the cursor back on "Any" afterwards.
namespace ufc3_venues {
inline int g_any_saved_v = -1;   // cursor to put back after the confirm (-1 = no draw in this confirm)
inline bool g_any_checked = false;
inline void DrawForAny(uint8_t* base) {
  Screen& s = g_screen;
  if (g_confirm_depth <= 0 || g_any_checked || s.pride || s.in_input) return;
  g_any_checked = true;
  const int v = CurV(base);
  if (s.list[v].venue >= 0 || s.list[v].slot != 0 || s.list.size() < 3) return;
  static std::mt19937 rng{std::random_device{}()};
  int pick = 1 + int(rng() % uint32_t(s.list.size() - 1));   // entry 0 = "Any"
  if (s.list[pick].venue < 0 && s.list[pick].slot == 0) return;
  g_any_saved_v = s.v;
  s.v = pick;
  const Entry& e = s.list[pick];
  REXLOG_INFO("[venues] 'Any' -> {}", e.venue >= 0 ? Venues()[e.venue].name : "stock slot " + std::to_string(e.slot));
}
}  // namespace ufc3_venues

inline void WithStockCursor(PPCContext& ctx, uint8_t* base, void (*fn)(PPCContext&, uint8_t*), bool note) {
  using namespace ufc3_venues;
  uint32_t m = ctx.r3.u32;
  if (!Ours(m)) return fn(ctx, base);
  DrawForAny(base);
  const Entry& e = g_screen.list[CurV(base)];
  uint32_t sel = Load32(base, m + kSel);
  Store32(base, m + kSel, g_screen.pride ? 0 : uint32_t(e.slot));
  fn(ctx, base);
  Store32(base, m + kSel, sel);
  if (note && g_confirm_depth > 0) {
    g_pending = e.venue;
    g_pending_set = true;
  }
}

extern "C" REX_FUNC(sub_8299C410) {
  using namespace ufc3_venues;
  const uint32_t m = ctx.r3.u32;
  const bool ours = Ours(m) && !g_screen.pride;
  if (ours) DrawForAny(base);   // before reading the entry: "Any" may stand for an extra venue in this confirm
  const int venue = ours ? g_screen.list[CurV(base)].venue : -1;
  WithStockCursor(ctx, base, __imp__sub_8299C410, true);
  // Exhibition reselect: C678 shows the short UFC list for custom counts, but C410
  // only decodes it for five rounds. Resolve an explicit stock slot without changing rules.
  if (venue < 0 && g_confirm_depth > 0 && uint32_t(ctx.lr) == 0x829C3290 && ctx.r3.u32 == 0) {
    const uint8_t rounds = base[kSettings + 0x32924];
    const uint32_t count = ours && g_screen.laid_out ? g_screen.count : Load32(base, m + kCount);
    if (count == 6 && (rounds == 1 || rounds == 2 || rounds == 4)) {
      const uint32_t slot = ours ? uint32_t(g_screen.list[CurV(base)].slot) : Load32(base, m + kSel);
      if (slot > 0 && slot < count) ctx.r3.u64 = Load32(base, kUfcTable + 32 + (slot - 1) * 4);
    }
  }
  // An extra UFC venue is its own base stage: on the 5-round list (table 0x82107C74) stages 2, 1 and 30 have no slot
  if (venue >= 0 && ctx.r3.s32 != Venues()[venue].base) {
    if (Trace()) REXLOG_INFO("[venues] {}: cursor stage {} -> {}", Venues()[venue].name, ctx.r3.s32, Venues()[venue].base);
    ctx.r3.s64 = Venues()[venue].base;
  }
}
extern "C" REX_FUNC(sub_8299B8C8) { WithStockCursor(ctx, base, __imp__sub_8299B8C8, false); }

// Era venues (venues.txt default_ref): referee "Any" stands for the venue's own referee. The confirm stores the
// pick (sub_8299B848, the referee of the cursor; "Any" = random) as id * 100 at settings +0xA1D0; when that pick
// was "Any" and the confirmed venue has a default_ref, the field gets the default instead. A referee picked by
// name, stock venues and PRIDE stay as they were.
// The confirm functions run every frame on the screen; only a call that confirmed (the pick or SetStage ran inside
// it) touches the field, else the last fight's venue (still g_active) wrote its default over the screen's value
// every frame (and over quick_fight.h's no-confirm sentinel: a false confirm with the old venue, VENUE-CHAIN-STALE).
inline void DefaultRef(uint8_t* base, uint32_t picks_before, uint32_t sets_before, uint32_t m) {
  using namespace ufc3_venues;
  if (g_active < 0) return;
  const Venue& v = Venues()[g_active];
  if (!v.default_ref) return;
  if (v.pride) {
    // UFC-JAPAN-PRESENTATION (12-13): a PRIDE-list venue with a default_ref fights under that referee. The PRIDE screen
    // has no referee pick (the confirm forces 507), so every confirm of the venue stores it; ref 502 without his pack
    // files -> 500. The PRIDE flow plays any referee model (selftest jp-xA, ref 500: "fight scene referee 500").
    if (ufc3_ref::g_picks == picks_before && g_confirm_sets == sets_before) return;
    const int ref = v.default_ref == ufc3_ref::kId && !ufc3_ref::Active() ? 500 : v.default_ref;
    const uint32_t old = Load32(base, kSettings + 0xA1D0);
    Store32(base, kSettings + 0xA1D0, uint32_t(ref) * 100);
    REXLOG_INFO("[venues] {}: referee -> {} (PRIDE venue default_ref {}; was {})", v.name, ref, v.default_ref, old / 100);
    return;
  }
  if (base[kSettings + 0x32922] == 1 || base[kSettings + 0x32922] == 2) return;
  bool any;
  if (ufc3_ref::g_picks != picks_before) any = ufc3_ref::g_pick_any;   // the pick ran inside this confirm
  else if (g_confirm_sets != sets_before && ufc3_ref::IsScreen(base, m)) any = Load32(base, m + ufc3_ref::kCursor) == 0;
  else return;
  uint32_t old = Load32(base, kSettings + 0xA1D0);
  if (!any) {
    if (Trace()) REXLOG_INFO("[venues] {}: referee picked by name ({}), default_ref not used", v.name, old / 100);
    return;
  }
  if (v.default_ref == ufc3_ref::kId && !ufc3_ref::Active()) {
    REXLOG_INFO("[venues] {}: default_ref {} not available (no referee 502 files), 'Any' stays random", v.name,
                v.default_ref);
    return;
  }
  Store32(base, kSettings + 0xA1D0, uint32_t(v.default_ref) * 100);
  REXLOG_INFO("[venues] {}: referee 'Any' -> {} (venue default; random pick was {})", v.name, v.default_ref, old / 100);
}

inline void VenueConfirm(PPCContext& ctx, uint8_t* base, void (*fn)(PPCContext&, uint8_t*)) {
  using namespace ufc3_venues;
  if (g_confirm_depth == 0) {
    g_any_checked = false;
    g_any_saved_v = -1;
  }
  ++g_confirm_depth;
  g_pending_set = false;
  const uint32_t picks = ufc3_ref::g_picks, sets = g_confirm_sets, m = g_screen.m;
  fn(ctx, base);
  --g_confirm_depth;
  g_pending_set = false;
  if (g_confirm_depth == 0 && g_any_saved_v >= 0) {   // back on "Any" (the screen may show it again)
    if (g_screen.m == m && g_any_saved_v < int(g_screen.list.size())) g_screen.v = g_any_saved_v;
    g_any_saved_v = -1;
  }
  if (g_confirm_depth == 0) DefaultRef(base, picks, sets, m);
}

namespace ufc3_venues {
inline void (*g_before_confirm)(PPCContext&, uint8_t*) = nullptr;  // quick_fight.h (test option)
inline void (*g_after_confirm)(PPCContext&, uint8_t*) = nullptr;
}  // namespace ufc3_venues
extern "C" REX_FUNC(sub_829C3180) {
  if (ufc3_venues::g_before_confirm) ufc3_venues::g_before_confirm(ctx, base);
  VenueConfirm(ctx, base, __imp__sub_829C3180);
  if (ufc3_venues::g_after_confirm) ufc3_venues::g_after_confirm(ctx, base);
}
extern "C" REX_FUNC(sub_82A76CD8) { VenueConfirm(ctx, base, __imp__sub_82A76CD8); }
extern "C" REX_FUNC(sub_82A1DA50) { VenueConfirm(ctx, base, __imp__sub_82A1DA50); }

// ---- fight area (claude/ring-cage-swap; FINDINGS-ring-cage-swap.md) ----
// SetStage writes four fields from the stage range: +0x32910 area type (0 cage, 2 ring, 4 small cage, 5 other),
// +0x3291C cage/ring model index ("oct": 0 octagon_00, 1 octagon_01 small cage, 2 octagon_02 ring, 3 octagon_03
// floor-level ring; 2/3 = "ring" for ~25 behaviour checks, the referee data sys/refd_pride and the arena models'
// ring/octagon visibility tags) and bits 0x3C00 of +0x32980 (cage 0x3800, ring 0x3000, small cage 0x0400).
// A venue with a fight_area (venue_<id>_area.txt) gets those three rewritten for its own cage/ring; the stage number
// and everything keyed on it (walkouts list, sounds, the stage 20-29 helper sub_82D41BF8: forcing that one crashes
// the walkout) stay the base arena's. The stock game does the same for the PRIDE tutorial at the UFC Gym
// (sub_822FB750 / sub_822FBF60: stage 30-36, oct 3).
// Applied after SetStage keyed on the final active venue, and again at the cage/ring load (whoever picked the venue:
// venue screen, quick fight or another hook that sets g_active after SetStage).
// A PRIDE-list venue on a non-PRIDE base: the PRIDE confirm always calls SetStage(20) (829C32B4); for such a venue
// the call is retargeted to the venue's base stage.
// Research/test: --ufc3_fight_area forces an area on every fight stage (no venue needed). Forcing the stage 20-29
// helper sub_82D41BF8 as well crashes at the walkout (FINDINGS-ring-cage-swap.md), so it stays stage-keyed.
REXCVAR_DEFINE_STRING(ufc3_fight_area, "", "ufc3",
                      "Research: force the fight area on every fight stage: ring (octagon_02), ring_low (octagon_03), "
                      "cage (octagon_00), cage_small (octagon_01); empty = the venue's / stage's own");
namespace ufc3_venues {
inline int ForcedOct() {
  static const int o = AreaOct(REXCVAR_GET(ufc3_fight_area));
  return o;
}
// The cage/ring model index wanted for this stage, -1 = the stage's own.
inline int WantedOct(int stage) {
  if (stage < 0 || stage > 39) return -1;
  if (ForcedOct() >= 0) return ForcedOct();
  if (g_active >= 0 && Venues()[g_active].base == stage) return Venues()[g_active].area;
  return -1;
}
inline void WriteArea(uint8_t* base, int stage, int oct) {
  static const uint32_t kType[4] = {0, 4, 2, 2}, kBits[4] = {0x3800, 0x0400, 0x3000, 0x3000};
  if (oct < 0 || oct > 3) return;
  uint32_t old_oct = Load32(base, kSettings + 0x3291C), old_type = Load32(base, kSettings + 0x32910);
  uint32_t flags = Load32(base, kSettings + 0x32980), want = (flags & ~0x3C00u) | kBits[oct];
  if (old_oct == uint32_t(oct) && old_type == kType[oct] && flags == want) return;
  Store32(base, kSettings + 0x3291C, uint32_t(oct));
  Store32(base, kSettings + 0x32910, kType[oct]);
  Store32(base, kSettings + 0x32980, want);
  REXLOG_INFO("[fight_area] stage {}: oct {} -> {}, type {} -> {}, flags {:08X} -> {:08X}", stage, old_oct, oct,
              old_type, kType[oct], flags, want);
}
// After SetStage (oct argument "from the range" only; -1 / explicit models are the game's own choice).
inline void ApplyFightArea(uint8_t* base, int stage, int oct_arg) {
  if (oct_arg != 16) return;
  WriteArea(base, stage, WantedOct(stage));
}
// Before SetStage: the PRIDE confirm's SetStage(20) for a PRIDE-list venue on another base arena.
inline void RetargetPrideStage(PPCContext& ctx) {
  if (g_confirm_depth <= 0 || !g_pending_set || g_pending < 0 || ctx.r4.s32 != 20) return;
  const Venue& v = Venues()[g_pending];
  if (!v.pride || v.base == 20 || v.area < 0) return;
  REXLOG_INFO("[fight_area] {}: PRIDE confirm SetStage(20) -> SetStage({})", v.name, v.base);
  ctx.r4.s64 = v.base;
}
// At the cage/ring load: make sure the fields and the model index argument match the active venue.
inline void FightAreaAtLoad(PPCContext& ctx, uint8_t* base) {
  int stage = int(Load32(base, kStage));
  int o = WantedOct(stage);
  if (o < 0) return;
  WriteArea(base, stage, o);
  if (ctx.r4.s32 != o) {
    REXLOG_INFO("[fight_area] cage/ring load: stage {} oct {} -> {}", stage, ctx.r4.s32, o);
    ctx.r4.s64 = o;
  }
}
}  // namespace ufc3_venues
// Order trace (--ufc3_trace_venues): when the fight's move tables (sub_82EB6BC0 -> sub_82B99628) and the match-load
// position/transition lists (sub_82905C48) are built, and what +0x3291C holds then, relative to SetStage and the
// cage/ring load (sub_82C42DB0) logged above.
REX_EXTERN(__imp__sub_82EB6BC0);
REX_EXTERN(__imp__sub_82905C48);
extern "C" REX_FUNC(sub_82EB6BC0) {
  using namespace ufc3_venues;
  if (Trace())
    REXLOG_INFO("[fight_area] order: move tables (sub_82EB6BC0) stage {} oct {}", int(Load32(base, kStage)),
                int(Load32(base, kSettings + 0x3291C)));
  __imp__sub_82EB6BC0(ctx, base);
}
extern "C" REX_FUNC(sub_82905C48) {
  using namespace ufc3_venues;
  if (Trace())
    REXLOG_INFO("[fight_area] order: position/transition lists (sub_82905C48) stage {} oct {}",
                int(Load32(base, kStage)), int(Load32(base, kSettings + 0x3291C)));
  __imp__sub_82905C48(ctx, base);
}
// Early write for the moveset setup sub_82B9F320 (per fighter at fight load; Rules mixer reads +0x3291C at
// 0x82B9F3DC). Mid-asm hook at 0x82B9F334, after the prologue (config/functions.toml; the function itself is
// replaced by skip_trace_calls.h): the final active venue's area is written before the moveset reads it, which
// covers a venue picked after SetStage (career).
void ufc3_fight_area_moveset(PPCRegister& r3) {
  using namespace ufc3_venues;
  uint8_t* base = REX_KERNEL_MEMORY()->virtual_membase();
  int stage = int(Load32(base, kStage));
  int o = WantedOct(stage);
  if (Trace())
    REXLOG_INFO("[fight_area] order: moveset setup (sub_82B9F320, fighter {:08X}) stage {} oct {} wanted {}", r3.u32,
                stage, int(Load32(base, kSettings + 0x3291C)), o);
  if (o >= 0) WriteArea(base, stage, o);
}
// ---- end fight area ----

namespace ufc3_venues { inline void SyncTransition(uint8_t* base); }
extern "C" REX_FUNC(sub_82ED9C08) {
  using namespace ufc3_venues;
  if (g_event_setup) g_event_setup(ctx, base);
  RetargetPrideStage(ctx);   // fight area: PRIDE-list venue on a non-PRIDE base arena
  if (g_stage_retarget && g_confirm_depth <= 0 && g_career_pick == kCareerUntouched)
    if (int s = g_stage_retarget(base, ctx.r4.s32); s >= 0 && s != ctx.r4.s32) ctx.r4.s64 = s;
  int stage = ctx.r4.s32;
  if (g_confirm_depth > 0) ++g_confirm_sets;
  const auto& venues = Venues();
  if (!venues.empty()) {
    int before = g_active;
    // Career fight setup calls SetStage(0) (corner setup) before SetStage(ev+44): a venue pick waits for the call
    // with its base stage; kCareerNone takes the first call. The director resets the pick after the setup.
    if (g_career_pick >= 0 && g_career_pick < int(venues.size()) && venues[g_career_pick].base == stage) {
      g_active = g_career_pick;
      g_career_active = true;
      g_career_pick = kCareerUntouched;
    } else if (g_career_pick == kCareerNone) {
      if (g_career_active) g_active = -1;
      g_career_active = false;
      g_career_pick = kCareerUntouched;
    } else if (g_career_pick >= 0) {
      // not its stage yet: keep the pick for the next call
    } else if (g_confirm_depth > 0 && g_pending_set) {
      g_active = (g_pending >= 0 && venues[g_pending].base == stage) ? g_pending : -1;
      g_career_active = false;
      g_pending_set = false;
    } else if (int vi = g_stage_pick ? g_stage_pick(base, stage) : -1;
               vi >= 0 && vi < int(venues.size()) && venues[vi].base == stage) {
      g_active = vi;
      g_career_active = true;
    } else if (g_active >= 0 && stage >= 0 && stage != venues[g_active].base) {
      g_active = -1;
      g_career_active = false;
    }
    if (Trace())
      REXLOG_INFO("[venues] SetStage({}, {}, {}) lr={:08X} confirm={} active: {} -> {}", stage,
                  ctx.r5.s32, ctx.r6.s32, uint32_t(ctx.lr), g_confirm_depth,
                  before >= 0 ? venues[before].name : "-", g_active >= 0 ? venues[g_active].name : "-");
  }
  // Resolve after the venue overrides, including fresh selections on the same stage.
  const bool selected = g_active >= 0 && g_active < int(venues.size());
  const int event_id = selected ? venues[g_active].id : (g_active == -1 ? -1 : -2);
  const auto look = bd::gpu::pride_lighting::resolve(event_id, selected ? venues[g_active].base : -1, stage);
  bd::gpu::decision::lineupMatch.store(0);
  bd::gpu::pride_lighting::loadedSaitama.store(false);
  bd::gpu::pride_lighting::loadedExhibition.store(0);
  bd::gpu::pride_lighting::loadedDojoRing.store(false);
  bd::gpu::pride_lighting::loadedWhite.store(false);
  bd::gpu::pride_lighting::brazilTape.store(bd::gpu::pride_lighting::brazilProfile(event_id,selected ? venues[g_active].base : -1,stage), std::memory_order_relaxed);
  bd::gpu::pride_lighting::active.store(look, std::memory_order_relaxed);
  if (Trace())
    REXLOG_INFO("[light5] event={} stage={} profile={} skin={}", event_id, stage,
                unsigned(look), unsigned(bd::gpu::pride_lighting::skin(look)));
  int oct_arg = ctx.r6.s32;
  __imp__sub_82ED9C08(ctx, base);
  ufc3_venues::ApplyFightArea(base, stage, oct_arg);
  // every stage change (exhibition venue screen and the in-match venue change alike): the FN wipe's name and
  // resident textures follow the venue state right away, before the wipe plays
  if (!venues.empty()) ufc3_venues::SyncTransition(base);
}

// ---- venue screen pictures: own records (load, element redirect, teardown) + trace ----
REX_EXTERN(__imp__sub_8299D070);  // venue screen: per-frame loader (vt+16)
REX_EXTERN(__imp__sub_8299CE00);  // venue screen: teardown (dtor body)
REX_EXTERN(__imp__sub_828F7C58);  // base screen vt+232: element <- texture record address
REX_EXTERN(__imp__sub_828F7930);  // base screen vt+120: play a scene animation by name
REX_EXTERN(sub_82757F60);  // new texture object (96 bytes)
REX_EXTERN(sub_8277E068);  // record handle for a texture (out, handle table, texture)
REX_EXTERN(sub_8279C6C8);  // current texture memory pool
REX_EXTERN(sub_8279D358);  // set texture memory pool
REX_EXTERN(sub_82748FE0);  // deferred texture destroy (queue, texture)
REX_EXTERN(sub_822841B0);  // release a record's handle

namespace ufc3_venues {
constexpr uint32_t kScreenVt = 0x82107DC0;
constexpr uint32_t kPhase = 208;
inline bool IsVenueScreen(uint8_t* base, uint32_t m) { return m && Load32(base, m) == kScreenVt; }
inline uint32_t g_elem_addr[512] = {};   // trace: last record address per element id
inline std::string CStr(uint8_t* base, uint32_t a, size_t max = 48) {
  std::string s;
  for (size_t i = 0; a && i < max && base[a + i]; ++i) s += char(base[a + i]);
  return s;
}
inline const char* RecKind(uint32_t m, uint32_t r, int& k) {
  if (r >= m + kThumbs && r < m + kThumbs + kSlots * kRecBytes) { k = int((r - m - kThumbs) / kRecBytes); return "thumb"; }
  if (r >= m + kPics && r < m + kPics + kSlots * kRecBytes) { k = int((r - m - kPics) / kRecBytes); return "pic"; }
  if (r >= m + 1464 && r < m + 1464 + 9 * kRecBytes) { k = int((r - m - 1464) / kRecBytes); return "ref"; }
  k = -1;
  return "other";
}
}  // namespace ufc3_venues

inline void TracePicsAfterInput(uint8_t* base, uint32_t m) {
  using namespace ufc3_venues;
  for (uint32_t e : {451u, 459u, 460u}) {
    uint32_t a = g_elem_addr[e];
    if (a) REXLOG_INFO("[venues] pics after input sel={} elem {} @{:08X} now = {:08X} {:08X}", Load32(base, m + kSel), e, a,
                       Load32(base, a), Load32(base, a + 4));
  }
}

namespace ufc3_venues {
// vt+12 of the texture object (sub_82785F60): texture from DDS bytes in memory (the stock loader's call).
inline void TexFromMemory(PPCContext& ctx, uint8_t* base, uint32_t tex, uint32_t data, uint32_t size) {
  PPCContext saved = ctx;
  ctx.r3.u64 = tex;
  ctx.r4.u64 = 0;
  ctx.r5.u64 = data;
  ctx.r6.u64 = size;
  ctx.r7.u64 = 0;
  ctx.r8.u64 = 1;
  ctx.ctr.u64 = Load32(base, Load32(base, tex) + 12);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  ctx = saved;
}

// The extra venues' textures, loaded as the stock loader loads its own (sub_8299D070 phase 2).
inline void LoadArt(PPCContext& ctx, uint8_t* base, uint32_t m) {
  const auto& venues = Venues();
  MakeRecords(base);
  int done = 0;
  for (const Entry& e : g_screen.list) {
    if (e.venue < 0) continue;
    OwnArt& a = g_art[e.venue];
    for (int k = 0; k < 3; ++k) {
      if (k==2 && (!ufc3_vt::Active() || !g_screen.pride)) continue;
      if (!venues[e.venue].art[k] || !a.rec[k] || a.loaded[k]) continue;
      std::ifstream f(pt6::input(StageDir() / ArtFile(venues[e.venue], k)), std::ios::binary);
      std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      if (bytes.size() < 128 || std::memcmp(bytes.data(), "DDS ", 4) != 0) {
        REXLOG_WARN("[venues] {}: {} unreadable", venues[e.venue].name, ArtFile(venues[e.venue], k));
        continue;
      }
      uint32_t buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(uint32_t(bytes.size()));
      if (!buf) continue;
      std::memcpy(base + buf, bytes.data(), bytes.size());
      PPCContext c = ctx;
      c.r3.u64 = 0;
      sub_82757F60(c, base);   // new texture object
      uint32_t tex = c.r3.u32;
      if (!tex) {
        REX_KERNEL_MEMORY()->SystemHeapFree(buf);
        continue;
      }
      c = ctx;
      c.r3.u64 = a.rec[k];
      c.r4.u64 = Load32(base, kHandleTable);
      c.r5.u64 = tex;
      sub_8277E068(c, base);   // record handle
      Store32(base, a.rec[k] + 4, tex);
      c = ctx;
      sub_8279C6C8(c, base);
      uint32_t old = c.r3.u32;
      c = ctx;
      c.r3.u64 = 27;
      sub_8279D358(c, base);
      TexFromMemory(ctx, base, tex, buf, uint32_t(bytes.size()));
      c = ctx;
      c.r3.u64 = old;
      sub_8279D358(c, base);
      a.buf[k] = buf;
      a.loaded[k] = true;
      ++done;
      if (Trace())
        REXLOG_INFO("[venues] pics own {} {} @{:08X} = {:08X} {:08X} ({} bytes)", venues[e.venue].name,
                    k==2 ? "official" : (k ? "picture" : "thumb"), a.rec[k], Load32(base, a.rec[k]), tex, bytes.size());
    }
  }
  if (done) { g_art_owner = m; ShowBrazilThumb(ctx,base,m); }
}

inline void FreeArt(PPCContext& ctx, uint8_t* base, uint32_t m) {
  if (!g_art_owner || g_art_owner != m) return;
  for (OwnArt& a : g_art)
    for (int k = 0; k < 3; ++k) {
      if (!a.loaded[k]) continue;
      PPCContext c = ctx;
      c.r3.u64 = Load32(base, kTexReleaser);
      c.r4.u64 = Load32(base, a.rec[k] + 4);
      sub_82748FE0(c, base);   // destroy once the GPU is done with it
      c = ctx;
      c.r3.u64 = a.rec[k];
      sub_822841B0(c, base);   // release the handle
      Store32(base, a.rec[k], 0xFFFF);
      Store32(base, a.rec[k] + 4, 0);
      if (a.buf[k]) REX_KERNEL_MEMORY()->SystemHeapFree(a.buf[k]);
      a.buf[k] = 0;
      a.loaded[k] = false;
    }
  g_art_owner = 0;
  if (Trace()) REXLOG_INFO("[venues] pics own textures released {:08X}", m);
}
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_8299D070) {
  using namespace ufc3_venues;
  uint32_t m = ctx.r3.u32;
  uint32_t a = Load32(base, m + kPhase);
  __imp__sub_8299D070(ctx, base);
  uint32_t b = Load32(base, m + kPhase);
  if (a == 2 && b == 3 && Ours(m)) LoadArt(ctx, base, m);
  if (a == 2 && b == 3) ufc3_ref::LoadThumb(ctx, base, m);
  if (!Trace() || a == b) return;
  REXLOG_INFO("[venues] pics phase {}->{} {:08X} count={} pkgs={:08X} {:08X} {:08X}", a, b, m,
              Load32(base, m + kCount), Load32(base, m + 1532), Load32(base, m + 1536), Load32(base, m + 1540));
  if (b == 3)
    for (int k = 0; k < kSlots; ++k) {
      uint32_t t = m + kThumbs + k * kRecBytes, p = m + kPics + k * kRecBytes;
      REXLOG_INFO("[venues] pics rec thumb[{}] @{:08X} = {:08X} {:08X}  pic[{}] @{:08X} = {:08X} {:08X}", k, t,
                  Load32(base, t), Load32(base, t + 4), k, p, Load32(base, p), Load32(base, p + 4));
    }
}

extern "C" REX_FUNC(sub_8299CE00) {
  using namespace ufc3_venues;
  if (Trace()) REXLOG_INFO("[venues] pics teardown {:08X}", ctx.r3.u32);
  FreeArt(ctx, base, ctx.r3.u32);
  ufc3_ref::FreeThumb(ctx, base, ctx.r3.u32);
  __imp__sub_8299CE00(ctx, base);
}

// Base screen vt+232 (element <- record address), shared by every screen: while our sub_8299B5F0 call
// runs, a thumbnail/picture record of the venue screen is swapped for the one of the entry that element
// shows (the venue's own, or its base arena's stock record). The element keeps that address.
extern "C" REX_FUNC(sub_828F7C58) {
  using namespace ufc3_venues;
  uint32_t m = ctx.r3.u32;
  if (g_redirect && Ours(m)) {
    uint32_t r = ctx.r5.u32;
    bool thumb = r >= m + kThumbs && r < m + kThumbs + kSlots * kRecBytes;
    bool pic = r >= m + kPics && r < m + kPics + kSlots * kRecBytes;
    if (thumb || pic) {
      int k = int((r - m - (pic ? kPics : kThumbs)) / kRecBytes);
      const Screen& s = g_screen;
      const Entry& e = s.list[Mod(CurV(base) + Norm9(k - int(Load32(base, m + kSel))), int(s.list.size()))];
      uint32_t own = e.venue >= 0 ? OwnRecord(e.venue, pic) : 0;
      ctx.r5.u64 = own ? own : m + (pic ? kPics : kThumbs) + uint32_t(s.pride ? 0 : e.slot) * kRecBytes;
    }
  }
  if (Trace() && IsVenueScreen(base, m)) {
    uint32_t e = ctx.r4.u32, r = ctx.r5.u32;
    int k;
    const char* kind = RecKind(m, r, k);
    if (e < 512) g_elem_addr[e] = r;
    REXLOG_INFO("[venues] pics elem {} <- {:08X} ({} {}) = {:08X} {:08X}", e, r, kind, k, Load32(base, r),
                Load32(base, r + 4));
  }
  __imp__sub_828F7C58(ctx, base);
}

namespace ufc3_venues {
// belt_marks.h: true = the call was captured (not played), while it runs the select screen's stock mark code.
inline bool (*g_anim_capture)(uint8_t* base, uint32_t name) = nullptr;
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_828F7930) {
  using namespace ufc3_venues;
  if (g_anim_capture && g_anim_capture(base, ctx.r4.u32)) {
    ctx.r3.u64 = 1;
    return;
  }
  if (!IsVenueScreen(base, ctx.r3.u32)) return __imp__sub_828F7930(ctx, base);
  std::string name = CStr(base, ctx.r4.u32);
  bool skip = g_hold_referee && (name == "scr_up_r" || name == "scr_dwn_r");
  if (Trace()) REXLOG_INFO("[venues] anim '{}' r6={} r7={}{}", name, ctx.r6.s32, ctx.r7.s32, skip ? " (held)" : "");
  if (skip) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_828F7930(ctx, base);
}

// ---- cage fence size per venue (claude/wec-cage) ----
// The octagon's fence limits are fixed data, not read from the cage pac: 0x82154268 (435.0, boundary size),
// 0x83333AB0 (the 16-vertex fence prism of the cage area, vec4 x y z w: x/z = +-445 / +-185, y 1 and 800; picked by
// sub_82BC4430, the ring's +-450 and the small area's +-270 prisms sit just before it) and 0x8333B588 (465.0, entry 0
// of a per-area float array). A venue whose cage mesh is scaled by s in x/z (octagon_00_vID.pac: meshes, the 8 wall
// boxes of octagon.ycx and octagon_60.hkx, e.g. the WEC 25 ft cage at 0.8229) gets all of them scaled by s at its
// cage load; every other cage/ring load puts the stock values back. Values first seen = stock (read before any write).
#include "hex_cage.h"   // "walls 6": six-wall fence code for the hexagon cage
REXCVAR_DEFINE_DOUBLE(ufc3_cage_fence_test, 0.0, "ufc3",
                      "Research: cage fence scale for the venue's own cage load (0 = the venue's venue_ID_fence.txt, "
                      "1 = stock fence with the venue's cage mesh)");
namespace ufc3_venues {
constexpr uint32_t kFenceSize = 0x82154268, kFencePrism = 0x83333AB0, kFenceLine = 0x8333B588;
constexpr int kFencePrismVerts = 16;
inline float FenceLoad(uint8_t* base, uint32_t a) {
  uint32_t u = Load32(base, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void FenceStore(uint8_t* base, uint32_t a, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  Store32(base, a, u);
}
// Factors on the stock values: boundary size, fence prism, fence line (1 = stock). venue_ID_fence.txt "scale" sets
// all three; "size" / "prism" / "line" set one each (size and line in units, turned into factors here).
// hex > 0: "walls 6", the prism is a hexagon of that apothem instead (corners on +-x, flat walls on +-z, the two
// spare corners of the 8 as mid-edge points; the friend's helper: apothem 366.19 for fence line 384.03).
struct FenceFactors {
  float size = 1, prism = 1, line = 1, hex = 0;
  bool operator==(const FenceFactors& o) const {
    return size == o.size && prism == o.prism && line == o.line && hex == o.hex;
  }
};
constexpr float kHexPrismPerLine = 366.19f / 384.03f;
inline void HexPrism(float a, float out[8][2]) {
  const float r = a / 0.8660254f, h = r / 2;   // corner radius, half wall
  const float pts[8][2] = {{-r, 0}, {-h, a}, {h, a}, {(h + r) / 2, a / 2}, {r, 0}, {h, -a}, {-h, -a}, {-(h + r) / 2, -a / 2}};
  std::memcpy(out, pts, sizeof pts);
}
inline void CageFence(uint8_t* base, FenceFactors f, const char* who) {
  static bool have = false;
  static float size, line, prism[kFencePrismVerts][2];
  static FenceFactors now;
  if (!have) {
    size = FenceLoad(base, kFenceSize);
    line = FenceLoad(base, kFenceLine);
    for (int i = 0; i < kFencePrismVerts; ++i) {
      prism[i][0] = FenceLoad(base, kFencePrism + 16 * i);
      prism[i][1] = FenceLoad(base, kFencePrism + 16 * i + 8);
    }
    have = true;
  }
  if (f == now) return;
  {   // 0x82154268 is .rdata: read-only on the host (a plain write faults), so open its page for the write
    rex::memory::PageAccess old;
    if (!rex::memory::Protect(base + kFenceSize, 4, rex::memory::PageAccess::kReadWrite, &old)) {
      REXLOG_WARN("[venues] cage fence: cannot unprotect 0x{:08X}, stock fence kept", kFenceSize);
      return;
    }
    FenceStore(base, kFenceSize, size * f.size);
    rex::memory::Protect(base + kFenceSize, 4, old);
  }
  FenceStore(base, kFenceLine, line * f.line);
  float hex[8][2];
  if (f.hex > 0) HexPrism(f.hex, hex);
  for (int i = 0; i < kFencePrismVerts; ++i) {   // 8 corners at y 1, the same 8 at y 800
    FenceStore(base, kFencePrism + 16 * i, f.hex > 0 ? hex[i % 8][0] : prism[i][0] * f.prism);
    FenceStore(base, kFencePrism + 16 * i + 8, f.hex > 0 ? hex[i % 8][1] : prism[i][1] * f.prism);
  }
  now = f;
  if (f.hex > 0)
    REXLOG_INFO("[venues] cage fence ({}): size {:.2f}, hexagon prism apothem {:.2f}, line {:.2f}", who, size * f.size,
                f.hex, line * f.line);
  else
    REXLOG_INFO("[venues] cage fence ({}): size {:.2f}, prism {:.2f}/{:.2f} (x{:.4f}), line {:.2f}", who, size * f.size,
                prism[0][0] * f.prism, prism[0][1] * f.prism, f.prism, line * f.line);
}
inline FenceFactors VenueFence(const Venue& v) {
  FenceFactors f;
  double t = REXCVAR_GET(ufc3_cage_fence_test);
  if (t > 0) {   // research override: one scale for all three
    f.size = f.prism = f.line = float(t);
    return f;
  }
  if (v.fence_scale > 0) f.size = f.prism = f.line = v.fence_scale;
  if (v.fence_size > 0) f.size = v.fence_size / 435.0f;
  if (v.fence_prism > 0) f.prism = v.fence_prism;
  if (v.fence_line > 0) f.line = v.fence_line / 465.0f;
  if (v.fence_walls == 6) f.hex = 465.0f * f.line * kHexPrismPerLine;
  return f;
}
}  // namespace ufc3_venues
// ---- end cage fence size ----

extern "C" REX_FUNC(sub_82C42DB0) {
  using namespace ufc3_venues;
  FightAreaAtLoad(ctx, base);   // fight area: the active venue's cage/ring
  int oct = ctx.r4.s32;
  int stage = int(Load32(base, kStage));
  // Final ring model is known only here, after all venue and area overrides.
  bd::gpu::pride_lighting::loadedExhibition.store(0);
  bd::gpu::pride_lighting::loadedDojoRing.store(false);
  bd::gpu::pride_lighting::loadedWhite.store(false);
  bd::gpu::pride_lighting::loadedSaitama.store(
      bd::gpu::pride_lighting::stockRing(g_active, stage, oct));
  if (g_active < 0 || Venues()[g_active].base != stage) {
    if (Trace()) REXLOG_INFO("[venues] cage/ring load: stage {} oct {} (stock)", stage, oct);
    CageFence(base, FenceFactors{}, "stock");
    ufc3_hex_cage::Set(false, 0);
    return __imp__sub_82C42DB0(ctx, base);
  }
  const Venue& v = Venues()[g_active];
  bool po = v.octagon && oct == VenueOct(v);
  bool pl = v.logo != 0;
  uint32_t fmts = (po || pl) ? GuestFormats(base, g_active) : 0;
  if (!fmts) po = pl = false;
  bd::gpu::pride_lighting::loadedDojoRing.store(
      bd::gpu::pride_lighting::dojoRing(v.id, v.base, stage, oct, po && v.pride));
  bd::gpu::pride_lighting::loadedExhibition.store(
      bd::gpu::pride_lighting::exhibitionStage(v.id,v.base,stage,oct,po && v.pride));
  bd::gpu::pride_lighting::loadedWhite.store(
      bd::gpu::pride_lighting::whiteCage(v.id, v.base, stage, oct, po));
  const FenceFactors ff = po && oct == 0 ? VenueFence(v) : FenceFactors{};   // only with the venue's own cage pac
  CageFence(base, ff, v.name.c_str());
  ufc3_hex_cage::Set(ff.hex > 0, 465.0f * ff.line);   // six-wall fence code + the cage object's tables (hex_cage.h)
  uint32_t saved[3] = {Load32(base, kFmtTable), Load32(base, kFmtTable + 4), Load32(base, kFmtTable + 8)};
  if (po) {
    Store32(base, kFmtTable, fmts);
    Store32(base, kFmtTable + 4, fmts);
  }
  if (pl) Store32(base, kFmtTable + 8, fmts + kFmtRoom);
  if (Trace())
    REXLOG_INFO("[venues] cage/ring load: stage {} oct {} -> {}{}{}", stage, oct, v.name,
                po ? " " + OctFile(v) : "", pl ? " " + LogoFile(v) : "");
  __imp__sub_82C42DB0(ctx, base);
  for (int i = 0; i < 3; ++i) Store32(base, kFmtTable + 4 * i, saved[i]);
}

// Arena file per venue: while the arena loader (sub_82CC71D8) runs for an active venue that has its own
// copy of the base arena (stage/<base*100>_v<id>.pac), its one format call gets "stage/%04d_v<id>.pac"
// instead of "stage/%04d.pac". The stage number (and every key built from it) stays the base arena's.
namespace ufc3_venues {
inline uint32_t g_arena_fmt = 0;
inline uint32_t ArenaFormat(uint8_t* base, int venue) {
  static std::vector<uint32_t> made;
  if (made.size() < Venues().size()) made.resize(Venues().size(), 0);
  if (!made[venue]) {
    uint32_t g = REX_KERNEL_MEMORY()->SystemHeapAlloc(kFmtRoom);
    if (!g) return 0;
    std::memset(base + g, 0, kFmtRoom);
    std::snprintf(reinterpret_cast<char*>(base + g), kFmtRoom, "stage/%%04d_v%02d.pac", Venues()[venue].id);
    made[venue] = g;
  }
  return made[venue];
}
// A stock arena with entrances (stage_<NN>_walkouts.txt) can have a copy with the crowd cleared along the walkway:
// stage/<stage*100>_walk.pac (build_venues "stock_walkouts" ... "arena_crowd_clear"), read in exhibition only.
inline bool StockWalkouts(uint8_t* base, int stage);
inline std::string StockArenaFile(int stage) {
  char b[64];
  std::snprintf(b, sizeof b, "%04d_walk.pac", stage * 100);
  return b;
}
inline uint32_t StockArenaFormat(uint8_t* base, int stage) {
  static uint32_t fmt = 0;
  static signed char known[100];          // 0 unknown, 1 yes, -1 no
  if (stage < 0 || stage >= 100 || !StockWalkouts(base, stage)) return 0;
  if (!known[stage]) known[stage] = pt6::exists(StageDir() / StockArenaFile(stage)) ? 1 : -1;
  if (known[stage] < 0) return 0;
  if (!fmt) {
    fmt = REX_KERNEL_MEMORY()->SystemHeapAlloc(kFmtRoom);
    if (!fmt) return 0;
    std::memset(base + fmt, 0, kFmtRoom);
    std::snprintf(reinterpret_cast<char*>(base + fmt), kFmtRoom, "stage/%%04d_walk.pac");
  }
  return fmt;
}
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_82CC71D8) {
  using namespace ufc3_venues;
  int stage = int(Load32(base, kStage));
  std::string to;
  if (g_active >= 0 && Venues()[g_active].base == stage && Venues()[g_active].arena) {
    g_arena_fmt = ArenaFormat(base, g_active);
    to = ArenaFile(Venues()[g_active]);
  } else if (g_active < 0 && (g_arena_fmt = StockArenaFormat(base, stage)) != 0) {
    to = StockArenaFile(stage);
  }
  if (Trace()) REXLOG_INFO("[venues] arena load: stage {}{}", stage, g_arena_fmt ? " -> " + to : "");
  __imp__sub_82CC71D8(ctx, base);
  g_arena_fmt = 0;
}

// Props per venue (the ring girl's round boards object/010..014, ...): the object loader (sub_82BF9EC8) formats
// "object/%03d.pac" with the object number in r5 (one code reference). While a venue with media files is active
// and <mods>/DAT/object/v<id>/<NNN>.pac exists, that call gets "object/v<id>/%03d.pac"; other objects and every
// stock venue keep the disc file. Data: mods_src/venues/tools/era_mat/hud/make_roundcards_54.py.
namespace ufc3_venues {
constexpr uint32_t kObjectFmt = 0x82137274;   // "object/%03d.pac" (.rdata; one code reference, in sub_82BF9EC8)
// Sponsor sheets per venue: the walkout corner banners and the fighters' sponsor logos come from
// menu/Textures/Sptex.mpc / Sptex2.mpc (":CmPATH:Sptex:CmEXT:mpc:CmSDIR:Sptex/0:CmSNAME:%03d"), whose file name the
// game builds with "menu/Textures/%s.%s" (r5 = CmPATH, r6 = CmEXT). While a venue with media files is active and
// <mods>/DAT/menu/Textures/v<id>/<name>.mpc exists, that call gets "menu/Textures/v<id>/%s.%s" (any sheet name, so
// a venue can replace any menu/Textures mpc this way; others and every stock venue keep the disc file).
// Data: mods_src/venues/tools/era_mat/tapout2/make_sptex_55.py.
constexpr uint32_t kTexturesFmt = 0x821244FC; // "menu/Textures/%s.%s"
inline bool ModsFileExists(const std::string& rel);              // defined below (per-venue media)
inline std::string VenueMediaDir(uint8_t* base);
inline uint32_t GuestMovieName(uint8_t* base, const std::string& s);
}  // namespace ufc3_venues

// ---- ring girls per venue (venue 60 STRIKEFORCE: S shield / strikeforce prints on the UFC ring girls' tops) ----
// Character models load through sub_82BCF1D8, which formats "chara/%03d/%03d.pac" (0x82135938, r5 = r6 = id) with the
// string formatter sub_827A37A0. For the ring-girl ids (510 / 512 / 514 / 515) and referees (500-507; PRIDE venues use
// 507, venue 76 ships a recoloured shirt: era_mat/thaigym/ref_shirt_76.py), while a venue with media files is
// active and <mods>/DAT/chara/v<id>/<NNN>/<NNN>.pac exists, that call gets "chara/v<id>/%03d/%03d.pac"; fighters,
// staff and every stock venue keep the disc files. Data: mods_src/venues/tools/era_mat/strikeforce/make_ringgirl_60.py.
namespace ufc3_venues {
constexpr uint32_t kCharaFmt = 0x82135938;    // "chara/%03d/%03d.pac"
inline void RingGirlRedirect(PPCContext& ctx, uint8_t* base) {
  if (ctx.r4.u32 != kCharaFmt) return;
  int id = int(ctx.r5.s32);
  bool referee = id >= 500 && id <= 507;   // venue 76 THAI GYM: Thai stadium referee shirt (THAI-FINAL)
  if (id != 510 && id != 512 && id != 514 && id != 515 && !referee) return;
  std::string dir = VenueMediaDir(base);
  if (dir.empty()) return;
  char num[16];
  std::snprintf(num, sizeof(num), "%03d", id);
  if (!ModsFileExists("chara/" + dir + "/" + num + "/" + num + ".pac")) return;
  uint32_t g = GuestMovieName(base, "chara/" + dir + "/%03d/%03d.pac");
  if (g) ctx.r4.u64 = g;
  if (Trace()) REXLOG_INFO("[venues] {}: chara/{}/{}.pac -> chara/{}/{}/{}.pac", referee ? "referee" : "ring girl", num,
                           num, dir, num, num);
}

// TV cameramen (chara 998, PRIDE-OCT-CAMERAMEN): the crew loader sub_82CC5D68 builds the model name with the guest
// snprintf sub_827A0878 (r3 buf, r4 size, r5 fmt = kCharaFmt, r6 = r7 = 998), not the sprintf formatter above. A venue
// with <mods>/DAT/chara/v<id>/998/998.pac gets that file (venue 90: PRIDE staff tee); every other venue keeps the disc one.
inline void CameramanRedirect(PPCContext& ctx, uint8_t* base) {
  if (ctx.r5.u32 != kCharaFmt || ctx.r6.s32 != 998) return;
  std::string dir = VenueMediaDir(base);
  if (dir.empty() || !ModsFileExists("chara/" + dir + "/998/998.pac")) return;
  uint32_t g = GuestMovieName(base, "chara/" + dir + "/%03d/%03d.pac");
  if (g) ctx.r5.u64 = g;
  if (Trace()) REXLOG_INFO("[venues] cameraman: chara/998/998.pac -> chara/{}/998/998.pac", dir);
}
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_827A37A0) {
  using namespace ufc3_venues;
  RingGirlRedirect(ctx, base);   // ring girls per venue (block above)
  if (g_arena_fmt && ctx.r4.u32 == kArenaFmt) ctx.r4.u64 = g_arena_fmt;
  if (ctx.r4.u32 == kObjectFmt) {
    std::string dir = VenueMediaDir(base);
    if (Trace()) REXLOG_INFO("[venues] object load {:03d} (venue dir '{}')", int(ctx.r5.s32), dir);
    if (!dir.empty()) {
      char num[16];
      std::snprintf(num, sizeof(num), "%03d", int(ctx.r5.s32));
      if (ModsFileExists("object/" + dir + "/" + num + ".pac")) {
        uint32_t g = GuestMovieName(base, "object/" + dir + "/%03d.pac");
        if (g) ctx.r4.u64 = g;
        if (Trace()) REXLOG_INFO("[venues] object: {}.pac -> object/{}/{}.pac", num, dir, num);
      }
    }
  }
  if (ctx.r4.u32 == kTexturesFmt && ctx.r5.u32 && ctx.r6.u32) {
    std::string dir = VenueMediaDir(base);
    if (!dir.empty()) {
      const char* n = reinterpret_cast<const char*>(base + ctx.r5.u32);
      const char* e = reinterpret_cast<const char*>(base + ctx.r6.u32);
      std::string name(n, strnlen(n, 64)), ext(e, strnlen(e, 8));
      if (!name.empty() && name.find('/') == std::string::npos &&
          ModsFileExists("menu/Textures/" + dir + "/" + name + "." + ext)) {
        uint32_t g = GuestMovieName(base, "menu/Textures/" + dir + "/%s.%s");
        if (g) ctx.r4.u64 = g;
        if (Trace()) REXLOG_INFO("[venues] textures: {}.{} -> menu/Textures/{}/{}.{}", name, ext, dir, name, ext);
      }
    }
  }
  __imp__sub_827A37A0(ctx, base);
}

// Title belt strapped on the winner, per venue: the belt chooser sub_82C48198 (fighter accessory, flags bit 0x200)
// does not use the object loader above. It hands the accessory model loader sub_82C47BA8 a literal path in r5:
// "object/020.pac" (UFC), 305 (WFA), 400 / 410 (PRIDE) at .rdata 0x8213A4E0 / 4F0 / 500 / 510. While a venue with
// media files is active and <mods>/DAT/object/v<id>/<NNN>.pac exists, r5 gets "object/v<id>/<NNN>.pac": the same
// file the referee and the cornerman carry (WEC 69, STRIKEFORCE 60). Data: era_mat/hud/install_promo_belts.py.
REX_EXTERN(__imp__sub_82C47BA8);
namespace ufc3_venues {
inline int (*namedBelt)(uint8_t*)=nullptr;
constexpr uint32_t kBeltPaths = 0x8213A4E0;   // four 16-byte "object/NNN.pac" slots, read only by sub_82C48198
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_82C47BA8) {
  using namespace ufc3_venues;
  const uint32_t p = ctx.r5.u32;
  if (p >= kBeltPaths && p <= kBeltPaths + 0x30 && (p & 15) == 0) {
    const char* s = reinterpret_cast<const char*>(base + p);
    std::string path(s, strnlen(s, 16)), dir = VenueMediaDir(base);
    const int chosen=namedBelt?namedBelt(base):-1;
    if(chosen>=0 && chosen<4 && path!="object/305.pac"){
      const char* mapped[]={"object/020.pac","object/400.pac","object/v69/020.pac","object/v60/020.pac"};
      if(!(chosen==1&&(path=="object/410.pac"||path=="object/400.pac")) && path!=mapped[chosen]){
        if(auto name=GuestMovieName(base,mapped[chosen]))ctx.r5.u64=name;
      }
    }else if (!dir.empty() && path.rfind("object/", 0) == 0) {
      std::string to = "object/" + dir + "/" + path.substr(7);
      if (ModsFileExists(to)) {
        uint32_t g = GuestMovieName(base, to);
        if (g) ctx.r5.u64 = g;
        if (Trace()) REXLOG_INFO("[venues] title belt: {} -> {}", path, to);
      }
    }
  }
  __imp__sub_82C47BA8(ctx, base);
}

// ---- per-venue HUD packs (venue 51 "UFC 1999": the Dreamcast UFC look) ----
// The HUD pack loader sub_82B4F520 picks the HUD set from the stage (1-2 = Fight Night *_fn/_ufn, PRIDE flag =
// _pr/_pride, else PPV) and copies the file names into 256-byte slots of a name table at [r3+8]. After it runs,
// while an extra venue is active on its base stage in exhibition, every slot whose file exists as
// <mods>/DAT/<dir>/v<id>/<file> is rewritten to <dir>/v<id>/<file>. Missing files stay stock, so a venue can
// replace any subset; stock Pearl at the Palms / Red Rock keep theirs. Data: mods_src/venues/tools/era_mat/hud
// (build_venue_hud.py, make_totsp_51.py).
REX_EXTERN(__imp__sub_82B4F520);  // HUD pack loader

namespace ufc3_pride_mu {  // pride_matchup.h
inline bool OverlayAvailable();
}

namespace ufc3_venues {
constexpr uint32_t kHudSlots[] = {576,     // exh_*         in-fight HUD (timer badge, plates, bars)
                                  1152,    // result        exhibition result screen
                                  1728,    // hud_matchup_* match-up plates
                                  2304,    // hud_tailoftape_*
                                  2880,    // pmov_*_pre    pre-fight call plates
                                  3456,    // pmov_intv_*   between rounds
                                  4032,    // pmov_*_after  decision / winner
                                  4608,    // Entrance_*    walkout name plates
                                  29376};  // menu/Textures/tot_sp.mpc  tale-of-the-tape sponsor
constexpr uint32_t kHudSlotBytes = 256;
constexpr uint32_t kGameModePtr = 0x83574A00;   // [ ] -> object; byte +12 = game mode (sub_82EE8980)
constexpr int kModeCareer = 10, kModeEvent = 11, kModeTitle = 6;
// The venue list is exhibition-only; a career fight staged by the career director is the one exception.
inline bool ModeBlocksVenue(int mode) {
  if (mode == kModeCareer) return !g_career_active;
  return mode == kModeEvent && !g_event_active;
}
// UFC JAPAN 1997 under UFC rules: Saitama's stage number, but no PRIDE presentation.
inline bool JapanUfc(uint8_t* base) {
  if (g_active < 0) return false;
  const Venue& v = Venues()[g_active];
  const uint8_t rules = base[kSettings + 0x32922];
  return v.id == kJapan97 && int(Load32(base, kStage)) == v.base && rules != 1 && rules != 2;
}
inline int VenueIndex(int id) {
  const auto& vs = Venues();
  for (int i = 0; i < int(vs.size()); ++i)
    if (vs[i].id == id) return i;
  return -1;
}

inline void RedirectHud(uint8_t* base, uint32_t obj) {
  if (g_active < 0) return;
  const Venue& v = Venues()[g_active];
  if (int(Load32(base, kStage)) != v.base) return;   // PRIDE venues too (56-58 PRIDE GP 2003 / Tokyo Dome / PRIDE FC)
  uint32_t mo = Load32(base, kGameModePtr);
  int mode = mo ? int(base[mo + 12]) : -1;
  if (ModeBlocksVenue(mode)) return;
  uint32_t names = Load32(base, obj + 8);
  if (!names) return;
  auto dat = std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT";
  char vdir[8];
  std::snprintf(vdir, sizeof vdir, "v%02d", JapanUfc(base) ? kJapanLook : v.id);
  for (uint32_t off : kHudSlots) {
    char* s = reinterpret_cast<char*>(base + names + off);
    std::string name(s, strnlen(s, kHudSlotBytes));
    auto slash = name.rfind('/');
    if (slash == std::string::npos || name.empty()) continue;
    std::string dir = name.substr(0, slash), file = name.substr(slash + 1);
    if (!pt6::exists(dat / dir / vdir / file)) continue;
    std::string sub = vdir;
    // PRIDE venues: the match-up pack with blank plates while the host draws the lines (src/pride_matchup.h)
    if (file == "hud_matchup_prd.pac" && ufc3_pride_mu::OverlayAvailable() &&
        pt6::exists(dat / dir / vdir / "ovl" / file))
      sub += "/ovl";
    std::string redirected = dir + "/" + sub + "/" + file;
    if (redirected.size() >= kHudSlotBytes) continue;
    std::memcpy(s, redirected.c_str(), redirected.size() + 1);
    if (Trace()) REXLOG_INFO("[venues] HUD slot +{}: {} -> {}", off, name, redirected);
  }
}

// ---- PRIDE ring submission wheel (PRIDE-RING-SUBWHEEL) ----
// Under the PRIDE rules preset only (ufc3_rules=pride; the game / ufc / valetudo presets keep the stock octagon), the
// in-fight HUD slot (+576, after any venue redirect) loads <dir>/ring/<file> when it exists: the same exh_*.pac with
// a square ring wheel (data: mods_src/venues/tools/era_mat/hud/make_subwheel_ring.py). Picture only: the wheel's
// gameplay is a free angle, untouched.
inline bool g_ring_wheel = false;   // the last HUD load took the ring copy: the bar strips follow the square too
inline bool g_pride_hud = false;    // the last HUD load was exh_pride (any PRIDE fight): vivid bar colours (owner 12-03, B)

inline void RedirectRingWheel(uint8_t* base, uint32_t obj) {
  g_ring_wheel = false;
  g_pride_hud = false;
  uint32_t names = Load32(base, obj + 8);
  if (!names) return;
  char* s = reinterpret_cast<char*>(base + names + kHudSlots[0]);
  std::string name(s, strnlen(s, kHudSlotBytes));
  g_pride_hud = name.find("exh_pride") != std::string::npos;
  if (rex::cvar::GetFlagByName("ufc3_rules") != "pride") return;
  auto slash = name.rfind('/');
  if (slash == std::string::npos) return;
  std::string ring = name.substr(0, slash) + "/ring" + name.substr(slash);
  auto dat = std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT";
  if (ring.size() >= kHudSlotBytes || !pt6::exists(dat / ring)) return;
  std::memcpy(s, ring.c_str(), ring.size() + 1);
  g_ring_wheel = true;
  REXLOG_INFO("[venues] PRIDE ring wheel: {} -> {}", name, ring);
}

// The submission bar strips (SUBWHEEL-BARS-EXE) are not layout data: SUB_hud's draw sub_82D158A0 -> sub_82CF8540 (one call
// per strip) -> sub_82CF7EF0(obj, f1-f5, r9 = {centre angle, length} in degrees, r10) cuts the bar into pieces on the
// octagon's 8 sides (45 degrees each, side k centred on 45k, rodata 0x82143D24 / 0x82143D48 / 0x8213C534) and hands each
// to sub_82CF60E8(obj, f1-f5, r7 = side, f6/f7 = piece start/end in degrees from the side's start, stack +92 = r10,
// +100 = {0, v start, 1, v end}), which lays it at R*tan(angle - 22.5) on side k turned by 45k, so pieces meet on rays.
// With the ring wheel the cut is redone on 4 sides of 90 (centred on 0/90/180/270, corners at 45/135/225/315): a piece
// on square side j at p..q degrees from its start goes to sub_82CF60E8 as side 2j with p-22.5..q-22.5 (the same
// R*tan(p-45)), so the corners mitre on the diagonals. Same v texture coordinate rule as the stock cut
// ((180 - bar left beyond that point) / 180). The angle the game keeps is untouched.
//
// Strip args (SUBWHEEL-BARS-TINT): f1/f2 = wheel centre, f3 = scale, f4 = inner edge (apothem, 720p layout units,
// 1 unit = 1 ring texel), f5 = width outward, r10 = colour {R, G, B, A} as 4 u32. sub_82CF8540 makes 5 calls with
// numbers from .data 0x8333BAB8.. (240 / 0 / 14 / 14 / 24): bar r9=obj (colour stack+80) is two 14-wide lines at 240 and
// 278, drawn twice (render state 17, then 18), and bar r9=obj+52 (colour stack+160) is the 24-wide band between them
// (254), drawn last = on top. Colours: [r4+1636]==0 -> obj red 255,0,0 / obj+52 blue 4,5,227, else blue 5,6,255 / red
// 217,0,0. With the ring wheel both bars share one track on the middle rope at the same width: the obj bar keeps one
// line per pass, the obj+52 bar stays on top. alpha 0 = the stock colour.
struct RingStrip {
  uint32_t ret;   // return address of the bl in sub_82CF8540 (one per strip)
  bool draw;
  float radius, width;
  uint32_t alpha;
};
inline constexpr float kRingTrack = 259.0f, kRingTrackWidth = 14.0f;   // stock band 254..278 centred on 266
inline constexpr RingStrip kRingStrips[] = {
    {0x82CF8724, true, kRingTrack, kRingTrackWidth, 0},    // obj bar, inner line, state 17
    {0x82CF875C, false, 0, 0, 0},                          // obj bar, outer line, state 17
    {0x82CF87C0, true, kRingTrack, kRingTrackWidth, 0},    // obj bar, inner line, state 18
    {0x82CF87EC, false, 0, 0, 0},                          // obj bar, outer line, state 18
    {0x82CF8840, true, kRingTrack, kRingTrackWidth, 255},  // obj+52 bar, band, on top (SUBWHEEL-BAR-ALPHA: opaque)
};
inline void SquareBarStrip(PPCContext& ctx, uint8_t* base, const RingStrip* strip);
}  // namespace ufc3_venues
REXCVAR_DEFINE_INT32(ufc3_pride_subbar_alpha, 255, "ufc3",
                     "PRIDE octagon submission bar alpha (1-255; 0 keeps stock colours). Owner 12-03: B = 255 + vivid");
REXCVAR_DEFINE_BOOL(ufc3_pride_subbar_vivid, true, "ufc3",
                    "Use pure red and blue for PRIDE octagon submission bars when alpha is overridden");
REX_EXTERN(__imp__sub_82CF7EF0);
REX_EXTERN(sub_82CF60E8);
namespace ufc3_venues {
inline void SquareBarStrip(PPCContext& ctx, uint8_t* base, const RingStrip* strip) {
  auto loadf = [&](uint32_t a) {
    uint32_t u = Load32(base, a);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
  };
  auto storef = [&](uint32_t a, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    Store32(base, a, u);
  };
  const uint32_t obj = ctx.r3.u32;
  uint32_t extra = ctx.r10.u32;
  double f[5] = {ctx.f1.f64, ctx.f2.f64, ctx.f3.f64, ctx.f4.f64, ctx.f5.f64};
  if (strip) f[3] = strip->radius, f[4] = strip->width;
  float a = std::fmod(loadf(ctx.r9.u32), 360.0f), len = std::fmod(loadf(ctx.r9.u32 + 4), 360.0f);
  if (a < 0) a += 360.0f;
  if (len < 0) len += 360.0f;
  const float half = len * 0.5f;
  const uint32_t sp = ctx.r1.u32, frame = sp - 288;
  Store32(base, frame, sp);   // back chain
  ctx.r1.u32 = frame;
  if (strip && strip->alpha) {   // own copy of the colour at frame+128, alpha replaced
    for (int i = 0; i < 3; ++i) Store32(base, frame + 128 + i * 4, Load32(base, extra + i * 4));
    Store32(base, frame + 140, strip->alpha);
    extra = frame + 128;
  }
  auto piece = [&](int side, float p, float q, float v0, float v1) {
    storef(frame + 112, 0.0f);
    storef(frame + 116, v0);
    storef(frame + 120, 1.0f);
    storef(frame + 124, v1);
    Store32(base, frame + 92, extra);
    Store32(base, frame + 100, frame + 112);
    ctx.r3.u64 = obj;
    ctx.f1.f64 = f[0], ctx.f2.f64 = f[1], ctx.f3.f64 = f[2], ctx.f4.f64 = f[3], ctx.f5.f64 = f[4];
    ctx.r7.u64 = uint32_t(side * 2);
    ctx.f6.f64 = p - 22.5f;
    ctx.f7.f64 = q - 22.5f;
    sub_82CF60E8(ctx, base);
  };
  auto v = [](float left) { return (180.0f - left) / 180.0f; };
  float pos = std::fmod(a + 45.0f, 360.0f);
  const int first = std::min(int(pos / 90.0f), 3);
  pos -= first * 90.0f;
  // Forward half: from the centre angle up.
  float left = half;
  int side = first;
  float q = std::min(90.0f, pos + left);
  piece(side, pos, q, v(left), v(left - (q - pos)));
  left -= q - pos;
  for (int n = 0; n < 4 && left > 0; ++n) {
    side = (side + 1) & 3;
    float l = std::min(90.0f, left);
    piece(side, 0.0f, l, v(left), v(left - l));
    left -= l;
  }
  // Backward half: from the centre angle down.
  left = half;
  side = first;
  float p = std::max(0.0f, pos - left);
  piece(side, p, pos, v(left - (pos - p)), v(left));
  left -= pos - p;
  for (int n = 0; n < 4 && left > 0; ++n) {
    side = (side + 3) & 3;
    float l = std::min(90.0f, left);
    piece(side, 90.0f - l, 90.0f, v(left - l), v(left));
    left -= l;
  }
  ctx.r1.u32 = sp;
}
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_82CF7EF0) {
  if (!ufc3_venues::g_ring_wheel) {
    const int alpha = std::clamp<int>(REXCVAR_GET(ufc3_pride_subbar_alpha), 0, 255);
    if (alpha == 0 || !ufc3_venues::g_pride_hud) {   // any PRIDE fight (exh_pride HUD), not only the PRIDE preset
      __imp__sub_82CF7EF0(ctx, base);
      return;
    }

    // Give the stock draw its own guest caller frame, with the colour above its save area.
    const uint32_t sp = ctx.r1.u32, frame = sp - 288, colour = frame + 128;
    const uint64_t stock_r10 = ctx.r10.u64;
    const uint32_t stock_colour = ctx.r10.u32;
    uint32_t red = ufc3_venues::Load32(base, stock_colour);
    uint32_t green = ufc3_venues::Load32(base, stock_colour + 4);
    uint32_t blue = ufc3_venues::Load32(base, stock_colour + 8);
    if (REXCVAR_GET(ufc3_pride_subbar_vivid)) {
      const bool is_red = red > blue;
      red = is_red ? 255 : 0;
      green = 0;
      blue = is_red ? 0 : 255;
    }
    ufc3_venues::Store32(base, frame, sp);  // back chain
    ufc3_venues::Store32(base, colour, red);
    ufc3_venues::Store32(base, colour + 4, green);
    ufc3_venues::Store32(base, colour + 8, blue);
    ufc3_venues::Store32(base, colour + 12, uint32_t(alpha));
    ctx.r1.u32 = frame;
    ctx.r10.u64 = colour;
    __imp__sub_82CF7EF0(ctx, base);
    ctx.r10.u64 = stock_r10;
    ctx.r1.u32 = sp;
    return;
  }
  const ufc3_venues::RingStrip* strip = nullptr;
  for (const auto& s : ufc3_venues::kRingStrips)
    if (s.ret == ctx.lr) strip = &s;
  if (strip && !strip->draw) return;
  ufc3_venues::SquareBarStrip(ctx, base, strip);
}
namespace ufc3_venues {

// ---- title-bout tale header (TALE-BOUT-IN-TITLE) ----
// The tale's header chooser sub_82D3DE28 plays the layout animation '<cls>_bt', or '<cls>_chp' when sub_82B52258 says
// championship. The Fight Night tale (hud_tailoftape_fn.pac) has no _chp animations, so a title bout said BOUT. For a
// venue with <mods>/DAT/hud/v<id>/chp_<cls>/hud_tailoftape_fn.pac, a championship bout loads that copy instead: its
// one-texture header animation is renamed '<cls>_chp' and shows '<CLASS> / CHAMPIONSHIP' (data:
// mods_src/venues/tools/era_mat/hud/make_tale_title_fn.py). Checked at the HUD load and again at the end of match start
// (titles.h decides the title there), so the slot is right whichever runs last.
}  // namespace ufc3_venues
REXCVAR_DECLARE(bool, ufc3_titles);   // titles.h
namespace ufc3_venues {
constexpr uint32_t kTaleSlot = 2304;
constexpr uint32_t kRuleBlock = 0x83541FE0 + 0x32920;   // titles.h kSettings + kRules: +3 class, +4 rounds, +12 flags
constexpr const char* kTaleClass[] = {"hvy", "lhv", "mdl", "wlt", "lgt", "fet", "ban"};   // class byte 0-6
inline uint32_t g_tale_names = 0;      // name table of the last HUD load whose tale slot went to a venue file
inline std::string g_tale_venue;       // that venue file (hud/v<id>/hud_tailoftape_fn.pac)

// sub_82B52258's answer: title bit 0x400, or 5 rounds in modes 3 / 12 (titles.h: in exhibition with ufc3_titles on
// only the title bit counts).
inline bool TaleChampionship(uint8_t* base, int mode) {
  if (((base[kRuleBlock + 12] << 8) | base[kRuleBlock + 13]) & 0x400) return true;
  if (mode != 3 && mode != 12) return false;
  if (mode == 3 && REXCVAR_GET(ufc3_titles)) return false;
  return base[kRuleBlock + 4] == 5;
}

inline void SyncTaleTitle(uint8_t* base) {
  if (!g_tale_names || g_tale_venue.empty()) return;
  uint32_t mo = Load32(base, kGameModePtr);
  int mode = mo ? int(base[mo + 12]) : -1;
  uint8_t cls = base[kRuleBlock + 3];
  std::string want = g_tale_venue;
  if (cls < std::size(kTaleClass) && TaleChampionship(base, mode)) {
    auto slash = g_tale_venue.rfind('/');
    std::string chp = g_tale_venue.substr(0, slash) + "/chp_" + kTaleClass[cls] + g_tale_venue.substr(slash);
    if (pt6::exists(std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / chp))
      want = chp;
  }
  char* s = reinterpret_cast<char*>(base + g_tale_names + kTaleSlot);
  if (want.size() >= kHudSlotBytes || std::string(s, strnlen(s, kHudSlotBytes)) == want) return;
  std::memcpy(s, want.c_str(), want.size() + 1);
  REXLOG_INFO("[venues] tale of the tape: {} (class {}, mode {})", want, int(cls), mode);
}
}  // namespace ufc3_venues

namespace ufc3_venues {
inline void SyncTransition(uint8_t* base);   // defined with the movie hooks below
}

extern "C" REX_FUNC(sub_82B4F520) {
  uint32_t obj = ctx.r3.u32;
  __imp__sub_82B4F520(ctx, base);
  if (ufc3_venues::Trace())
    REXLOG_INFO("[venues] HUD loader: stage {} active {}", int(ufc3_venues::Load32(base, ufc3_venues::kStage)),
                ufc3_venues::g_active);
  ufc3_venues::RedirectHud(base, obj);
  ufc3_venues::RedirectRingWheel(base, obj);
  {
    using namespace ufc3_venues;
    uint32_t names = Load32(base, obj + 8);
    const char* s = names ? reinterpret_cast<const char*>(base + names + kTaleSlot) : "";
    std::string tale(s, strnlen(s, kHudSlotBytes));
    bool venue_file = tale.find("/v") != std::string::npos;
    g_tale_names = venue_file ? names : 0;
    g_tale_venue = venue_file ? tale : std::string();
    SyncTaleTitle(base);
  }
  ufc3_venues::SyncTransition(base);
  ufc3_venues::g_bout_done = false;  // a fight is loading: its BOUT intro may play again
  ufc3_venues::g_bout_stage = 0;
}

// Fight Night check (sub_82ECEA00: stage 1-2 -> 1). Pearl at the Palms / Red Rock skip the walkouts;
// research hook: --ufc3_trace_venues logs each new caller (LR) of the check, and while a venue is active
// the callers listed in --ufc3_venue_fn_off (hex LRs, comma separated) see "not Fight Night".
REXCVAR_DEFINE_STRING(ufc3_venue_fn_off, "", "ufc3",
                      "Hex return addresses whose Fight Night check (sub_82ECEA00) answers 0 for an extra venue");
// "PRIDE's arena" (stage 20 exactly): picks PRIDE's plates, clocks and result cards over the UFC ones, whose files a
// UFC JAPAN 1997 card loads (PRIDE's introduction plate without its file crashed the first intro).
REX_EXTERN(__imp__sub_82ECEA78);
extern "C" REX_FUNC(sub_82ECEA78) {
  const uint32_t stage = ctx.r3.u32, lr = uint32_t(ctx.lr);
  __imp__sub_82ECEA78(ctx, base);
  if (stage != 20 || !ufc3_venues::JapanUfc(base)) return;
  // An event card's name plate (made at 822331F4, shown at 82233524) goes with the arena overview, which UFC JAPAN 1997
  // skips (scene 1510 in RingSceneRule); without it the plate would stay on screen. Left out, as before.
  if (lr == 0x822331F8 || lr == 0x82233528) return;
  ctx.r3.u64 = 0;
  if (ufc3_venues::Trace()) {
    static std::vector<uint32_t> seen;
    if (std::find(seen.begin(), seen.end(), lr) == seen.end()) {
      seen.push_back(lr);
      REXLOG_INFO("[japan] PRIDE arena check from {:08X} -> 0", lr);
    }
  }
}
REX_EXTERN(__imp__sub_82ECEA00);
namespace ufc3_venues {
inline bool FnOff(uint32_t lr) {
  static std::string parsed_from = "\x01";
  static std::vector<uint32_t> lrs;
  std::string s = REXCVAR_GET(ufc3_venue_fn_off);
  if (s != parsed_from) {
    parsed_from = s;
    lrs.clear();
    std::stringstream in(s);
    std::string t;
    while (std::getline(in, t, ','))
      if (!t.empty()) lrs.push_back(uint32_t(std::stoul(t, nullptr, 16)));
  }
  for (uint32_t a : lrs)
    if (a == lr) return true;
  return false;
}
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_82ECEA00) {
  using namespace ufc3_venues;
  uint32_t lr = uint32_t(ctx.lr);
  int stage = ctx.r3.s32;
  __imp__sub_82ECEA00(ctx, base);
  if (stage == 20 && JapanUfc(base)) ctx.r3.u64 = 1;   // the UFC 1999 graphics are the Fight Night set
  if (Trace()) {
    static std::vector<uint32_t> seen;
    if (std::find(seen.begin(), seen.end(), lr) == seen.end()) {
      seen.push_back(lr);
      REXLOG_INFO("[venues] fight-night check from {:08X} (stage {}) -> {}", lr, stage, ctx.r3.u32);
    }
  }
  if (ctx.r3.u32 && g_active >= 0 && FnOff(lr)) {
    ctx.r3.u64 = 0;
    if (Trace()) REXLOG_INFO("[venues] fight-night check from {:08X} -> 0 (venue {})", lr, Venues()[g_active].name);
  }
}

// Scene factory (sub_82B51060(manager, scene type, arg)): --ufc3_trace_venues logs every scene type created
// (research for the walkout: MSG creates types 22 and 101 that Pearl at the Palms never does).
REX_EXTERN(__imp__sub_82B51060);
extern "C" REX_FUNC(sub_82B51060) {
  using namespace ufc3_venues;
  if (Trace())
    REXLOG_INFO("[venues] scene {} (arg {}) lr={:08X} stage {}", ctx.r4.s32, ctx.r5.s32, uint32_t(ctx.lr),
                int(Load32(base, kStage)));
  __imp__sub_82B51060(ctx, base);
}

// Game-mode flow state machine (sub_8222DE88, state at +316): --ufc3_trace_venues logs every state change
// (research for the walkout gate).
REX_EXTERN(__imp__sub_8222DE88);
namespace ufc3_venues { inline int g_flow_state = -1; }   // game-mode flow state (walkout = 4..7)
REXCVAR_DEFINE_INT32(ufc3_venue_walk_stage, -1, "ufc3",
                     "Research: stage number the flow state machine sees during the walkout states (4-7) of a walkout venue");
extern "C" REX_FUNC(sub_8222DE88) {
  using namespace ufc3_venues;
  uint32_t obj = ctx.r3.u32;
  uint32_t before = Load32(base, obj + 316);
  int fake = REXCVAR_GET(ufc3_venue_walk_stage);
  int stage = int(Load32(base, kStage));
  bool swap = fake >= 0 && g_active >= 0 && Venues()[g_active].walkouts && Venues()[g_active].base == stage &&
              before >= 4 && before <= 7;
  if (swap) Store32(base, kStage, uint32_t(fake));
  g_flow_state = int(before);
  __imp__sub_8222DE88(ctx, base);
  g_flow_state = int(Load32(base, obj + 316));
  if (swap) Store32(base, kStage, uint32_t(stage));
  if (Trace()) {
    uint32_t after = Load32(base, obj + 316);
    if (after != before) REXLOG_INFO("[venues] flow {:08X} state {} -> {} stage {}", obj, before, after, int(Load32(base, kStage)));
    if (after == 21) {   // the award replay's wait: gives up at 120 s
      static std::chrono::steady_clock::time_point last;
      const auto now = std::chrono::steady_clock::now();
      if (now - last > std::chrono::seconds(10)) {
        last = now;
        REXLOG_INFO("[venues] flow {:08X} state 21 timer {:.1f}", obj, std::bit_cast<float>(Load32(base, obj + 0x160)));
      }
    }
  }
}

// Entrances on a Fight Night arena: sub_82ED0C00 ("this stage has walkouts": stages 0, 3, 5, 6, 7, 20 only;
// Pearl at the Palms 2 / Red Rock 1 / the gym go straight to the cage intros) answers for a venue with
// venue_<id>_walkouts.txt as for MSG: the stage field is 0 while it runs (it reads nothing else of it).
// The flow then takes the walkout states (8 -> 4 -> 5 -> 6, 12 -> 7) as on Bell Centre / MSG.
// Stock arenas get the same entrances from DAT/stage/stage_<NN>_walkouts.txt (same lines as
// venue_<id>_walkouts.txt; "place X Y Z DEG" for the walk-up spot): Pearl at the Palms (stage 2) as venue 51 has
// them, keeping its own look. Exhibition only (no extra venue active, not career / event mode). A stage/<NNNN>_walk.pac
// next to it (the arena with the crowd cleared along the walkway, as venue 51's copy) is read instead of the stock
// arena while those entrances are on (StockArenaFormat, arena loader hook above).
REX_EXTERN(__imp__sub_82ED0C00);
namespace ufc3_venues {
inline std::filesystem::path StockWalkFile(int stage) {
  char b[64];
  std::snprintf(b, sizeof b, "stage_%02d_walkouts.txt", stage);
  return StageDir() / b;
}
inline int GameMode(uint8_t* base) {
  uint32_t mo = Load32(base, kGameModePtr);
  return mo ? int(base[mo + 12]) : -1;
}
// Not in career, event or Title Mode (6). Title Mode's ladder fights at Pearl at the Palms looped tale of the tape ->
// referee -> tale of the tape with entrances forced there, then sat on the circling arena-lights camera for good
// (TITLE-MODE-FIGHT2-HANG 12-06: its flow has no walkout states for a Fight Night arena). Tournament (8) keeps them.
inline bool StockWalkouts(uint8_t* base, int stage) {
  static signed char known[100];          // 0 unknown, 1 yes, -1 no
  if (g_active >= 0 || stage < 0 || stage >= 100) return false;
  if (!known[stage]) known[stage] = pt6::exists(StockWalkFile(stage)) ? 1 : -1;
  if (known[stage] < 0) return false;
  const int mode = GameMode(base);
  return mode != kModeCareer && mode != kModeEvent && mode != kModeTitle;
}
// Entrances forced for this stage: an extra venue with walkouts on its base stage, or a stock arena's file.
// An extra venue not in Title Mode: SetStage keeps it active while the stage stays its base arena, so a Title Mode
// fight at the Palms after an exhibition on venue 51 would inherit it (Tournament picks extra venues: keeps them).
inline bool WalkoutsForced(uint8_t* base, int stage) {
  if (g_active >= 0) {
    return !g_career_active && GameMode(base) != kModeTitle && Venues()[g_active].walkouts &&
           Venues()[g_active].base == stage;
  }
  return StockWalkouts(base, stage);
}
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_82ED0C00) {
  using namespace ufc3_venues;
  int stage = int(Load32(base, kStage));
  if (g_active >= 0 && Venues()[g_active].no_walkouts && Venues()[g_active].base == stage) {
    Store32(base, kStage, 4);   // venue_<id>_nowalk.txt: answer as stage 4 (no entrances) does
    __imp__sub_82ED0C00(ctx, base);
    Store32(base, kStage, uint32_t(stage));
    if (Trace()) REXLOG_INFO("[venues] walkouts check ({}) -> {} (entrances off)", Venues()[g_active].name, ctx.r3.u32);
    return;
  }
  bool force = WalkoutsForced(base, stage);
  if (force) Store32(base, kStage, 0);
  __imp__sub_82ED0C00(ctx, base);
  if (force) Store32(base, kStage, uint32_t(stage));
  if (Trace())
    REXLOG_INFO("[venues] walkouts check ({}, game mode {}) -> {}{}",
                g_active >= 0 ? Venues()[g_active].name : fmt::format("stock stage {}", stage), GameMode(base),
                ctx.r3.u32, force ? " (forced)" : "");
}

// PRIDE winner bar: the fight flow's state 10 (sub_8222BDF8, call returning to 0x8222C0B0) asks sub_82ED0CC8
// ("PRIDE presentation": stage 20 and PRIDE rules) before it requests the winner's eventinterface picture and
// flag from the HUD resource object (vtable 0x82133538 slots 5 / 13 / 8). A PRIDE venue on another base stage
// (68 PRIDE DOJO on the gym, stage 30) answers no there, so the bar kept the HUD's stock placeholders (Rampage +
// USA flag). The result-bar setup sub_82CEFF88 asks it too (returns 0x82CF0440 / 0x82CF0670) before it shows
// HUD element 45 (PRD_winflag). For those calls only, the venue answers as stage 20; the rules byte is read as it is.
REX_EXTERN(__imp__sub_82ED0CC8);
// "PRIDE stage" (20-29), asked by the walkout and presentation code: UFC JAPAN 1997 plays the UFC scenes.
REX_EXTERN(__imp__sub_82D41BF8);
extern "C" REX_FUNC(sub_82D41BF8) {
  __imp__sub_82D41BF8(ctx, base);
  if (ctx.r3.u32 && ufc3_venues::JapanUfc(base)) {
    ctx.r3.u64 = 0;
    if (ufc3_venues::Trace()) REXLOG_INFO("[venues] PRIDE stage check from {:08X} -> 0", uint32_t(ctx.lr));
  }
}
namespace ufc3_venues {
constexpr uint32_t kWinnerPicRet[] = {0x8222C0B0, 0x82CF0440, 0x82CF0670};
inline bool WinnerPicCall(uint32_t lr) {
  for (uint32_t r : kWinnerPicRet)
    if (lr == r) return true;
  return false;
}
}  // namespace ufc3_venues
extern "C" REX_FUNC(sub_82ED0CC8) {
  using namespace ufc3_venues;
  int stage = int(Load32(base, kStage));
  bool swap = WinnerPicCall(uint32_t(ctx.lr)) && g_active >= 0 && Venues()[g_active].pride &&
              Venues()[g_active].base == stage && stage != 20;
  if (swap) Store32(base, kStage, 20);
  __imp__sub_82ED0CC8(ctx, base);
  if (swap) {
    Store32(base, kStage, uint32_t(stage));
    if (Trace())
      REXLOG_INFO("[venues] winner picture check {:08X} ({}) -> {}", uint32_t(ctx.lr), Venues()[g_active].name, ctx.r3.u32);
  }
}

// ---- per-venue Bink movies + screen transitions (venue 51: no Fight Night branding) ----
// Movies are named in a boot-time table (sub_822D5E10, 62 entries). A stream request copies the name into the
// player channel (sub_82260D28: strncpy(chan+228, name, 127)); the channel opens "bik/" + that copy later. A
// preloaded movie builds "bik/" + [table+idx*4] inside sub_822D5770. While an extra venue's HUD rules apply,
// a movie with a file at <mods>/DAT/bik/v<id>/<name> plays from there. The Fight Night transition object
// (sub_823492C0) copies "menu/mad/Trnstn_UFN[sd].pac" to [obj+184]; that name is redirected the same way.
REX_EXTERN(__imp__sub_82260D28);  // player channel: set stream name
REX_EXTERN(__imp__sub_822D5770);  // movie table: play by index
REX_EXTERN(__imp__sub_823492C0);  // Fight Night transition object init

namespace ufc3_venues {
constexpr uint32_t kChanName = 228, kChanNameRoom = 127;
constexpr int kMovieCount = 62;

inline std::string VenueMediaDir(uint8_t* base) {
  if (g_active < 0) return {};
  const Venue& v = Venues()[g_active];
  if (int(Load32(base, kStage)) != v.base) return {};   // PRIDE venues too (their own HUD, movies, wipe)
  uint32_t mo = Load32(base, kGameModePtr);
  int mode = mo ? int(base[mo + 12]) : -1;
  if (ModeBlocksVenue(mode)) return {};
  char d[8];
  std::snprintf(d, sizeof d, "v%02d", JapanUfc(base) ? kJapanLook : v.id);
  return d;
}

inline bool ModsFileExists(const std::string& rel) {
  return pt6::exists(std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / rel);
}

// Wwise states per venue (THAI-GYM-WALK-LA2, venue 76): stage/venue_ID_wwise.txt holds "<group> <state>" hex pairs
// (e.g. "E6BBD7DE 7532696E" = state group "venue" -> the stock gym's value: no crowd bed). While that venue is
// active, SetState (fighter_music.h hook on sub_82F16520) gets the file's state for that group instead of the game's.
inline uint32_t VenueWwiseState(uint8_t* base, uint32_t group, uint32_t state) {
  if (VenueMediaDir(base).empty()) return state;
  int a = g_active;   // one snapshot: set by the menu thread, read here on audio/game threads
  if (a < 0 || a >= int(Venues().size())) return state;
  int id = Venues()[a].id;   // venue_ID_wwise.txt is read once per venue, then cached
  static std::mutex m;
  static std::unordered_map<int, std::vector<std::pair<uint32_t, uint32_t>>> files;
  std::lock_guard lock(m);
  auto [it, added] = files.try_emplace(id);
  if (added) {
    char b[64];
    std::snprintf(b, sizeof b, "venue_%02d_wwise.txt", id);
    std::ifstream f(pt6::input(StageDir() / b));
    std::string g, s;
    while (f >> g >> s) {
      char *eg = nullptr, *es = nullptr;
      unsigned long gv = std::strtoul(g.c_str(), &eg, 16), sv = std::strtoul(s.c_str(), &es, 16);
      if (*eg || *es) {
        REXLOG_WARN("[venues] {}: not a hex pair '{} {}'", b, g, s);
        continue;
      }
      it->second.emplace_back(uint32_t(gv), uint32_t(sv));
      REXLOG_INFO("[venues] {}: Wwise state {} -> {}", b, g, s);
    }
  }
  for (auto& [gr, st] : it->second)
    if (gr == group) return st;
  return state;
}

inline uint32_t GuestMovieName(uint8_t* base, const std::string& s) {
  static std::vector<std::pair<std::string, uint32_t>> made;
  for (auto& m : made)
    if (m.first == s) return m.second;
  uint32_t g = REX_KERNEL_MEMORY()->SystemHeapAlloc(uint32_t(s.size() + 1));
  if (!g) return 0;
  std::memcpy(base + g, s.c_str(), s.size() + 1);
  made.emplace_back(s, g);
  return g;
}
}  // namespace ufc3_venues

namespace ufc3_venues {
inline const char* EventBumper(uint8_t* b, const std::string& name) {
  if (name != "gradiator.bik" || GameMode(b) != kModeEvent) return nullptr;
  const char* file = nullptr;
  switch (g_event_opening_venue) {
    case 20: case 56: case 57: case 58: case 66: case 90: file = "event_pride.bik"; break;
    case 77: case 78: case 79: case 80: file = "event_brasil.bik"; break;
    default: return nullptr;
  }
  return ModsFileExists(std::string("bik/") + file) ? file : nullptr;
}
}
extern "C" REX_FUNC(sub_82260D28) {
  using namespace ufc3_venues;
  uint32_t chan = ctx.r3.u32;
  __imp__sub_82260D28(ctx, base);
  char* s = reinterpret_cast<char*>(base + chan + kChanName);
  std::string name(s, strnlen(s, kChanNameRoom));
  std::string dir = VenueMediaDir(base);
  if (Trace()) REXLOG_INFO("[venues] movie stream request: {} (venue dir '{}')", name, dir);
  if (const char* clip = EventBumper(base, name)) {
    std::memcpy(s, clip, std::strlen(clip)+1);
    REXLOG_INFO("[event] opening stream {}", clip);
    return;
  }
  if (dir.empty() || name.empty() || name.find('/') != std::string::npos) return;
  if (!ModsFileExists("bik/" + dir + "/" + name)) return;
  std::string to = dir + "/" + name;
  if (to.size() > kChanNameRoom) return;
  std::memcpy(s, to.c_str(), to.size() + 1);
  if (Trace()) REXLOG_INFO("[venues] movie stream: {} -> bik/{}", name, to);
}

REXCVAR_DEFINE_INT32(ufc3_venue_reel_r7, -1, "ufc3",
                     "Research: r7 (channel +1052) for the PRIDE-venue fighter reels' play call (-1 = as called, stock 0)");
namespace ufc3_venues {
inline std::string g_bout_movie;   // set by the BOUT-intro hook for one play: "v<id>/f<fighter>.bik" (fighter reel)
}
extern "C" REX_FUNC(sub_822D5770) {
  using namespace ufc3_venues;
  uint32_t self = ctx.r3.u32;
  int idx = ctx.r5.s32;
  std::string dir = VenueMediaDir(base);
  uint32_t slot = 0, saved = 0;
  if (idx >= 0 && idx < kMovieCount) {
    uint32_t np = Load32(base, self + uint32_t(idx) * 4);
    uint32_t pre = Load32(base, self + uint32_t(idx + 62) * 4);
    if (Trace() && np)
      REXLOG_INFO("[venues] movie play #{} {} preload {}", idx, reinterpret_cast<char*>(base + np), pre);
    if (np && (!dir.empty() || g_event_opening_venue)) {
      std::string name(reinterpret_cast<char*>(base + np));
      uint32_t g = 0;
      if (const char* clip = EventBumper(base, name)) {
        g = GuestMovieName(base, clip);
        // Event films with embedded music: drop only the choir cue from the current movie's queue object. The caller
        // has already copied its cue IDs and re-posts any nonzero ID while its handle is zero, so
        // zeroing the ID here stops the retry. Other cues and later queued movies are untouched.
        if (g && clip && (std::strcmp(clip, "event_pride.bik") == 0 || std::strcmp(clip, "event_brasil.bik") == 0) && idx == 49 &&
            static_cast<uint32_t>(ctx.lr) == 0x8222DD94u) {
          constexpr uint32_t kChoirEvent = 0xE18A0BC5u;
          const uint32_t queue = ctx.r31.u32;
          if (queue != 0 && (queue & 3u) == 0 && queue <= 0xFFFFFFFFu - 291u &&
              Load32(base, queue + 272u) == 49u) {
            for (uint32_t cueOffset = 0; cueOffset < 8u; cueOffset += 4u) {
              // Handle +276/+280 pairs with event ID +284/+288.
              if (Load32(base, queue + 276u + cueOffset) == 0 &&
                  Load32(base, queue + 284u + cueOffset) == kChoirEvent) {
                Store32(base, queue + 284u + cueOffset, 0u);
                REXLOG_INFO("Event intro: cleared choir cue E18A0BC5 from current movie");
              }
            }
          }
        }
        if (g) REXLOG_INFO("[event] opening index {} {}",idx,clip);
        if (g && g_event_film) g_event_film(clip);
      } else if (!dir.empty() && ModsFileExists("bik/" + dir + "/" + name)) {
        g = GuestMovieName(base, dir + "/" + name);
      }
      if (!g_bout_movie.empty() && idx >= 16 && idx <= 22) {   // fighter reel
        g = GuestMovieName(base, g_bout_movie);
        if (REXCVAR_GET(ufc3_venue_reel_r7) >= 0) ctx.r7.s64 = REXCVAR_GET(ufc3_venue_reel_r7);
      }
      if (g) {
        slot = self + uint32_t(idx) * 4;
        saved = np;
        Store32(base, slot, g);
      }
    }
  }
  __imp__sub_822D5770(ctx, base);
  if (slot) Store32(base, slot, saved);
}

// The screen-transition (wipe) objects are built once at boot (log: init with no venue), so their file names
// are kept and switched between the stock and the venue copy whenever the venue state is looked at (HUD
// loader, UI movies, SetStage). Three kinds: Fight Night (sub_823492C0, menu/mad/Trnstn_UFN[sd].pac, stages 1-2),
// PPV (sub_823491E0, menu/mad/Trnstn_PPV[sd].pac, the other UFC arenas) and PRIDE (sub_82349250,
// menu/mad/Trnstn_PRIDE[sd].pac, string 0x82011108/0x820110EC). A venue's own copy is
// <mods>/DAT/menu/mad/v<id>/<same name> (+ an optional Trnstn_UFN.swap / Trnstn_PPV.swap, see below).
namespace ufc3_venues {
struct TrswEntry {
  std::vector<uint8_t> stock, venue;
  std::vector<uint32_t> hits;   // physical offsets
};
struct Trn {
  const char* tag;              // "FN" / "PPV" (trace)
  const char* swap;             // resident-texture swap file name in menu/mad/v<id>/
  uint32_t obj = 0;
  std::string stock;            // the stock pac name the object was built with
  std::vector<TrswEntry> trsw;
  std::string trsw_dir;         // venue dir the table was loaded for
  bool applied = false, scanned = false;
  bool loaded_stock = false;    // the wipe's last pac load used the stock name
  std::string loaded_dir;       // venue dir of that load ("" = stock name)
  bool scan_venue = false;      // the hits are copies holding the venue bytes (pac loaded under the venue name)
};
inline Trn g_trn[3] = {{"FN", "Trnstn_UFN.swap"}, {"PPV", "Trnstn_PPV.swap"}, {"PRIDE", "Trnstn_PRIDE.swap"}};
inline void SyncTransitionTextures(uint8_t* base);
inline void SyncTransition(uint8_t* base) {
  SyncTransitionTextures(base);
  std::string dir = VenueMediaDir(base);
  for (Trn& t : g_trn) {
    if (!t.obj || t.stock.empty()) continue;
    std::string want = t.stock;
    auto slash = t.stock.rfind('/');
    if (!dir.empty() && slash != std::string::npos) {
      std::string v = t.stock.substr(0, slash) + "/" + dir + t.stock.substr(slash);
      if (v.size() < 256 && ModsFileExists(v)) want = v;
    }
    char* s = reinterpret_cast<char*>(base + t.obj + 184);
    if (want == std::string(s, strnlen(s, 256))) continue;
    std::memcpy(s, want.c_str(), want.size() + 1);
    if (Trace()) REXLOG_INFO("[venues] {} transition name -> {}", t.tag, want);
  }
}
inline void TransitionInit(uint8_t* base, Trn& t, uint32_t obj) {
  char* s = reinterpret_cast<char*>(base + obj + 184);
  t.obj = obj;
  t.stock.assign(s, strnlen(s, 256));
  if (Trace()) REXLOG_INFO("[venues] {} transition init: {}", t.tag, t.stock);
  SyncTransition(base);
}
}  // namespace ufc3_venues

REX_EXTERN(__imp__sub_823491E0);  // PPV transition object init (strcpy(obj+184, "menu/mad/Trnstn_PPV[sd].pac"))
// Which loading picture (0 PPV, 1 Fight Night, 2 WFA, 3 PRIDE, 4 none), by stage number.
namespace ufc3_venues {
inline void LoadingArt(uint8_t* base, PPCContext& ctx) {
  if (ctx.r3.u32 == 3 && JapanUfc(base)) ctx.r3.u64 = 1;
}
// after sub_82349098; the function itself is defined in career_hot_trace_calls.h
inline const bool g_loading_art_hook_set = (ufc3_career_hot::g_loading_art_hook = LoadingArt, true);
}  // namespace ufc3_venues
// The show director builds the running order (which scene lists, take rules, plates) from a copy of the match settings
// and knows UFC shows on stages 0-18 only: any other stage gets the gym's order, whose plates are not loaded (crash at
// the first intro). UFC JAPAN 1997 is announced to it as UFC 1999's arena.
namespace ufc3_venues {
inline ufc3_skip_trace::StageUndo ShowStage(uint8_t* base, uint32_t at) {
  ufc3_skip_trace::StageUndo u;
  if (!at) at = kStage;
  if (!JapanUfc(base) || Load32(base, at) != Load32(base, kStage)) return u;
  u.at = at;
  u.old = Load32(base, at);
  Store32(base, at, 2);
  return u;
}
inline void ShowStageUndo(uint8_t* base, const ufc3_skip_trace::StageUndo& u) { Store32(base, u.at, u.old); }
// Scenes 20 / 120 of a UFC walk are crowd shots without a fighter, so they name no corner. The ramp scene shown
// there has the fighter: keep the corner of the scene before it (10 / 110).
inline void WalkCorner(uint8_t* base, PPCContext& ctx) {
  static uint32_t walker = 0;
  if (uint32_t(ctx.lr) != 0x822C5BF8 || !JapanUfc(base)) return;
  const uint32_t scene = Load32(base, ctx.r31.u32), was = ctx.r4.u32;
  if (scene == 10 || scene == 110) walker = was;
  if (scene == 20 || scene == 120) ctx.r4.u64 = walker;
  if (Trace() && was != ctx.r4.u32) REXLOG_INFO("[japan] scene {}: corner code {} -> {}", scene, was, ctx.r4.u32);
}
inline const bool g_walk_corner_set = (ufc3_skip_trace::g_scene_corner_hook = WalkCorner, true);
// Corner banners (sub_82BF95B8): [obj+20] / [obj+24] = each corner's picture: 1-999 the fighter's own sponsor block,
// 1000-1999 a flag, 2000-2999 only the arena's strip (added fighters), 3000+ a created one. The strip alone gets drawn
// stretched over the whole cloth; every sponsor block of the 1990s banner is the same picture, so use the first one.
// The cloth finds its picture by the number, so the number goes back after the load.
inline void CornerBanner(uint8_t* base, uint32_t obj, bool after) {
  static thread_local int was[2];
  const bool japan = JapanUfc(base);
  for (int c = 0; c < 2; ++c) {
    const uint32_t at = obj + 20 + 4 * c;
    if (after) {
      Store32(base, at, uint32_t(was[c]));
      continue;
    }
    const int id = was[c] = int(Load32(base, at));
    if (Trace()) REXLOG_INFO("[venues] corner banner {}: picture {}{}", c, id, japan ? " (UFC Japan)" : "");
    if (japan && id > 0 && (id < 1000 || (id >= 2000 && id < 3000))) Store32(base, at, 1);
  }
}
inline const bool g_corner_banner_set = (ufc3_skip_trace::g_corner_banner_hook = CornerBanner, true);
inline const bool g_show_stage_set = (ufc3_skip_trace::g_show_stage_hook = ShowStage,
                                      ufc3_skip_trace::g_show_stage_undo = ShowStageUndo, true);
}  // namespace ufc3_venues
// "UFC show with a tale of the tape and an in-cage opening": stages 0-19 only, so UFC JAPAN 1997 asks as UFC 1999.
REX_EXTERN(__imp__sub_82ED0808);
extern "C" REX_FUNC(sub_82ED0808) {
  using namespace ufc3_venues;
  const bool japan = JapanUfc(base);
  const uint32_t stage = Load32(base, kStage);
  if (japan) Store32(base, kStage, 2);
  __imp__sub_82ED0808(ctx, base);
  if (japan) Store32(base, kStage, stage);
}
REX_EXTERN(__imp__sub_82349250);  // PRIDE transition object init (strcpy(obj+184, "menu/mad/Trnstn_PRIDE[sd].pac"))
extern "C" REX_FUNC(sub_823492C0) {
  uint32_t obj = ctx.r3.u32;
  __imp__sub_823492C0(ctx, base);
  ufc3_venues::TransitionInit(base, ufc3_venues::g_trn[0], obj);
}
extern "C" REX_FUNC(sub_823491E0) {
  uint32_t obj = ctx.r3.u32;
  __imp__sub_823491E0(ctx, base);
  ufc3_venues::TransitionInit(base, ufc3_venues::g_trn[1], obj);
}
extern "C" REX_FUNC(sub_82349250) {
  uint32_t obj = ctx.r3.u32;
  __imp__sub_82349250(ctx, base);
  ufc3_venues::TransitionInit(base, ufc3_venues::g_trn[2], obj);
}

// ---- UI movies (sub_82B303D0): the tale of the tape, match-up, BOUT intros, bumper etc. ----
// They come from a movie registry ([0x83574A40]: u16 count at +0, records of 156 bytes at [+4]: name[128],
// hash +128, preload flag +132), looked up by hash; the player builds "bik/" + record name (preload) or hands
// the name to the stream channel. For the call, every record with a venue copy in <mods>/DAT/bik/v<id>/ gets
// the name "v<id>/<name>"; the stock names are put back afterwards.
REX_EXTERN(__imp__sub_82B303D0);
namespace ufc3_venues {
constexpr uint32_t kMovieReg = 0x83574A40;
constexpr uint32_t kMovieRec = 156, kMovieNameRoom = 128;
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_82B303D0) {
  using namespace ufc3_venues;
  SyncTransition(base);
  std::string dir = VenueMediaDir(base);
  uint32_t reg = Load32(base, kMovieReg);
  std::vector<std::pair<uint32_t, std::string>> saved;
  if (!dir.empty() && reg) {
    uint32_t count = Load32(base, reg) & 0xFFFF, recs = Load32(base, reg + 4);
    static std::string cached_dir;
    static std::vector<std::string> have;           // record names with a venue copy
    if (cached_dir != dir) {
      cached_dir = dir;
      have.clear();
      for (uint32_t i = 0; i < count && recs; ++i) {
        char* n = reinterpret_cast<char*>(base + recs + i * kMovieRec);
        std::string name(n, strnlen(n, kMovieNameRoom));
        if (!name.empty() && name.find('/') == std::string::npos && ModsFileExists("bik/" + dir + "/" + name))
          have.push_back(name);
      }
      if (Trace()) REXLOG_INFO("[venues] UI movies: {} records, {} with a {} copy", count, have.size(), dir);
    }
    for (uint32_t i = 0; i < count && recs && !have.empty(); ++i) {
      char* n = reinterpret_cast<char*>(base + recs + i * kMovieRec);
      std::string name(n, strnlen(n, kMovieNameRoom));
      if (std::find(have.begin(), have.end(), name) == have.end()) continue;
      std::string to = dir + "/" + name;
      if (to.size() >= kMovieNameRoom) continue;
      saved.emplace_back(recs + i * kMovieRec, name);
      std::memcpy(n, to.c_str(), to.size() + 1);
    }
  }
  if (Trace()) {
    uint32_t hash = Load32(base, ctx.r3.u32 + 376);
    std::string name = "?";
    if (reg) {
      uint32_t count = Load32(base, reg) & 0xFFFF, recs = Load32(base, reg + 4);
      for (uint32_t i = 0; i < count && recs; ++i)
        if (Load32(base, recs + i * kMovieRec + 128) == hash) {
          char* n = reinterpret_cast<char*>(base + recs + i * kMovieRec);
          name.assign(n, strnlen(n, kMovieNameRoom));
          REXLOG_INFO("[venues] UI movie play: {} preload {} (dir '{}', active {}, stage {}, {} swapped)", name,
                      Load32(base, recs + i * kMovieRec + 132), dir, g_active, int(Load32(base, kStage)),
                      saved.size());
        }
    }
  }
  __imp__sub_82B303D0(ctx, base);
  for (auto& [a, name] : saved) std::memcpy(base + a, name.c_str(), name.size() + 1);
}

// Walkout cutscenes of a Fight Night base arena: the walkout's arena-keyed cutscene scripts are numbered by stage
// (e20_<stage>, e100_<stage>, e120_<stage>, e310_<stage>, ...: camera/motion sets of that arena's walkway). Pearl
// at the Palms has no walkway set of its own (its walkout was never played), so with walkouts forced the fighters
// walk the default path, through the cage. Research (default off): venue_<id>_walkouts.txt "listdonor N" gives
// every list entry whose index is the base stage, in the scene groups of --ufc3_venue_walk_scenes, the donor's
// index; "set <scene> <index>" pins one group. These did not fix the clipping walk-up shot: that was the walk-up
// takes' per-stage placement (sub_822BEF40 hook below, "donor N" / "place").
REXCVAR_DEFINE_STRING(ufc3_venue_walk_scenes, "0,20,100,120,140,310", "ufc3",
                      "Cutscene scene groups keyed by stage that a walkout venue's donor stage replaces");
namespace ufc3_venues {
struct WalkMap {
  int donor = -1;        // "donor N": walk-up takes placed where stage N places them (sub_822BEF40 hook)
  bool place = false;    // "place X Y Z DEG": walk-up takes placed there instead (take table units, see below)
  int px = 0, py = 0, pz = 0, pang = 0;
  int listdonor = -1;    // "listdonor N" (research): cutscene list entries of the walk scenes use index N
  std::vector<std::pair<int, int>> set;   // "set <scene> <index>" lines: that scene group always uses index
};
inline WalkMap ParseWalkFile(const std::filesystem::path& path) {
  WalkMap m;
  std::ifstream f(pt6::input(path));
  std::string line;
  while (std::getline(f, line)) {
    std::istringstream in(line);
    std::string w;
    int a = 0, c = 0;
    if (!(in >> w)) continue;
    int b = 0, e = 0;
    if (w == "donor" && in >> a) m.donor = a;
    else if (w == "place" && in >> a >> b >> c >> e) {
      m.place = true;
      m.px = a, m.py = b, m.pz = c, m.pang = e;
    }
    else if (w == "listdonor" && in >> a) m.listdonor = a;
    else if (w == "set" && in >> a >> c) m.set.push_back({a, c});
  }
  return m;
}
inline const WalkMap& WalkFor(int venue) {
  static std::vector<WalkMap> maps;
  if (maps.empty()) {
    maps.resize(Venues().size());
    for (size_t i = 0; i < Venues().size(); ++i) {
      char b[64];
      std::snprintf(b, sizeof b, "venue_%02d_walkouts.txt", Venues()[i].id);
      maps[i] = ParseWalkFile(StageDir() / b);
    }
  }
  static const WalkMap none;
  return venue >= 0 && venue < int(maps.size()) ? maps[venue] : none;
}
inline const WalkMap& WalkForStage(int stage) {   // stock arena: stage_<NN>_walkouts.txt
  static std::vector<WalkMap> maps(100);
  static std::vector<bool> read(100, false);
  static const WalkMap none;
  if (stage < 0 || stage >= 100) return none;
  if (!read[stage]) maps[stage] = ParseWalkFile(StockWalkFile(stage)), read[stage] = true;
  return maps[stage];
}
inline bool WalkScene(int scene) {
  std::stringstream in(REXCVAR_GET(ufc3_venue_walk_scenes));
  std::string t;
  while (std::getline(in, t, ','))
    if (!t.empty() && std::stoi(t) == scene) return true;
  return false;
}
inline void RemapWalkCutscenes(uint8_t* base, uint32_t obj) {
  if (g_active < 0) return;
  const Venue& v = Venues()[g_active];
  int stage = int(Load32(base, kStage));
  const WalkMap& w = WalkFor(g_active);
  if (!v.walkouts || v.base != stage) return;
  uint32_t count = Load32(base, obj + 12), arr = Load32(base, obj + 24);
  for (uint32_t i = 0; i < count && i < 64 && arr; ++i) {
    int scene = int(Load32(base, arr + 136 * i)), index = int(Load32(base, arr + 136 * i + 4));
    int to = (w.listdonor >= 0 && index == stage && WalkScene(scene)) ? w.listdonor : -1;
    for (auto& [sc, ix] : w.set)
      if (sc == scene) to = ix;
    if (to >= 0 && to != index) {
      Store32(base, arr + 136 * i + 4, uint32_t(to));
      if (Trace()) REXLOG_INFO("[venues] walkout cutscene e{}_{:04} -> e{}_{:04}", scene, index, scene, to);
    }
  }
}
inline const bool g_walk_hook_set = (ufc3_skip_trace::g_cutscene_list_hook = RemapWalkCutscenes, true);
}  // namespace ufc3_venues

// Walk-up placement (the clipping walk-up shot, 2026-11-10). The walk-up takes (scene groups e10 / e110: fighter,
// escorts, cornermen walking at the camera) carry a placement table, one 8-byte entry per stage {s16 x, s16 y,
// s16 z, u16 (angle in degrees << 7) | stage}: where that arena's walkway is (MSG -864,2416 0 deg; Bell Centre
// -2259,-1010 90 deg; stage 7 812,-1800 180 deg ...). sub_822BEF40(list r3, ..., target r5, scene r6, take r7)
// looks up the entry of the current stage and writes target+2480 x, +2484 -z, +2488 y, +2496 angle (rad),
// +2500 = 0 (1 = no entry). Stages without walkouts (1 Red Rock, 2 Pearl at the Palms, 4, 8) have an all-zero
// entry, so with walkouts forced the take is played at the cage centre: the camera backs through the fence
// while the group walks up. For a venue with walkouts forced, a zero entry of its base stage is replaced by the
// donor stage's entry from the same take ("donor N" in venue_<id>_walkouts.txt; default for Pearl at the Palms:
// stage 7, whose walkway side is the open end of the Palms floor) or by "place X Y Z DEG".
REX_EXTERN(__imp__sub_822BEF40);
namespace ufc3_venues {
constexpr uint32_t kPlaceX = 2480, kPlaceZ = 2484, kPlaceY = 2488, kPlaceAngle = 2496, kPlaceMissing = 2500;
constexpr uint32_t kDegToRad = 0x820012E0;   // .rdata float pi/180 the game uses for this angle
inline int DefaultWalkDonor(int base_stage) { return base_stage == 2 ? 7 : -1; }
inline float LoadF(uint8_t* base, uint32_t a) {
  uint32_t v = Load32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
inline void StoreF(uint8_t* base, uint32_t a, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  Store32(base, a, v);
}
inline bool GuestPtr(uint32_t p) { return p >= 0x10000 && p < 0xF0000000; }
inline void PlaceWalkTake(uint8_t* base, uint32_t list, uint32_t dst, int scene, int take) {
  int stage = int(Load32(base, kStage));
  if (!WalkoutsForced(base, stage)) return;
  uint32_t mode = Load32(base, kSettings + 0x3291C);
  if (mode == 2 || mode == 3) return;            // the game takes the first entry then, not the stage's
  if (!GuestPtr(list) || !GuestPtr(dst) || scene < 0 || take < 0 || take >= 256) return;
  if (scene >= int(Load32(base, list + 12)) || Load32(base, dst + kPlaceMissing) != 0) return;
  uint32_t ents = Load32(base, list + 1092);
  if (!GuestPtr(ents)) return;
  uint32_t takes = Load32(base, ents + uint32_t(scene) * 8 + 4);
  if (!GuestPtr(takes)) return;
  uint32_t rec = takes + uint32_t(take) * 64;
  uint32_t hdr = Load32(base, rec), tbl = Load32(base, rec + 48);
  if (!GuestPtr(hdr) || !GuestPtr(tbl)) return;
  int n = base[hdr + 11];
  const WalkMap& w = g_active >= 0 ? WalkFor(g_active) : WalkForStage(stage);
  int donor = w.donor >= 0 ? w.donor : DefaultWalkDonor(stage);
  struct Entry { int x, y, z, ang, stage; };
  bool own_zero = false, have_donor = false;
  Entry d{};
  for (int i = 0; i < n && i < 64; ++i) {
    uint32_t e = tbl + uint32_t(i) * 8;
    uint32_t xy = Load32(base, e), zp = Load32(base, e + 4);
    Entry t{int16_t(xy >> 16), int16_t(xy & 0xFFFF), int16_t(zp >> 16), int16_t(zp & 0xFFFF) >> 7,
            int((zp & 0x7F) ^ 0x40) - 0x40};
    if (t.stage == stage && !own_zero) own_zero = t.x == 0 && t.y == 0 && t.z == 0;
    if (t.stage == stage && (t.x || t.y || t.z)) return;   // the arena has a walkway of its own: keep it
    if (t.stage == donor && !have_donor) d = t, have_donor = true;
  }
  if (!own_zero) return;
  // The game wrote the zero entry: x 0, -z 0, y 0 (nothing else picked the placement).
  if (LoadF(base, dst + kPlaceX) != 0.0f || LoadF(base, dst + kPlaceY) != 0.0f || LoadF(base, dst + kPlaceZ) != 0.0f)
    return;
  if (w.place) d = Entry{w.px, w.py, w.pz, w.pang, -1}, have_donor = true;
  if (!have_donor) return;
  StoreF(base, dst + kPlaceX, float(d.x));
  StoreF(base, dst + kPlaceZ, -float(d.z));
  StoreF(base, dst + kPlaceY, float(d.y));
  StoreF(base, dst + kPlaceAngle, float(d.ang) * LoadF(base, kDegToRad));
  if (Trace())
    REXLOG_INFO("[venues] walk-up take e-list {} take {}: stage {} placement 0 -> ({}, {}, {}, {} deg){}", scene, take,
                stage, d.x, d.y, d.z, d.ang, w.place ? " (place)" : fmt::format(" (stage {})", donor));
}
}  // namespace ufc3_venues

// In-cage takes in a smaller cage (WEC-SF-INCAGE-WARMUP). The scene loader (0x822C0C..) loads every take of every
// scene of the list up front: sub_822BEF40(list, ., take object, slot, take). The slot's scene number is the s16 at
// [list+1092][slot*8] (the scene template, as in sub_822C5A20). sub_822AA9B0(player r3, take object r4) starts a take
// and builds its root from +2480.. unless +2500 (no entry) is set. With ufc3_trace_venues: one line per take load
// (placement) and per take start, to find the takes that keep a fighter on the stock 435 fence line.
// --ufc3_take_shift "<scene>:<dx>:<dz>,..." (research, any venue) moves every take of that scene by dx/dz (x and the
// take table's z) on top of its placement; --ufc3_take_index "<scene>=<index>,..." forces the take index.
REXCVAR_DEFINE_STRING(ufc3_take_shift, "", "ufc3",
                      "Research: <scene>:<dx>:<dz>[,...] cutscene take placement offset for that scene's takes");
REXCVAR_DEFINE_STRING(ufc3_take_index, "", "ufc3", "Research: <scene>=<index>[,...] cutscene take index for that scene");
namespace ufc3_venues {
struct TakeInfo { int scene, slot, take; };
inline std::mutex g_take_mu;
inline std::unordered_map<uint32_t, TakeInfo> g_takes;   // take object -> scene/slot/take (trace)
inline std::unordered_map<uint32_t, std::pair<float, float>> g_take_pending;   // take object -> shift not applied yet
// Slot -> scene: the list builder sub_822C5A20 fills one 136-byte entry per scene in slot order (+0 scene number) just
// before the loader runs; TakeIndex below records them (a new list starts when the entry is not the next one).
inline std::vector<int> g_slot_scenes;
inline uint32_t g_slot_last = 0;
inline void NoteSlotScene(uint32_t entry, int scene) {
  if (entry != g_slot_last + 136) g_slot_scenes.clear();
  g_slot_last = entry;
  g_slot_scenes.push_back(scene);
}
inline int SlotScene(int slot) { return slot < int(g_slot_scenes.size()) ? g_slot_scenes[slot] : -1; }
inline bool VenueTakeShift(uint8_t* base, int scene, float& dx, float& dz);   // venue_ID_fence.txt "take" lines
inline bool TakeShift(uint8_t* base, int scene, float& dx, float& dz) {
  if (VenueTakeShift(base, scene, dx, dz)) return true;
  std::stringstream in(REXCVAR_GET(ufc3_take_shift));
  std::string t;
  while (std::getline(in, t, ',')) {
    int sc = -1;
    float x = 0, z = 0;
    if (std::sscanf(t.c_str(), "%d:%f:%f", &sc, &x, &z) == 3 && sc == scene) return dx = x, dz = z, true;
  }
  return false;
}
inline void ShiftTake(uint8_t* base, uint32_t list, uint32_t dst, int slot, int take) {
  if (!GuestPtr(list) || !GuestPtr(dst) || slot < 0) return;
  const int scene = SlotScene(slot);
  float dx = 0, dz = 0;
  const bool shift = TakeShift(base, scene, dx, dz);
  const uint32_t missing = Load32(base, dst + kPlaceMissing);
  {
    std::lock_guard<std::mutex> lk(g_take_mu);
    g_takes[dst] = TakeInfo{scene, slot, take};
    if (shift) g_take_pending[dst] = {dx, dz};   // added to the take's root matrix when it starts (TakeStart)
    else g_take_pending.erase(dst);
  }
  if (!Trace()) return;
  REXLOG_INFO("[venues] take load: e{} take {} (slot {}) obj {:08X} place ({:.0f}, {:.0f}, {:.0f}, {:.1f} rad){}{}", scene,
              take, slot, dst, LoadF(base, dst + kPlaceX), LoadF(base, dst + kPlaceY), -LoadF(base, dst + kPlaceZ),
              LoadF(base, dst + kPlaceAngle), missing ? " no entry" : "",
              shift ? fmt::format(" shifted {:.0f} {:.0f}", dx, dz) : "");
}
// The take's root matrix: take +2080, 4x4 floats (used as is when the take has no placement entry, +2500 set; the
// placement path composes T/R with it). A shift is added to its translation row (+48 x, +56 z) once, at the take's
// start (sub_822AA9B0), so the whole take (actors and camera) moves together.
constexpr uint32_t kTakeRoot = 2080;
inline void TakeStart(uint8_t* base, uint32_t player, uint32_t obj) {
  if (g_event_scene) g_event_scene();
  {
    std::lock_guard<std::mutex> lk(g_take_mu);
    auto p = g_take_pending.find(obj);
    if (p != g_take_pending.end()) {
      const uint32_t m = obj + kTakeRoot;
      float r[16];
      for (int i = 0; i < 16; ++i) r[i] = LoadF(base, m + 4 * i);
      StoreF(base, m + 48, r[12] + p->second.first);
      StoreF(base, m + 56, r[14] + p->second.second);
      REXLOG_INFO("[venues] take {:08X} root shifted {:.0f} {:.0f} (row 3 was {:.1f} {:.1f} {:.1f} {:.1f}; rows 0-2 "
                  "{:.2f} {:.2f} {:.2f} / {:.2f} {:.2f} {:.2f} / {:.2f} {:.2f} {:.2f}; col 3 {:.1f} {:.1f} {:.1f})", obj,
                  p->second.first, p->second.second, r[12], r[13], r[14], r[15], r[0], r[1], r[2], r[4], r[5], r[6],
                  r[8], r[9], r[10], r[3], r[7], r[11]);
      g_take_pending.erase(p);
    }
  }
  if (!Trace()) return;
  TakeInfo t{-1, -1, -1};
  {
    static std::unordered_map<uint32_t, uint32_t> last;   // player -> take object (called again while it plays)
    std::lock_guard<std::mutex> lk(g_take_mu);
    if (last[player] == obj) return;
    last[player] = obj;
    auto it = g_takes.find(obj);
    if (it != g_takes.end()) t = it->second;
  }
  if (t.scene >= 0) REXLOG_INFO("[venues] take start: e{} take {} obj {:08X} player {:08X}", t.scene, t.take, obj, player);
}
inline void TakeIndex(uint8_t* base, PPCContext& ctx, uint32_t entry, int scene) {
  NoteSlotScene(entry, scene);
  std::stringstream in(REXCVAR_GET(ufc3_take_index));
  std::string t;
  while (std::getline(in, t, ',')) {
    int sc = -1, idx = -1;
    if (std::sscanf(t.c_str(), "%d=%d", &sc, &idx) == 2 && sc == scene && idx >= 0) {
      REXLOG_INFO("[venues] take index: scene {} {} -> {} (ufc3_take_index)", scene, ctx.r3.s32, idx);
      ctx.r3.u64 = uint64_t(idx);
      return;
    }
  }
}
inline bool VenueTakeShift(uint8_t* base, int scene, float& dx, float& dz) {
  // only with the venue's own shrunk cage loaded (CageFence active), or at a ring-scenes venue (cage-staged UFC
  // intro / referee takes 300/320/330 clip the ring ropes: PT-AFFLICTION-INTRO-CLIP), at its base stage
  if (g_active < 0 || scene < 0) return false;
  const Venue& v = Venues()[g_active];
  if (int(Load32(base, kStage)) != v.base || (VenueFence(v) == FenceFactors{} && !v.ring_scenes)) return false;
  for (const auto& t : v.take_shift)
    if (t.scene == scene) return dx = t.dx, dz = t.dz, true;
  return false;
}
inline const bool g_take_start_hook_set = (ufc3_anim_step::g_take_start_hook = TakeStart, true);
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_822BEF40) {
  uint32_t list = ctx.r3.u32, dst = ctx.r5.u32;
  int scene = ctx.r6.s32, take = ctx.r7.s32;
  __imp__sub_822BEF40(ctx, base);
  ufc3_venues::PlaceWalkTake(base, list, dst, scene, take);
  ufc3_venues::ShiftTake(base, list, dst, scene, take);
}

// Registry preload (sub_82EF8600(registry, record index, buffer)): reads "bik/" + record name into memory ahead
// of the screen (the match-up movies load during the loading screen this way). Same name swap for that record.
REX_EXTERN(__imp__sub_82EF8600);
extern "C" REX_FUNC(sub_82EF8600) {
  using namespace ufc3_venues;
  uint32_t reg = ctx.r3.u32, idx = ctx.r4.u32 & 0xFFFF;
  std::string dir = VenueMediaDir(base);
  uint32_t rec = 0;
  std::string name;
  uint32_t recs = reg ? Load32(base, reg + 4) : 0;
  if (recs) {
    rec = recs + idx * kMovieRec;
    char* n = reinterpret_cast<char*>(base + rec);
    name.assign(n, strnlen(n, kMovieNameRoom));
  }
  bool swapped = false;
  if (!dir.empty() && rec && !name.empty() && name.find('/') == std::string::npos &&
      ModsFileExists("bik/" + dir + "/" + name)) {
    std::string to = dir + "/" + name;
    if (to.size() < kMovieNameRoom) {
      std::memcpy(base + rec, to.c_str(), to.size() + 1);
      swapped = true;
    }
  }
  if (Trace()) REXLOG_INFO("[venues] UI movie preload: {}{}", name, swapped ? " -> bik/" + dir + "/" + name : "");
  __imp__sub_82EF8600(ctx, base);
  if (swapped) std::memcpy(base + rec, name.c_str(), name.size() + 1);
}

// ---- the FN transition's resident textures (venue 51) ----
// Trnstn_UFN.pac is loaded once at boot, so renaming its file does nothing later. Its textures stay in physical
// memory, so <mods>/DAT/menu/mad/v<id>/Trnstn_UFN.swap (TRSW: per texture the stock and the venue payload, same
// size) is applied in place: the stock payload is found in physical memory once (verified in full), overwritten
// while the venue's rules apply, and written back otherwise.
namespace ufc3_venues {

inline void TrswLoad(Trn& T, const std::string& dir) {
  T.trsw.clear();
  T.scanned = false;
  T.trsw_dir = dir;
  auto p = std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "menu" / "mad" / dir / T.swap;
  std::ifstream f(pt6::input(p), std::ios::binary);
  if (!f) return;
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (d.size() < 8 || std::memcmp(d.data(), "TRSW", 4) != 0) return;
  uint32_t n, pos = 8;
  std::memcpy(&n, d.data() + 4, 4);
  for (uint32_t i = 0; i < n && pos + 4 <= d.size(); ++i) {
    uint32_t len;
    std::memcpy(&len, d.data() + pos, 4);
    pos += 4;
    if (pos + 2ull * len > d.size()) break;
    TrswEntry e;
    e.stock.assign(d.begin() + pos, d.begin() + pos + len);
    e.venue.assign(d.begin() + pos + len, d.begin() + pos + 2 * len);
    pos += 2 * len;
    T.trsw.push_back(std::move(e));
  }
}

// Committed spans of the physical heaps (guest 0xA0000000-0xFFFFFFFF), from the heaps' own page tables:
// uncommitted physical pages fault on read (crash walk51j), so only committed regions are searched.
inline std::vector<std::pair<uint32_t, uint32_t>> PhysCommittedSpans() {
  std::vector<std::pair<uint32_t, uint32_t>> spans;
  auto* mem = REX_KERNEL_MEMORY();
  for (uint32_t start : {0xA0000000u, 0xC0000000u, 0xE0000000u}) {
    auto* heap = mem->LookupHeap(start);
    if (!heap) continue;
    uint64_t a = heap->heap_base(), end = uint64_t(heap->heap_base()) + heap->heap_size();
    while (a < end) {
      rex::memory::HeapAllocationInfo info{};
      if (!heap->QueryRegionInfo(uint32_t(a), &info) || info.region_size == 0) break;
      if (info.state & rex::memory::kMemoryAllocationCommit) spans.emplace_back(uint32_t(a), info.region_size);
      a += info.region_size;
    }
  }
  return spans;
}

inline void TrswScan(Trn& T, bool venue_side = false) {
  T.scanned = true;
  T.scan_venue = venue_side;
  auto* mem = REX_KERNEL_MEMORY();
  auto spans = PhysCommittedSpans();
  uint64_t committed = 0;
  for (auto& s : spans) committed += s.second;
  if (Trace()) REXLOG_INFO("[venues] transition scan: {} committed spans, {} MB", spans.size(), committed >> 20);
  for (auto& e : T.trsw) {
    // needle: 64 bytes from the payload middle (the edges are often all-transparent blocks)
    e.hits.clear();
    const std::vector<uint8_t>& src = venue_side ? e.venue : e.stock;
    if (src.size() < 256) continue;
    // the most varied 64-byte window (a repetitive needle made the first search take 4 s)
    size_t at = src.size() / 2;
    int best = -1;
    for (size_t o = 0; o + 64 <= src.size(); o += 64) {
      bool seen[256] = {};
      int distinct = 0;
      for (size_t k = 0; k < 64; ++k)
        if (!seen[src[o + k]]) { seen[src[o + k]] = true; ++distinct; }
      if (distinct > best) { best = distinct; at = o; }
    }
    const uint8_t* nb = src.data() + at;
    std::boyer_moore_horspool_searcher srch(nb, nb + 64);
    for (auto& [g0, glen] : spans) {
      uint8_t* p0 = mem->TranslateVirtual<uint8_t*>(g0);
      uint8_t* cur = p0;
      uint8_t* end = p0 + glen;
      while (true) {
        auto it = std::search(cur, end, srch);
        if (it == end) break;
        size_t off = size_t(it - p0);
        if (off >= at && off - at + src.size() <= glen &&
            std::memcmp(p0 + off - at, src.data(), src.size()) == 0)
          e.hits.push_back(g0 + uint32_t(off - at));
        cur = it + 1;
      }
    }
    // ---- max-hits guard (2026-11-13, venue 75 review) ----
    // A swap entry must be one real texture: more than 8 copies means the needle is not unique (a flat or all-zero
    // payload once matched 190 million places), and writing them all would corrupt memory. Such an entry is never
    // written; logged once per scan whatever the trace setting.
    if (e.hits.size() > 8) {
      REXLOG_WARN("[venues] {} transition texture ({} bytes): {} matches, not unique - entry skipped", T.tag,
                  src.size(), e.hits.size());
      e.hits.clear();
    }
    if (Trace())
      REXLOG_INFO("[venues] {} transition texture ({} bytes, {} side): {} resident copies{}{}", T.tag, src.size(),
                  venue_side ? "venue" : "stock", e.hits.size(),
                  e.hits.empty() ? "" : fmt::format(" at {:08X}", e.hits[0]),
                  e.hits.size() > 1 ? fmt::format(", {:08X}", e.hits[1]) : "");
  }
}

inline void TrswApply(Trn& T, bool on) {
  if (on == T.applied) return;
  auto* mem = REX_KERNEL_MEMORY();
  int n = 0;
  for (auto& e : T.trsw)
    for (uint32_t h : e.hits) {
      uint8_t* p = mem->TranslateVirtual<uint8_t*>(h);
      const auto& want = on ? e.venue : e.stock;
      const auto& have = on ? e.stock : e.venue;
      if (std::memcmp(p, have.data(), have.size()) != 0) continue;   // memory changed: leave it
      std::memcpy(p, want.data(), want.size());
      ++n;
    }
  T.applied = on;
  if (Trace()) REXLOG_INFO("[venues] {} transition textures {} ({} copies)", T.tag, on ? "-> venue" : "-> stock", n);
}

inline void SyncTransitionTextures(Trn& T, const std::string& dir) {
  // The wipe's pac was loaded under a venue name: its resident textures are that venue's. A stage change that
  // skips the wipe's reload (the in-match venue change: rematch -> venue select) must put the stock bytes back
  // (user 2026-11-11: Pearl at the Palms showed the UFC 1999 logo after a UFC 1999 fight).
  if (!T.loaded_stock && !T.loaded_dir.empty()) {
    if (T.trsw_dir != T.loaded_dir) TrswLoad(T, T.loaded_dir);
    if (T.trsw.empty()) return;
    if (!T.scanned || !T.scan_venue) {
      TrswScan(T, true);
      T.applied = true;               // the copies found hold the venue bytes
    }
    TrswApply(T, dir == T.loaded_dir);
    return;
  }
  if (dir.empty()) {
    if (T.applied) TrswApply(T, false);
    return;
  }
  if (dir != T.trsw_dir) {
    if (T.applied) TrswApply(T, false);
    TrswLoad(T, dir);
  }
  if (T.trsw.empty()) return;
  // only needed when the wipe's pac was loaded under its stock name (before the venue was known)
  if (!T.loaded_stock) return;
  if (!T.scanned || T.scan_venue) TrswScan(T, false);
  TrswApply(T, true);
}

inline void SyncTipBar(uint8_t* base);
inline void (*g_sync_gloves)(uint8_t* base) = nullptr;   // venue_gloves.h
inline void SyncTransitionTextures(uint8_t* base) {
  std::string dir = VenueMediaDir(base);
  for (Trn& T : g_trn) SyncTransitionTextures(T, dir);
  SyncTipBar(base);   // loading-screen tip bar logo (below)
  if (g_sync_gloves) g_sync_gloves(base);
}
}  // namespace ufc3_venues

// The transition object loads its pac (sub_82348490: "file size + async load" of [obj+184]) when a wipe starts,
// not only at boot (the venue screen finds no resident copy). Bring the name up to date right before that load,
// so the venue's own Trnstn_UFN.pac is read and the in-memory swap above is only a fallback.
REX_EXTERN(__imp__sub_82348490);
extern "C" REX_FUNC(sub_82348490) {
  using namespace ufc3_venues;
  uint32_t obj = ctx.r3.u32;
  Trn* tp = nullptr;
  for (Trn& t : g_trn)
    if (obj && obj == t.obj) tp = &t;
  if (tp) {
    Trn& T = *tp;
    SyncTransition(base);
    char* s = reinterpret_cast<char*>(base + obj + 184);
    std::string loaded(s, strnlen(s, 256));
    std::string ldir;
    if (loaded != T.stock) {           // "menu/mad/v51/Trnstn_UFN.pac" -> "v51"
      auto b = loaded.rfind('/');
      auto a = b == std::string::npos ? b : loaded.rfind('/', b - 1);
      if (a != std::string::npos) ldir = loaded.substr(a + 1, b - a - 1);
    }
    if (T.loaded_stock != (loaded == T.stock) || ldir != T.loaded_dir) {
      T.loaded_stock = loaded == T.stock;
      T.loaded_dir = ldir;
      T.scanned = false;               // another copy of the pac: find it again when needed
      T.applied = false;
      for (auto& e : T.trsw) e.hits.clear();
    }
    if (Trace()) REXLOG_INFO("[venues] {} transition load: {}", T.tag, loaded);
  }
  __imp__sub_82348490(ctx, base);
}

// ---- BOUT intro movies at an era venue's exhibitions ----
// The cutscene player's per-frame update (sub_822AA9B0) calls sub_822A6A10(player) every frame. That plays
// movie table index [[player+16]+2336] (the "WELTERWEIGHT BOUT"-style intros UFN00..UFN06 = 16..22, set by event
// mode) on a free movie channel once ([player+264] = channel, -1 = none yet). Exhibitions leave the index < 0, so the
// intros never play there. While a venue with its own copies is active (exhibition, base stage), the index is set to
// 16 + the bout's weight class for that one call (the red corner fighter's plpm record, see BoutWeight); the play goes through the index player, so sub_822D5770 above swaps in bik/v<id>/UFNnn_*.bik. Only
// the first player of a fight (the pre-fight sequence after the match-up); the post-KO player must not replay it.
REX_EXTERN(__imp__sub_822A6A10);
REX_EXTERN(__imp__sub_822D42A8);  // movie manager
REX_EXTERN(__imp__sub_822D45E8);  // movie manager: start channel r4
extern "C" REX_FUNC(sub_822D5770);
namespace ufc3_venues {
constexpr uint32_t kBoutIdx = 2336;           // [player+16] + 2336: movie table index for the bout intro (-1 = none)
constexpr uint32_t kBoutChan = 264;           // player + 264: channel of the playing intro (-1 = none)
constexpr int kBoutFirst = 16;                // table index of UFN00_Hvy.bik
inline const char* const kBoutNames[7] = {"UFN00_Hvy.bik", "UFN01_Lhv.bik", "UFN02_Mdd.bik", "UFN03_Wlt.bik",
                                          "UFN04_Lgt.bik", "UFN05_Fth.bik", "UFN06_Bnt.bik"};
inline uint32_t g_bout_last_log = 0;
inline int BoutWeight(uint8_t* base) {
  // Red corner fighter id (fight setup +0 = id * 100, fighter_music.h) looked up like sub_82EDA778 does: the raw
  // 276-byte plpm records in the table at [[0x83576FC8]] (u32 count, then records; id = s16 at record +16).
  // Weight class = plpm +0x59 high nibble (FINDINGS-open-weight.md), 0 heavy .. 6 bantam.
  uint32_t id = Load32(base, kSettings) / 100;
  uint32_t obj = Load32(base, 0x83576FC8);
  uint32_t tbl = obj ? Load32(base, obj) : 0;
  if (!id || !tbl) return -1;
  uint32_t n = Load32(base, tbl);
  for (uint32_t i = 0; i < n && i < 4096; ++i) {
    uint32_t rec = tbl + i * 276 + 16;
    if (uint32_t(int16_t(Load32(base, rec) >> 16)) == id) {
      int w = base[rec + 0x59] >> 4;
      return w < 7 ? w : -1;
    }
  }
  return -1;
}
}  // namespace ufc3_venues

// Fighter reels (PRIDE venues 56-58, PRIDE GP 2003 hype reels): when bik/v<id>/f<fighter id>.bik exists for the red
// corner, the forced intro plays that file instead of UFNnn (g_bout_movie, read by sub_822D5770 above); when the red
// reel's channel is free again, the blue corner's reel is forced the same way. No reel for a corner = that corner is
// skipped; no reel for either = the weight-class intro as before. Stage per fight: 0 none, 1 red started, 2 blue
// started, 3 done (cleared with g_bout_done by the HUD loader at fight load).
namespace ufc3_venues {
inline uint64_t g_bout_started_ms = 0;
constexpr uint64_t kReelSwitchMs = 10800;   // reels are 330 frames at 29.97 fps (11.0 s, 0.5 s fades)
inline std::string FighterReel(uint8_t* base, const std::string& dir, int corner) {
  uint32_t id = Load32(base, kSettings + uint32_t(corner) * 20712) / 100;
  if (!id) return {};
  std::string f = dir + "/f" + std::to_string(id) + ".bik";
  return ModsFileExists("bik/" + f) ? f : std::string();
}
// Red reel then blue reel as ONE movie: the pre-fight cutscene is not updated while a movie plays, so a second movie
// can't be chained from here (test px3/px4). Both reels are Bink 1 files with the same header (1280x720, 29.97 fps, one
// 48 kHz stereo track: make_fighter_movies.py), so they are joined into <mods>/DAT/bik/v<id>/_pair.bik at fight load:
// header from the red reel with the frame counts / largest frame / audio packet size updated, one frame index (offsets
// shifted, keyframe bit kept), then the red frames and the blue frames. The game's file system lists the mods folder
// once at boot (a file made later is not found, test px5), so _pair.bik is a placeholder shipped with the reels
// (12 MiB) and the joined movie is written into it, zero-padded to the placeholder's size.
inline std::string PairReel(const std::string& red, const std::string& blue) {
  namespace fs = std::filesystem;
  fs::path dat = fs::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "bik";
  std::string rel = red.substr(0, red.find('/')) + "/_pair.bik";
  std::error_code ec;
  uintmax_t room = fs::file_size(dat / rel, ec);
  if (ec || room == 0) return {};
  auto read = [](const fs::path& p) {
    std::ifstream f(pt6::input(p), std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  };
  std::vector<uint8_t> a = read(dat / red), b = read(dat / blue);
  auto u32 = [](const std::vector<uint8_t>& d, size_t o) {
    return o + 4 <= d.size() ? uint32_t(d[o]) | uint32_t(d[o + 1]) << 8 | uint32_t(d[o + 2]) << 16 | uint32_t(d[o + 3]) << 24 : 0u;
  };
  if (a.size() < 64 || b.size() < 64 || std::memcmp(a.data(), "BIK", 3) || std::memcmp(b.data(), "BIK", 3)) return {};
  uint32_t na = u32(a, 8), nb = u32(b, 8), nt = u32(a, 40);
  size_t hs = 44 + 12 * size_t(nt);
  if (nt != u32(b, 40) || nt > 8 || std::memcmp(a.data() + 20, b.data() + 20, 20) ||
      std::memcmp(a.data() + 44 + 4 * nt, b.data() + 44 + 4 * nt, 8 * nt))
    return {};   // different picture / rate / audio: no join
  size_t sa = hs + 4 * (size_t(na) + 1), sb = hs + 4 * (size_t(nb) + 1);
  if ((u32(a, hs) & ~1u) != sa || (u32(b, hs) & ~1u) != sb) return {};
  size_t ea = u32(a, hs + 4 * na) & ~1u, eb = u32(b, hs + 4 * nb) & ~1u;
  if (ea > a.size() || eb > b.size()) return {};
  uint32_t n = na + nb;
  size_t start = hs + 4 * (size_t(n) + 1), la = ea - sa, lb = eb - sb;
  std::vector<uint8_t> out(a.begin(), a.begin() + hs);
  auto put = [&](size_t o, uint32_t v) { for (int i = 0; i < 4; ++i) out[o + i] = uint8_t(v >> (8 * i)); };
  auto push = [&](uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i))); };
  for (uint32_t i = 0; i < na; ++i) { uint32_t x = u32(a, hs + 4 * i); push(uint32_t((x & ~1u) - sa + start) | (x & 1)); }
  for (uint32_t i = 0; i < nb; ++i) { uint32_t x = u32(b, hs + 4 * i); push(uint32_t((x & ~1u) - sb + start + la) | (x & 1)); }
  push(uint32_t(start + la + lb));
  out.insert(out.end(), a.begin() + sa, a.begin() + ea);
  out.insert(out.end(), b.begin() + sb, b.begin() + eb);
  put(4, uint32_t(out.size() - 8));
  put(8, n);
  put(16, n);
  put(12, std::max(u32(a, 12), u32(b, 12)));
  for (uint32_t t = 0; t < nt; ++t) put(44 + 4 * t, std::max(u32(a, 44 + 4 * t), u32(b, 44 + 4 * t)));
  if (out.size() > room) return {};
  out.resize(size_t(room), 0);   // same size as at boot (the file system keeps the boot listing)
  {
    std::fstream f(dat / rel, std::ios::binary | std::ios::in | std::ios::out);
    if (!f) return {};
    f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
    if (!f) return {};
  }
  REXLOG_INFO("[venues] bout intro: joined {} + {} -> bik/{} ({} frames, {} bytes)", red, blue, rel, n, out.size());
  return rel;
}
// How long the 3D layers stay hidden for a forced BOUT intro (native/ufc_photo.cpp ReelLayerSkip): the movie's own
// length from its Bink header (frames * den / num) plus the stream start. Run rf-fix58b (2026-11-14, PRIDE FC 4.04 s
// intro): a 2.6 s margin left the ring announcer hidden for ~2 s of the next (3D) shot; rf-fix58c: footage still up at
// 3.9 s after the play call, the 3D shot at 4.2 s (announcer still hidden there with 0.4 s), so the margin is 0.1 s.
// 0 = header unreadable (old fixed 14 s).
REXCVAR_DEFINE_INT32(ufc3_bout_hide_extra_ms, 100, "ufc3",
                     "Era-venue BOUT intros: ms added to the movie's length for the 3D-layer hide (stream start)");
inline uint64_t BoutHideMs(const std::string& rel_in_bik) {
  namespace fs = std::filesystem;
  fs::path p = fs::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "bik" / rel_in_bik;
  std::ifstream f(pt6::input(p), std::ios::binary);
  uint8_t h[36] = {};
  if (!f.read(reinterpret_cast<char*>(h), sizeof(h)) || std::memcmp(h, "BIK", 3)) return 0;
  auto u32 = [&](int o) { return uint32_t(h[o]) | uint32_t(h[o + 1]) << 8 | uint32_t(h[o + 2]) << 16 | uint32_t(h[o + 3]) << 24; };
  uint32_t frames = u32(8), num = u32(28), den = u32(32);
  if (!frames || !num || !den) return 0;
  return uint64_t(frames) * den * 1000 / num + uint64_t(std::max(0, int(REXCVAR_GET(ufc3_bout_hide_extra_ms))));
}
}  // namespace ufc3_venues

// Research (fighter reels drawn over by the ring announcer's 3D model): the channel start sub_822D45E8(movies, chan,
// r5) stores r5 at channel +1032; the BOUT intro passes 0. --ufc3_venue_reel_start=N passes N for our reels only.
REXCVAR_DEFINE_INT32(ufc3_venue_reel_start, -1, "ufc3",
                     "Research: r5 (channel +1032) for the PRIDE-venue fighter reels' channel start (-1 = as called, stock 0)");
extern "C" REX_FUNC(sub_822D45E8) {
  if (!ufc3_venues::g_bout_movie.empty() && REXCVAR_GET(ufc3_venue_reel_start) >= 0)
    ctx.r5.s64 = REXCVAR_GET(ufc3_venue_reel_start);
  __imp__sub_822D45E8(ctx, base);
}

extern "C" REX_FUNC(sub_822A6A10) {
  using namespace ufc3_venues;
  uint32_t player = ctx.r3.u32;
  uint32_t obj = player ? Load32(base, player + 16) : 0;
  uint32_t forced_at = 0, old = 0;
  std::string what, dir_at_force;
  int next = 0;
  if (obj) {
    int32_t idx = int32_t(Load32(base, obj + kBoutIdx));
    int32_t chan = int32_t(Load32(base, player + kBoutChan));
    if (Trace() && (obj ^ uint32_t(idx) ^ uint32_t(chan) ^ uint32_t(g_bout_stage << 28)) != g_bout_last_log) {
      g_bout_last_log = obj ^ uint32_t(idx) ^ uint32_t(chan) ^ uint32_t(g_bout_stage << 28);
      REXLOG_INFO("[venues] bout intro check: player {:08X} obj {:08X} idx {} chan {} weight {} (red id {}, blue id {}) mode {} stage {}",
                  player, obj, idx, chan, BoutWeight(base), Load32(base, kSettings) / 100,
                  Load32(base, kSettings + 20712) / 100,
                  Load32(base, kGameModePtr) ? int(base[Load32(base, kGameModePtr) + 12]) : -1, g_bout_stage);
    }
    std::string dir = VenueMediaDir(base);
    int w = BoutWeight(base);
    // The cutscene waits for the channel the red reel plays on ([player+264], which keeps that number; the channel
    // itself stays allocated until much later). So the blue reel is started on the SAME channel just before the red
    // one ends (reels are 11.0 s; at 10.8 s after the play call, inside red's fade-out): the stock play sequence
    // sub_822D5770(movies, chan, index, r6, 0, 0) + sub_822D45E8(movies, chan, 0) with g_bout_movie = blue.
    // Test 2026-11-13 (px3): this player is not updated while the reel plays; the next call came 12.9 s after the
    // play, after the cutscene had moved on to the walkout, and the blue reel then ran hidden. So the switch is only
    // made inside red's last 0.7 s; a later first call ends the reels (red only).
    if (g_bout_stage == 1 && GetTickCount64() - g_bout_started_ms >= kReelSwitchMs + 700) {
      REXLOG_INFO("[venues] bout intro: no update during the red reel ({} ms): blue reel skipped",
                  GetTickCount64() - g_bout_started_ms);
      g_bout_stage = 3;
    }
    if (g_bout_stage == 1 && chan >= 0 && !dir.empty() && w >= 0 &&
        GetTickCount64() - g_bout_started_ms >= kReelSwitchMs) {
      std::string blue = FighterReel(base, dir, 1);
      PPCContext c = ctx;
      __imp__sub_822D42A8(c, base);
      uint32_t movies = c.r3.u32;
      if (!blue.empty() && movies) {
        uint32_t p = Load32(base, 0x833C80B4);
        uint32_t r6 = (p && Load32(base, p + 24) > 49) ? Load32(base, Load32(base, p + 28) + 196) : 0;
        g_bout_movie = blue;
        c = ctx;
        c.r3.u64 = movies; c.r4.s64 = chan; c.r5.s64 = kBoutFirst + w; c.r6.u64 = r6; c.r7.u64 = 0; c.r8.u64 = 0;
        sub_822D5770(c, base);   // through our hook: plays g_bout_movie
        c = ctx;
        c.r3.u64 = movies; c.r4.s64 = chan; c.r5.u64 = 0;
        __imp__sub_822D45E8(c, base);
        g_bout_movie.clear();
        REXLOG_INFO("[venues] bout intro: red reel -> {} on channel {} after {} ms", blue, chan,
                    GetTickCount64() - g_bout_started_ms);
        g_bout_stage = 2;
        g_bout_started_ms = GetTickCount64();
        g_ufc_reel_len_ms.store(std::max<uint64_t>(BoutHideMs(blue), 14000));   // native/ufc_photo.cpp: blue reel too
        g_ufc_reel_start_ms.store(g_bout_started_ms);
      } else {
        g_bout_stage = 3;
      }
    }
    if (!dir.empty() && idx < 0 && chan == -1 && w >= 0 && g_bout_stage < 3) {
      std::string red = FighterReel(base, dir, 0), blue = FighterReel(base, dir, 1);
      if (g_bout_stage == 0) {
        std::string pair = (!red.empty() && !blue.empty()) ? PairReel(red, blue) : std::string();
        if (!pair.empty()) what = pair, next = 3;
        else if (!red.empty()) what = red, next = 1;
        else if (!blue.empty()) what = blue, next = 2;
        else if (ModsFileExists("bik/" + dir + "/" + kBoutNames[w])) what = kBoutNames[w], next = 3;
      } else if (g_bout_stage == 1) {
        REXLOG_INFO("[venues] bout intro: red reel ended after {} ms", GetTickCount64() - g_bout_started_ms);
        if (!blue.empty() && GetTickCount64() - g_bout_started_ms < 90000) what = blue, next = 2;
        else g_bout_stage = 3;   // no blue reel, or this is a later player (post-KO): never mid-fight
      } else {   // 2: blue reel ended
        REXLOG_INFO("[venues] bout intro: blue reel ended after {} ms", GetTickCount64() - g_bout_started_ms);
        g_bout_stage = 3;
      }
      if (!what.empty()) {
        old = uint32_t(idx);
        forced_at = obj;
        dir_at_force = dir;
        if (what.find('/') != std::string::npos) g_bout_movie = what;   // a reel (single or joined pair)
        Store32(base, obj + kBoutIdx, uint32_t(kBoutFirst + w));
      }
    }
  }
  __imp__sub_822A6A10(ctx, base);
  if (forced_at) {
    Store32(base, forced_at + kBoutIdx, old);
    g_bout_movie.clear();
    int32_t chan = int32_t(Load32(base, player + kBoutChan));
    if (chan != -1) {
      g_bout_done = true;    // started: not again in this fight (post-KO player)
      g_bout_stage = next;
      g_bout_started_ms = GetTickCount64();
      // native/ufc_photo.cpp: hide the 3D layers (ring announcer, fighters, items) for the length of the movie. Armed
      // for the venue's own weight-class intro too (2026-11-14: at PRIDE FC that 4 s footage had the announcer
      // drawn over it; only reels, with a '/' in the name, armed it before).
      // Reels keep at least the 14 s window they were tested with (bc4faa6); the 4 s intros get their own length.
      if (what.find('/') != std::string::npos) g_ufc_reel_len_ms.store(std::max<uint64_t>(BoutHideMs(what), 14000));
      else g_ufc_reel_len_ms.store(BoutHideMs(dir_at_force + "/" + what));
      g_ufc_reel_start_ms.store(g_bout_started_ms);
      REXLOG_INFO("[venues] bout intro: 3D layers hidden for {} ms", g_ufc_reel_len_ms.load());
    }
    if (Trace() || next != 3)
      REXLOG_INFO("[venues] bout intro: {} (index {}) -> channel {} stage {}", what, kBoutFirst + BoutWeight(base), chan,
                  g_bout_stage);
  }
}

// ---- walkout corner banners per venue ----
// The cornermen's banners are paint/banner.mpc (stagen/red_|blue_<stage*100>: the top strip with the venue name;
// roster/<fighter>: each fighter's sponsor block). Its one reference (0x82BFA228, in sub_82BFA1C8) passes the
// .rdata string "paint/banner.mpc" (0x82137284, read-only: writing it faults) as r5 to the archive loader
// sub_8224CFC0. While a venue with media files is active and <mods>/DAT/paint/bnr_<id>.mpc exists, that call gets
// "paint/bnr_<id>.mpc"; every other call and every stock venue are untouched.
// Data: mods_src/venues/tools/era_mat/tapout2/make_banner_55.py.
REX_EXTERN(__imp__sub_8224CFC0);  // archive loader (r5 = file name)
extern "C" REX_FUNC(sub_8224CFC0) {
  using namespace ufc3_venues;
  constexpr uint32_t kBannerName = 0x82137284;  // "paint/banner.mpc"
  if (ctx.r5.u32 == kBannerName) {
    // UFC JAPAN 1997 hangs the 1990s UFC banner made for UFC 1993 (sub_82BF95B8 then asks for stage 2's strip).
    std::string dir = JapanUfc(base) ? "v71" : VenueMediaDir(base);
    if (!dir.empty()) {
      std::string f = "paint/bnr_" + dir.substr(1) + ".mpc";
      if (ModsFileExists(f)) {
        uint32_t g = GuestMovieName(base, f);
        if (g) ctx.r5.u64 = g;
      }
    }
    if (Trace()) REXLOG_INFO("[venues] walkout banners: {}", reinterpret_cast<const char*>(base + ctx.r5.u32));
  }
  __imp__sub_8224CFC0(ctx, base);
}

// ---- race guard: walkout light update loses its model mid-update (crash px9-v56, 2026-11-13) ----
// sub_82C4D318 (light manager update) calls sub_82C4C388(entry, ...) for each live light entry ([mgr+8] + i*128).
// An entry can follow a bone of a model: [entry+112] = model (vfunc +8 = world matrix, +4 = sub_822488B8 bone matrix,
// +176 bone matrices, +184 bone info (80 B), +188 bone count), [entry+116] = bone index, [entry+120] = mode.
// sub_82C4C388 tests [entry+112] once at entry (null = stock "no model" path 82C4C5E4: the entry's own matrix at
// +32), then RE-READS the field after each virtual call (82C4C464 after vfunc +8, 82C4C4BC after vfunc +4) and
// dereferences it unchecked (+188, +184, +0). Neither vfunc writes it (sub_822488B8 is a 4-instruction leaf), so a
// null there means another guest thread detached the model between two reads: px9-v56 crashed at 82C4C4C8 with
// r3 = 0, r30 = the entry, r25 = a valid bone matrix (the model was alive one call earlier).
// Guard: midasm hooks (config/functions.toml) right after both re-reads. When the re-read is null they jump to
// 82C4C5E4, the same path the function's own entry test takes for a null model, so the frame is computed exactly as
// if the detach had landed a few instructions earlier. Nothing else changes: a non-null re-read runs stock code.
// ufc3_walkout_race_guard=false keeps the detection log but lets the stock null read happen (baseline A/B).
REXCVAR_DEFINE_BOOL(ufc3_walkout_race_guard, true, "ufc3",
                    "Walkout light race guard (sub_82C4C388 model re-read null -> stock no-model path); false = log only");
REXCVAR_DEFINE_BOOL(ufc3_walkout_race_watch, false, "ufc3",
                    "Diagnostic: hardware write watch on up to 4 light entries' model field [entry+112]; each change is "
                    "logged with the writer's host address and guest lr (src/walkout_race_watch.cpp)");
REXCVAR_DEFINE_INT32(ufc3_walkout_race_watch_bone, -1, "ufc3",
                     "Diagnostic: watch only light entries following this bone index (-1 = the first 4 entries seen; "
                     "px9-v56 crashed on bone 73)");
bool Ufc3RaceWatchSee(uint64_t mem_base, uint32_t entry);
bool Ufc3RaceWatchNext(char* buf, size_t size);
bool ufc3_walkout_model_lost(PPCRegister& r3, PPCRegister& r30) {
  if (REXCVAR_GET(ufc3_walkout_race_watch)) {
    uint8_t* mb = REX_KERNEL_MEMORY()->virtual_membase();
    const int32_t want = REXCVAR_GET(ufc3_walkout_race_watch_bone);
    {  // each (entry, model) pair once, up to 256 lines: which lights follow which model / bone, and when
      static std::mutex mu;
      static std::vector<uint64_t> seen;
      const uint64_t key = (uint64_t(r30.u32) << 32) | r3.u32;
      std::lock_guard<std::mutex> lk(mu);
      if (r3.u32 && seen.size() < 256 && std::find(seen.begin(), seen.end(), key) == seen.end()) {
        seen.push_back(key);
        REXLOG_INFO("[venues] walkout race watch: entry {:08X} follows model {:08X} bone {} mode {}", r30.u32, r3.u32,
                    int32_t(ufc3_venues::Load32(mb, r30.u32 + 116)), ufc3_venues::Load32(mb, r30.u32 + 120));
      }
    }
    if (r3.u32 != 0 && (want < 0 || int32_t(ufc3_venues::Load32(mb, r30.u32 + 116)) == want) &&
        Ufc3RaceWatchSee(reinterpret_cast<uint64_t>(mb), r30.u32))
      REXLOG_INFO("[venues] walkout race watch: watching light entry {:08X} (model {:08X} bone {})", r30.u32, r3.u32,
                  int32_t(ufc3_venues::Load32(mb, r30.u32 + 116)));
    char line[320];
    while (Ufc3RaceWatchNext(line, sizeof line)) REXLOG_INFO("[venues] walkout race watch: {}", line);
  }
  if (r3.u32 != 0) return false;
  static std::atomic<uint32_t> hits{0};
  const uint32_t n = hits.fetch_add(1, std::memory_order_relaxed) + 1;
  const bool guard = REXCVAR_GET(ufc3_walkout_race_guard);
  if (n <= 5 || n == 10 || n == 100 || n % 1000 == 0) {
    uint8_t* base = REX_KERNEL_MEMORY()->virtual_membase();
    const uint32_t e = r30.u32;
    REXLOG_WARN("[venues] walkout race: light entry {:08X} lost its model mid-update (bone {} mode {}, model now "
                "{:08X}); {} ({} so far)",
                e, int32_t(ufc3_venues::Load32(base, e + 116)), ufc3_venues::Load32(base, e + 120),
                ufc3_venues::Load32(base, e + 112), guard ? "took the stock no-model path" : "GUARD OFF, stock read",
                n);
  }
  return guard;
}

// ---- effect packs per venue (eff/mad/<pack>.pac -> eff/mad/v<id>/<pack>.pac) ----
// The walkout effects (PRIDE mode: eff/mad/PRIDE.pac = LED-wall / walkway colour schemes PRIDE_hana_*, PRIDE_ce_sta_*,
// PRIDE_vision; UFC mode: eff/mad/UFC.pac) are loaded by name in r4 through the effect object's loader, vfunc +88 of
// the object built by sub_82C4F5D0 (vtable 0x8213A660 -> sub_82C4EC68); sub_82CC42B8 passes the .rdata names
// 0x82142A58 / 0x82142A48. For any name "eff/mad/<pack>.pac": while a venue with media files is active and
// <mods>/DAT/eff/mad/v<id>/<pack>.pac exists, the call gets "eff/mad/v<id>/<pack>.pac"; every other call and every
// stock venue are untouched. Data: mods_src/venues/tools/era_mat/pridegp/extras/make_pride_extras.py.
REX_EXTERN(__imp__sub_82C4EC68);  // effect object: load pack (r4 = file name)
REXCVAR_DEFINE_BOOL(ufc3_venue_eff_redirect, true, "ufc3",
                    "Per-venue effect packs (eff/mad/v<id>/<pack>.pac); false = this hook does nothing (crash soak control)");
extern "C" REX_FUNC(sub_82C4EC68) {
  using namespace ufc3_venues;
  if (!REXCVAR_GET(ufc3_venue_eff_redirect)) {
    __imp__sub_82C4EC68(ctx, base);
    return;
  }
  if (ctx.r4.u32) {
    const char* n = reinterpret_cast<const char*>(base + ctx.r4.u32);
    std::string name(n, strnlen(n, 96));
    constexpr const char kEff[] = "eff/mad/";
    if (name.rfind(kEff, 0) == 0 && name.size() > 12 && name.compare(name.size() - 4, 4, ".pac") == 0 &&
        name.find('/', sizeof(kEff) - 1) == std::string::npos) {
      std::string dir = VenueMediaDir(base);
      std::string to = std::string(kEff) + dir + "/" + name.substr(sizeof(kEff) - 1);
      if (!dir.empty() && ModsFileExists(to)) {
        uint32_t g = GuestMovieName(base, to);
        if (g) ctx.r4.u64 = g;
      }
      if (Trace()) REXLOG_INFO("[venues] effects: {}", reinterpret_cast<const char*>(base + ctx.r4.u32));
    }
  }
  __imp__sub_82C4EC68(ctx, base);
}

// ---- gym people per venue (claude/pride-dojo, venue 68 PRIDE DOJO) ----
// The UFC Gym's training people come from audience/xgp_%03d.pac (string 0x82142AC0; formatted by the CRT sprintf
// sub_82EFE788 in the gym people loader at 0x82CC57EC, number in r5). While a venue with media files is active and
// <mods>/DAT/audience/v<id>/xgp_NNN.pac exists, that call gets "audience/v<id>/xgp_%03d.pac" (the venue's own shirts:
// mods_src/venues/tools/era_mat/pridegp/dojo/make_dojo_brand.py --mods); every other format call and every stock venue
// keep the disc file. The number check is cheap: one compare per sprintf call.
REX_EXTERN(__imp__sub_82EFE788);  // CRT sprintf (dst r3, format r4, varargs from r5)

extern "C" REX_FUNC(sub_82EFE788) {
  using namespace ufc3_venues;
  // PRIDE GP 2003 ringside staff only. Leave the other stage 20 venues on stock OSP.
  constexpr uint32_t kOspFmt56 = 0x82142E94;  // sub_82CC8C48, audience/osp_%03d.pac
  if (ctx.r4.u32 == kOspFmt56 && ctx.r5.s32 == 3 && VenueMediaDir(base) == "v56" &&
      ModsFileExists("audience/v56/osp_003.pac")) {
    uint32_t g = GuestMovieName(base, "audience/v56/osp_%03d.pac");
    if (g) {
      ctx.r4.u64 = g;
      if (Trace()) REXLOG_INFO("[venues] GP 2003 ringside: audience/v56/osp_003.pac");
    }
  }
  constexpr uint32_t kXgpFmt = 0x82142AC0;   // "audience/xgp_%03d.pac"
  // sub_82CC8C48 formats the separate ringside staff and stand packs.
  if (ctx.r4.u32 == 0x82142E94 || ctx.r4.u32 == 0x82142E7C) {
    const bool crew = ctx.r4.u32 == 0x82142E94;
    const auto venue=VenueMediaDir(base);
    // Pancrase 1995 shares OSP 3 with other stage 20 rings. Only redirect its staff.
    if (crew && ctx.r5.u32==3 && VenueMediaDir(base)=="v75" && ModsFileExists("audience/v75/osp_003.pac")) {
      if (uint32_t g=GuestMovieName(base,"audience/v75/osp_%03d.pac")) ctx.r4.u64=g;
    } else if (crew && ctx.r5.u32==3 && (JapanUfc(base) || venue=="v91") && ModsFileExists("audience/v91/osp_003.pac")) {
      // UFC Japan 1997: crew without PRIDE prints. Under UFC rules VenueMediaDir says v51 here, so ask for the arena itself.
      if (uint32_t g=GuestMovieName(base,"audience/v91/osp_%03d.pac")) ctx.r4.u64=g;
    } else if ((venue=="v77" || (!venue.empty() && ufc3_vt::Historic(g_active))) && ctx.r5.u32==3) {
      const char* fmt = crew ? "audience/v77/osp_%03d.pac" : "audience/v77/aud_%03d.pac";
      if (ModsFileExists(crew ? "audience/v77/osp_003.pac" : "audience/v77/aud_003.pac")) {
        if (uint32_t g=GuestMovieName(base,fmt)) ctx.r4.u64=g;
      }
    }
    if (Trace()) REXLOG_INFO("[venues] audience {} number {}",reinterpret_cast<const char*>(base+ctx.r4.u32),ctx.r5.u32);
  }
  if (ctx.r4.u32 == kXgpFmt) {
    std::string dir = VenueMediaDir(base);
    if (!dir.empty()) {
      char num[16];
      std::snprintf(num, sizeof(num), "%03d", int(ctx.r5.s32));
      if (ModsFileExists("audience/" + dir + "/xgp_" + num + ".pac")) {
        uint32_t g = GuestMovieName(base, "audience/" + dir + "/xgp_%03d.pac");
        if (g) ctx.r4.u64 = g;
      }
    }
    if (Trace()) REXLOG_INFO("[venues] gym people: {}", reinterpret_cast<const char*>(base + ctx.r4.u32));
  }
  // Walkout crowd per venue (THAI-GYM-WALK-CROWD, venue 76): the walkout arenas' own crowd set
  // pms/aud/<stage*100>_00N.pac (lights + aud/spr instances; loader sub_822B1228, name string in r5) is drawn
  // during the walk instead of the arena's crowd, so a venue on Saitama walked through Saitama's stands. With
  // <mods>/DAT/pms/aud/v<id>/<name>.pac present that venue gets its own copy
  // (mods_src/venues/tools/era_mat/thaigym/walk_crowd_76.py: crowd moved away).
  constexpr uint32_t kPmsAudFmt = 0x8200F18C;   // "pms/aud/%s.pac"
  if (ctx.r4.u32 == kPmsAudFmt && ctx.r5.u32) {
    std::string dir = VenueMediaDir(base);
    if (!dir.empty()) {
      const char* s = reinterpret_cast<const char*>(base + ctx.r5.u32);
      std::string name(s, strnlen(s, 32));
      if (ModsFileExists("pms/aud/" + dir + "/" + name + ".pac")) {
        uint32_t g = GuestMovieName(base, "pms/aud/" + dir + "/%s.pac");
        if (g) ctx.r4.u64 = g;
      }
    }
    if (Trace()) REXLOG_INFO("[venues] walk crowd: {}", reinterpret_cast<const char*>(base + ctx.r4.u32));
  }
  __imp__sub_82EFE788(ctx, base);
}
// ---- end gym people per venue ----

// ---- loading-screen tip bar per venue (claude/tipbar-hook, venue 75 PANCRASE 1995 and 67 AFFLICTION) ----
// The loading screen's tip bar (menu/mad/Online_ticker.pac) shows the PRIDE logo OnTckr_02_p (170x114) or the UFC 3 logo
// OnTckr_02_2 (512x256) + its shadow OnTckr_03_2 (256x128). The pack is loaded ONCE at boot (sub_8293C810 at 0x8293C9F4
// -> the menu layer's "load pac" sub_828F9028(layer, "menu/mad/Online_ticker.pac"), the path formatted from
// "menu/mad/%s.pac" at 0x820FCEB0), so a venue's own logo is written into the resident texture data while that venue is
// active and the stock bytes are put back otherwise. The textures are reached through the loaded pack's own structures
// (found 2026-11-14, runs tipbar-r3..r7), never by searching memory:
//   layer (r3 of sub_828F9028)  +0x10  -> scene object (vtable 0x820F9A18)
//   scene +0x190: its texture set, held in place (vtable 0x820E8564): +0x194 = list, +0x198 = count (12 here)
//   list: count x {u32 key, u32 record}
//   record (vtable 0x820EB560, 0xB0 bytes): +0x10 name (lower case, NUL ended, e.g. "ontckr_02_p"), +0x20 index,
//     +0x50 -> its D3D texture header (= record +0x6C, the pac's 52-byte "360" header, fetch constant at header +0x1C),
//     +0x60 data size, +0x64 data address (the texture's own GPU memory, e.g. F3E35000; = fetch dword1 & ~0xFFF).
// Each entry of <mods>/DAT/menu/mad/v<id>/Online_ticker.swap names its texture; the record must match by name, by the
// fetch constant's format/size dwords (from the stock header in the file), by size and data address, and the bytes at
// that address must equal the stock payload in full (or the venue payload when putting back) before anything is
// written. Venues without the file, other packs and every stock venue are untouched.
// Data + file layout: mods_src/venues/tools/era_mat/hud/make_tipbar.py (mods_src/venues/README.md).
REX_EXTERN(__imp__sub_828F9028);  // menu layer: load pac (r3 layer, r4 path)
namespace ufc3_venues {
constexpr const char kTickerPac[] = "menu/mad/Online_ticker.pac";
constexpr uint32_t kTickerSceneVt = 0x820F9A18, kTexSetVt = 0x820E8564, kTexRecVt = 0x820EB560;
struct TipTex {
  std::string name;               // lower case, as the record holds it
  uint32_t fetch0 = 0, fetch2 = 0;  // stock header fetch constant dword 0 (type/pitch) and dword 2 (size)
  std::vector<uint8_t> stock, venue;
  uint32_t data = 0;              // texture data address, found when the venue is applied
};
struct TipBar {
  uint32_t layer = 0;             // Online_ticker's menu layer (set by its pac load)
  std::string dir;                // venue dir the table was loaded for
  std::vector<TipTex> tex;
  bool applied = false;
};
inline TipBar g_tipbar;
// Other headers' menu pac redirect (path as loaded -> guest path to load instead, 0 = keep): tour_ow.h's OPEN WEIGHT
// bracket banner.
inline uint32_t (*g_pac_redirect)(uint8_t* base, const std::string& path) = nullptr;

inline uint32_t BE32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
// Committed and readable guest range (unmapped pages fault on read).
inline bool GuestReadable(uint32_t a, uint32_t len) {
  if (a < 0x40000000u || uint64_t(a) + len > 0x100000000ull) return false;
  auto* heap = REX_KERNEL_MEMORY()->LookupHeap(a);
  if (!heap) return false;
  uint32_t p = a & ~(heap->page_size() - 1);
  while (uint64_t(p) < uint64_t(a) + len) {
    rex::memory::HeapAllocationInfo info{};
    if (!heap->QueryRegionInfo(p, &info) || info.region_size == 0) return false;
    if (!(info.state & rex::memory::kMemoryAllocationCommit) || !(info.protect & rex::memory::kMemoryProtectRead))
      return false;
    uint64_t e = uint64_t(info.base_address) + info.region_size;
    if (e <= p) return false;
    if (e >= 0x100000000ull) break;
    p = uint32_t(e);
  }
  return true;
}

inline void TipLoad(TipBar& T, const std::string& dir) {
  T.tex.clear();
  T.dir = dir;
  if (dir.empty()) return;
  auto p = std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "DAT" / "menu" / "mad" / dir /
           "Online_ticker.swap";
  std::ifstream f(pt6::input(p), std::ios::binary);
  if (!f) return;
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  uint32_t ver = 0, n = 0;
  if (d.size() < 12 || std::memcmp(d.data(), "TBAR", 4) != 0) return;
  std::memcpy(&ver, d.data() + 4, 4);
  std::memcpy(&n, d.data() + 8, 4);
  if (ver != 1) return;
  size_t pos = 12;
  for (uint32_t i = 0; i < n && i < 16; ++i) {
    if (pos + 32 + 52 + 4 > d.size()) break;
    TipTex t;
    const char* nm = reinterpret_cast<const char*>(d.data() + pos);
    t.name.assign(nm, strnlen(nm, 32));
    for (char& c : t.name) c = char(std::tolower(uint8_t(c)));
    const uint8_t* hdr = d.data() + pos + 32;
    t.fetch0 = BE32(hdr + 0x1C);
    t.fetch2 = BE32(hdr + 0x24);
    uint32_t len;
    std::memcpy(&len, d.data() + pos + 84, 4);
    pos += 88;
    if (len < 16 || pos + 2ull * len > d.size()) break;
    t.stock.assign(d.begin() + pos, d.begin() + pos + len);
    t.venue.assign(d.begin() + pos + len, d.begin() + pos + 2 * len);
    pos += 2ull * len;
    T.tex.push_back(std::move(t));
  }
  REXLOG_INFO("[venues] tip bar: {} texture(s) from menu/mad/{}/Online_ticker.swap", T.tex.size(), dir);
}

// The texture's data address through the loaded pack's own records (0 = not found / not as expected).
inline uint32_t TipFind(uint8_t* base, const TipBar& T, const TipTex& t) {
  if (!T.layer || !GuestReadable(T.layer, 0x20)) return 0;
  uint32_t scene = Load32(base, T.layer + 0x10);
  if (!GuestReadable(scene, 0x19C) || Load32(base, scene) != kTickerSceneVt || Load32(base, scene + 0x190) != kTexSetVt) {
    REXLOG_WARN("[venues] tip bar: Online_ticker layer {:08X} scene {:08X} not as expected, left alone", T.layer, scene);
    return 0;
  }
  uint32_t list = Load32(base, scene + 0x194), n = Load32(base, scene + 0x198);
  if (n == 0 || n > 64 || !GuestReadable(list, n * 8)) return 0;
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t rec = Load32(base, list + i * 8 + 4);
    if (!GuestReadable(rec, 0xB0) || Load32(base, rec) != kTexRecVt) continue;
    const char* nm = reinterpret_cast<const char*>(base + rec + 0x10);
    if (std::string(nm, strnlen(nm, 32)) != t.name) continue;
    uint32_t hdr = Load32(base, rec + 0x50), size = Load32(base, rec + 0x60), data = Load32(base, rec + 0x64);
    bool ok = hdr == rec + 0x6C && Load32(base, hdr) == 0x33363000u && Load32(base, hdr + 0x1C) == t.fetch0 &&
              Load32(base, hdr + 0x24) == t.fetch2 && (Load32(base, hdr + 0x20) & ~0xFFFu) == data &&
              size >= t.stock.size() && GuestReadable(data, uint32_t(t.stock.size()));
    if (Trace() || !ok)
      REXLOG_INFO("[venues] tip bar: record {} at {:08X}: data {:08X} size {} {}", t.name, rec, data, size,
                  ok ? "ok" : "NOT as expected, left alone");
    return ok ? data : 0;
  }
  REXLOG_WARN("[venues] tip bar: no texture record '{}' in Online_ticker", t.name);
  return 0;
}

inline void TipApply(uint8_t* base, TipBar& T, bool on) {
  if (on == T.applied) return;
  int n = 0;
  for (TipTex& t : T.tex) {
    if (on) t.data = TipFind(base, T, t);
    if (!t.data || !GuestReadable(t.data, uint32_t(t.stock.size()))) continue;
    uint8_t* p = REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(t.data);   // physical heap (E0000000: page offset)
    const auto& want = on ? t.venue : t.stock;
    const auto& have = on ? t.stock : t.venue;
    if (std::memcmp(p, have.data(), have.size()) != 0) continue;   // not the bytes we expect: leave them
    std::memcpy(p, want.data(), want.size());
    ++n;
  }
  T.applied = on;
  REXLOG_INFO("[venues] tip bar {} ({}): {} of {} texture(s) written", on ? "-> venue" : "-> stock", T.dir, n,
              T.tex.size());
}

inline int g_event_menu_logo=0;
inline void SyncTipBar(uint8_t* base) {
  TipBar& T = g_tipbar;
  if (!T.layer) return;
  std::string dir = VenueMediaDir(base);
  if (dir.empty() && g_event_menu_logo && GameMode(base)==11)
    dir=g_event_menu_logo==2?"v77":"v58";
  if (dir != T.dir) {
    if (T.applied) TipApply(base, T, false);
    TipLoad(T, dir);
  }
  if (!T.tex.empty()) TipApply(base, T, true);
}
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_828F9028) {
  using namespace ufc3_venues;
  uint32_t layer = ctx.r3.u32;
  bool ticker = false;
  if (ctx.r4.u32) {
    const char* n = reinterpret_cast<const char*>(base + ctx.r4.u32);
    const std::string path(n, strnlen(n, 64));
    ticker = path == kTickerPac;
    // Event still loads the UFC controller art when its pause labels are blue-first.
    // Use the native PRIDE variant, which shares the exact same layout.
    if (path == "menu/mad/PAUSE_consel.pac" && GameMode(base)==kModeEvent &&
        (base[kRuleBlock+2]==1 || base[kRuleBlock+2]==2)) {
      if (auto to=GuestMovieName(base,"menu/mad/PAUSE_consel_pr.pac")) {
        ctx.r4.u64=to;
        REXLOG_INFO("[event-pad] pause blue-first artwork");
      }
    }
    if (g_pac_redirect)
      if (uint32_t to = g_pac_redirect(base, path)) ctx.r4.u64 = to;
  }
  __imp__sub_828F9028(ctx, base);
  if (ticker) {
    if (g_tipbar.applied && g_tipbar.layer && g_tipbar.layer != layer) TipApply(base, g_tipbar, false);
    g_tipbar.layer = layer;
    if (Trace()) REXLOG_INFO("[venues] tip bar: Online_ticker layer {:08X}", layer);
  }
}

// ---- ring scenes per venue (claude/ring-venue-scenes; FINDINGS-ring-cage-swap.md) ----
// A UFC-rules venue that fights in a ring (fight_area ring) still runs the UFC presentation flow, whose cutscene
// scripts (e<scene>_<index>.pms in static_x.mpc /root/sys/cutscene) are staged for the cage: the fighters' corner
// spots, intro poses and celebrations stand at cage-corner distance, so in the ring they clip into the ropes. The PRIDE
// flow has the same scene groups staged for the ring, numbered +2000 with the same index sets (e360_0101 ->
// e2360_0101, e440_0034 -> e2440_0034). The PRIDE flow itself can't be used on a UFC base (it crashes at the PRIDE
// intro), so for a venue with venue_<id>_ringscenes.txt the cutscene list loader (sub_822C0D48) gets the PRIDE
// script FILE for each UFC scene of the groups below: only the pac lookup by name (sub_827A7C68, called from
// 0x822C0F18/0x822C0F24 with the "e%02d_%04d.pms" name) is redirected, the list itself (scene numbers the flow plays
// by) stays UFC. A missing PRIDE file keeps the UFC one; "fallback" entries try another PRIDE index first.
// --ufc3_ring_scenes=force applies it to every UFC-flow fight in a ring (research), =off disables it.
REX_EXTERN(__imp__sub_827A7C68);   // pac entry lookup by name (r3 pac reader, r4 name) -> data or 0
REXCVAR_DEFINE_STRING(ufc3_ring_scenes, "", "ufc3",
                      "Ring scenes: '' = venues with venue_<id>_ringscenes.txt, force = every UFC-flow ring fight, "
                      "off = never");
// Intro groups 300/320 are NOT swapped: the PRIDE intro takes run out of step with Buffer's audio
// (FINDINGS-ring-cage-swap.md, "Intro timing at ring-scenes venues").
// Post-fight line-up and celebration (RING-SCENES-KO-GROUPS, 2026-11-15): exhibition plays 430 (line-up) + 440
// (decision) / 450 (finish) celebrations, career 431 + 441 / 451. PRIDE has one celebration group for all of them
// (e2441, rule 60) and line-ups only for decisions (e2430_0200-0203, no 2431/2450/2451). A finish line-up
// (430/431 index 0000-0004, and 0400-0403 = same content as 02xx) takes the PRIDE decision line-up (referee raises
// the winner's hand) via ufc3_ring_scene_fallback, with Buffer's UFC result cue (s4) and, for 431, the career
// sections s7/s10 spliced in. 430/431 01xx/03xx/05xx and 0005 (other line-ups, no winner pair) stay UFC.
// Between rounds (PT-AFFLICTION-ROUNDS, 2026-12-04): 370 (walk back to the corner), 380 (corner stool, 0xxx red /
// 1xx blue / fighter-id takes) and 390 (out of the corner) are staged for the cage: at 67 the ropes ran through the
// fighters' chests in the corner shots (selftest aff-rounds-a). The PRIDE groups e2370/e2380/e2390 have the same
// index sets (2380 incl. every fighter-id take) and put the fighter, stool and crew in the ring corner. 395/396 (stand
// up, ring girl, ref) have no PRIDE file and stay UFC (clean in the ring).
REXCVAR_DEFINE_STRING(ufc3_ring_scene_groups,
                      "331,360,370,380,390,410,411,420,430,431:2430,440,441,450:2441,451:2441", "ufc3",
                      "UFC cutscene groups whose script file comes from the PRIDE group (+2000, or <ufc>:<pride>) in a "
                      "ring-scenes venue");
// Ring entrance (claude/ring-entrance-poles): with venue_<id>_ringentrance.txt as well, the full UFC entrance runs in
// the ring. Entrance scenes carry a step number (shot info +8): UFC e00-e50 = steps 3-8 (red), e100-e150 = 9-14 (blue);
// PRIDE e2010-e2060 = 3-8, e2100-e2160 = 9-15. The "poles" (one side's ropes pulled upright at a corner) come from the
// UFC in-cage takes e50/e150 (steps 8/14): staged for the cage, they walk the fighter in from the cage-door spot across
// the ring's rope line, and the ropes he walks through are dragged up (in-game A/B 2026-11-14: e50/e150 UFC = poles,
// e50/e150 PRIDE = none; e30/e40/e130/e140, the cutman and commission checks outside the door, are clean in a ring).
// So those two groups take the PRIDE in-ring takes e2060/e2160 (the fighter in his ring corner after climbing in) with
// the PRIDE take rules 55/56. Not the PRIDE walk / ring-entry takes (e2010-e2040, e2110-e2150): they are staged on
// Saitama's ramp and screens and show black void or empty crowd shots in a UFC arena.
REXCVAR_DEFINE_STRING(ufc3_ring_entrance, "", "ufc3",
                      "Ring entrance: '' = venues with venue_<id>_ringentrance.txt, force = every UFC-flow ring fight "
                      "with ring scenes, off = never");
REXCVAR_DEFINE_STRING(ufc3_ring_entrance_groups, "50:2060,150:2160", "ufc3",
                      "Ring entrance: UFC entrance groups <ufc>:<pride> whose script comes from the PRIDE group");
REXCVAR_DEFINE_STRING(ufc3_ring_entrance_rules, "50=55,150=56", "ufc3",
                      "Ring entrance: <ufc scene>=<PRIDE take rule> for the swapped entrance groups");
// Cage entrance (PRIDE-OCT-ENTRANCE, mirror of the ring entrance): a PRIDE-flow venue that fights in a cage
// (venue_<id>_cageentrance.txt) keeps the PRIDE walk (Saitama stage, ramp, e2010-e2040 / e2110-e2150) but the ring-entry
// takes e2060/e2160 play the UFC cage-door takes e50/e150 and the intros e2300/e2320 the UFC in-cage intros e300/e320.
// UFC take rules (stock UFC trace): 50 = 45, 150 = 44 (PRIDE: 2060 = 55, 2160 = 56). The intros 2300/2320 play the UFC
// in-cage takes e300/e320 (rules 2300=2, 2320=3) with the PRIDE take's section 4 spliced in (PRIDE-OCT-INTRO-FIX): the
// PRIDE flow leaves a fighter intro only when the take fires the PRIDE intro cue (s4 shot 0: 52626E64 red, 0F993F1B
// blue); a bare UFC take loops its corner shot forever (selftest ic-* 2026-12-13, UFC-tests/pride-oct-white/INTRO-CAUSE.md).
REXCVAR_DEFINE_STRING(ufc3_cage_entrance, "", "ufc3",
                      "Cage entrance: '' = PRIDE-flow venues with venue_<id>_cageentrance.txt, force = every PRIDE-flow "
                      "fight on a stage 20-39 arena, off = never");
REXCVAR_DEFINE_STRING(ufc3_cage_entrance_groups, "2060:50,2160:150,2300:300,2320:320", "ufc3",
                      "Cage entrance: PRIDE groups <pride>:<ufc> whose script comes from the UFC group");
REXCVAR_DEFINE_STRING(ufc3_cage_entrance_rules, "2060=45,2160=44,2300=2,2320=3", "ufc3",
                      "Cage entrance: <pride scene>=<UFC take rule> for the swapped groups");
// PRIDE-OCT-BUFFER-SPOT (2026-12-13): the UFC red take e300 also carries Bruce Buffer, shot 0 only in all 116 takes:
// actor motion 000A (s1 role 7200) and his name-call entries s8-s10 on his cue 03BFE8D3, which the s4 copy kills. The
// PRIDE intro has no announcer in the ring (Lenne Hardt is voice only) and empty s8-s10, so "8/9/10" copies those empty
// sections in and ufc3_cage_entrance_crew drops his actor (RingCrew syntax). The cage-door takes e50/e150 fire UFC walkout
// commentary cues (s4 F186F219 / 5BD62322 -> 61CCFAE8 / 0EE9D48F + 59F996A8, FINDINGS-2009-goldberg.md) that the PRIDE
// ring-entry takes e2060/e2160 do not have (no s4/s8-s10 at all): "4-/8-/9-/10-" empties them so the walk plays only the
// PRIDE lines, as at Saitama. UFC-tests/pride-oct-white/BUFFER-SPOT.md.
REXCVAR_DEFINE_STRING(ufc3_cage_entrance_splice,
                      "2060:4-/8-/9-/10-,2160:4-/8-/9-/10-,2300:4/8/9/10,2320:4", "ufc3",
                      "Cage entrance: <pride scene>:<shot-0 sections from the PRIDE take> copied into the UFC take "
                      "(same syntax as ufc3_ring_scene_splice)");
REXCVAR_DEFINE_STRING(ufc3_cage_entrance_crew, "10=-", "ufc3",
                      "Cage entrance: intro actor motions <ufc>=<pride>|- of the spliced takes ('-' = drop; 10 = "
                      "Buffer), '' = off");
REXCVAR_DEFINE_STRING(ufc3_ring_scene_fallback,
                      "430=+200:0-3,430=200:4-4,430=-200:400-403,431=+200:0-3,431=200:4-4,431=-200:400-403", "ufc3",
                      "Ring scenes: <group>=<index>|+N|-N[:lo-hi][,...]: PRIDE index tried when the PRIDE file of the "
                      "UFC index is missing (+N/-N relative; lo-hi = only for those UFC indices)");
namespace ufc3_venues {
constexpr uint32_t kCutLookupRet = 0x822C0F24;   // return address of the lookup call in the cutscene list loader
inline bool RingScenesActive(uint8_t* base) {
  const std::string& mode = REXCVAR_GET(ufc3_ring_scenes);
  if (mode == "off") return false;
  uint32_t oct = Load32(base, kSettings + 0x3291C);
  if (mode == "force") return oct == 2 || oct == 3;
  if (g_active < 0) return false;
  const Venue& v = Venues()[g_active];
  return v.ring_scenes && int(Load32(base, kStage)) == v.base;
}
inline bool RingEntranceActive(uint8_t* base) {
  if (!RingScenesActive(base)) return false;
  const std::string& mode = REXCVAR_GET(ufc3_ring_entrance);
  if (mode == "off") return false;
  if (mode == "force") return true;
  return g_active >= 0 && Venues()[g_active].ring_entrance;
}
inline bool CageEntranceActive(uint8_t* base) {
  const std::string& mode = REXCVAR_GET(ufc3_cage_entrance);
  if (mode == "off") return false;
  const int stage = int(Load32(base, kStage));
  if (mode == "force") return stage >= 20 && stage <= 39 && !RingScenesActive(base);
  if (g_active < 0) return false;
  const Venue& v = Venues()[g_active];
  return v.cage_entrance && stage == v.base;
}
// UFC-JAPAN-PRESENTATION (12-13): the active venue's own cage-entrance set (venue_<id>_cageentrance.txt "<key> <value>"
// lines) beats the cvar, so venue 91 (UFC JAPAN: Buffer kept, UFC between-round corners) and venue 90 (PRIDE OCTAGON:
// marker line only = the cvar defaults, unchanged) differ.
inline std::string CageCfg(const char* key, const std::string& cvar) {
  const int a = g_active;
  if (a < 0 || a >= int(Venues().size())) return cvar;
  const auto& m = Venues()[a].cage_cfg;
  const auto it = m.find(key);
  return it == m.end() ? cvar : it->second;
}
// The UFC file name for a PRIDE scene file name under the cage entrance ("" = keep the PRIDE file).
inline std::string CageEntranceFile(const std::string& name) {
  int scene = -1, index = -1;
  if (std::sscanf(name.c_str(), "e%d_%d.pms", &scene, &index) != 2 || scene < 2000) return {};
  std::stringstream g(CageCfg("groups", REXCVAR_GET(ufc3_cage_entrance_groups)));
  std::string t;
  while (std::getline(g, t, ',')) {
    int a = -1, b = -1;
    if (std::sscanf(t.c_str(), "%d:%d", &a, &b) == 2 && a == scene) {
      char o[32];
      std::snprintf(o, sizeof o, "e%02d_%04d.pms", b, index);
      return o;
    }
  }
  return {};
}
// The PRIDE file names to try for a UFC scene file name, best first ("" list = keep the UFC file).
inline std::vector<std::string> RingSceneFiles(const std::string& name, bool entrance) {
  int scene = -1, index = -1;
  if (std::sscanf(name.c_str(), "e%d_%d.pms", &scene, &index) != 2 || scene < 0 || scene >= 1000) return {};
  int to_scene = -1;   // "440" = e2440, "450:2441" = e2441 (the list builder turns 440 into 450 where the PRIDE
                       // one turns 2440 into 2441)
  for (int list = 0; list < (entrance ? 2 : 1); ++list) {
    std::stringstream g(list ? REXCVAR_GET(ufc3_ring_entrance_groups) : REXCVAR_GET(ufc3_ring_scene_groups));
    std::string t;
    while (std::getline(g, t, ',')) {
      int a = -1, b = -1;
      int n = std::sscanf(t.c_str(), "%d:%d", &a, &b);
      if (n >= 1 && a == scene) to_scene = n == 2 ? b : a + 2000;
    }
  }
  if (to_scene < 0) return {};
  std::vector<int> idx{index};
  std::stringstream in(REXCVAR_GET(ufc3_ring_scene_fallback));
  std::string t;
  while (std::getline(in, t, ',')) {
    // <group>=<index> | <group>=+N / -N (relative to the UFC index), optional :lo-hi = only for UFC indices lo..hi
    int g = -1, i = -1, lo = -1, hi = -1;
    const auto eq = t.find('=');
    if (eq == std::string::npos) continue;
    const bool rel = eq + 1 < t.size() && (t[eq + 1] == '+' || t[eq + 1] == '-');
    const int n = std::sscanf(t.c_str(), "%d=%d:%d-%d", &g, &i, &lo, &hi);
    if (n < 2 || g != scene) continue;
    if (n == 4 && (index < lo || index > hi)) continue;
    if (rel) i += index;
    if (i >= 0 && i != index) idx.push_back(i);
  }
  std::vector<std::string> out;
  for (int i : idx) {
    char b[32];
    std::snprintf(b, sizeof b, "e%02d_%04d.pms", to_scene, i);
    out.push_back(b);
  }
  return out;
}
}  // namespace ufc3_venues

// Spliced takes (the red intro). A script (parser sub_822BDBC8) is u16 0x013B, u16 shot count, then per shot a
// 16-byte header whose bytes 1-13 count 13 sections, 32 bytes of shot info, and the sections (sizes per count: 2
// [even], 16, 2 [even], 8, 8, 4, 8, 8, 8, 4, 8, 4, 4). The UFC red intro (e300) has, in shot 0, sections the PRIDE
// one lacks: s1, the s3 entry 000A (a dialogue track), s4 (cue hash 03BFE8D3), s8, s9, s10 (an event on that cue): they hold the take until Buffer's
// red call-out ends and bring up the name plate. Without them the PRIDE take ends after ~2 s, the camera sits on the
// crowd and the presentation is ~18 s short. --ufc3_ring_scene_splice "<scene>:<sections>" (sections '/'-separated,
// "4u" = union with the PRIDE entries) builds the PRIDE script with those shot-0 sections taken from the UFC script.
// The loader keeps the returned buffer (the parse points into it): the result goes into a new buffer from the
// game's allocator (sub_827A9DF0, as the pac get uses) and both source scripts are freed. e360 (corners before the
// bell): its UFC takes list Buffer's closing cues in s4 (43DAC4C2 / DB6E8695), and the PRIDE corner take is ~1.5 s
// where the UFC one is ~4 s, so the round started ~5 s early and "It's time" (61CCFAE8, 0EE9D48F) played into the
// live round: "x3" plays the PRIDE take's shot three times (same idle loop; ~4 s per fighter, the lines then end
// before the bell as on a stock arena). 300 (red intro) is no longer spliced: it stays the stock UFC take (see
// ufc3_ring_scene_groups). "x3" goes BEFORE "4" so the repeats do not copy Buffer's closing cue 3 times (doubled
// "gentlemen" + camera twitch, FINDINGS-ring-cage-swap.md "Intro timing at ring-scenes venues"). "4", not "4u": the
// 53 PRIDE corner takes whose UFC twin has cue 43DAC4C2 also carry 249CAF53, the referee's centre instructions (the
// e350/e396 cue, already played by the UFC e350 just before); kept and tripled it made the ref say "gentlemen ..."
// again up to 3 times per corner (AFFLICTION-REF-GENTLEMEN, 2026-12-06). The repeats carry no s4 at all.
// RING-INTRO-REF-CORNER (2026-12-07): 360 is no longer swapped or spliced. The x3 repeat showed as the corner cut to each
// fighter playing 3 times before the bell (owner, 67); the stock UFC e360 take is one ~4 s shot per fighter, so the timing
// holds without it (selftest ric-b: one e360 shot, "It's time" resolved once). Use "360:x3/4" + group 360 to bring it back.
REXCVAR_DEFINE_STRING(ufc3_ring_scene_splice, "360:4,430:4,431:4/7/10", "ufc3",
                      "Ring scenes: <ufc scene>:<shot-0 sections from the UFC script>[,...] spliced into the PRIDE "
                      "script ('4u' = union)");
// Shot flags. Shot info +28 (u32) differs between the UFC and PRIDE takes of a group: UFC red intros (e300) and
// celebrations (e440/441/450) carry 0x00040000, UFC blue intros mostly 0x10000000; their PRIDE takes do not. With the
// PRIDE flags the take does not wait for Buffer's line (red intro ~2 s instead of ~18 s, blue 6 s short, the whole
// presentation ~25 s short). --ufc3_ring_scene_flags (hex mask): those bits come from the UFC take of the same
// index (shot k from UFC shot min(k, last)).
REXCVAR_DEFINE_STRING(ufc3_ring_scene_flags, "00040000", "ufc3",
                      "Ring scenes: hex mask of shot-info flag bits (+28) taken from the UFC take (0 = none)");
REX_EXTERN(__imp__sub_8279DFD0);   // free(ptr r3, heap r4 = 2): pairs with sub_827A9DF0, the pac get's allocation
REX_EXTERN(__imp__sub_827A9DF0);   // alloc(size r3) -> ptr: what the pac get (sub_827A7FE8) allocates the script with
namespace ufc3_venues {
struct PmsShot {
  uint8_t hdr[16];
  uint8_t info[32];
  std::vector<uint8_t> sec[13];   // raw entries (without the even-count padding)
};
constexpr int kPmsSecSize[13] = {2, 16, 2, 8, 8, 4, 8, 8, 8, 4, 8, 4, 4};
constexpr bool kPmsSecEven[13] = {true, false, true, false, false, false, false, false, false, false, false, false,
                                  false};
inline bool PmsParse(const uint8_t* d, size_t room, std::vector<PmsShot>& out, size_t& len) {
  if (room < 4 || d[0] != 0x01 || d[1] != 0x3B) return false;
  int n = (d[2] << 8) | d[3];
  if (n < 1 || n > 32) return false;
  size_t p = 4;
  out.clear();
  for (int k = 0; k < n; ++k) {
    if (p + 48 > room) return false;
    PmsShot s;
    std::memcpy(s.hdr, d + p, 16);
    std::memcpy(s.info, d + p + 16, 32);
    p += 48;
    for (int i = 0; i < 13; ++i) {
      size_t c = s.hdr[i + 1], c2 = kPmsSecEven[i] ? c + (c & 1) : c;
      if (p + c2 * kPmsSecSize[i] > room) return false;
      s.sec[i].assign(d + p, d + p + c * kPmsSecSize[i]);
      p += c2 * kPmsSecSize[i];
    }
    out.push_back(std::move(s));
  }
  len = p;
  return true;
}
inline std::vector<uint8_t> PmsWrite(const std::vector<PmsShot>& shots) {
  std::vector<uint8_t> o{0x01, 0x3B, uint8_t(shots.size() >> 8), uint8_t(shots.size())};
  for (const PmsShot& s : shots) {
    uint8_t hdr[16];
    std::memcpy(hdr, s.hdr, 16);
    for (int i = 0; i < 13; ++i) hdr[i + 1] = uint8_t(s.sec[i].size() / kPmsSecSize[i]);
    o.insert(o.end(), hdr, hdr + 16);
    o.insert(o.end(), s.info, s.info + 32);
    for (int i = 0; i < 13; ++i) {
      o.insert(o.end(), s.sec[i].begin(), s.sec[i].end());
      if (kPmsSecEven[i] && (s.sec[i].size() / kPmsSecSize[i]) & 1) o.insert(o.end(), kPmsSecSize[i], 0);
    }
  }
  return o;
}
// The splice rule of a UFC scene: per section (header count byte 1-13 -> sec[n-1]) "n" = copy the UFC entries,
// "nu" = union with the PRIDE entries, "n+HHHH" = add that one entry (hex, section entry size) if missing, "n-" = empty
// it (needs no source take).
struct SpliceOp {
  int sec = 0;
  char mode = 'c';            // 'c' copy, 'u' union, '+' add entry
  std::vector<uint8_t> entry;
};
inline std::vector<SpliceOp> SpliceRule(int scene, const std::string& spec = REXCVAR_GET(ufc3_ring_scene_splice)) {
  std::vector<SpliceOp> r;
  std::stringstream in(spec);
  std::string t;
  while (std::getline(in, t, ',')) {
    auto c = t.find(':');
    if (c == std::string::npos) continue;
    int sc = -1;
    try { sc = std::stoi(t.substr(0, c)); } catch (...) { continue; }
    if (sc != scene) continue;
    std::stringstream s2(t.substr(c + 1));
    std::string w;
    while (std::getline(s2, w, '/')) {
      SpliceOp op;
      if (w.size() >= 2 && w[0] == 'x') {   // "xN": the PRIDE take's shots played N times (a short PRIDE take)
        op.mode = 'x';
        try { op.sec = std::stoi(w.substr(1)); } catch (...) { continue; }
        if (op.sec >= 2 && op.sec <= 4) r.push_back(op);
        continue;
      }
      size_t k = 0;
      while (k < w.size() && std::isdigit(uint8_t(w[k]))) ++k;
      if (!k) continue;
      if (k > 2) continue;   // sections are 1-13 (also keeps stoi from throwing on a long number)
      op.sec = std::stoi(w.substr(0, k)) - 1;
      if (op.sec < 0 || op.sec >= 13) continue;
      if (k < w.size() && w[k] == 'u') op.mode = 'u';
      if (k < w.size() && w[k] == '-') op.mode = '-';
      if (k < w.size() && w[k] == '+') {
        op.mode = '+';
        std::string h = w.substr(k + 1);
        if (h.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) continue;   // bad hex (venue file): skip
        for (size_t j = 0; j + 1 < h.size(); j += 2) op.entry.push_back(uint8_t(std::stoul(h.substr(j, 2), nullptr, 16)));
      }
      r.push_back(op);
    }
  }
  return r;
}
// Called with the UFC script (ufc, its buffer) and the PRIDE one; true = ufc's buffer now holds the spliced script.
inline uint32_t RingFlagMask() {
  try { return uint32_t(std::stoul(REXCVAR_GET(ufc3_ring_scene_flags), nullptr, 16)); } catch (...) { return 0; }
}
inline void MergeFlags(std::vector<PmsShot>& p, const std::vector<PmsShot>& u) {
  const uint32_t mask = RingFlagMask();
  if (!mask || u.empty()) return;
  for (size_t k = 0; k < p.size(); ++k) {
    const uint8_t* uf = u[std::min(k, u.size() - 1)].info + 28;
    uint8_t* pf = p[k].info + 28;
    for (int b = 0; b < 4; ++b) {
      uint8_t m = uint8_t(mask >> (24 - 8 * b));
      pf[b] = uint8_t((pf[b] & ~m) | (uf[b] & m));
    }
  }
}
// PRIDE script at pride gets the UFC flag bits in place (same size).
inline void FlagsInPlace(uint8_t* base, uint32_t ufc, uint32_t pride, const std::string& what) {
  std::vector<PmsShot> u, p;
  size_t ulen = 0, plen = 0;
  if (!RingFlagMask() || !PmsParse(base + ufc, 4096, u, ulen) || !PmsParse(base + pride, 4096, p, plen)) return;
  MergeFlags(p, u);
  size_t at = 4;
  for (size_t k = 0; k < p.size(); ++k) {   // shot info sits 16 bytes into each shot
    const uint32_t before = Load32(base, pride + uint32_t(at) + 16 + 28);
    std::memcpy(base + pride + at + 16 + 28, p[k].info + 28, 4);
    if (Trace() && before != Load32(base, pride + uint32_t(at) + 16 + 28))
      REXLOG_INFO("[ring_scenes] {} shot {} flags {:08X} -> {:08X}", what, k, before,
                  Load32(base, pride + uint32_t(at) + 16 + 28));
    at += 48;
    for (int i = 0; i < 13; ++i) {
      size_t c = p[k].sec[i].size() / kPmsSecSize[i];
      at += (kPmsSecEven[i] ? c + (c & 1) : c) * kPmsSecSize[i];
    }
  }
}
inline void GuestFree(PPCContext& ctx, uint8_t* base, uint32_t p) {
  if (!p) return;
  const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, lr = ctx.lr;
  ctx.r3.u64 = p;
  ctx.r4.u64 = 2;
  __imp__sub_8279DFD0(ctx, base);
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.lr = lr;
}
// Called with the UFC script (ufc, its buffer) and the PRIDE one; true = ufc's buffer now holds the spliced script.
// Builds the spliced script in out (the caller puts it in a new game allocation); false = parse failed.
inline bool SpliceInto(uint8_t* base, uint32_t ufc, uint32_t pride, const std::vector<SpliceOp>& rule,
                       const std::string& what, std::vector<uint8_t>& out, bool flags = true) {
  std::vector<PmsShot> u, p;
  size_t ulen = 0, plen = 0;
  if (!PmsParse(base + ufc, 4096, u, ulen) || !PmsParse(base + pride, 4096, p, plen)) return false;
  auto has = [](const std::vector<uint8_t>& v, const uint8_t* e, int n) {
    for (size_t j = 0; j + n <= v.size(); j += n)
      if (std::memcmp(v.data() + j, e, n) == 0) return true;
    return false;
  };
  for (const SpliceOp& op : rule) {
    if (op.mode == 'x') {   // the repeats carry no dialogue cues (s4): each cue fires once, from the first copy
      const std::vector<PmsShot> once = p;
      for (int k = 1; k < op.sec; ++k)
        for (PmsShot s : once) {
          s.sec[3].clear();
          p.push_back(std::move(s));
        }
      continue;
    }
    const int i = op.sec, n = kPmsSecSize[i];
    std::vector<uint8_t>& v = p[0].sec[i];
    if (op.mode == '-') {
      v.clear();
    } else if (op.mode == 'c') {
      v = u[0].sec[i];
    } else if (op.mode == 'u') {
      for (size_t k = 0; k + n <= u[0].sec[i].size(); k += n)
        if (!has(v, u[0].sec[i].data() + k, n)) v.insert(v.end(), u[0].sec[i].begin() + k, u[0].sec[i].begin() + k + n);
    } else if (int(op.entry.size()) == n && !has(v, op.entry.data(), n)) {
      v.insert(v.end(), op.entry.begin(), op.entry.end());
    }
  }
  if (flags) MergeFlags(p, u);
  out = PmsWrite(p);
  if (Trace()) REXLOG_INFO("[ring_scenes] splice {}: PRIDE {} + UFC sections = {} bytes (UFC {})", what, plen,
                           out.size(), ulen);
  return true;
}
inline uint32_t GuestAlloc(PPCContext& ctx, uint8_t* base, uint32_t size) {
  const uint64_t r3 = ctx.r3.u64, lr = ctx.lr;
  ctx.r3.u64 = size;
  __imp__sub_827A9DF0(ctx, base);
  const uint32_t p = ctx.r3.u32;
  ctx.r3.u64 = r3;
  ctx.lr = lr;
  return p;
}
}  // namespace ufc3_venues

// Intro crew (RING-INTRO-PRIDE-CREW, FINDINGS-ring-cage-swap.md "Intro cornermen and commission official"). The UFC
// intro takes e300/e320 stay UFC (timing), but their actors stand at the cage: each non-fighter cast plays a pms/ps
// motion (s2, u16 id) whose pelvis track places it in scene space, so the three cornermen lean on a fence above the top
// rope and the commission official (530/535) stands inside the ring. The PRIDE intro takes play the SAME scene files
// with two crew motions staged at a ring corner and no official. At a ring-scenes venue every shot of e300/e320 gets
// its s2 motions mapped "<ufc>=<pride>|-": '-' drops the s2 entry and the s1 cast record (16 bytes: u8 cast, u8 s2
// index, u8 1 = has a motion, 0 = fighter) that plays it; later records' s2 index moves down (Buffer, cast 11, 4 -> 2).
// Offline twin over all 232 takes: UFC-tests/ring-intro-pride-crew/twin.py.
REXCVAR_DEFINE_STRING(ufc3_ring_scene_crew,
                      "500=3000,501=3010,505=3001,506=3011,520=3000,521=3010,525=3001,526=3011,550=3500,551=3510,"
                      "555=3501,556=3511,502=-,507=-,522=-,527=-,552=-,557=-,530=-,535=-",
                      "ufc3",
                      "Ring scenes: intro (e300/e320) actor motions <ufc>=<pride>|- ('-' = drop the actor), '' = off");
namespace ufc3_venues {
// Returns the script to hand to the loader: ufc, or a new allocation holding the rewritten script (ufc freed).
inline uint32_t RingCrew(PPCContext& ctx, uint8_t* base, uint32_t ufc, const std::string& what,
                         const std::string& spec = REXCVAR_GET(ufc3_ring_scene_crew)) {
  std::map<int, int> map;   // -1 = drop
  std::stringstream in(spec);
  std::string t;
  while (std::getline(in, t, ',')) {
    int a = -1, b = -1, used = 0;   // whole entry must parse: "<id>=<id>" or "<id>=-"
    if (std::sscanf(t.c_str(), "%d=%d%n", &a, &b, &used) == 2 && used == int(t.size()) && a >= 0 && b >= 0 &&
        b < 0x10000)
      map[a] = b;
    else if (std::sscanf(t.c_str(), "%d=-%n", &a, &used) == 1 && used == int(t.size()) && a >= 0)
      map[a] = -1;
  }
  std::vector<PmsShot> shots;
  size_t len = 0;
  if (map.empty() || !PmsParse(base + ufc, 4096, shots, len)) return ufc;
  bool changed = false;
  for (PmsShot& s : shots) {
    std::vector<uint8_t>& cast = s.sec[1];
    std::vector<uint8_t>& mot = s.sec[2];
    std::vector<int> to(mot.size() / 2, -1);   // old s2 index -> new (-1 = dropped)
    std::vector<uint8_t> kept;
    for (size_t j = 0; j < to.size(); ++j) {
      const int m = (mot[2 * j] << 8) | mot[2 * j + 1];
      auto it = map.find(m);
      const int n = it == map.end() ? m : it->second;
      if (n != m) changed = true;
      if (n < 0) continue;
      to[j] = int(kept.size() / 2);
      kept.push_back(uint8_t(n >> 8));
      kept.push_back(uint8_t(n));
    }
    std::vector<uint8_t> recs;
    for (size_t j = 0; j + 16 <= cast.size(); j += 16) {
      uint8_t r[16];
      std::memcpy(r, cast.data() + j, 16);
      if (r[2] != 0) {   // actor with a motion: r[1] = its s2 index
        if (r[1] >= to.size() || to[r[1]] < 0) continue;
        r[1] = uint8_t(to[r[1]]);
      }
      recs.insert(recs.end(), r, r + 16);
    }
    mot = std::move(kept);
    cast = std::move(recs);
  }
  if (!changed) return ufc;
  const std::vector<uint8_t> out = PmsWrite(shots);
  const uint32_t mixed = GuestAlloc(ctx, base, uint32_t(out.size()));
  if (!mixed) return ufc;
  std::memcpy(base + mixed, out.data(), out.size());
  GuestFree(ctx, base, ufc);
  if (Trace()) REXLOG_INFO("[ring_scenes] crew {}: {} -> {} bytes", what, len, out.size());
  return mixed;
}
// PRIDE-OCT-INTRO-DONOR (2026-12-23), venue 90 only: the UFC intro rules pick indices that have no PRIDE twin (149/87:
// e300_0162 exists, e2300_0162 does not), so the splice had no cue source and the red intro got no script at all. The
// cue then comes from another PRIDE take of the same group: only its s4 entry, the UFC take stays the fighter's own.

inline uint32_t IntroExitCue(int scene) {   // the s4 cue that ends a PRIDE fighter intro; 0 = no donor for this scene
  if (g_active < 0 || g_active >= int(Venues().size()) || Venues()[g_active].id != 90) return 0;
  return scene == 2300 ? 0x52626E64u : scene == 2320 ? 0x0F993F1Bu : 0u;
}
// The shot-0 s4 entry with that cue in the cue word (empty = none, no script or not a script).
inline std::vector<uint8_t> IntroCueEntry(uint8_t* base, uint32_t script, uint32_t cue) {
  std::vector<PmsShot> s;
  size_t len = 0;
  if (!script || !PmsParse(base + script, 4096, s, len) || s.empty()) return {};
  const std::vector<uint8_t>& v = s[0].sec[3];
  const uint8_t want[4] = {uint8_t(cue >> 24), uint8_t(cue >> 16), uint8_t(cue >> 8), uint8_t(cue)};
  for (size_t j = 0; j + 8 <= v.size(); j += 8)
    if (std::memcmp(v.data() + j + 4, want, 4) == 0)
      return {v.begin() + j, v.begin() + j + 8};
  return {};
}
// Loads a PRIDE take of the group that has the cue (the caller frees it); 0 = none. Keeps r3, r4 and lr.
inline uint32_t IntroDonor(PPCContext& ctx, uint8_t* base, uint64_t reader, int scene, uint32_t cue) {
  // Both stock and mod packs have matching, verified shot-0 cues on take 1.
  const uint32_t name = GuestMovieName(base, scene == 2300 ? "e2300_0001.pms" : "e2320_0001.pms");
  if (!name) return 0;
  const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, lr = ctx.lr;
    ctx.r3.u64 = reader;
    ctx.r4.u64 = name;
    ctx.lr = lr;
    __imp__sub_827A7C68(ctx, base);
    const uint32_t p = ctx.r3.u32;
    ctx.r3.u64 = r3;
    ctx.r4.u64 = r4;
    ctx.lr = lr;
    if (p && IntroCueEntry(base, p, cue).empty()) {
      GuestFree(ctx, base, p);
      return 0;
    }
    return p;
}
// The splice rule for a donor: its s4 gives the exit cue only, the other sections as configured.
inline std::vector<SpliceOp> IntroDonorRule(const std::vector<SpliceOp>& rule, const std::vector<uint8_t>& entry) {
  std::vector<SpliceOp> r;
  for (SpliceOp op : rule) {
    if (op.sec == 3 && op.mode == 'u') continue;
    if (op.sec == 3 && op.mode == 'c') op.mode = '-';
    r.push_back(op);
  }
  SpliceOp add;
  add.sec = 3;
  add.mode = '+';
  add.entry = entry;
  r.push_back(add);
  return r;
}
}  // namespace ufc3_venues

namespace ufc3_venues {
// UFC JAPAN 1997 (JapanUfc): the UFC flow on Saitama's stage. The UFC walk scenes have no takes for stage 20, so each
// one plays the PRIDE ramp scene of the same entrance step (rule = that PRIDE template's take rule). The cage-door
// scenes 50/150 stay UFC (they carry the walkout commentary cues).
struct JapanWalk { int ufc, pride, rule; };
constexpr JapanWalk kJapanWalk[] = {{0, 2010, 47},   {10, 2020, 49},  {20, 2030, 51},  {30, 2040, 53},  {40, 2050, 0},
                                    {100, 2110, 48}, {110, 2120, 50}, {120, 2130, 52}, {130, 2140, 54}, {140, 2150, 0}};
// Shot info +8 is the entrance step, which also picks the fighter. The PRIDE blue walk has one scene more in front
// (e2100 = 9), so its 2110-2150 are steps 10-14 where the UFC scenes 100-140 are 9-13.
inline void JapanBlueSteps(uint8_t* base, uint32_t script, const std::string& what) {
  std::vector<PmsShot> shots;
  size_t len = 0;
  if (!PmsParse(base + script, 4096, shots, len)) return;
  uint32_t at = script + 4;
  for (const PmsShot& s : shots) {
    const uint32_t v = Load32(base, at + 16 + 8), step = v >> 16;
    if (step >= 10 && step <= 14) Store32(base, at + 16 + 8, v - 0x10000);
    if (Trace()) REXLOG_INFO("[japan] {}: step {} -> {}", what, step, Load32(base, at + 16 + 8) >> 16);
    at += 48;
    for (int i = 0; i < 13; ++i) {
      const size_t c = s.sec[i].size() / kPmsSecSize[i];
      at += uint32_t((kPmsSecEven[i] ? c + (c & 1) : c) * kPmsSecSize[i]);
    }
  }
}
inline const JapanWalk* JapanWalkFor(int scene) {
  for (const JapanWalk& w : kJapanWalk)
    if (w.ufc == scene) return &w;
  return nullptr;
}
}  // namespace ufc3_venues

extern "C" REX_FUNC(sub_827A7C68) {
  using namespace ufc3_venues;
  if (uint32_t(ctx.lr) == kCutLookupRet && JapanUfc(base)) {
    const char* cn = reinterpret_cast<const char*>(base + ctx.r4.u32);
    const std::string name(cn, strnlen(cn, 64));
    int scene = -1, index = -1;
    const JapanWalk* w = std::sscanf(name.c_str(), "e%d_%d.pms", &scene, &index) == 2 ? JapanWalkFor(scene) : nullptr;
    if (w) {
      char to[32];
      std::snprintf(to, sizeof to, "e%d_%04d.pms", w->pride, index);
      if (const uint32_t g = GuestMovieName(base, to)) {
        const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, lr = ctx.lr;
        ctx.r4.u64 = g;
        __imp__sub_827A7C68(ctx, base);
        ctx.lr = lr;
        if (Trace()) REXLOG_INFO("[japan] {} -> {}{}", name, to, ctx.r3.u32 ? "" : " (missing)");
        if (ctx.r3.u32) {
          if (scene >= 100) JapanBlueSteps(base, ctx.r3.u32, to);
          return;
        }
        ctx.r3.u64 = r3;
        ctx.r4.u64 = r4;
      }
    }
  }
  if (uint32_t(ctx.lr) == kCutLookupRet && !RingScenesActive(base) && CageEntranceActive(base)) {
    const char* cn = reinterpret_cast<const char*>(base + ctx.r4.u32);
    const std::string ufc_name = CageEntranceFile(std::string(cn, strnlen(cn, 64)));
    const uint32_t g = ufc_name.empty() ? 0 : GuestMovieName(base, ufc_name);
    if (g) {
      const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, lr = ctx.lr;
      ctx.r4.u64 = g;
      __imp__sub_827A7C68(ctx, base);
      ctx.lr = lr;
      if (ctx.r3.u32) {
        if (Trace()) REXLOG_INFO("[cage_entrance] {} -> {}", std::string(cn, strnlen(cn, 64)), ufc_name);
        int ps = -1, pi = -1;
        std::sscanf(cn, "e%d_%d.pms", &ps, &pi);
        const std::vector<SpliceOp> rule = SpliceRule(ps, CageCfg("splice", REXCVAR_GET(ufc3_cage_entrance_splice)));
        bool clear_only = !rule.empty();
        for (const SpliceOp& op : rule) clear_only = clear_only && op.mode == '-';
        if (clear_only) {   // only UFC cues to empty (cage-door takes): no PRIDE take needed (e2160 has 16 takes, e150 28)
          const uint32_t ufc = ctx.r3.u32;
          std::vector<uint8_t> out;
          if (SpliceInto(base, ufc, ufc, rule, ufc_name, out, false)) {
            const uint32_t mixed = GuestAlloc(ctx, base, uint32_t(out.size()));
            if (mixed) {
              std::memcpy(base + mixed, out.data(), out.size());
              GuestFree(ctx, base, ufc);
              ctx.r3.u64 = mixed;
            }
          }
          ctx.lr = lr;
        } else if (!rule.empty()) {   // the PRIDE flow waits for the PRIDE take's cue: copy its sections into the UFC take
          const uint32_t ufc = ctx.r3.u32;
          ctx.r3.u64 = r3;
          ctx.r4.u64 = r4;
          __imp__sub_827A7C68(ctx, base);   // the PRIDE take it was called with
          ctx.lr = lr;
          uint32_t pride = ctx.r3.u32;
          std::vector<SpliceOp> use = rule;
          const uint32_t cue = IntroExitCue(ps);
          if (cue && IntroCueEntry(base, pride, cue).empty()) {   // no PRIDE twin, or one that never leaves the intro
            if (const uint32_t donor = IntroDonor(ctx, base, r3, ps, cue)) {
              if (Trace()) REXLOG_INFO("[cage_entrance] {}: {}, exit cue from a donor take", ufc_name,
                                       pride ? "no exit cue in the PRIDE file" : "no PRIDE file");
              use = IntroDonorRule(rule, IntroCueEntry(base, donor, cue));
              if (pride) GuestFree(ctx, base, pride);
              pride = donor;
            }
          }
          std::vector<uint8_t> out;
          uint32_t mixed = 0;
          if (pride && SpliceInto(base, pride, ufc, use, ufc_name, out, false)) {   // base = UFC, source = PRIDE
            mixed = GuestAlloc(ctx, base, uint32_t(out.size()));
            if (mixed) std::memcpy(base + mixed, out.data(), out.size());
          }
          if (mixed) {
            GuestFree(ctx, base, ufc);
            GuestFree(ctx, base, pride);
            ctx.r3.u64 = RingCrew(ctx, base, mixed, ufc_name, CageCfg("crew", REXCVAR_GET(ufc3_cage_entrance_crew)));
          } else {
            if (Trace()) REXLOG_INFO("[cage_entrance] {}: splice failed ({}), PRIDE result kept", ufc_name,
                                     pride ? "parse/alloc" : "no PRIDE file");
            GuestFree(ctx, base, ufc);   // a bare UFC take has no PRIDE cue: the flow would loop in the intro
            ctx.r3.u64 = pride;
          }
          ctx.lr = lr;
        }
        return;
      }
      if (Trace()) REXLOG_INFO("[cage_entrance] {}: no {} (PRIDE kept)", std::string(cn, strnlen(cn, 64)), ufc_name);
      ctx.r3.u64 = r3;
      ctx.r4.u64 = r4;
    }
    const uint64_t reader = ctx.r3.u64, lr = ctx.lr;
    __imp__sub_827A7C68(ctx, base);
    int ps = -1, pi = -1;
    if (!ctx.r3.u32 && std::sscanf(cn, "e%d_%d.pms", &ps, &pi) == 2 && pi >= 0) {   // no UFC and no PRIDE file
      ctx.lr = lr;
      if (const uint32_t cue = IntroExitCue(ps)) ctx.r3.u64 = IntroDonor(ctx, base, reader, ps, cue);
    }
    return;
  }
  if (uint32_t(ctx.lr) != kCutLookupRet || !RingScenesActive(base)) {
    __imp__sub_827A7C68(ctx, base);
    return;
  }
  const uint64_t r3 = ctx.r3.u64, lr = ctx.lr;
  const char* n = reinterpret_cast<const char*>(base + ctx.r4.u32);
  std::string name(n, strnlen(n, 64));
  const std::vector<std::string> tries = RingSceneFiles(name, RingEntranceActive(base));
  __imp__sub_827A7C68(ctx, base);   // the UFC script (kept when no PRIDE file; else the flag/splice source)
  uint32_t ufc = ctx.r3.u32;   // 0 when the take only exists in PRIDE (e440_0303 from the PRIDE take rule)
  int scene = -1, index = -1;
  std::sscanf(name.c_str(), "e%d_%d.pms", &scene, &index);
  if (tries.empty()) {
    if (ufc && (scene == 300 || scene == 320)) {   // UFC intro take: PRIDE crew, no official
      ctx.r3.u64 = RingCrew(ctx, base, ufc, name);
      ctx.lr = lr;
    }
    return;
  }
  bool donor = false;   // ufc is take 0 of the group, loaded only as the flag source
  if (!ufc && scene >= 0) {   // flag source for a PRIDE-only take: the group's take 0 (UFC flags are per group)
    char b[32];
    std::snprintf(b, sizeof b, "e%02d_%04d.pms", scene, 0);
    const uint32_t g0 = GuestMovieName(base, b);
    if (g0) {
      ctx.r3.u64 = r3;
      ctx.r4.u64 = g0;
      ctx.lr = lr;
      __imp__sub_827A7C68(ctx, base);
      ufc = ctx.r3.u32;
      donor = ufc != 0;
    }
  }
  const std::vector<SpliceOp> rule = SpliceRule(scene);
  for (const std::string& to : tries) {
    uint32_t g = GuestMovieName(base, to);   // cached guest copy of the name
    if (!g) break;
    ctx.r3.u64 = r3;
    ctx.r4.u64 = g;
    ctx.lr = lr;
    __imp__sub_827A7C68(ctx, base);
    const uint32_t pride = ctx.r3.u32;
    ctx.lr = lr;
    if (!pride) {
      if (Trace()) REXLOG_INFO("[ring_scenes] {}: no {}", name, to);
      continue;
    }
    if (Trace()) REXLOG_INFO("[ring_scenes] {} -> {}", name, to);
    std::vector<uint8_t> out;
    if (!ufc) {   // nothing to take flags/sections from
      ctx.r3.u64 = pride;
      return;
    }
    if (!donor && !rule.empty() && SpliceInto(base, ufc, pride, rule, to, out)) {
      const uint32_t mixed = GuestAlloc(ctx, base, uint32_t(out.size()));
      if (mixed) {
        std::memcpy(base + mixed, out.data(), out.size());
        GuestFree(ctx, base, pride);
        GuestFree(ctx, base, ufc);
        ctx.r3.u64 = mixed;
        ctx.lr = lr;
        return;
      }
    }
    FlagsInPlace(base, ufc, pride, to);
    GuestFree(ctx, base, ufc);
    ctx.r3.u64 = pride;
    return;
  }
  if (donor) {
    GuestFree(ctx, base, ufc);
    ufc = 0;
  }
  ctx.r3.u64 = ufc;
  ctx.lr = lr;
  if (Trace()) REXLOG_INFO("[ring_scenes] {} kept", name);
}
// Take choice. A scene template's index rule (template +2, a 65-way switch in sub_822C5050) picks the take: for
// some groups the PRIDE template uses a rule of its own (the fighter's PRIDE intro / PRIDE celebration, e.g.
// e2440_0303 where the UFC rule gives e440_0034 for the same fighter, and the PRIDE files of the UFC take keep the
// UFC motion). --ufc3_ring_scene_rules "<ufc scene>=<rule>,..." gives those UFC scenes the PRIDE template's rule in
// a ring-scenes venue; the rule numbers come from the trace ([ring_scenes] take: lines, any flow). Defaults
// (2026-11-14 trace, UFC flow at 67 vs PRIDE flow at Saitama, same fighters): 410 rule 17 -> 59 (post-fight),
// 440 rule 22 -> 60 (winner's
// celebration: e2440_03xx PRIDE ring celebration instead of the UFC motion), 450 (the 440 variant) -> 60, and the
// career groups 441/451 (same rule 22) -> 60 too (2026-11-15; the UFC index of a blue-corner win, 01xx, has no PRIDE
// file, so without the PRIDE rule those wins played the UFC take). 330/350/360
// share their rules; 340 has one PRIDE take (index 0, ufc3_ring_scene_fallback); 430 (decision line-up) has no
// PRIDE scene and stays UFC. NOT 300/320 (PRIDE rules 57/58): the PRIDE intro takes e2300/e2320 end ~1 s after
// each name line starts while the UFC takes hold until Buffer's whole list has played, so the referee and ring-girl
// takes run 3-6 s ahead of the audio. The stock UFC intro takes are clean in the ring (FINDINGS-ring-cage-swap.md,
// "Intro timing at ring-scenes venues").
REXCVAR_DEFINE_STRING(ufc3_ring_scene_rules, "410=59,440=60,441=60,450=60,451=60", "ufc3",
                      "Ring scenes: <ufc scene>=<index rule>[,...]: take-index rule (sub_822C5050) used for that UFC "
                      "scene in a ring-scenes venue (the PRIDE template's rule for scene+2000)");
// PRIDE finish flow (PT-RING-FINISH-FLOW, owner 2026-12-04). Stock PRIDE after a KO/TKO/sub plays 2410 (the winner's
// post-fight celebration, loser left down), 2420 (index -1 = none), then 2440 after the replay: its list has NO line-up
// (e2430 only holds the decision line-ups 0200-0203). The UFC finish list is 410, 420, 430, 440. Take rule 21
// (sub_822C3C20, the 430/431 index): list ctx +356 != 0 (finish) -> 0000-0005 (+100), else 02xx/04xx (+100), so an
// index below 200 is a finish line-up. With ufc3_ring_finish_lineup off, a ring-scenes venue gets index -1 for it,
// the game's own "no take" value (as 420), and the flow goes straight from the celebration to the result. Decisions
// keep the PRIDE hand-raise line-up (e2430_0200-0203).
REXCVAR_DEFINE_BOOL(ufc3_ring_finish_lineup, false, "ufc3",
                    "Ring scenes: true = keep a post-finish line-up (430/431 0xxx/1xxx) at ring-scenes venues; false = "
                    "the stock PRIDE flow (no line-up after a KO/TKO/sub)");
// Celebration pool: rule 60 (sub_822C42B0) reads the winner's own celebration field (finish: record +48, 3xx-5xx;
// decision: +16, 3-34). e2440/e2441 hold 69 takes: three finish blocks 300-305 / 400-405 / 500-505 (rule 60 picks
// the block from a settings flag and list ctx +204; 4xx = the title-belt celebration, seen in ko-new-67 with 0404
// in a non-title fight, so a pick never leaves its block), the decision set 3-25/30-34, and fighter-id signature
// takes (41, 46, ... 263, 278). Owner: "whatever the pride celebrations are have all of them": a result inside a
// set is replaced by a random take of that set (440/441/450/451 at a ring-scenes venue: finish and decision, red and
// blue, exhibition and career); a signature take is kept. Empty = the fighter's own field as before.
// KEN-HOWL-AGAIN (12-06): the decision set was 3-25/30-34, but 6, 10, 11, 13-24 are one stock fighter's signature
// (decision field +0xC0 on the disc: 13 = Rampage's howl 3626, 14 Liddell, 19 Franklin, 24 St-Pierre, ...; 8 / 12 a
// handful), so any winner could howl. Only the shared takes stay: 3-5 (12-30 fighters each), 25, 30-34.
// OFF by default (owner 12-07): the pool was a misread. Ring venues only needed the PRIDE scenes (no happy KO'd loser);
// every fighter keeps his own celebration field. The pool code stays for anyone who sets the cvar.
REXCVAR_DEFINE_STRING(ufc3_ring_celebration_pool, "", "ufc3",
                      "Ring scenes: celebration take sets <lo-hi>[/<lo-hi>...][,<set>...]: a rule-60 result inside a set "
                      "is replaced by a random take of that set (empty = off)");
namespace ufc3_venues {
inline bool InRanges(const std::string& set, int v, std::vector<int>* all) {
  std::stringstream in(set);
  std::string r;
  bool hit = false;
  while (std::getline(in, r, '/')) {
    int lo = -1, hi = -1;
    const int n = std::sscanf(r.c_str(), "%d-%d", &lo, &hi);
    if (n == 1) hi = lo;
    if (n < 1 || lo < 0 || hi < lo) continue;
    if (v >= lo && v <= hi) hit = true;
    if (all)
      for (int i = lo; i <= hi; ++i) all->push_back(i);
  }
  return hit;
}
inline int CelebrationPick(int index) {
  std::stringstream in(REXCVAR_GET(ufc3_ring_celebration_pool));
  std::string set;
  while (std::getline(in, set, ',')) {
    std::vector<int> all;
    if (!InRanges(set, index, &all) || all.empty()) continue;
    static std::mt19937 rng{std::random_device{}()};
    return all[std::uniform_int_distribution<size_t>(0, all.size() - 1)(rng)];
  }
  return index;
}
// After the stock rule: the finish line-up drop and the celebration pool (both only at a ring-scenes venue).
inline void RingFinishFlow(uint8_t* base, PPCContext& ctx, int scene) {
  if (!RingScenesActive(base)) return;
  const int index = ctx.r3.s32;
  if ((scene == 430 || scene == 431) && index >= 0 && index < 200 && !REXCVAR_GET(ufc3_ring_finish_lineup)) {
    ctx.r3.u64 = uint64_t(int64_t(-1));
    REXLOG_INFO("[ring_scenes] {} finish line-up {:04d} dropped (PRIDE finish flow)", scene, index);
    return;
  }
  if (scene == 440 || scene == 441 || scene == 450 || scene == 451) {
    const int pick = CelebrationPick(index);
    if (pick != index) {
      ctx.r3.u64 = uint64_t(int64_t(pick));
      REXLOG_INFO("[ring_scenes] {} celebration {:04d} -> {:04d} (PRIDE pool)", scene, index, pick);
    }
  }
}
constexpr uint32_t kTakeRuleRet = 0x822C5B24;   // return address of the rule call in the list builder sub_822C5A20
inline void RingSceneRule(uint8_t* base, PPCContext& ctx, bool after) {
  if (uint32_t(ctx.lr) != kTakeRuleRet) return;
  const uint32_t entry = ctx.r31.u32, tmpl = ctx.r30.u32;
  if (!GuestPtr(entry) || !GuestPtr(tmpl)) return;
  const int scene = int(Load32(base, entry));
  const int stock_rule = int(int16_t(Load32(base, tmpl) & 0xFFFF));
  if (!after && JapanUfc(base)) {   // the ramp scene's own take rule
    if (const JapanWalk* w = JapanWalkFor(scene)) ctx.r4.u64 = uint64_t(w->rule);
  }
  if (after) {
    if (Trace())
      REXLOG_INFO("[ring_scenes] take: scene {} rule {} -> index {}", scene, stock_rule, ctx.r3.s32);
    bd::gpu::decision::take(Load32(base, 0x83574A08), scene, ctx.r3.s32);
    // Scenes only an event card plays, which Saitama's stage cannot: the arena overview (1510) waits for a welcome line
    // that only the UFC stages have, the studio preview (1500) crashes right after Start Fight (1.4.2 too), and of the
    // extra shots between Buffer's opening and the introductions (210, 220, 230) the last never ends. UFC JAPAN 1997
    // goes without them, which leaves the running order of an exhibition fight.
    if (JapanUfc(base) && (scene == 1510 || scene == 1500 || scene == 210 || scene == 220 || scene == 230))
      ctx.r3.u64 = uint64_t(int64_t(-1));
    RingFinishFlow(base, ctx, scene);
    TakeIndex(base, ctx, entry, scene);
    return;
  }
  if (scene >= 2000 && CageEntranceActive(base) && !CageEntranceFile("e" + std::to_string(scene) + "_0000.pms").empty()) {
    std::stringstream in(CageCfg("rules", REXCVAR_GET(ufc3_cage_entrance_rules)));
    std::string t;
    while (std::getline(in, t, ',')) {
      int sc = -1, rule = -1;
      if (std::sscanf(t.c_str(), "%d=%d", &sc, &rule) == 2 && sc == scene && rule >= 0 && rule <= 64) {
        if (Trace()) REXLOG_INFO("[cage_entrance] take: scene {} rule {} -> {} (UFC rule)", scene, ctx.r4.s32, rule);
        ctx.r4.u64 = uint64_t(rule);
        return;
      }
    }
  }
  if (!RingScenesActive(base) || scene < 0 || scene >= 1000) return;
  const bool entrance = RingEntranceActive(base);
  for (int list = 0; list < (entrance ? 2 : 1); ++list) {
    std::stringstream in(list ? REXCVAR_GET(ufc3_ring_entrance_rules) : REXCVAR_GET(ufc3_ring_scene_rules));
    std::string t;
    while (std::getline(in, t, ',')) {
      int sc = -1, rule = -1;
      if (std::sscanf(t.c_str(), "%d=%d", &sc, &rule) == 2 && sc == scene && rule >= 0 && rule <= 64) {
        if (Trace()) REXLOG_INFO("[ring_scenes] take: scene {} rule {} -> {} (PRIDE rule)", scene, ctx.r4.s32, rule);
        ctx.r4.u64 = uint64_t(rule);
        return;
      }
    }
  }
}
inline const bool g_take_rule_hook_set = (ufc3_legacy_roster::g_scene_rule_hook = RingSceneRule, true);
}  // namespace ufc3_venues
// ---- end ring scenes per venue ----
