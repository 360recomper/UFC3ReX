#include "saku_walk.h"
// Photo mode (native renderer only): a player feature plus dev extras for likeness work.
//
// PLAYER (--ufc3_photo_mode=true; the launcher's Settings > Photo mode). PHOTO-MODE.md is the player guide.
//   Available only while a round is live (match phase -1, not paused, the round clock at match +15832 moving):
//   never in walkouts, tale of the tape, intros, menus, replays or the pause menu (those run on their own
//   timers and are not frozen by the match speed). L3+R3 / F6 elsewhere shows a short notice and does nothing.
//   - freezes the match: the match's own speed (match +15620, which sub_82B868E0 copies into the time scale
//     0x8333A044 at the start of every frame) goes to 0, so fighters, ref, clock and the fight camera stop with
//     the same dt for every part (no gaps at gloves / shorts, 739cd6b). Exit puts the saved speed back.
//   - free camera: every main view goes through sub_8273BD00(scene, cam, -1); while on, the camera's local/world
//     matrix (+32/+96) and fov (+428) are ours, rebuilt by sub_82745378 + sub_82746580 before the game copies it
//     into the view table. Exit writes the game's own camera back once (same frame as before entering).
//   - hides the 2D layers (sub_82767DE0 returns 0 for the names in ufc3_photo_hide_layers); A/F12 saves the
//     presented picture at its internal size as PNG (present.cpp copies it before the overlays), to
//     ufc3_photo_dir or Pictures\Undisputed Ultimate Edition. A small ImGui help panel (never in the PNG).
//   Pad (taken whole while on): left stick move, right stick look (orbit with R3), LT/RT down/up, LB/RB zoom,
//   D-pad left/right roll, D-pad up/down speed, A photo, Y reset camera, X help, BACK HUD, B or L3+R3 exit.
//   Keyboard/mouse (game window in front): F6/Esc exit, WASD move, Q/E down/up, arrows or right mouse drag look,
//   wheel or -/= zoom, , and . roll, Shift fast, Ctrl slow, V orbit, R reset, H HUD, F1 help, F12/Space photo.
//
// DEV EXTRAS (also --ufc3_photo_dev=true; never in normal play): entering anywhere (menus, cutscenes: those keep
//   running), the command file (ufc3_photo_cmd_file), live head-asset reload, the face-bone log, neutral face,
//   'hide' / 'watch', scene triggers (ufc3_photo_auto), timed bone logs, P freeze toggle, F7 reload, F8 bones,
//   N neutral. FEDOR-STATUS.md "PHOTO MODE" has the workflow, FINDINGS-photo-mode.md the research.
//
// Live reload (dev: F7 / "reload", or automatically when ufc3_photo_reload_src changes on disk)
//   compares the pac in ufc3_photo_reload_src with what the game loaded (ufc3_photo_reload_base,
//   one or more pacs; after a reload, with the last version applied) entry by entry, names matched
//   without the "NNN_" fighter prefix:
//   - textures (all.tex DDS, DXT): the live guest textures whose level 0 equals the old DDS are
//     rewritten level by level in the guest's tiled layout; the mirrors rebuild on the next bind.
//   - everything else (ymx meshes after YZ inflate, maps, ...): the old bytes are found in guest
//     memory (one scan with anchors from pointer-free spots) and every changed non-pointer word is
//     written where guest memory still holds the old word (256-byte chunks that agree >= 90 %).
//     Vertex positions/normals/uv/weights and material constants (g_f4WrinkUV) change this way.
//     A mesh whose size or pointer layout changed (other vertex count) needs a restart: logged.
//
// Face-bone log (dev: F8 / "bones <label>" / ufc3_photo_bones_at): the next whole frame's skinned
//   draws with VS c50-c52 (view) and the bone palette c74-c136 (21 3x4 matrices, slot = palette
//   entry of the drawn mesh), to <out>/facebones_<n>_<label>.txt. Format in
//   FINDINGS-fighter-model-facts.md ("Face-bone log"); tools/fedor_disc/face_bone_log.py turns it
//   into bone-name matrices for posed_mimic.py.

#include "ufc_photo.h"
#include "ufc_settings_menu.h"
#include "ufc_lid_blend.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <fmt/format.h>
#include <imgui.h>
#include <miniz.h>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/windowed_app_context.h>

#include "core/logging.h"
#include "core/memory_helpers.h"
#include "core/windows_lean.h"
#include "gpu/native_texture_mirror.h"
#include "ufc_geometry.h"
#include "ufc_native.h"

#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
#include "pride_lighting_active.h"
#include "decision.h"
#include "walkout.h"
#include "walkout_choices.h"
#include "gp_open.h"
#include "gp_camera.h"
REXCVAR_DEFINE_BOOL(ufc3_gp_models, false, "ufc3", "Read the active fighter packs for the PRIDE GP opening");
REXCVAR_DEFINE_BOOL(ufc3_gp_directed, false, "ufc3", "Use the opening camera sweep and roll call before the GP lineup");
REXCVAR_DEFINE_BOOL(ufc3_gp_opening, false, "ufc3", "Opening lineup during the first PRIDE tournament or Event walkout at stock Saitama or PRIDE GP 2003 or PRIDE Octagon White in random lighting mode");
REXCVAR_DEFINE_INT32(ufc3_walkout_stage_fx, 0, "ufc3", "Saitama and PRIDE Octagon White entrance options for random mode (add 1 sweeping beams, 2 camera flashes, 4 low fog, 8 varied flames)");
REXCVAR_DEFINE_STRING(ufc3_walkout_overrides, "", "ufc3", "Random entrance exceptions by current fighter ID, e.g. 342=red:flames,302=auto:none");
REXCVAR_DEFINE_BOOL(ufc3_walkout_pyro, true, "ufc3", "Allow random entrance effects, including fighter overrides, in mode 3");
REXCVAR_DEFINE_INT32(ufc3_walkout_lights, 0, "ufc3", "Stock Saitama and PRIDE Octagon White entrance lights with arena lighting (0 off, 1 ice, 2 indigo, 3 random by bout)");
REXCVAR_DEFINE_BOOL(ufc3_walkout_sparks, false, "ufc3", "Paired sparks on the wide stage cut in fixed modes 1 and 2");
REXCVAR_DEFINE_BOOL(ufc3_decision_spots, false, "ufc3", "PRIDE decision lights on confirmed Saitama rings with arena lighting");
#include "gp_provider.h"
#include "wings_cards.h"
REXCVAR_DEFINE_BOOL(ufc3_pride_wings, false, "ufc3", "Paired video screens on the stock Saitama and PRIDE Octagon White entrance stage");
REXCVAR_DEFINE_BOOL(ufc3_pride_show, false, "ufc3", "PRIDE stage lights, ceremony screens, breaks and results with side screens enabled");
REXCVAR_DEFINE_BOOL(ufc3_gp_long, false, "ufc3", "Extend only the first directed PRIDE GP presentation cut with the stage show");
namespace bd::gpu::pride_lighting { extern std::atomic<bool> bypassArena; }
namespace bd::gpu::skin_material { extern std::atomic<bool> bypass, bypassLight; }
#endif
REXCVAR_DEFINE_BOOL(ufc3_photo_mode, false, "ufc3",
                    "Photo mode (native renderer): in a live round L3+R3 / F6 freezes the fight, hides the HUD and "
                    "gives a free camera; A / F12 saves a PNG (PHOTO-MODE.md)");
REXCVAR_DEFINE_STRING(ufc3_photo_dir, "", "ufc3",
                      "Photo mode: folder for saved photos (empty = Pictures\\Undisputed Ultimate Edition, or "
                      "photos\\ beside the exe if that can't be made)");
REXCVAR_DEFINE_BOOL(ufc3_photo_help, true, "ufc3",
                    "Photo mode: show the controls panel when photo mode starts (X / F1 toggles it; never in photos)");
REXCVAR_DEFINE_BOOL(ufc3_photo_dev, false, "ufc3",
                    "Photo mode dev extras (likeness work, not for play): entering outside a live round, the command "
                    "file, live head-asset reload, face-bone log, neutral face, hide/watch, scene triggers");
REXCVAR_DEFINE_STRING(ufc3_photo_cmd_file, "", "ufc3",
                      "Photo mode dev: command file, run whenever it changes (enter, exit, cam px py pz tx "
                      "ty tz [fov], move dx dy dz, turn yaw pitch, fov deg, reset, freeze 0|1, hud 0|1, "
                      "reload [pac], bones [label], log, shot)");
REXCVAR_DEFINE_STRING(ufc3_photo_reload_src, "", "ufc3",
                      "Photo mode dev: pac with the new head assets (reloaded on F7 / 'reload' and "
                      "when the file changes)");
REXCVAR_DEFINE_STRING(ufc3_photo_reload_base, "", "ufc3",
                      "Photo mode dev: the pac(s) the game loaded (comma separated), i.e. what the live "
                      "assets hold before the first reload");
REXCVAR_DEFINE_STRING(ufc3_photo_out, "", "ufc3",
                      "Photo mode dev: folder for face-bone logs (empty = photo\\ beside the exe)");
REXCVAR_DEFINE_STRING(ufc3_photo_hide_layers, "2D,Dialog,Movie,2Dbetween3D,Transition,Debug,Fade",
                      "ufc3", "Photo mode: render layers skipped while the HUD is hidden");
REXCVAR_DEFINE_STRING(ufc3_photo_bones_at, "", "ufc3",
                      "Photo mode dev: face-bone log at these seconds after the first draw (comma separated; "
                      "works without entering photo mode)");
REXCVAR_DEFINE_STRING(ufc3_pose_rec, "", "ufc3",
                      "Photo mode dev, face tools T1: pose recorder file (binary, tools/face_tools/pose_rec.py). Every "
                      "ufc3_pose_rec_every frames, each skinned draw whose index count is in ufc3_pose_rec_counts: "
                      "frame, time, match phase / clock / replay, VS hash, c50-c52, c74-c136, c227 (g_f4Swell)");
REXCVAR_DEFINE_STRING(ufc3_pose_rec_counts, "", "ufc3",
                      "Pose recorder: index counts of the meshes to record (comma separated; empty = every skinned draw)");
REXCVAR_DEFINE_INT32(ufc3_pose_rec_every, 1, "ufc3", "Pose recorder: record every Nth frame");
REXCVAR_DEFINE_BOOL(ufc3_photo_generic_patch, false, "ufc3",
                    "Photo mode dev reload: also patch non-texture entries by finding their old bytes in guest "
                    "memory (experimental: meshes are converted at load, see tools/photo_mode/mesh_reload.py)");
REXCVAR_DEFINE_STRING(ufc3_photo_neutral_map, "", "ufc3",
                      "Photo mode dev: neutral-face map (tools/photo_mode/neutral_map.py); N / 'neutral 1' holds the "
                      "face bones at bind pose");
REXCVAR_DEFINE_STRING(ufc3_photo_auto, "", "ufc3",
                      "Photo mode dev: scene-triggered commands, lines '<event> <delay ms> <command>' with event "
                      "tott (tale of the tape built), card<N> (N-th fighter card this match: walkout / intro / "
                      "ref) or card (any); e.g. 'tott 1500 trigger tott' logs [photo] TRIGGER tott");
REXCVAR_DEFINE_BOOL(ufc3_photo_trace, false, "ufc3",
                    "Photo mode: log layer names and camera calls once a second, and the round gate's inputs");

namespace bd::gpu {
std::vector<u32> SvrMirroredTextures();       // ufc_resources.cpp
void SvrMirrorInvalidate(u32 texture_va);     // ufc_resources.cpp
void SvrMirrorsInvalidateRange(u32 physical, u32 size);
u64 SvrFrameIndex();
bool SvrStreamInfo(u32 device_guest, u32 n, u32 &dword0, u32 &dword1, u32 &stride);  // ufc_geometry.cpp
}  // namespace bd::gpu

REX_EXTERN(__imp__sub_8273BD00);  // scene view hand-off (scene, cam, view index)
REX_EXTERN(__imp__sub_82767DE0);  // render layer runner
REX_EXTERN(__imp__sub_82745378);  // camera: set fov (cam, f1 fov, r5)
REX_EXTERN(__imp__sub_82746580);  // camera: rebuild world / view / frustum

namespace {

constexpr uint32_t kMatchPtr = 0x83574A08;
constexpr uint32_t kTimeScale = 0x8333A044;
constexpr uint32_t kMatchPaused = 712;     // non-zero: the round clock is held (pause, between rounds)
constexpr uint32_t kMatchSpeed = 15620;
constexpr uint32_t kMatchPhase = 15632;    // -1 (0xFFFFFFFF) from the fight load through the live round
constexpr uint32_t kMatchClock = 15832;    // the round's elapsed time (float), counts up only while the round runs
constexpr uint32_t kMatchReplay = 15912;
constexpr uint32_t kMatchSize = 15916;

uint32_t Load32(uint8_t *base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return _byteswap_ulong(v);
}
void Store32(uint8_t *base, uint32_t a, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + a, &v, 4);
}
float LoadF(uint8_t *base, uint32_t a) {
  uint32_t v = Load32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
void StoreF(uint8_t *base, uint32_t a, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  Store32(base, a, v);
}
bool GuestPtr(uint32_t p) { return p >= 0x40000000u && p < 0xF0000000u; }
// Guest bytes [p, p + n) are mapped (camera / layer pointers from registers are checked first).
// VirtualQuery is a system call: the hooks run it thousands of times a frame, so committed regions are cached per
// thread for 250 ms (a region freed meanwhile would only matter to a dangling camera / layer pointer).
bool Readable(uint8_t *base, uint32_t p, uint32_t n) {
  if (!GuestPtr(p))
    return false;
  struct Region { uint8_t *lo = nullptr, *hi = nullptr; };
  thread_local Region cache[8];
  thread_local unsigned next = 0;
  thread_local auto stamp = std::chrono::steady_clock::now();
  const auto now = std::chrono::steady_clock::now();
  if (now - stamp > std::chrono::milliseconds(250)) {
    for (Region &r : cache) r = {};
    stamp = now;
  }
  uint8_t *a = base + p, *e = base + p + n;
  for (const Region &r : cache)
    if (a >= r.lo && e <= r.hi)
      return true;
  MEMORY_BASIC_INFORMATION mbi{};
  if (!VirtualQuery(a, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
    return false;
  uint8_t *lo = static_cast<uint8_t *>(mbi.BaseAddress), *hi = lo + mbi.RegionSize;
  cache[next++ % 8] = {lo, hi};
  return e <= hi;
}

std::filesystem::path U8Path(const std::string &s) {
  return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

std::filesystem::path OutDir() {
  const std::string &o = REXCVAR_GET(ufc3_photo_out);
  std::filesystem::path p = o.empty() ? rex::filesystem::GetExecutableFolder() / "photo" : U8Path(o);
  std::error_code ec;
  std::filesystem::create_directories(p, ec);
  return p;
}

bool ReadFile(const std::filesystem::path &p, std::vector<uint8_t> &out) {
  std::ifstream f(p, std::ios::binary);
  if (!f)
    return false;
  f.seekg(0, std::ios::end);
  out.resize(size_t(f.tellg()));
  f.seekg(0);
  f.read(reinterpret_cast<char *>(out.data()), std::streamsize(out.size()));
  return bool(f);
}

// ------------------------------------------------------------------------------------- vectors
struct V3 {
  float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 Norm(V3 a) {
  const float l = std::sqrt(Dot(a, a));
  return l > 1e-6f ? a * (1.0f / l) : a;
}
// Rodrigues: v about unit axis k by angle a.
V3 Rotate(V3 v, V3 k, float a) {
  const float c = std::cos(a), s = std::sin(a);
  return v * c + Cross(k, v) * s + k * (Dot(k, v) * (1 - c));
}

// ------------------------------------------------------------------------------------ state
struct Pad {
  uint16_t buttons = 0;
  uint8_t lt = 0, rt = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

struct Photo {
  std::mutex mutex;
  bool active = false;
  bool want_toggle = false;
  std::chrono::steady_clock::time_point want_toggle_at{};  // a press with no 3D view to act on (loading) expires
  bool frozen = true;
  bool hud_hidden = true;
  bool need_capture = false;  // take the game's camera at the next view hand-off
  bool have_cam = false;
  bool restore_cam = false;   // exit: write the game's camera back once at the next hand-off
  uint32_t entered_match = 0; // the match photo mode froze (player mode leaves if it changes)
  // The main view's camera: several cameras hand off with view -1 per frame (arena screens too);
  // the one with the biggest viewport over the first 150 ms is followed until it stops showing up.
  uint32_t cam_lock = 0;
  std::map<uint32_t, int> cam_cands;
  std::chrono::steady_clock::time_point cands_start{}, lock_seen{};
  V3 world_up{0, 1, 0};        // the game world is Y up (bone log: heads at y ~160, floor 0)
  float up_sign = -1.0f;       // the camera's row 1 points DOWN on screen in the game's matrices
  V3 row[3], pos;              // our camera: rotation rows + position (game matrix layout)
  float fov = 0.785f;
  float fwd_sign = -1.0f;      // forward = fwd_sign * row[2]
  float det_sign = 1.0f;
  V3 game_row[3], game_pos;    // the game's camera when photo mode started (Y / R resets to it)
  float game_fov = 0.785f;
  uint32_t game_cam = 0;       // which camera object those came from
  bool orbit = false;          // right stick / mouse orbit a point ahead instead of turning the camera
  V3 pivot;
  float speed = 200.0f;        // cm per second (default raised from 100, user 11-14: too slow)
  float saved_match_speed = 1.0f, saved_replay_speed = 100.0f;
  uint32_t frozen_match = 0, frozen_replay = 0;
  Pad pad;
  uint16_t prev_buttons = 0;
  std::chrono::steady_clock::time_point last_tick{};
  bool ticked = false;
  // requests from the pad thread / command file, run in the game thread's tick
  bool want_reload = false, want_bones = false;
  std::string bones_label = "pad";
  // "pad <button> [seconds]" from the command file: pressed on the real pad's state (photo mode off)
  uint16_t inject = 0;
  std::chrono::steady_clock::time_point inject_until{};
};
Photo &P() {
  static Photo p;
  return p;
}

bool Enabled() { return g_ufc3_native && REXCVAR_GET(ufc3_photo_mode); }
bool Dev() { return Enabled() && REXCVAR_GET(ufc3_photo_dev); }

// --------------------------------------------------------------------------- face-bone log
std::mutex g_bone_mutex;
std::atomic<int> g_bone_state{0};  // 0 idle, 1 armed (start at next frame), 2 logging
uint64_t g_bone_frame = 0;
std::FILE *g_bone_file = nullptr;
std::string g_bone_label;
int g_bone_count = 0, g_bone_draws = 0;
std::filesystem::path g_bone_path;

// Neutral face: for the meshes in the map (tools/photo_mode/neutral_map.py: index count -> Bip Head's
// palette slot + the face bones' slots), every face bone's skinning matrix is replaced by Bip Head's
// before the draw: S_face = World_head * Bind_head^-1 * Bind_face * Bind_face^-1 = S_head, i.e. the face
// at its bind pose riding on the head. Separates "the sculpt is wrong" from "the expression is wrong".
struct NeutralEntry {
  int head = -1;
  std::vector<int> slots;
};
std::mutex g_neutral_mutex;
std::unordered_map<uint32_t, NeutralEntry> g_neutral_map;
std::atomic<bool> g_neutral{false};
// 'hide': skinned draws whose stream-0 vertex buffer lies in one of these address ranges are skipped (the other
// fighter / referee, so a frozen full-body shot has a clear line of sight). Ranges come from draw_groups.py.
std::atomic<bool> g_hide_on{false};
std::mutex g_hide_mutex;
std::vector<std::pair<uint32_t, uint32_t>> g_hide_ranges;
// 'watch': run commands once an event is seen (+ delay): a draw with pixel shader <hash> (e.g. the rocked
// vignette) or the match phase reaching <min> (KO / stoppage: 10000+, match+15632).
std::mutex g_watch_mutex;
int g_watch_kind = 0;  // 0 off, 1 ps, 2 phase
uint64_t g_watch_ps = 0;
uint32_t g_watch_phase = 0;
int g_watch_delay_ms = 0;
std::string g_watch_cmds;
std::atomic<bool> g_watch_ps_armed{false};
std::atomic<bool> g_watch_hit{false};
std::chrono::steady_clock::time_point g_watch_hit_at;

bool LoadNeutralMap(const std::string &file) {
  std::ifstream f(U8Path(file));
  if (!f)
    return false;
  std::unordered_map<uint32_t, NeutralEntry> map;
  std::string line;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#')
      continue;
    std::istringstream in(line);
    uint32_t count = 0;
    NeutralEntry e;
    in >> count >> e.head;
    int slot;
    while (in >> slot)
      e.slots.push_back(slot);
    if (count && e.head >= 0 && e.head < 21)
      map[count] = std::move(e);
  }
  std::lock_guard lock(g_neutral_mutex);
  g_neutral_map = std::move(map);
  BD_INFO("[photo] neutral-face map {}: {} meshes", file, g_neutral_map.size());
  return true;
}

void ArmBones(const std::string &label) {
  std::lock_guard lock(g_bone_mutex);
  if (g_bone_state.load() != 0)
    return;
  g_bone_label = label.empty() ? "log" : label;
  g_bone_state.store(1);
}

void FinishBonesLocked() {
  if (g_bone_file) {
    std::fclose(g_bone_file);
    g_bone_file = nullptr;
    BD_INFO("[photo] face-bone log: {} skinned draws -> {}", g_bone_draws, g_bone_path.string());
  }
  g_bone_state.store(0);
}

// --------------------------------------------------------------------------- pose recorder (face tools T1)
// Binary file: "UFCPOSE1" + u32 record size, then records (little-endian header, VS constants raw big-endian as the
// guest holds them): char[4] "DRAW", u64 frame, f64 seconds since the first record, u32 index count, u64 vs hash,
// u32 match phase (0xFFFFFFFF in a live round, 0xFFFFFFFE = no match), f32 round clock, u32 replay word,
// 8 x 16 bytes c50-c57 (c54-c57 = g_fm44ViewProj), 63 x 16 bytes c74-c136, 16 bytes c227.
std::mutex g_rec_mutex;
std::FILE *g_rec = nullptr;
bool g_rec_init = false;
std::vector<uint32_t> g_rec_counts;
std::chrono::steady_clock::time_point g_pose_rec_t0;
uint64_t g_rec_n = 0;
std::atomic<uint8_t *> g_rec_base{nullptr};  // guest base, from the command poll
// 'isolate <count,count,...>' / 'isolate none' / 'isolate off' (face tools T2 parity shots): every INDEXED draw whose
// index count is not in the list is skipped (non-indexed draws: post / 2D quads, still drawn). Two frozen shots, the
// head's meshes listed and 'none', differ exactly in the head's pixels.
std::atomic<bool> g_iso_on{false};
std::mutex g_iso_mutex;
std::vector<uint32_t> g_iso_counts;
bool g_iso_exclude = false;  // 'isolate -<counts>': skip only the listed counts (e.g. the other fighter's gloves)
#pragma pack(push, 1)
struct PoseRecord {
  char tag[4];
  uint64_t frame;
  double t;
  uint32_t count;
  uint64_t vs;
  uint32_t phase;
  float clock;
  uint32_t replay;
  uint8_t view[8 * 16];   // c50-c57 (c54-c57 = g_fm44ViewProj)
  uint8_t pal[63 * 16];
  uint8_t swell[16];
};
#pragma pack(pop)

void PoseRecordDraw(uint32_t device_guest, uint32_t count, uint64_t vs_hash, uint64_t frame) {
  std::lock_guard lock(g_rec_mutex);
  if (!g_rec_init) {
    g_rec_init = true;
    const std::string list = REXCVAR_GET(ufc3_pose_rec_counts);
    size_t pos = 0;
    while (pos < list.size()) {
      size_t end = std::min(list.find(',', pos), list.size());
      const unsigned long v = std::strtoul(list.substr(pos, end - pos).c_str(), nullptr, 10);
      if (v) g_rec_counts.push_back(uint32_t(v));
      pos = end + 1;
    }
    const std::string path = REXCVAR_GET(ufc3_pose_rec);
    g_rec = std::fopen(path.c_str(), "wb");
    if (g_rec) {
      const uint32_t size = sizeof(PoseRecord);
      std::fwrite("UFCPOSE1", 1, 8, g_rec);
      std::fwrite(&size, 4, 1, g_rec);
    }
    g_pose_rec_t0 = std::chrono::steady_clock::now();
    BD_INFO("[photo] pose recorder -> {} ({} mesh counts, every {} frames){}", path, g_rec_counts.size(),
            REXCVAR_GET(ufc3_pose_rec_every), g_rec ? "" : " FAILED to open");
  }
  if (!g_rec)
    return;
  if (!g_rec_counts.empty() && std::find(g_rec_counts.begin(), g_rec_counts.end(), count) == g_rec_counts.end())
    return;
  const int every = REXCVAR_GET(ufc3_pose_rec_every);
  if (every > 1 && frame % uint64_t(every))
    return;
  const uint8_t *dev = bd::mem::try_at<const uint8_t>(device_guest);
  if (!dev)
    return;
  PoseRecord r{};
  std::memcpy(r.tag, "DRAW", 4);
  r.frame = frame;
  r.t = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_pose_rec_t0).count();
  r.count = count;
  r.vs = vs_hash;
  r.phase = 0xFFFFFFFEu;
  if (uint8_t *base = g_rec_base.load(std::memory_order_relaxed)) {
    const uint32_t match = Readable(base, kMatchPtr, 4) ? Load32(base, kMatchPtr) : 0;
    if (match && Readable(base, match, kMatchSize)) {
      r.phase = Load32(base, match + kMatchPhase);
      const uint32_t c = Load32(base, match + kMatchClock);
      std::memcpy(&r.clock, &c, 4);
      r.replay = Load32(base, match + kMatchReplay);
    }
  }
  std::memcpy(r.view, dev + 0x780 + 50 * 16, sizeof(r.view));   // c50-c57
  std::memcpy(r.pal, dev + 0x780 + 74 * 16, sizeof(r.pal));
  std::memcpy(r.swell, dev + 0x780 + 227 * 16, sizeof(r.swell));
  std::fwrite(&r, sizeof(r), 1, g_rec);
  if (++g_rec_n % 512 == 0)
    std::fflush(g_rec);
}

// ------------------------------------------------------------------------------- pac parsing
struct Entry {
  std::string key;  // "ext:name" with the fighter prefix stripped
  std::vector<uint8_t> data;  // YZ inflated
};

std::string StripId(const std::string &n) {
  size_t i = 0;
  while (i < n.size() && n[i] >= '0' && n[i] <= '9')
    ++i;
  if (i == 3 && i == n.size())
    return "";
  if (i == 3 && n[i] == '_')
    return n.substr(4);
  return n;
}

bool Inflate(const uint8_t *d, size_t n, std::vector<uint8_t> &out) {
  if (n < 16 || std::memcmp(d, "YZLI", 4) != 0)
    return false;
  uint32_t size;
  std::memcpy(&size, d + 4, 4);  // little-endian
  out.resize(size);
  mz_ulong len = size;
  return mz_uncompress(out.data(), &len, d + 16, mz_ulong(n - 16)) == MZ_OK && len == size;
}

void ParsePac(const uint8_t *d, size_t n, const std::string &prefix, std::vector<Entry> &out) {
  if (n < 16)
    return;
  auto be = [&](size_t o) { return o + 4 <= n ? _byteswap_ulong(*reinterpret_cast<const uint32_t *>(d + o)) : 0u; };
  const uint32_t count = be(0);
  if (be(4) != 0x00010000u || count > 4096 || 16 + size_t(count) * 32 > n)
    return;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t *e = d + 16 + i * 32;
    std::string name(reinterpret_cast<const char *>(e), strnlen(reinterpret_cast<const char *>(e), 16));
    std::string ext(reinterpret_cast<const char *>(e + 16), strnlen(reinterpret_cast<const char *>(e + 16), 4));
    const uint32_t size = be(16 + i * 32 + 20), off = be(16 + i * 32 + 24);
    if (size_t(off) + size > n)
      continue;
    const uint8_t *p = d + off;
    if (ext == "tex") {  // a pac of DDS textures
      ParsePac(p, size, "tex", out);
      continue;
    }
    Entry en;
    en.key = (prefix.empty() ? ext : prefix) + ":" + StripId(name);
    if (!Inflate(p, size, en.data))
      en.data.assign(p, p + size);
    out.push_back(std::move(en));
  }
}

// id = the pac's fighter number (its first entry's name, "005" in 005.pac): a reload source only
// patches the bases with the same id (renumber the source to the slot the game loaded).
bool LoadPac(const std::filesystem::path &path, std::map<std::string, std::vector<uint8_t>> &out,
             std::string *id = nullptr) {
  std::vector<uint8_t> raw;
  if (!ReadFile(path, raw))
    return false;
  if (id && raw.size() >= 32)
    *id = std::string(reinterpret_cast<const char *>(raw.data() + 16),
                      strnlen(reinterpret_cast<const char *>(raw.data() + 16), 16));
  std::vector<Entry> ents;
  ParsePac(raw.data(), raw.size(), "", ents);
  out.clear();
  for (auto &e : ents)
    out[e.key] = std::move(e.data);
  return !out.empty();
}

struct Base {
  std::filesystem::path path;
  std::string id;
  std::map<std::string, std::vector<uint8_t>> entries;  // what the guest holds now
  std::map<std::string, std::vector<uint32_t>> tex_vas;  // guest textures found per entry
};
std::vector<Base> g_bases;
bool g_bases_loaded = false;
std::filesystem::file_time_type g_src_time{};

void LoadBases() {
  if (g_bases_loaded)
    return;
  g_bases_loaded = true;
  const std::string list = REXCVAR_GET(ufc3_photo_reload_base);
  size_t pos = 0;
  while (pos <= list.size()) {
    size_t end = std::min(list.find(',', pos), list.size());
    std::string one = list.substr(pos, end - pos);
    pos = end + 1;
    if (one.empty())
      continue;
    Base b;
    b.path = U8Path(one);
    if (LoadPac(b.path, b.entries, &b.id)) {
      BD_INFO("[photo] reload base {} (id {}): {} entries", b.path.string(), b.id, b.entries.size());
      g_bases.push_back(std::move(b));
    } else {
      BD_WARN("[photo] reload base {} not readable", b.path.string());
    }
  }
  std::error_code ec;
  const std::string &src = REXCVAR_GET(ufc3_photo_reload_src);
  if (!src.empty())
    g_src_time = std::filesystem::last_write_time(U8Path(src), ec);
}

// ------------------------------------------------------------------------------- DDS textures
struct Dds {
  uint32_t width = 0, height = 0, levels = 0, format = 0, bpb = 0;
  std::vector<std::pair<size_t, size_t>> level;  // offset, size
};
bool ParseDds(const std::vector<uint8_t> &d, Dds &out) {
  if (d.size() < 128 || std::memcmp(d.data(), "DDS ", 4) != 0)
    return false;
  auto le = [&](size_t o) { uint32_t v; std::memcpy(&v, d.data() + o, 4); return v; };
  out.height = le(12);
  out.width = le(16);
  out.levels = std::max(1u, le(28));
  const char *fcc = reinterpret_cast<const char *>(d.data() + 84);
  if (!std::memcmp(fcc, "DXT5", 4) || !std::memcmp(fcc, "DXT4", 4)) {
    out.format = 0x14;
    out.bpb = 16;
  } else if (!std::memcmp(fcc, "DXT3", 4) || !std::memcmp(fcc, "DXT2", 4)) {
    out.format = 0x13;
    out.bpb = 16;
  } else if (!std::memcmp(fcc, "DXT1", 4)) {
    out.format = 0x12;
    out.bpb = 8;
  } else {
    return false;
  }
  size_t off = 128;
  for (uint32_t l = 0; l < out.levels; ++l) {
    const uint32_t w = std::max(out.width >> l, 1u), h = std::max(out.height >> l, 1u);
    const size_t size = size_t((w + 3) / 4) * ((h + 3) / 4) * out.bpb;
    if (off + size > d.size()) {
      out.levels = l;
      break;
    }
    out.level.push_back({off, size});
    off += size;
  }
  return out.levels > 0;
}

// Live guest textures holding `old` (level 0 compared in full).
std::vector<uint32_t> FindTextures(const Dds &dd, const std::vector<uint8_t> &old) {
  std::vector<uint32_t> found;
  std::vector<uint8_t> buf(dd.level[0].second);
  for (uint32_t va : bd::gpu::SvrMirroredTextures()) {
    bd::gpu::NativeTextureLevelInfo info;
    if (!bd::gpu::NativeTextureInfo(va, info) || info.width != dd.width || info.height != dd.height ||
        info.format != dd.format)
      continue;
    if (!bd::gpu::NativeTextureAccessLevel(va, 0, buf.data(), buf.size(), false))
      continue;
    if (std::memcmp(buf.data(), old.data() + dd.level[0].first, buf.size()) == 0)
      found.push_back(va);
  }
  return found;
}

std::string PatchTexture(Base &b, const std::string &key, const std::vector<uint8_t> &old,
                         const std::vector<uint8_t> &now) {
  Dds od, nd;
  if (!ParseDds(old, od) || !ParseDds(now, nd))
    return "not a DXT DDS, skipped";
  if (od.width != nd.width || od.height != nd.height || od.format != nd.format)
    return fmt::format("size/format changed ({}x{} -> {}x{}): needs a restart", od.width, od.height,
                       nd.width, nd.height);
  std::vector<uint32_t> &vas = b.tex_vas[key];
  // Known textures still holding what we wrote last time, else search.
  std::vector<uint32_t> live;
  {
    std::vector<uint8_t> buf(od.level[0].second);
    for (uint32_t va : vas)
      if (bd::gpu::NativeTextureAccessLevel(va, 0, buf.data(), buf.size(), false) &&
          !std::memcmp(buf.data(), old.data() + od.level[0].first, buf.size()))
        live.push_back(va);
  }
  if (live.empty())
    live = FindTextures(od, old);
  vas = live;
  if (live.empty())
    return "no live guest texture holds the old pixels (not loaded, or already different)";
  int levels_written = 0;
  for (uint32_t va : live) {
    bd::gpu::NativeTextureLevelInfo info;
    bd::gpu::NativeTextureInfo(va, info);
    const uint32_t n = std::min(info.levels, nd.levels);
    for (uint32_t l = 0; l < n; ++l) {
      std::vector<uint8_t> lv(now.begin() + nd.level[l].first,
                              now.begin() + nd.level[l].first + nd.level[l].second);
      if (bd::gpu::NativeTextureAccessLevel(va, l, lv.data(), lv.size(), true))
        ++levels_written;
    }
    bd::gpu::SvrMirrorInvalidate(va);
    bd::gpu::SvrMirrorsInvalidateRange(info.base_physical, 1);
  }
  return fmt::format("{} guest texture(s) rewritten ({} levels)", live.size(), levels_written);
}

// ------------------------------------------------------------------- generic in-memory patch
struct Region {
  uint8_t *host = nullptr;
  uint32_t guest = 0;  // guest virtual address, or physical address when physical
  size_t size = 0;
  bool physical = false;
};

std::vector<Region> GuestRegions() {
  std::vector<Region> out;
  auto *memory = REX_KERNEL_MEMORY();
  if (!memory)
    return out;
  auto add = [&](uint8_t *host, uint32_t guest, size_t size, bool physical) {
    uint8_t *p = host, *end = host + size;
    while (p < end) {
      MEMORY_BASIC_INFORMATION mbi{};
      if (!VirtualQuery(p, &mbi, sizeof(mbi)))
        break;
      uint8_t *rb = static_cast<uint8_t *>(mbi.BaseAddress);
      uint8_t *re = std::min(rb + mbi.RegionSize, end);
      const DWORD prot = mbi.Protect & 0xFF;
      const bool readable = mbi.State == MEM_COMMIT && !(mbi.Protect & PAGE_GUARD) &&
                            (prot == PAGE_READWRITE || prot == PAGE_READONLY || prot == PAGE_EXECUTE_READWRITE ||
                             prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ);
      uint8_t *s = std::max(rb, p);
      if (readable && re > s) {
        if (!out.empty() && out.back().host + out.back().size == s && out.back().physical == physical)
          out.back().size += size_t(re - s);
        else
          out.push_back({s, guest + uint32_t(s - host), size_t(re - s), physical});
      }
      p = re;
    }
  };
  add(memory->TranslateVirtual<uint8_t *>(0x40000000u), 0x40000000u, 0x60000000u, false);
  add(memory->TranslatePhysical<uint8_t *>(0), 0, 0x20000000u, true);
  return out;
}

// Pointer words of a JBOY model (POF0 table): never anchors, never written.
std::vector<bool> PointerWords(const std::vector<uint8_t> &d) {
  std::vector<bool> ptr(d.size() / 4, false);
  if (d.size() < 16 || std::memcmp(d.data(), "JBOY", 4) != 0)
    return ptr;
  const uint32_t body = _byteswap_ulong(*reinterpret_cast<const uint32_t *>(d.data() + 4)) + 8;
  if (body + 8 > d.size() || std::memcmp(d.data() + body, "POF0", 4) != 0)
    return ptr;
  const uint32_t n = _byteswap_ulong(*reinterpret_cast<const uint32_t *>(d.data() + body + 4));
  size_t p = body + 8, end = std::min(d.size(), size_t(body) + 8 + n);
  uint64_t cur = 0;
  while (p < end) {
    const uint8_t b = d[p], t = b & 0xC0;
    uint32_t v;
    if (t == 0)
      break;
    if (t == 0x40) {
      v = b & 0x3F;
      p += 1;
    } else if (t == 0x80) {
      if (p + 1 >= end) break;
      v = ((b & 0x3F) << 8) | d[p + 1];
      p += 2;
    } else {
      if (p + 3 >= end) break;
      v = ((b & 0x3F) << 24) | (d[p + 1] << 16) | (d[p + 2] << 8) | d[p + 3];
      p += 4;
    }
    cur += uint64_t(v) * 4;
    const uint64_t a = cur + 8;
    if (a / 4 < ptr.size())
      ptr[a / 4] = true;
  }
  // The POF table itself and everything after the body is never patched.
  for (size_t w = body / 4; w < ptr.size(); ++w)
    ptr[w] = true;
  return ptr;
}

struct Patch {
  std::string key;
  const std::vector<uint8_t> *old = nullptr, *now = nullptr;
  std::vector<bool> ptr;
  struct Anchor {
    uint32_t off;
    uint64_t head;
  };
  std::vector<Anchor> anchors;
  std::map<std::pair<size_t, int64_t>, int> votes;  // (region, base offset in region) -> hits
  std::string result;
};

void MakeAnchors(Patch &p) {
  const auto &d = *p.old;
  const size_t words = d.size() / 4;
  if (words < 8)
    return;
  const size_t step = std::max<size_t>(64, (d.size() / 3000) & ~size_t(3));
  for (size_t o = 0; o + 16 <= d.size(); o += step) {
    const size_t w = o / 4;
    bool ok = true;
    uint32_t v[4];
    int zeros = 0;
    for (int i = 0; i < 4; ++i) {
      if (w + i >= words || p.ptr[w + i]) ok = false;
      std::memcpy(&v[i], d.data() + o + 4 * i, 4);
      zeros += v[i] == 0;
    }
    if (!ok || zeros > 1 || (v[0] == v[1] && v[1] == v[2]) || v[0] == v[2])
      continue;
    uint64_t head;
    std::memcpy(&head, d.data() + o, 8);
    p.anchors.push_back({uint32_t(o), head});
  }
}

void ScanAll(std::vector<Patch> &patches, const std::vector<Region> &regions) {
  // anchor head -> (patch, anchor) list, behind a 2^22-bit filter
  std::unordered_multimap<uint64_t, std::pair<uint32_t, uint32_t>> map;
  std::vector<uint64_t> filter(1u << 16, 0);
  auto fh = [](uint64_t h) { return uint32_t((h * 0x9E3779B97F4A7C15ull) >> 42); };
  for (uint32_t pi = 0; pi < patches.size(); ++pi)
    for (uint32_t ai = 0; ai < patches[pi].anchors.size(); ++ai) {
      const uint64_t h = patches[pi].anchors[ai].head;
      map.emplace(h, std::make_pair(pi, ai));
      const uint32_t f = fh(h);
      filter[f >> 6] |= 1ull << (f & 63);
    }
  if (map.empty())
    return;
  for (size_t ri = 0; ri < regions.size(); ++ri) {
    const Region &r = regions[ri];
    const uint8_t *p = r.host;
    for (size_t o = 0; o + 16 <= r.size; o += 4) {
      uint64_t h;
      std::memcpy(&h, p + o, 8);
      const uint32_t f = fh(h);
      if (!(filter[f >> 6] & (1ull << (f & 63))))
        continue;
      auto [it, end] = map.equal_range(h);
      for (; it != end; ++it) {
        Patch &pt = patches[it->second.first];
        const uint32_t ao = pt.anchors[it->second.second].off;
        if (std::memcmp(p + o, pt.old->data() + ao, 16) != 0)
          continue;
        pt.votes[{ri, int64_t(o) - int64_t(ao)}]++;
      }
    }
  }
}

void ApplyPatch(Patch &p, const std::vector<Region> &regions) {
  const auto &od = *p.old, &nd = *p.now;
  const size_t words = od.size() / 4;
  size_t copies = 0, written = 0, chunks_skipped = 0;
  const int need = p.anchors.size() <= 2 ? 1 : 2;
  for (const auto &[where, votes] : p.votes) {
    if (votes < need)
      continue;
    const Region &r = regions[where.first];
    const int64_t base_off = where.second;
    size_t wrote_here = 0;
    for (size_t c = 0; c < words; c += 64) {
      const size_t ce = std::min(words, c + 64);
      bool changed = false;
      for (size_t w = c; w < ce && !changed; ++w)
        changed = !p.ptr[w] && std::memcmp(od.data() + 4 * w, nd.data() + 4 * w, 4) != 0;
      if (!changed)
        continue;
      const int64_t g0 = base_off + int64_t(c) * 4, g1 = base_off + int64_t(ce) * 4;
      if (g0 < 0 || g1 > int64_t(r.size)) {
        ++chunks_skipped;
        continue;
      }
      uint8_t *g = r.host + g0;
      size_t total = 0, same = 0, same_nonzero = 0;
      for (size_t w = c; w < ce; ++w) {
        if (p.ptr[w]) continue;
        ++total;
        if (!std::memcmp(g + 4 * (w - c), od.data() + 4 * w, 4)) {
          ++same;
          uint32_t v;
          std::memcpy(&v, od.data() + 4 * w, 4);
          same_nonzero += v != 0;
        }
      }
      if (!total || same * 10 < total * 9 || same_nonzero < 4) {
        ++chunks_skipped;
        continue;
      }
      for (size_t w = c; w < ce; ++w) {
        if (p.ptr[w]) continue;
        if (!std::memcmp(g + 4 * (w - c), od.data() + 4 * w, 4) &&
            std::memcmp(od.data() + 4 * w, nd.data() + 4 * w, 4)) {
          std::memcpy(g + 4 * (w - c), nd.data() + 4 * w, 4);
          ++wrote_here;
        }
      }
    }
    if (wrote_here) {
      ++copies;
      written += wrote_here;
      if (r.physical) {
        const uint32_t first = uint32_t(std::max<int64_t>(0, int64_t(r.guest) + base_off));
        bd::gpu::SvrInvalidateGeometry(first, uint32_t(od.size()));
        bd::gpu::SvrMirrorsInvalidateRange(first, uint32_t(od.size()));
      }
      BD_INFO("[photo]   {} copy at {} 0x{:08X}: {} words", p.key, r.physical ? "physical" : "virtual",
              uint32_t(int64_t(r.guest) + base_off), wrote_here);
    }
  }
  p.result = fmt::format("{} copies patched, {} words written, {} chunks skipped (no match)", copies,
                         written, chunks_skipped);
}

void Reload(const std::string &src_override) {
  LoadBases();
  const std::string src = src_override.empty() ? REXCVAR_GET(ufc3_photo_reload_src) : src_override;
  if (src.empty() || g_bases.empty()) {
    BD_WARN("[photo] reload: set ufc3_photo_reload_src and ufc3_photo_reload_base");
    return;
  }
  const auto t0 = std::chrono::steady_clock::now();
  std::map<std::string, std::vector<uint8_t>> now;
  std::string src_id;
  if (!LoadPac(U8Path(src), now, &src_id)) {
    BD_WARN("[photo] reload: {} not readable", src);
    return;
  }
  BD_INFO("[photo] reload from {} (id {}, {} entries)", src, src_id, now.size());
  std::vector<Region> regions;
  int matched = 0;
  for (Base &b : g_bases) {
    if (b.id != src_id)
      continue;
    ++matched;
    std::vector<Patch> patches;
    int textures = 0;
    for (auto &[key, data] : now) {
      auto it = b.entries.find(key);
      if (it == b.entries.end() || it->second == data)
        continue;
      if (key.rfind("tex:", 0) == 0) {
        const std::string r = PatchTexture(b, key, it->second, data);
        BD_INFO("[photo]  {} {}: {}", b.path.filename().string(), key, r);
        ++textures;
        if (r.find("rewritten") != std::string::npos)
          it->second = data;
        continue;
      }
      if (!REXCVAR_GET(ufc3_photo_generic_patch)) {
        BD_INFO("[photo]  {} {}: changed; not a texture (meshes: tools/photo_mode/mesh_reload.py)",
                b.path.filename().string(), key);
        it->second = data;
        continue;
      }
      if (it->second.size() != data.size()) {
        BD_WARN("[photo]  {} {}: size {} -> {} (other vertex count / layout): needs a restart",
                b.path.filename().string(), key, it->second.size(), data.size());
        continue;
      }
      Patch p;
      p.key = key;
      p.old = &it->second;
      p.now = &data;
      p.ptr = PointerWords(it->second);
      if (PointerWords(data) != p.ptr) {
        BD_WARN("[photo]  {} {}: pointer layout changed: needs a restart", b.path.filename().string(), key);
        continue;
      }
      MakeAnchors(p);
      patches.push_back(std::move(p));
    }
    if (!patches.empty()) {
      if (regions.empty())
        regions = GuestRegions();
      ScanAll(patches, regions);
      for (Patch &p : patches) {
        ApplyPatch(p, regions);
        BD_INFO("[photo]  {} {}: {} ({} anchors)", b.path.filename().string(), p.key, p.result,
                p.anchors.size());
      }
      for (Patch &p : patches)
        b.entries[p.key] = *p.now;
    }
    if (!textures && patches.empty())
      BD_INFO("[photo]  {}: nothing changed", b.path.filename().string());
  }
  if (!matched)
    BD_WARN("[photo] reload: no base pac has id {} (renumber the source to the loaded slot)", src_id);
  BD_INFO("[photo] reload done in {} ms",
          std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
}


// ------------------------------------------------------------------------------- overlay
// A small ImGui panel (controls, photo folder) and one-line notices ("Saved ..."). Drawn by the ImGui overlay at
// present time on top of the window picture; the PNG is copied before that, so it is never in a photo.
std::atomic<bool> g_help_on{false};       // photo mode on and the panel wanted
std::atomic<int> g_overlay_state{0};      // 0 none, 1 being created, 2 alive
std::atomic<int> g_wheel{0};              // mouse wheel, 1/120 notches, read by Tick
struct UiState {
  std::mutex mutex;
  std::string toast;
  std::chrono::steady_clock::time_point toast_until{};
  float fov_deg = 45, speed = 200;
  bool orbit = false, hud = false, live = false;
  std::string dir;
};
UiState &Ui() {
  static UiState u;
  return u;
}
void Toast(const std::string &text, double seconds = 3.0) {
  UiState &u = Ui();
  std::lock_guard lock(u.mutex);
  u.toast = text;
  u.toast_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(seconds * 1000));
}
// A stale or skipped ceremony must never leave a black overlay on gameplay.
std::atomic<uint64_t> gpCurtain{};
unsigned CurtainSample() {
  const auto value=gpCurtain.load();
  return value && bd::gpu::walkout::gpMilliseconds()-(value>>9)<220 ? unsigned(value&511) : 0;
}
std::atomic<uint64_t> gpTitle{};
uint64_t ActiveTitle(){
  const auto ticket=gpTitle.load();
  if(ticket && bd::gpu::walkout::gpMilliseconds()-(ticket>>8)<8500)return ticket;
  return 0;
}
bool OverlayWanted() {
  if(ActiveTitle())return true;
  if (CurtainSample()) return true;
  if (g_help_on.load())
    return true;
  UiState &u = Ui();
  std::lock_guard lock(u.mutex);
  return !u.toast.empty() && std::chrono::steady_clock::now() < u.toast_until;
}

class PhotoOverlay final : public rex::ui::ImGuiDialog {
 public:
  explicit PhotoOverlay(rex::ui::ImGuiDrawer *drawer) : ImGuiDialog(drawer) {}

 protected:
  void OnDraw(ImGuiIO &io) override {
    if (!OverlayWanted()) {
      g_overlay_state.store(0);
      Close();
      return;
    }
    if(auto ticket=ActiveTitle()){
      unsigned count=unsigned(ticket&255u);
      static uint64_t lastTitle{};
      if(ticket!=lastTitle){lastTitle=ticket;BD_INFO("[GP27] title drawn field={}",count);}
      const float w=io.DisplaySize.x,h=io.DisplaySize.y;
      if(w<32 || h<32)return;
      const float t=float(bd::gpu::walkout::gpMilliseconds()-(ticket>>8))*.001f;
      gp_open::drawTitle(count,t,w,h);
      return;
    }
    if (unsigned curtain=CurtainSample(); curtain>1) {
      ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(0,0),io.DisplaySize,IM_COL32(0,0,0,curtain-1));
      static bool covered=false;
      if (curtain==256 && !covered) BD_INFO("[GP21] full frame covered");
      covered=curtain==256;
    }
    if (io.MouseWheel != 0.0f)
      g_wheel.fetch_add(int(io.MouseWheel * 120.0f));
    std::string toast, dir;
    float fov, speed;
    bool orbit, hud, live;
    {
      UiState &u = Ui();
      std::lock_guard lock(u.mutex);
      if (std::chrono::steady_clock::now() < u.toast_until)
        toast = u.toast;
      fov = u.fov_deg, speed = u.speed, orbit = u.orbit, hud = u.hud, live = u.live, dir = u.dir;
    }
    const float scale = std::max(1.0f, io.DisplaySize.y / 1080.0f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    // Launcher look (launcher/Tabs/Theme.cs); pushed only around these two panels.
    const ImVec4 kBg(0x0B / 255.f, 0x0B / 255.f, 0x0D / 255.f, 0.88f);
    const ImVec4 kBorder(0x3A / 255.f, 0x3A / 255.f, 0x42 / 255.f, 1);
    const ImVec4 kAccent(1.0f, 0x2A / 255.f, 0x2A / 255.f, 1);
    const ImVec4 kTitle(1.0f, 0x5C / 255.f, 0x5C / 255.f, 1);
    const ImVec4 kInk(0xF4 / 255.f, 0xF4 / 255.f, 0xF6 / 255.f, 1);
    const ImVec4 kDim(0xB4 / 255.f, 0xB4 / 255.f, 0xBE / 255.f, 1);
    const ImVec4 kGold(0xC9 / 255.f, 0xA2 / 255.f, 0x4B / 255.f, 1);
    auto push_style = [&]() {
      ImGui::PushStyleColor(ImGuiCol_WindowBg, kBg);
      ImGui::PushStyleColor(ImGuiCol_Border, kBorder);
      ImGui::PushStyleColor(ImGuiCol_Text, kInk);
      ImGui::PushStyleColor(ImGuiCol_TextDisabled, kDim);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f * scale);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, std::max(1.0f, scale));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * scale, 10 * scale));
    };
    auto pop_style = [&]() {
      ImGui::PopStyleVar(3);
      ImGui::PopStyleColor(4);
    };
    // Thin rule across the panel's content width.
    auto rule = [&](const ImVec4 &col, float thick) {
      ImVec2 p = ImGui::GetCursorScreenPos();
      // Width comes from the window, but Dummy reserves height only, so the rule never feeds the auto-size.
      float w = ImGui::GetWindowSize().x - 2 * ImGui::GetStyle().WindowPadding.x;
      ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w, p.y + std::max(1.0f, thick * scale)),
                                                ImGui::ColorConvertFloat4ToU32(col));
      ImGui::Dummy(ImVec2(0, std::max(1.0f, thick * scale) + 4 * scale));
    };
    // Accent bar down the left edge of the panel.
    auto accent_bar = [&]() {
      ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
      ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + 4 * scale, p.y + sz.y),
                                                ImGui::ColorConvertFloat4ToU32(kAccent), 4.0f * scale,
                                                ImDrawFlags_RoundCornersLeft);
    };
    // Launcher look: Segoe UI Semibold from the settings menu's baked ladder (null = keep ImGui's default).
    ImFont *semi = ufc3_settings_menu::SemiboldFont(15.0f * scale);
    if (g_help_on.load()) {
      ImGui::SetNextWindowPos(ImVec2(16 * scale, io.DisplaySize.y - 16 * scale), ImGuiCond_Always, ImVec2(0, 1));
      push_style();
      if (semi) ImGui::PushFont(semi, semi->LegacySize);
      if (ImGui::Begin("##ufc3_photo_help", nullptr, flags)) {
        if (!semi) ImGui::SetWindowFontScale(scale);
        accent_bar();
        ImGui::TextColored(kTitle, "PHOTO MODE");
        ImGui::SameLine();
        ImGui::TextDisabled("  %s camera   speed %.0f   FOV %.0f   HUD %s", orbit ? "orbit" : "free", speed, fov,
                            hud ? "on" : "off");
        ImGui::SameLine();
        ImGui::TextColored(live ? kTitle : kGold, "  %s", live ? "LIVE" : "FROZEN");
        rule(kAccent, 1.0f);
        ImGui::TextUnformatted("Pad   L stick move   R stick look (R3: orbit)   LT / RT down / up");
        ImGui::TextUnformatted("      LB / RB zoom   D-pad left / right roll   D-pad up / down speed");
        ImGui::TextUnformatted("      A photo   Y reset   BACK HUD   START live / frozen   X hide this   B exit");
        ImGui::TextUnformatted("      LIVE: the fight plays on while the camera moves (your fighter stands idle)");
        ImGui::TextUnformatted("Keys  WASD move   Q / E down / up   arrows or right mouse drag look");
        ImGui::TextUnformatted("      wheel or - / = zoom   , / . roll   Shift fast   Ctrl slow   V orbit");
        ImGui::TextUnformatted("      F12 photo   R reset   H HUD   P live / frozen   F1 hide this   F6 or Esc exit");
        rule(kGold, 1.0f);
        ImGui::TextDisabled("Photos: %s", dir.c_str());
      }
      ImGui::End();
      if (semi) ImGui::PopFont();
      pop_style();
    }
    if (!toast.empty()) {
      ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 24 * scale), ImGuiCond_Always, ImVec2(0.5f, 0));
      push_style();
      if (semi) ImGui::PushFont(semi, semi->LegacySize);
      if (ImGui::Begin("##ufc3_photo_toast", nullptr, flags)) {
        if (!semi) ImGui::SetWindowFontScale(scale);
        accent_bar();
        ImGui::TextUnformatted(toast.c_str());
      }
      ImGui::End();
      if (semi) ImGui::PopFont();
      pop_style();
    }
  }
};

// Game thread: create the panel on the UI thread when something should show (it closes itself).
void EnsureOverlay() {
  if (g_overlay_state.load() != 0 || !OverlayWanted())
    return;
  rex::Runtime *rt = rex::Runtime::instance();
  if (!rt || !rt->imgui_drawer() || !rt->app_context())
    return;
  int expected = 0;
  if (!g_overlay_state.compare_exchange_strong(expected, 1))
    return;
  if (!rt->app_context()->CallInUIThread([rt] {
        if (rex::ui::ImGuiDrawer *d = rt->imgui_drawer()) {
          new PhotoOverlay(d);  // owned by the drawer's dialog list; deletes itself on Close()
          g_overlay_state.store(2);
        } else {
          g_overlay_state.store(0);
        }
      }))
    g_overlay_state.store(0);
}

// ------------------------------------------------------------------------------- photos (PNG)
std::filesystem::path PhotoDir() {
  std::error_code ec;
  const std::string &d = REXCVAR_GET(ufc3_photo_dir);
  std::filesystem::path p;
  if (!d.empty()) {
    p = U8Path(d);
  } else {
    PWSTR w = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &w)) && w)
      p = std::filesystem::path(w) / L"Undisputed Ultimate Edition";
    if (w)
      CoTaskMemFree(w);
  }
  if (!p.empty() && (std::filesystem::create_directories(p, ec), std::filesystem::is_directory(p, ec)))
    return p;
  p = rex::filesystem::GetExecutableFolder() / "photos";
  std::filesystem::create_directories(p, ec);
  return p;
}

// The present pass's colour change (gamma_correction_ps.hlsl with Param0 = 1 and Param1 = display correction 1,
// present.cpp kPresentDisplayCorrection): Rec709_encode(sRGB_decode(x)). Applied here so a photo looks like the
// screen.
float DisplayCurve(float x) {
  x = std::clamp(x, 0.0f, 1.0f);
  const float lin = x < 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
  return lin < 0.018f ? lin * 4.5f : 1.099f * std::pow(lin, 0.45f) - 0.099f;
}
uint8_t To8(float x) { return uint8_t(std::clamp(x, 0.0f, 1.0f) * 255.0f + 0.5f); }
float HalfToFloat(uint16_t h) {
  const uint32_t sign = uint32_t(h & 0x8000) << 16, exp = (h >> 10) & 0x1F, man = h & 0x3FF;
  uint32_t bits;
  if (exp == 0) {
    if (!man) {
      bits = sign;
    } else {  // subnormal
      int e = -1;
      uint32_t m = man;
      do { ++e; m <<= 1; } while (!(m & 0x400));
      bits = sign | uint32_t(127 - 15 - e) << 23 | (m & 0x3FF) << 13;
    }
  } else if (exp == 31) {
    bits = sign | 0x7F800000u | man << 13;
  } else {
    bits = sign | (exp + 112) << 23 | man << 13;
  }
  float f;
  std::memcpy(&f, &bits, 4);
  return std::isfinite(f) ? f : 0.0f;
}

std::atomic<bool> g_shot_busy{false};

void SavePng(const std::filesystem::path &path, uint32_t w, uint32_t h, int format, std::vector<uint8_t> &bytes) {
  if (format < 0 || !w || !h) {
    BD_WARN("[photo] photo not saved: the picture could not be read back");
    Toast("Photo could not be saved");
    return;
  }
  static const auto lut = [] {
    std::array<uint8_t, 256> t{};
    for (int i = 0; i < 256; ++i)
      t[i] = To8(DisplayCurve(i / 255.0f));
    return t;
  }();
  std::vector<uint8_t> rgb(size_t(w) * h * 3);
  const size_t n = size_t(w) * h;
  for (size_t i = 0; i < n; ++i) {
    uint8_t *o = rgb.data() + i * 3;
    switch (format) {
    case 0: {  // BGRA8
      const uint8_t *s = bytes.data() + i * 4;
      o[0] = lut[s[2]], o[1] = lut[s[1]], o[2] = lut[s[0]];
      break;
    }
    case 1: {  // RGBA8
      const uint8_t *s = bytes.data() + i * 4;
      o[0] = lut[s[0]], o[1] = lut[s[1]], o[2] = lut[s[2]];
      break;
    }
    case 2: {  // RGBA16F
      uint16_t c[3];
      std::memcpy(c, bytes.data() + i * 8, 6);
      for (int k = 0; k < 3; ++k) o[k] = To8(DisplayCurve(HalfToFloat(c[k])));
      break;
    }
    default: {  // RGBA16 unorm
      uint16_t c[3];
      std::memcpy(c, bytes.data() + i * 8, 6);
      for (int k = 0; k < 3; ++k) o[k] = To8(DisplayCurve(c[k] / 65535.0f));
      break;
    }
    }
  }
  bytes.clear();
  bytes.shrink_to_fit();
  size_t len = 0;
  void *png = tdefl_write_image_to_png_file_in_memory_ex(rgb.data(), int(w), int(h), 3, int(w * 3), &len, 6,
                                                          MZ_FALSE, nullptr, 0, nullptr, 0);
  bool ok = false;
  if (png && len) {
    std::ofstream f(path, std::ios::binary);
    f.write(static_cast<const char *>(png), std::streamsize(len));
    ok = bool(f);
  }
  if (png)
    mz_free(png);
  if (ok) {
    BD_INFO("[photo] saved {} ({}x{}, {} KB)", path.string(), w, h, len / 1024);
    Toast("Saved " + path.filename().string());
  } else {
    BD_WARN("[photo] photo not saved: could not write {}", path.string());
    Toast("Photo could not be saved: " + path.parent_path().string());
  }
}

// A / F12: the next presented frame (HUD as set; the help panel is drawn later and never in it).
void TakePhoto() {
  if (g_shot_busy.exchange(true)) {
    Toast("Still saving the last photo...", 1.5);
    return;
  }
  const std::filesystem::path dir = PhotoDir();
  char stamp[32];
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
  localtime_s(&tm, &t);
  std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &tm);
  std::filesystem::path path = dir / (std::string("photo_") + stamp + ".png");
  std::error_code ec;
  for (int i = 2; std::filesystem::exists(path, ec) && i < 1000; ++i)
    path = dir / fmt::format("photo_{}_{}.png", stamp, i);
  const bool queued = bd::gpu::UfcRequestScreenshot(
      [path](uint32_t w, uint32_t h, int format, std::vector<uint8_t> &&bytes) {
        std::thread([path, w, h, format, b = std::move(bytes)]() mutable {
          SavePng(path, w, h, format, b);
          g_shot_busy.store(false);
        }).detach();
      });
  if (!queued) {
    g_shot_busy.store(false);
    Toast("Photo could not be taken", 1.5);
  } else {
    BD_INFO("[photo] photo requested -> {}", path.string());
  }
}

// ------------------------------------------------------------------------------- round gate
// Player photo mode starts only while a round is live: the match exists, its phase is -1, the clock is not held
// (+712) and the round's elapsed time (+15832) moved within the last 0.4 s. Walkouts, tale of the tape, intros,
// the pause menu, between rounds, KO replays and result screens all fail it.
struct RoundGate {
  uint32_t match = 0;
  float clock = 0;
  bool seen = false;
  std::chrono::steady_clock::time_point moved{};
};
RoundGate g_round;

void TrackRound(uint8_t *base, std::chrono::steady_clock::time_point now) {
  const uint32_t match = Load32(base, kMatchPtr);
  if (!match || !Readable(base, match, kMatchSize)) {
    g_round = {};
    return;
  }
  const float clock = LoadF(base, match + kMatchClock);
  if (match != g_round.match) {
    g_round = {};
    g_round.match = match;
  } else if (g_round.seen && std::isfinite(clock) && clock > g_round.clock) {
    g_round.moved = now;
  }
  g_round.clock = clock;
  g_round.seen = true;
}

bool RoundLive(uint8_t *base, std::chrono::steady_clock::time_point now, const char **why) {
  const uint32_t match = Load32(base, kMatchPtr);
  if (!match || match != g_round.match || !Readable(base, match, kMatchSize)) {
    *why = "no fight";
    return false;
  }
  const uint32_t phase = Load32(base, match + kMatchPhase), held = Load32(base, match + kMatchPaused);
  if (phase != 0xFFFFFFFFu) {
    *why = "the round is over";
    return false;
  }
  if (held != 0) {
    *why = "the round clock is held";
    return false;
  }
  if (now - g_round.moved > std::chrono::milliseconds(400)) {
    *why = "the round clock is not running (walkout, intro, pause)";
    return false;
  }
  return true;
}

// ------------------------------------------------------------------------------- camera
void LogCamera(const char *why) {
  Photo &p = P();
  const V3 f = p.row[2] * p.fwd_sign;
  BD_INFO("[photo] cam {}: pos {:.1f} {:.1f} {:.1f} fwd {:.3f} {:.3f} {:.3f} up {:.3f} {:.3f} {:.3f} "
          "right {:.3f} {:.3f} {:.3f} fov {:.1f} deg (fwd sign {}, det {})",
          why, p.pos.x, p.pos.y, p.pos.z, f.x, f.y, f.z, p.row[1].x, p.row[1].y, p.row[1].z, p.row[0].x,
          p.row[0].y, p.row[0].z, p.fov * 57.29578f, p.fwd_sign, p.det_sign);
}

float Det(const V3 r[3]) { return Dot(r[0], Cross(r[1], r[2])); }

void LookAt(V3 pos, V3 target) {
  Photo &p = P();
  const V3 f = Norm(target - pos);
  V3 right = Norm(Cross(p.world_up, f));
  V3 up = Norm(Cross(f, right));
  if (Dot(up, p.world_up) < 0)
    up = up * -1.0f;
  p.row[2] = f * p.fwd_sign;
  p.row[1] = up * p.up_sign;
  p.row[0] = right;
  if ((Det(p.row) < 0) != (p.det_sign < 0))
    p.row[0] = p.row[0] * -1.0f;
  p.pos = pos;
}

void Orthonormalize() {
  Photo &p = P();
  p.row[2] = Norm(p.row[2]);
  p.row[0] = Norm(p.row[0] - p.row[2] * Dot(p.row[0], p.row[2]));
  V3 r1 = Cross(p.row[2], p.row[0]);
  if (Dot(r1, p.row[1]) < 0)
    r1 = r1 * -1.0f;
  p.row[1] = Norm(r1);
}

void Yaw(float a) {
  Photo &p = P();
  for (V3 &r : p.row)
    r = Rotate(r, p.world_up, a);
}
void Pitch(float a) {
  Photo &p = P();
  const V3 axis = Norm(p.row[0]);
  p.row[1] = Rotate(p.row[1], axis, a);
  p.row[2] = Rotate(p.row[2], axis, a);
}
void Roll(float a) {
  Photo &p = P();
  const V3 axis = Norm(p.row[2]);
  p.row[0] = Rotate(p.row[0], axis, a);
  p.row[1] = Rotate(p.row[1], axis, a);
}
// Pitch that stops short of straight up / down (the yaw axis is the world up: past it the view would flip).
float ClampPitch(float a) {
  Photo &p = P();
  const V3 f = Norm(Rotate(p.row[2] * p.fwd_sign, Norm(p.row[0]), a));
  return std::fabs(Dot(f, p.world_up)) > 0.97f ? 0.0f : a;
}

void Freeze(uint8_t *base, bool on) {
  Photo &p = P();
  const uint32_t match = Load32(base, kMatchPtr);
  if (on) {
    if (Readable(base, match, kMatchSize)) {
      if (p.frozen_match != match) {
        p.saved_match_speed = LoadF(base, match + kMatchSpeed);
        p.frozen_match = match;
      }
      StoreF(base, match + kMatchSpeed, 0.0f);
      const uint32_t replay = Load32(base, match + kMatchReplay);
      if (Readable(base, replay, 24)) {
        if (p.frozen_replay != replay) {
          p.saved_replay_speed = LoadF(base, replay + 20);
          p.frozen_replay = replay;
        }
        StoreF(base, replay + 20, 0.0f);
      }
    } else if (Dev()) {
      StoreF(base, kTimeScale, 0.0f);  // dev: no match, menus / cutscenes only
    }
    // In a match the time scale is NOT written mid-frame: the match copies its speed (now 0) into it at the
    // start of the next frame, so every system of a frame sees the same dt. Writing 0 after the camera
    // hand-off (as before) froze the skeleton one frame ahead of the parts updated later in that frame
    // (gloves, shorts, attached gear): visible gaps at the joins, stock fighters included.
  } else {
    if (p.frozen_match && p.frozen_match == match && Readable(base, match, kMatchSize)) {
      StoreF(base, match + kMatchSpeed, p.saved_match_speed);
      const uint32_t replay = Load32(base, match + kMatchReplay);
      if (p.frozen_replay && replay == p.frozen_replay && Readable(base, replay, 24))
        StoreF(base, replay + 20, p.saved_replay_speed);
    }
    if (p.frozen_match)
      StoreF(base, kTimeScale, p.saved_match_speed > 0 ? p.saved_match_speed : 1.0f);
    p.frozen_match = p.frozen_replay = 0;
  }
}

std::chrono::steady_clock::time_point g_restore_until{};
std::atomic<bool> g_swallow_pad{false};  // after leaving: the pad stays idle for the game until every button is up

void SetActive(uint8_t *base, bool on) {
  Photo &p = P();
  if (on == p.active)
    return;
  p.active = on;
  if (on) {
    p.need_capture = true;
    p.have_cam = false;
    p.restore_cam = false;
    p.cam_lock = 0;
    p.cam_cands.clear();
    p.frozen = true;
    p.hud_hidden = true;
    p.orbit = false;
    p.entered_match = Load32(base, kMatchPtr);
    g_help_on.store(REXCVAR_GET(ufc3_photo_help));
    if (Dev())
      LoadBases();
    BD_INFO("[photo] ON (match 0x{:08X})", p.entered_match);
  } else {
    Freeze(base, false);
    // the game's own camera goes back at its next hand-off (same values as when photo mode started)
    p.restore_cam = p.have_cam && p.game_cam;
    g_restore_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    g_help_on.store(false);
    g_swallow_pad.store(true);
    BD_INFO("[photo] OFF");
  }
}

// --------------------------------------------------------------------------- commands (dev)
// Scene-triggered commands (ufc3_photo_auto): scheduled on a scene event, run from the next poll.
struct AutoRule {
  std::string event;
  int delay_ms = 0;
  std::string command;
};
std::mutex g_auto_mutex;
std::vector<AutoRule> g_auto_rules;
std::vector<std::pair<std::chrono::steady_clock::time_point, std::string>> g_auto_due;
int g_card_count = 0;

void LoadAutoRules() {
  static bool loaded = false;
  if (loaded)
    return;
  loaded = true;
  const std::string &file = REXCVAR_GET(ufc3_photo_auto);
  if (file.empty())
    return;
  std::ifstream f(U8Path(file));
  std::string line;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#')
      continue;
    std::istringstream in(line);
    AutoRule r;
    in >> r.event >> r.delay_ms;
    std::getline(in, r.command);
    while (!r.command.empty() && (r.command[0] == ' ' || r.command[0] == '\t'))
      r.command.erase(0, 1);
    if (!r.event.empty() && !r.command.empty())
      g_auto_rules.push_back(r);
  }
  BD_INFO("[photo] auto rules {}: {}", file, g_auto_rules.size());
}

void SceneEvent(const std::string &event) {
  std::lock_guard lock(g_auto_mutex);
  LoadAutoRules();
  std::string ev = event;
  if (event == "card")
    ev = "card" + std::to_string(++g_card_count);
  if (event == "tott")
    g_card_count = 0;
  BD_INFO("[photo] SCENE {}", ev);
  const auto now = std::chrono::steady_clock::now();
  for (const AutoRule &r : g_auto_rules)
    if (r.event == ev || (r.event == "card" && event == "card"))
      g_auto_due.push_back({now + std::chrono::milliseconds(r.delay_ms), r.command});
}

std::filesystem::file_time_type g_cmd_time{};
bool g_cmd_seen = false;

void RunCommand(uint8_t *base, const std::string &line) {
  Photo &p = P();
  char cmd[32] = {};
  char arg[512] = {};
  float a[7] = {};
  const int n = std::sscanf(line.c_str(), "%31s %f %f %f %f %f %f %f", cmd, &a[0], &a[1], &a[2], &a[3],
                            &a[4], &a[5], &a[6]);
  std::sscanf(line.c_str(), "%*31s %511[^\r\n]", arg);
  const std::string c = cmd;
  if (c.empty() || c[0] == '#')
    return;
  BD_INFO("[photo] command: {}", line);
  if (c == "enter") SetActive(base, true);
  else if (c == "exit") SetActive(base, false);
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  // A frozen A/B can only bypass a material already enabled at startup.
  else if (c == "saitama" && Dev() && p.active && p.frozen && n == 3) {
    bd::gpu::pride_lighting::compareOld.store(a[0] == 0);
    bd::gpu::pride_lighting::compareRopeOff.store(a[1] == 0);
  }
  else if (c == "arena6" && Dev() && p.active && p.frozen && n == 2) {
    bd::gpu::pride_lighting::bypassArena.store(a[0] == 0, std::memory_order_relaxed);
    BD_INFO("[arena6] photo bypass={}", a[0] == 0);
  }
  else if (c == "light5" && Dev() && p.active && p.frozen && n == 2) {
    bd::gpu::skin_material::bypassLight.store(a[0] == 0, std::memory_order_relaxed);
    BD_INFO("[light5] photo bypass={}", a[0] == 0);
  }
  else if (c == "skin4" && Dev() && p.active && p.frozen && n == 2) {
    bd::gpu::skin_material::bypass.store(a[0] == 0, std::memory_order_relaxed);
    BD_INFO("[skin4] photo bypass={}", a[0] == 0);
  }
#endif
  else if (c == "freeze") p.frozen = n < 2 || a[0] != 0;
  else if (c == "hud") p.hud_hidden = !(n < 2 || a[0] != 0);
  else if (c == "reset") { p.need_capture = true; p.have_cam = false; }
  else if (c == "reload") Reload(arg);
  else if (c == "bones") ArmBones(arg);
  else if (c == "log") LogCamera("now");
  else if (c == "shot") TakePhoto();
  else if (c == "poke" || c == "peek" || c == "pokef") {
    // dev: poke <addr hex> <u32 hex> / pokef <addr hex> <float> / peek <addr hex> [words]
    unsigned addr = 0, val = 0, words = 1;
    float fv = 0;
    if (c == "pokef")
      std::sscanf(line.c_str(), "%*s %x %f", &addr, &fv);
    else
      std::sscanf(line.c_str(), "%*s %x %x", &addr, &val);
    if (c == "peek" && val) words = std::min(val, 64u);
    if (!Readable(base, addr, 4 * words)) {
      BD_WARN("[photo] {} 0x{:08X}: not mapped", c, addr);
    } else if (c == "poke") {
      Store32(base, addr, val);
    } else if (c == "pokef") {
      StoreF(base, addr, fv);
    } else {
      std::string out;
      for (unsigned i = 0; i < words; ++i)
        out += fmt::format(" {:08X}", Load32(base, addr + 4 * i));
      BD_INFO("[photo] peek 0x{:08X}:{}", addr, out);
    }
  }
  else if (c == "dump") {
    // dev: dump <physical addr hex> <bytes hex> <file>: guest physical memory to a file
    unsigned addr = 0, size = 0;
    char file[400] = {};
    std::sscanf(line.c_str(), "%*s %x %x %399[^\r\n]", &addr, &size, file);
    auto *memory = REX_KERNEL_MEMORY();
    if (memory && size && size <= 0x4000000u && addr + size <= 0x20000000u && file[0]) {
      std::ofstream f(U8Path(file), std::ios::binary);
      f.write(memory->TranslatePhysical<const char *>(addr), size);
      BD_INFO("[photo] dumped physical 0x{:08X} +0x{:X} -> {}", addr, size, file);
    }
  }
  else if (c == "write") {
    // write <physical addr hex> <file>: the file's bytes into guest physical memory (a rebuilt vertex
    // buffer from tools/photo_mode/mesh_reload.py); the geometry copies over it are rechecked.
    unsigned addr = 0;
    char file[400] = {};
    std::sscanf(line.c_str(), "%*s %x %399[^\r\n]", &addr, file);
    std::vector<uint8_t> data;
    auto *memory = REX_KERNEL_MEMORY();
    if (memory && file[0] && ReadFile(U8Path(file), data) && !data.empty() &&
        addr + data.size() <= 0x20000000u) {
      std::memcpy(memory->TranslatePhysical<uint8_t *>(addr), data.data(), data.size());
      bd::gpu::SvrInvalidateGeometry(addr, uint32_t(data.size()));
      BD_INFO("[photo] wrote {} bytes at physical 0x{:08X} from {}", data.size(), addr, file);
    } else {
      BD_WARN("[photo] write 0x{:08X} {}: failed", addr, file);
    }
  }
  else if (c == "neutral") {
    // neutral 0|1 [map file]: hold the face bones at bind pose (see LoadNeutralMap)
    char file[400] = {};
    std::sscanf(line.c_str(), "%*s %*s %399[^\r\n]", file);
    if (file[0])
      LoadNeutralMap(file);
    g_neutral.store(n >= 2 && a[0] != 0);
    BD_INFO("[photo] neutral face {}", g_neutral.load() ? "ON" : "off");
  }
  else if (c == "isolate") {
    std::vector<uint32_t> v;
    std::string a_ = arg;
    const bool exclude = !a_.empty() && a_[0] == '-';
    if (exclude)
      a_ = a_.substr(1);
    if (a_ != "off" && a_ != "none") {
      size_t pos = 0;
      while (pos < a_.size()) {
        size_t end = std::min(a_.find(',', pos), a_.size());
        const unsigned long x = std::strtoul(a_.substr(pos, end - pos).c_str(), nullptr, 10);
        if (x) v.push_back(uint32_t(x));
        pos = end + 1;
      }
    }
    {
      std::lock_guard lock(g_iso_mutex);
      g_iso_counts = v;
      g_iso_exclude = exclude;
    }
    g_iso_on.store(a_ != "off");
    BD_INFO("[photo] isolate: {}{} ({} counts)", exclude ? "all but " : "", a_, v.size());
  }
  else if (c == "hide") {
    // hide <file of 'lo hi' hex lines> | hide off
    char file[400] = {};
    std::sscanf(line.c_str(), "%*s %399[^\r\n]", file);
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    if (file[0] && std::string(file) != "off") {
      if (FILE *f = std::fopen(file, "r")) {
        unsigned lo = 0, hi = 0;
        while (std::fscanf(f, "%x %x", &lo, &hi) == 2)
          ranges.emplace_back(lo, hi);
        std::fclose(f);
      }
    }
    {
      std::lock_guard lock(g_hide_mutex);
      g_hide_ranges = ranges;
    }
    g_hide_on.store(!ranges.empty());
    BD_INFO("[photo] hide: {} vertex-buffer ranges", ranges.size());
  }
  else if (c == "watch") {
    // watch ps <hash hex> <delay ms> <cmd;cmd...> | watch phase <min> <delay ms> <cmd;...> | watch off
    char kind[16] = {}, what[40] = {}, cmds[400] = {};
    int delay = 0;
    std::sscanf(line.c_str(), "%*s %15s %39s %d %399[^\r\n]", kind, what, &delay, cmds);
    std::lock_guard lock(g_watch_mutex);
    g_watch_hit.store(false);
    g_watch_kind = 0;
    if (std::string(kind) == "ps") {
      g_watch_kind = 1;
      g_watch_ps = std::strtoull(what, nullptr, 16);
    } else if (std::string(kind) == "phase") {
      g_watch_kind = 2;
      g_watch_phase = uint32_t(std::strtoul(what, nullptr, 0));
    }
    g_watch_delay_ms = delay;
    g_watch_cmds = cmds;
    g_watch_ps_armed.store(g_watch_kind == 1);
    BD_INFO("[photo] watch {} {} +{} ms: {}", kind, what, delay, cmds);
  }
  else if (c == "trigger") {
    BD_INFO("[photo] TRIGGER {}", arg);
  }
  else if (c == "syspause") {
    // the system pause the replay player honours (sub_82EE8910: *(0x83356588) || *(0x8335658C))
    Store32(base, 0x83356588, (n >= 2 && a[0] != 0) ? 1 : 0);
  }
  else if (c == "pad") {
    static const std::pair<const char *, uint16_t> kNames[] = {
        {"UP", 0x0001}, {"DOWN", 0x0002}, {"LEFT", 0x0004}, {"RIGHT", 0x0008}, {"START", 0x0010},
        {"BACK", 0x0020}, {"LS", 0x0040}, {"RS", 0x0080}, {"LB", 0x0100}, {"RB", 0x0200},
        {"A", 0x1000}, {"B", 0x2000}, {"X", 0x4000}, {"Y", 0x8000}};
    char bname[16] = {};
    float secs = 0.2f;
    std::sscanf(line.c_str(), "%*s %15s %f", bname, &secs);
    uint16_t b = 0;
    for (const auto &[nm, v] : kNames)
      if (!std::strcmp(nm, bname)) b = v;
    std::lock_guard lock(p.mutex);
    p.inject = b;
    p.inject_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(secs * 1000));
  }
  else if (c == "lidblend") {
    // blink proof: lidblend off | on | force <w>
    char mode[16] = {};
    float w = 0;
    std::sscanf(line.c_str(), "%*s %15s %f", mode, &w);
    const std::string m = mode;
    if (m == "arm")
      bd::gpu::UfcLidBlendArmBlinkFreeze();
    else if (m == "armswell")
      bd::gpu::UfcLidBlendArmSwellFreeze();
    else if (m == "view")
      bd::gpu::UfcLidBlendViewFighter(int(w));
    else if (m == "test")
      bd::gpu::UfcLidBlendSetTest(int(w));
    else
      bd::gpu::UfcLidBlendSetMode(m == "off" ? 0 : m == "force" ? 2 : 1, w);
  }
  else if (c == "shotas") {
    // shotas <name>: like 'shot', to <ufc3_photo_out>/<name>.png
    const std::string path = (OutDir() / (std::string(arg) + ".png")).string();
    bd::gpu::UfcPhotoShotTo(path);
  }
  else if (c == "flip") p.fwd_sign = -p.fwd_sign;
  else if (!p.have_cam) BD_WARN("[photo] '{}' needs photo mode on with a camera", c);
  else if (c == "lidcam" && n >= 2) {
    // blink proof: lidcam <distance cm> [fov deg] [right cm] [up cm]: camera in front of the lid-blend
    // fighter's eyes, looking at their midpoint (ufc_lid_blend.cpp keeps it per frame)
    float e[3], f[3], u[3];
    if (bd::gpu::UfcLidBlendEyeView(e, f, u)) {
      const V3 eye{e[0], e[1], e[2]};
      const V3 fw = Norm(V3{f[0], f[1], f[2]});
      const V3 up = Norm(V3{u[0], u[1], u[2]});
      const V3 right = Norm(Cross(up, fw));
      const V3 pos = eye + fw * a[0] + right * (n >= 4 ? a[2] : 0.0f) + up * (n >= 5 ? a[3] : 0.0f);
      LookAt(pos, eye);
      if (n >= 3) p.fov = std::clamp(a[1], 3.0f, 100.0f) / 57.29578f;
      LogCamera("lidcam");
    } else {
      BD_WARN("[photo] lidcam: no lid-blend eye position yet (ufc3_lid_blend on?)");
    }
  } else if (c == "cam" && n >= 7) {
    LookAt({a[0], a[1], a[2]}, {a[3], a[4], a[5]});
    if (n >= 8) p.fov = a[6] / 57.29578f;
    LogCamera("set");
  } else if (c == "move" && n >= 4) p.pos = p.pos + V3{a[0], a[1], a[2]};
  else if (c == "turn" && n >= 3) { Yaw(a[0] / 57.29578f); Pitch(a[1] / 57.29578f); Orthonormalize(); }
  else if (c == "fov" && n >= 2) p.fov = std::clamp(a[0], 3.0f, 100.0f) / 57.29578f;
  else BD_WARN("[photo] unknown command: {}", line);
}

void RunDueAuto(uint8_t *base) {
  std::vector<std::string> run;
  {
    std::lock_guard lock(g_auto_mutex);
    const auto now = std::chrono::steady_clock::now();
    for (auto it = g_auto_due.begin(); it != g_auto_due.end();) {
      if (it->first <= now) {
        run.push_back(it->second);
        it = g_auto_due.erase(it);
      } else {
        ++it;
      }
    }
  }
  for (const std::string &c : run)
    RunCommand(base, c);
}

void RunWatch(uint8_t *base) {
  std::string cmds;
  {
    std::lock_guard lock(g_watch_mutex);
    if (!g_watch_kind)
      return;
    const auto now = std::chrono::steady_clock::now();
    if (g_watch_kind == 2 && !g_watch_hit.load()) {
      const uint32_t match = Load32(base, kMatchPtr);
      const uint32_t ph = Readable(base, match, 15636) ? Load32(base, match + 15632) : 0xFFFFFFFFu;
      // in a round the phase reads 0xFFFFFFFF: match only the stoppage block (10000-10099 for 10000)
      if (ph != 0xFFFFFFFFu && ph >= g_watch_phase && ph < g_watch_phase + 100) {
        g_watch_hit_at = now;
        g_watch_hit.store(true);
        BD_INFO("[photo] watch: match phase {}", Load32(base, match + 15632));
      }
    }
    if (!g_watch_hit.load() || now - g_watch_hit_at < std::chrono::milliseconds(g_watch_delay_ms))
      return;
    cmds = g_watch_cmds;
    g_watch_kind = 0;
    g_watch_ps_armed.store(false);
    g_watch_hit.store(false);
  }
  size_t pos = 0;
  while (pos <= cmds.size()) {
    size_t end = std::min(cmds.find(';', pos), cmds.size());
    if (end > pos)
      RunCommand(base, cmds.substr(pos, end - pos));
    pos = end + 1;
  }
}

std::mutex g_queue_mutex;
std::vector<std::string> g_queued;  // blink proof: commands from ufc_lid_blend.cpp, run at the next poll

void PollCommands(uint8_t *base) {
  if (!Dev())
    return;
  g_rec_base.store(base, std::memory_order_relaxed);
  RunDueAuto(base);
  RunWatch(base);
  {
    std::vector<std::string> q;
    {
      std::lock_guard lock(g_queue_mutex);
      q.swap(g_queued);
    }
    for (const auto &line : q)
      RunCommand(base, line);
  }
  const std::string &file = REXCVAR_GET(ufc3_photo_cmd_file);
  if (file.empty())
    return;
  // Polled from the view hand-off (game thread) and the pad poll (menus / movies have no 3D view).
  static std::mutex poll_mutex;
  std::unique_lock poll_lock(poll_mutex, std::try_to_lock);
  if (!poll_lock.owns_lock())
    return;
  static auto last = std::chrono::steady_clock::now() - std::chrono::seconds(1);
  const auto now = std::chrono::steady_clock::now();
  if (now - last < std::chrono::milliseconds(30))
    return;
  last = now;
  std::error_code ec;
  const auto path = U8Path(file);
  const auto t = std::filesystem::last_write_time(path, ec);
  if (ec || (g_cmd_seen && t == g_cmd_time))
    return;
  g_cmd_seen = true;
  g_cmd_time = t;
  std::ifstream f(path);
  std::string line;
  while (std::getline(f, line))
    RunCommand(base, line);
}

bool KeyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
bool GameInFront() {
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  return pid == GetCurrentProcessId();
}

void SetPivot() {
  Photo &p = P();
  const V3 f = Norm(p.row[2] * p.fwd_sign);
  // the point ahead nearest the ring's centre line at chest height (fighters are usually around it)
  const float d = std::clamp(Dot(V3{0, 110, 0} - p.pos, f), 80.0f, 1000.0f);
  p.pivot = p.pos + f * d;
}

// Once per ~frame on the game thread (the first view hand-off of a frame).
void Tick(uint8_t *base) {
  Photo &p = P();
  const auto now = std::chrono::steady_clock::now();
  if (p.ticked && now - p.last_tick < std::chrono::milliseconds(8))
    return;
  float dt = p.ticked ? std::chrono::duration<float>(now - p.last_tick).count() : 0.0f;
  dt = std::min(dt, 0.1f);
  p.last_tick = now;
  p.ticked = true;
  const bool dev = Dev();

  TrackRound(base, now);
  PollCommands(base);

  // game-thread rate while photo mode is on (frozen frames were reported slow): one line per 5 s
  if (p.active && (dev || REXCVAR_GET(ufc3_photo_trace))) {
    static int ticks = 0;
    static auto since = now;
    ++ticks;
    if (now - since > std::chrono::seconds(5)) {
      BD_INFO("[photo] game frames {:.1f}/s (frozen {})", ticks / std::chrono::duration<double>(now - since).count(),
              p.frozen ? 1 : 0);
      ticks = 0;
      since = now;
    }
  }

  // keyboard edges (game window in front only)
  static bool kprev[256] = {};
  bool kedge[256] = {};
  const bool front = GameInFront();
  for (int vk : {int(VK_F6), int(VK_F7), int(VK_F8), int(VK_F1), int(VK_F12), int(VK_ESCAPE), int(VK_SPACE), int('R'),
                 int('H'), int('P'), int('N'), int('V')}) {
    const bool d = front && KeyDown(vk);
    kedge[vk] = d && !kprev[vk];
    kprev[vk] = d;
  }
  // With the SDK's keyboard pad (mnk_mode) WASD / Q / E / arrows / Space already arrive as the pad: not read twice.
  static const bool mnk = rex::cvar::GetFlagByName("mnk_mode") == "true";
  static const bool mnk_mouse = mnk && rex::cvar::GetFlagByName("mnk_mouse") == "true";
  Pad pad;
  uint16_t edge = 0;
  bool toggled = false;
  {
    std::lock_guard lock(p.mutex);
    pad = p.pad;
    edge = pad.buttons & ~p.prev_buttons;
    p.prev_buttons = pad.buttons;
    if (p.want_toggle && now - p.want_toggle_at > std::chrono::milliseconds(500))
      p.want_toggle = false;
    if (p.want_toggle || kedge[VK_F6] || (p.active && kedge[VK_ESCAPE])) {
      p.want_toggle = false;
      toggled = true;
      const char *why = "";
      if (p.active) {
        SetActive(base, false);
      } else if (dev || RoundLive(base, now, &why)) {
        SetActive(base, true);
      } else {
        BD_INFO("[photo] not available now: {}", why);
        Toast("Photo mode works during a live round");
      }
    }
  }
  if (toggled)
    edge = 0;  // the presses that toggled are not also controls
  if (dev) {
    if (kedge[VK_F7] || p.want_reload) {
      p.want_reload = false;
      Reload("");
    }
    if (kedge[VK_F8] || p.want_bones) {
      p.want_bones = false;
      ArmBones(p.bones_label);
    }
    // file watch on the reload source
    static auto last_check = now;
    const std::string &src = REXCVAR_GET(ufc3_photo_reload_src);
    if (!src.empty() && now - last_check > std::chrono::milliseconds(500)) {
      last_check = now;
      LoadBases();
      std::error_code ec;
      const auto t = std::filesystem::last_write_time(U8Path(src), ec);
      if (!ec && t != g_src_time) {
        // let the writer finish
        static auto changed_at = now;
        static std::filesystem::file_time_type pending{};
        if (pending != t) {
          pending = t;
          changed_at = now;
        } else if (now - changed_at > std::chrono::milliseconds(700)) {
          g_src_time = t;
          BD_INFO("[photo] {} changed on disk: reloading", src);
          Reload("");
        }
      }
    }
  }
  {
    UiState &u = Ui();
    std::lock_guard lock(u.mutex);
    u.fov_deg = p.fov * 57.29578f;
    u.speed = p.speed;
    u.orbit = p.orbit;
    u.hud = !p.hud_hidden;
    u.live = !p.frozen;
    if (p.active && u.dir.empty())
      u.dir = PhotoDir().string();
  }
  EnsureOverlay();
  if (!p.active) {
    g_wheel.store(0);
    return;
  }
  // Player mode never outlives its fight (the match object is the one frozen).
  if (!dev) {
    const uint32_t match = Load32(base, kMatchPtr);
    if (match != p.entered_match || !Readable(base, match, kMatchSize)) {
      BD_INFO("[photo] the fight changed under photo mode: leaving");
      SetActive(base, false);
      return;
    }
  }
  if (front) {
    if (kedge['R']) { p.need_capture = true; p.have_cam = false; p.orbit = false; }
    if (kedge['H']) p.hud_hidden = !p.hud_hidden;
    if (kedge['V']) { p.orbit = !p.orbit; if (p.orbit) SetPivot(); }
    if (kedge[VK_F1]) g_help_on.store(!g_help_on.load());
    if (kedge[VK_F12] || (!mnk && kedge[VK_SPACE])) TakePhoto();
    if (kedge['P']) { p.frozen = !p.frozen; Toast(p.frozen ? "Frozen" : "Live: the fight plays on", 1.5); }
    if (dev && kedge['N']) {
      g_neutral.store(!g_neutral.load());
      BD_INFO("[photo] neutral face {}", g_neutral.load() ? "ON" : "off");
    }
  }
  if (edge & 0x1000) TakePhoto();                                              // A
  if (edge & 0x8000) { p.need_capture = true; p.have_cam = false; p.orbit = false; }  // Y
  if (edge & 0x4000) g_help_on.store(!g_help_on.load());                       // X
  if (edge & 0x0010) { p.frozen = !p.frozen; Toast(p.frozen ? "Frozen" : "Live: the fight plays on", 1.5); }  // START
  if (edge & 0x0020) p.hud_hidden = !p.hud_hidden;                             // BACK
  if (edge & 0x0080) { p.orbit = !p.orbit; if (p.orbit) SetPivot(); }          // R3
  if (edge & 0x0001) { p.speed = std::min(p.speed * 2.0f, 1600.0f); Toast(fmt::format("Camera speed {:.0f}", p.speed), 1.0); }
  if (edge & 0x0002) { p.speed = std::max(p.speed * 0.5f, 6.25f); Toast(fmt::format("Camera speed {:.0f}", p.speed), 1.0); }
  if (edge & 0x2000) {                                                         // B
    SetActive(base, false);
    return;
  }
  // LIVE (player mode too): the fight plays on while the camera flies; it ends with the round.
  if (!dev && !p.frozen) {
    const uint32_t match = Load32(base, kMatchPtr);
    if (!GuestPtr(match) || Load32(base, match + kMatchPhase) != 0xFFFFFFFFu ||
        Load32(base, match + kMatchPaused) != 0) {
      BD_INFO("[photo] the round ended while live: leaving");
      Toast("Round over: photo mode closed", 2.5);
      SetActive(base, false);
      return;
    }
  }
  Freeze(base, p.frozen);
  if (!p.frozen && p.frozen_match)
    Freeze(base, false);
  const int wheel = g_wheel.exchange(0);
  if (!p.have_cam || dt <= 0)
    return;
  auto axis = [](int16_t v) {
    float f = v / 32767.0f;
    return std::fabs(f) < 0.2f ? 0.0f : (f - std::copysign(0.2f, f)) / 0.8f;
  };
  float mx = axis(pad.lx), my = axis(pad.ly), lx = axis(pad.rx), ly = axis(pad.ry);
  float mz = (pad.rt - pad.lt) / 255.0f;
  float zoom = ((pad.buttons & 0x0100) ? 1.0f : 0.0f) - ((pad.buttons & 0x0200) ? 1.0f : 0.0f);
  float roll = ((pad.buttons & 0x0008) ? 1.0f : 0.0f) - ((pad.buttons & 0x0004) ? 1.0f : 0.0f);
  float mult = 1.0f, mdx = 0, mdy = 0;
  static bool mouse_held = false;
  static POINT mouse_prev{};
  if (front) {
    if (!mnk) {
      mx += (KeyDown('D') ? 1.f : 0.f) - (KeyDown('A') ? 1.f : 0.f);
      my += (KeyDown('W') ? 1.f : 0.f) - (KeyDown('S') ? 1.f : 0.f);
      mz += (KeyDown('E') ? 1.f : 0.f) - (KeyDown('Q') ? 1.f : 0.f);
      lx += (KeyDown(VK_RIGHT) ? 1.f : 0.f) - (KeyDown(VK_LEFT) ? 1.f : 0.f);
      ly += (KeyDown(VK_UP) ? 1.f : 0.f) - (KeyDown(VK_DOWN) ? 1.f : 0.f);
    }
    zoom += (KeyDown(VK_OEM_MINUS) ? 1.f : 0.f) - (KeyDown(VK_OEM_PLUS) ? 1.f : 0.f);
    roll += (KeyDown(VK_OEM_PERIOD) ? 1.f : 0.f) - (KeyDown(VK_OEM_COMMA) ? 1.f : 0.f);
    if (KeyDown(VK_SHIFT)) mult = 4.0f;
    if (KeyDown(VK_CONTROL)) mult = 0.25f;
    POINT cur{};
    if (!mnk_mouse && KeyDown(VK_RBUTTON) && GetCursorPos(&cur)) {
      if (mouse_held) {
        mdx = float(cur.x - mouse_prev.x);
        mdy = float(cur.y - mouse_prev.y);
      }
      mouse_prev = cur;
      mouse_held = true;
    } else {
      mouse_held = false;
    }
  } else {
    mouse_held = false;
  }
  const V3 fwd = Norm(p.row[2] * p.fwd_sign);
  const V3 right = Norm(p.row[0]);
  const float v = p.speed * mult * dt;
  const V3 move = fwd * (my * v) + right * (mx * v) + p.world_up * (mz * v);
  p.pos = p.pos + move;
  p.pivot = p.pivot + move;
  // turning: + = right / up for the look mode; orbit swings the camera round the pivot the other way
  const float yaw = -lx * 1.5f * dt - mdx * 0.0025f;
  const float pitch = ly * 1.0f * dt - mdy * 0.0025f;
  if (yaw != 0 || pitch != 0) {
    if (p.orbit) {
      V3 rel = p.pos - p.pivot;
      rel = Rotate(rel, p.world_up, -yaw);
      Yaw(-yaw);
      const float b = ClampPitch(-pitch);
      rel = Rotate(rel, Norm(p.row[0]), b);
      Pitch(b);
      p.pos = p.pivot + rel;
    } else {
      Yaw(yaw);
      Pitch(ClampPitch(pitch));
    }
    Orthonormalize();
  }
  if (roll != 0) {
    Roll(roll * 0.8f * dt);
    Orthonormalize();
  }
  // keep the camera above the floor and inside the arena
  if (!dev) {
    p.pos.y = std::max(p.pos.y, 3.0f);
    const float r = std::sqrt(p.pos.x * p.pos.x + p.pos.z * p.pos.z);
    if (r > 5000.0f) {
      p.pos.x *= 5000.0f / r;
      p.pos.z *= 5000.0f / r;
    }
  }
  float fov = p.fov * std::exp(zoom * dt);
  if (wheel)
    fov *= std::exp(-0.08f * float(wheel) / 120.0f);
  p.fov = std::clamp(fov, 5.0f / 57.29578f, 100.0f / 57.29578f);
}

void CaptureGameCamera(uint8_t *base, uint32_t cam) {
  Photo &p = P();
  for (int r = 0; r < 3; ++r)
    p.game_row[r] = {LoadF(base, cam + 32 + 16 * r), LoadF(base, cam + 36 + 16 * r),
                     LoadF(base, cam + 40 + 16 * r)};
  p.game_pos = {LoadF(base, cam + 80), LoadF(base, cam + 84), LoadF(base, cam + 88)};
  p.game_fov = LoadF(base, cam + 428);
  p.game_cam = cam;
  if (!(p.game_fov > 0.01f && p.game_fov < 3.0f))
    p.game_fov = 0.785f;
  for (int r = 0; r < 3; ++r)
    p.row[r] = p.game_row[r];
  p.pos = p.game_pos;
  p.fov = p.game_fov;
  // Which way row 2 points: toward the ring centre (fighters' heads ~1.5 m up) is forward.
  // Row 2 is the view direction (row0 x row1 = row2 with row 1 = screen down; checked against the
  // face-bone log's head positions in a fight shot).
  p.world_up = V3{0, 1, 0};
  p.up_sign = p.row[1].y <= 0 ? -1.0f : 1.0f;
  p.fwd_sign = 1.0f;
  p.det_sign = Det(p.row) >= 0 ? 1.0f : -1.0f;
  p.have_cam = true;
  p.need_capture = false;
  LogCamera("taken from the game");
}

void WriteCameraValues(PPCContext &ctx, uint8_t *base, uint32_t cam, const V3 row[3], V3 pos, float fov) {
  const float m[16] = {row[0].x, row[0].y, row[0].z, 0, row[1].x, row[1].y, row[1].z, 0,
                       row[2].x, row[2].y, row[2].z, 0, pos.x,    pos.y,    pos.z,    1};
  for (int i = 0; i < 16; ++i) {
    StoreF(base, cam + 32 + 4 * i, m[i]);
    StoreF(base, cam + 96 + 4 * i, m[i]);
  }
  PPCContext c = ctx;
  c.r3.u64 = cam;
  c.f1.f64 = fov;
  c.r5.u64 = 0;
  __imp__sub_82745378(c, base);
  PPCContext c2 = ctx;
  c2.r3.u64 = cam;
  __imp__sub_82746580(c2, base);
}
void WriteCamera(PPCContext &ctx, uint8_t *base, uint32_t cam) {
  Photo &p = P();
  WriteCameraValues(ctx, base, cam, p.row, p.pos, p.fov);
}

std::vector<std::string> HideNames() {
  std::vector<std::string> out;
  const std::string list = REXCVAR_GET(ufc3_photo_hide_layers);
  size_t pos = 0;
  while (pos <= list.size()) {
    size_t end = std::min(list.find(',', pos), list.size());
    if (end > pos)
      out.push_back(list.substr(pos, end - pos));
    pos = end + 1;
  }
  return out;
}

std::string LayerName(uint8_t *base, uint32_t layer) {
  if (!Readable(base, layer, 496))
    return {};
  const uint32_t at = layer + 464;
  auto printable = [&](uint32_t a) {
    std::string s;
    for (int i = 0; i < 31; ++i) {
      const char ch = char(base[a + i]);
      if (!ch) break;
      if (ch < 32 || ch > 126) return std::string();
      s += ch;
    }
    return s;
  };
  return printable(at);  // inline char[] (names seen: First, Shadow, ..., 2D, Fade)
}

}  // namespace

// ----------------------------------------------------------------------------------- hooks
void gp_open::beginTitle(unsigned count){
  if(count!=4 && count!=8 && count!=16)return;
  if(!ActiveTitle())gpTitle.store((bd::gpu::walkout::gpMilliseconds()<<8)|count);
  EnsureOverlay();
}
bool UfcPhotoOnPad(uint8_t *base, uint32_t user, uint32_t state) {
  if (!Enabled() || user != 0 || !state)
    return false;
  Photo &p = P();
  PollCommands(base);
  const uint16_t buttons = _byteswap_ushort(*reinterpret_cast<uint16_t *>(base + state + 4));
  const bool combo = (buttons & 0x00C0) == 0x00C0;  // L3 + R3
  static bool combo_held = false;
  std::lock_guard lock(p.mutex);
  if (p.inject && !p.active && Dev()) {
    if (std::chrono::steady_clock::now() < p.inject_until) {
      const uint16_t b = _byteswap_ushort(buttons | p.inject);
      std::memcpy(base + state + 4, &b, 2);
      return false;
    }
    p.inject = 0;
  }
  if (combo && !combo_held) {
    p.want_toggle = true;
    p.want_toggle_at = std::chrono::steady_clock::now();
  }
  combo_held = combo;
  // After photo mode: the buttons still held (B, L3 + R3) don't reach the fight.
  if (!p.active && g_swallow_pad.load() && buttons == 0)
    g_swallow_pad.store(false);
  if (!p.active && !combo && !g_swallow_pad.load())
    return false;
  p.pad.buttons = buttons;
  p.pad.lt = base[state + 6];
  p.pad.rt = base[state + 7];
  auto s16 = [&](uint32_t o) { return int16_t(_byteswap_ushort(*reinterpret_cast<uint16_t *>(base + state + o))); };
  p.pad.lx = s16(8);
  p.pad.ly = s16(10);
  p.pad.rx = s16(12);
  p.pad.ry = s16(14);
  std::memset(base + state + 4, 0, 12);  // buttons, triggers, thumbs
  return true;
}

#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
static gp_open::Field OpeningField(uint8_t* base,uint32_t shotIndex) {
  constexpr uint32_t settings=0x83541FE0;
  const uint32_t mo=Load32(base,0x83574A00);
  if (!Readable(base,mo,13)) return {};
  if (base[mo+12]==11) {
    const auto obj=Load32(base,0x8335E8AC);
    if (shotIndex!=1 || !obj || !Readable(base,obj,576) || base[settings+0x32964]!=0 ||
        base[settings+0x32922]!=1 || Load32(base,settings+0x32914)!=20 ||
        !REXCVAR_GET(ufc3_gp_long) || !REXCVAR_GET(ufc3_gp_directed) || !REXCVAR_GET(ufc3_gp_models) ||
        !REXCVAR_GET(ufc3_pride_wings) || !REXCVAR_GET(ufc3_pride_show)) return {};
    auto f=gp_open::claimEvent(gp_open::reader(),obj+8,Load32(base,settings+20712),Load32(base,settings));
    for(unsigned i=0;i<f.count;i++)gp_open::label(f.labels[i],gp_open::name(f.id[i]),f.id[i]);
    if(f.count)BD_INFO("[Event opening] claimed field={} fights={}",f.generation,f.count/2);
    return f;
  }
  if (base[mo+12]!=8) return {};
  const uint32_t tour=Load32(base,0x8335D5B8);
  if (!Readable(base,tour,4096)) return {};
  const uint32_t bout=Load32(base,tour+12), size=Load32(base,tour+32);
  if (REXCVAR_GET(ufc3_photo_trace)) BD_INFO("[GP] bout={} size={} pride={} gp={} final={}",bout,size,Load32(base,tour+20),Load32(base,settings+0x32930),Load32(base,settings+0x32934));
  // The bracket advances its cursor when it starts the bout. First walkout observes 1.
  if (!bout || !gp_open::allow(base[mo+12],Load32(base,settings+0x32914),bout-1u,Load32(base,tour+20),
                      Load32(base,settings+0x32930),Load32(base,settings+0x32934),shotIndex)) return {};
  auto f=gp_open::read(tour);
  if (f.count!=gp_open::count(size)) return {};
  // Start the extended roll only when the whole native draw is available.
  if (REXCVAR_GET(ufc3_gp_models) && REXCVAR_GET(ufc3_gp_directed)) {
    auto& r=gp_open::reader();
    std::lock_guard guard(r.mutex);
    if (!r.complete || r.complete->field.generation!=f.generation ||
        r.complete->field.count!=f.count || std::memcmp(r.complete->field.id,f.id,sizeof(f.id))) {
      BD_INFO("[GP20] incomplete model set, keeping native walkouts count={}",f.count);
      return {};
    }
  }
  const auto blue=Load32(base,settings+20712)/100u, red=Load32(base,settings)/100u;
  const bool ok=gp_open::valid(f,blue,red);
  for(uint32_t i=0;i<f.count;++i) {
    auto name=ok ? gp_open::name(f.id[i]) : std::string{};
    gp_open::label(f.labels[i],name,f.id[i]);
    if(REXCVAR_GET(ufc3_photo_trace)) BD_INFO("[GP] slot={} record={} name='{}' ok={}",i,f.id[i],name,ok);
  }
  return ok ? f : gp_open::Field{};
}
// The renderer holds the camera by reference. At the next handoff, if the
// script hasn't already advanced its pose, release our view before selection.
struct CeremonyCamera {
  uint32_t address{};
  V3 pos{},row[3]{},last{},forward{};
  void release(PPCContext& ctx,uint8_t* base,uint32_t cam) {
    if (!address) return;
    const bool same=address==cam;
    address=0;
    if (!same || !Readable(base,cam,576) || Load32(base,cam)!=0x82135438) return;
    auto equal=[&](int offset,V3 a){return LoadF(base,cam+offset)==a.x &&
      LoadF(base,cam+offset+4)==a.y && LoadF(base,cam+offset+8)==a.z;};
    if (equal(80,last) && equal(64,forward))
      WriteCameraValues(ctx,base,cam,row,pos,LoadF(base,cam+428));
  }
  void stage(PPCContext& ctx,uint8_t* base,uint32_t cam,bd::gpu::walkout::Sample& v) {
    auto pose=gp_camera::path(uint32_t(v.step),v.seconds,v.entrants,v.tangent);
    // Preserve the roll call and first half of the group view. Finish the
    // reveal wide enough for both displays, only when the extension is on.
    if (v.directed==2 && v.step==1 && v.tangent>.1f) {
      // Start each pairing with both portrait boards visible, then push in to the spotlight.
      const float a=std::clamp((v.seconds-.50f)/5.05f,0.f,.99999f)*(v.entrants/2);
      const int pair=int(a);
      const float u=a-pair;
      const float dolly=REXCVAR_GET(ufc3_gp_long)
          ? gp_camera::ease((u-.13f)/.31f)*(1-gp_camera::ease((u-.79f)/.21f))
          : gp_camera::ease((u-.40f)/.21f)*(1-gp_camera::ease((u-.79f)/.18f));
      const float offset=(2*pair+1-int(v.entrants)/2)*(v.entrants==4?189.f:100.f);
      // Leave complete pairs on either side of the aisle, including odd cards.
      const float edge=(v.entrants&2)?300.f:400.f;
      const float x=offset+(v.entrants>8 && std::abs(offset)>edge?std::copysign(550.f-edge,offset):0.f);
      // Keep the two faces in the same frame while the camera crosses the aisle.
      const float drift=gp_camera::ease((u-.38f)/.44f)-.5f;
      const float focus=x+drift*(v.entrants==4?18.f:12.f);
      // Interpolate magnification to spread the last metres of the move across the shot.
      const float close=v.entrants==4?104.f:86.f;
      const float width=1096.f*std::pow(close/1096.f,dolly);
      const float travel=(1096.f-width)/(1096.f-close);
      // Approach from the aisle, then track across the two keys at chest height.
      const float side=x<0.f?1.f:-1.f;
      const float truck=side*travel*((.105f-.12f*drift)*close/v.tangent);
      const float aimHeight=v.entrants==4?268.f:278.f;
      // Clear the overhead fixture on the two center pair close-ups.
      const bool center=v.models==2 ? std::abs(x)<=200.f : v.entrants==16 && (pair==3 || pair==4);
      const float eyeLift=center ? 105.f*travel*travel : 0.f;
      pose={focus*travel+truck,643-424*travel+eyeLift,-3750.f+width/v.tangent,focus*travel,609+(aimHeight-609)*travel};
    }
    if (v.step==2 && v.directed==2 && v.tangent>.1f) {
      // Hold the complete row in frame, then crane up to both displays.
      const float lift=gp_camera::ease((v.seconds-1.35f)/3.12f);
      const float row=v.entrants>=14?610.f:v.entrants>8?490.f:v.entrants==2?190.f:318.f;
      pose={-.095f*row*(1.f-lift)/v.tangent,296.f+412.f*lift,-3750.f+(row+(1128.f-row)*lift)/v.tangent,
            0.f,292.f+300.f*lift};
    } else if (v.step==2 && REXCVAR_GET(ufc3_pride_wings) && v.tangent>.1f) {
      const float t=gp_camera::ease((v.seconds-1.45f)/1.83f);
      pose.x*=1-t;
      pose.z+=t*(-3750.f+984.f/v.tangent-pose.z);
    }
    address=cam;
    auto vec=[](const float* p){return V3{p[0],p[1],p[2]};};
    pos=vec(v.eye); row[0]=vec(v.right); row[1]=vec(v.down); row[2]=vec(v.forward);
    last={pose.x,pose.y,pose.z};
    forward=Norm(V3{pose.aimX,pose.aimY,-3750}-last);
    V3 right=Norm(Cross(forward,V3{0,1,0}));
    V3 view[3]{right,Norm(Cross(forward,right)),forward};
    WriteCameraValues(ctx,base,cam,view,last,LoadF(base,cam+428));
    auto put=[](float* p,V3 a){p[0]=a.x;p[1]=a.y;p[2]=a.z;};
    put(v.eye,last);put(v.right,view[0]);put(v.down,view[1]);put(v.forward,view[2]);
    // Keep broadcast keys in front of the set throughout the directed push.
    const float overlay=(v.directed==2 && v.step==1)?60.f:205.f;
    v.plane=LoadF(base,cam+216)+LoadF(base,cam+232)/overlay;
  }
};
static thread_local CeremonyCamera ceremony;
// The roster record stores the same flag index as the tale of the tape.
static unsigned WingFlag(uint8_t* base,uint32_t id) {
  // The expanded roster uses the system heap below the camera pointer
  // range. Validate its own allocation without relaxing any camera checks.
  auto rosterRange=[&](uint32_t p,uint32_t bytes){
    if(p<0x10000u || p>0xefffffffu-bytes)return false;
    MEMORY_BASIC_INFORMATION r{};
    if(!VirtualQuery(base+p,&r,sizeof r) || r.State!=MEM_COMMIT ||
        (r.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
    return base+p+bytes<=static_cast<uint8_t*>(r.BaseAddress)+r.RegionSize;
  };
  uint32_t db=Load32(base,0x83576FC8);
  if (!rosterRange(db,4))return 0;
  uint32_t table=Load32(base,db);
  if (!rosterRange(table,16))return 0;
  unsigned n=Load32(base,table);
  if (!n || n>4096 || !rosterRange(table,16+n*276))return 0;
  for(unsigned i=0;i<n;++i){
    uint32_t record=table+16+i*276;
    if ((Load32(base,record)>>16)!=id)continue;
    const unsigned flag=base[record+0x56]&63;
    // PT roster tot_flag 044 is Suriname. PRD_winflag stores it at 042.
    // Keep unrelated slots, replaced fighters and other roster packs intact.
    if(id==343 && flag==44 && gp_open::name(id)=="Melvin Manhoef")return 42;
    return flag;
  }
  return 0;
}
static thread_local uint32_t announcedMatch{};
// Active round seconds only: logo 30, fade 1, cards 20, fade 1.
static float WingCardMix(float elapsed) {
  if (!(elapsed > 0.f) || !std::isfinite(elapsed)) return 0.f;
  const float t=std::fmod(elapsed,52.f);
  const float x=std::clamp(t<31.f?t-30.f:52.f-t,0.f,1.f);
  return x*x*(3.f-2.f*x);
}
static void WingView(uint8_t* base,uint32_t match,const bd::gpu::walkout::Sample& v,int event,const gp_open::EventTitle& title) {
  using namespace bd::gpu::wings;
  constexpr uint32_t settings=0x83541FE0;
  Cue cue{};
  cue.white=v.white;
  cue.event=event;
  if (!match || !Readable(base,match,kMatchSize) || base[settings+0x32922]!=1){
    post(cue);return;
  }
  const int phase=int(Load32(base,match+kMatchPhase));
  const bool pre=phase==-1 && !Load32(base,match+732) && !Load32(base,match+15832);
  const bool show=REXCVAR_GET(ufc3_pride_show);
  const bool lineup=v.directed==2 && v.entrants>=(v.models==2?2u:4u) && v.entrants<=16 && v.records[0];
  if(event && pre && !((event==56 && lineup) || (v.step>=2 && v.level>0))){
    // Preserve the existing opening before live round cues take over.
    if(show)(void)cards();
    if(show){
      cue.mode=Opening;
      cue.color=fightPalette(event,false);
      cue.fx=REXCVAR_GET(ufc3_walkout_stage_fx)&15;
    }
    post(std::move(cue));return;
  }
  if(!pre && !show){post(cue);return;}
  const uint32_t blue=Load32(base,settings+20712)/100u,red=Load32(base,settings)/100u;
  auto& reader=cards();
  if (!blue || !red || blue>=9999 || red>=9999){post(cue);return;}
  auto panels=[&](unsigned a,unsigned b){
    reader.queue(a,b);
    static thread_local Panel cache[2]{};
    static thread_local uint32_t priorMatch{};
    for(unsigned i=0;i<2;++i){
      auto& c=cache[i];
      auto id=i?b:a;
      if(priorMatch!=match || id!=c.id){
        c={};c.id=id;
        uint32_t text[4]{};
        gp_open::label(text,gp_open::name(id),id);
        std::memcpy(c.name.data(),text,16);
        c.flagId=WingFlag(base,id);c.nation=caption(country(c.flagId));
        if(!c.nation[3])c.flagId=0;
      }
      cue.panels[i]=c;
      cue.panels[i].portrait=reader.get(i,id);
    }
    priorMatch=match;
    cue.id=a;
  };
  cue.fx=REXCVAR_GET(ufc3_walkout_stage_fx)&15;
  if(!pre){
    cue.mode=interlude(phase,Load32(base,match+732),LoadF(base,match+kMatchClock));
    const unsigned win=Load32(base,match+14928);
    if(phase==315 || phase==215){
      const uint32_t mo=Load32(base,0x83574A00),tour=Load32(base,0x8335D5B8);
      bool final=!v.white && Readable(base,mo,13) && base[mo+12]==8 && Readable(base,tour,4096) &&
        finalBout(base[mo+12],Load32(base,tour+20),Load32(base,settings+0x32930),
                  Load32(base,settings+0x32934),Load32(base,tour+32),Load32(base,tour+12));
      cue.mode=result(phase,Load32(base,match+14920),win,announcedMatch==match,final);
      if(phase==315 && !cue.mode)cue.mode=Hold;
    }
    if(cue.mode==Interval || cue.mode==Winner || cue.mode==Champion){
      panels(blue,red);
      if(cue.mode!=Interval){
        cue.panels[0]=cue.panels[1]=cue.panels[win==0?1:0];
        cue.id=cue.panels[0].id;
      }
    }
    if(cue.mode==Fight){
      cue.color=fightPalette(event,v.white);
      const float elapsed=LoadF(base,match+kMatchClock)/60.f; // guest clock ticks, independent of render FPS
      if(elapsed>=28.f)reader.queue(blue,red);
      const float mix=WingCardMix(elapsed);
      if(mix>0.f){
        panels(blue,red);
        // Never show a half-loaded matchup.
        if(cue.panels[0].portrait && cue.panels[1].portrait)cue.accent=mix;
      }
      static thread_local bool showing=false;
      if(showing!=(cue.accent>0.f)){
        showing=cue.accent>0.f;
        REXLOG_INFO("[wings] rotation cards={} seconds={:.3f} event={} pair={}/{}",showing,elapsed,event,blue,red);
      }
    }
    post(std::move(cue));return;
  }
  if(lineup){
    cue.local=v.seconds;
    if(v.models==2){
      cue.fx|=32u;
      std::memcpy(cue.eventName.data(),title.line[0],16);
      // Pair portraits use per-panel labels. No opponent label in these modes.
      std::memcpy(cue.opponent.data(),title.line[1],16);
    }
    if(v.step==1){
      if(v.seconds<.50f){cue.mode=Intro;reader.queue(v.records[0],v.records[1]);}
      else{
        const float a=std::clamp((v.seconds-.50f)/5.05f,0.f,.99999f)*(v.entrants/2);
        const unsigned i=2*unsigned(a);
        cue.accent=a-uint32_t(a);cue.mode=Pair;panels(v.records[i],v.records[i+1]);
      }
    }else{cue.mode=Panorama;reader.queue(blue,red);}
    post(std::move(cue));return;
  }
  reader.queue(blue,red);
  cue.mode=show?Opening:House;
  if(show)cue.color=fightPalette(0,v.white);
  if(v.level>0){
    const auto soloColor=uint32_t(v.palette>8?v.palette-8:v.palette);
    if(!show)cue.color=soloColor;
    const bool gp=v.entrants && (v.step==2 || v.directed);
    if(gp){
      cue.mode=3;cue.color=soloColor;
      unsigned slot=0;
      if(v.step==1){
        float x=std::clamp((v.seconds-.26f)/5.24f,0.f,1.f)*(v.entrants-1);
        slot=unsigned(x+.5f)&~1u;
      }
      if(slot+1<v.entrants && v.entrants<=16){
        std::memcpy(cue.name.data(),v.labels[slot],16);
        std::memcpy(cue.opponent.data(),v.labels[slot+1],16);
      }
    } else if(v.step>=2){
      cue.mode=Single;cue.color=soloColor;cue.id=v.red?red:blue;
      static thread_local uint32_t prev{},prevMatch{};
      static thread_local Label name{},nation{};
      static thread_local unsigned flag{};
      if(prev!=cue.id || prevMatch!=match){
        prev=cue.id;prevMatch=match;
        uint32_t text[4]{};
        auto full=gp_open::name(cue.id);
        gp_open::label(text,full,cue.id);
        std::memcpy(name.data(),text,16);
        flag=WingFlag(base,cue.id);
        auto countryName=country(flag);
        nation=caption(countryName);
        BD_INFO("[wings] fighter={} name='{}' nation='{}' red={}",cue.id,full,countryName,bool(v.red));
      }
      cue.flagId=nation[3]?flag:0;
      cue.name=name;cue.nation=nation;cue.portrait=reader.get(v.red?1:0,cue.id);
    }
  }
  post(std::move(cue));
}
static void WalkoutView(PPCContext& ctx,uint8_t* base, uint32_t cam, int palette) {
  using namespace bd::gpu::walkout;
  const auto now = Clock::now();
  const uint32_t m = Load32(base,kMatchPtr);
  Sample v{};
  int step = -1;
  static thread_local Entrance plan;
  using bd::gpu::pride_lighting::Look;
  const Look venue=bd::gpu::pride_lighting::entranceLook();
  static thread_local Look previousVenue=Look::Stock;
  const int event=bd::gpu::pride_lighting::exhibitionEvent(venue);
  const bool openingAllowed=bd::gpu::pride_lighting::stockOpening(venue,event) ||
      (event==56 && venue==Look::GP) || (venue==Look::White && bd::gpu::pride_lighting::loadedWhite.load());
  static thread_local int previousEvent{};
  v.white=venue==Look::White;
  static thread_local gp_open::Field opening;
  static thread_local int finale=-1;
  static thread_local bool checked=false;
  // End the presentation at the ring cut, or invalidate on a skip directly
  // to gameplay. Rematches can reuse both the match and script addresses.
  if (plan.match && (palette!=3 || venue==Look::Stock || previousVenue!=venue || previousEvent!=event ||
      m!=plan.match || !Readable(base,m,kMatchSize) || Load32(base,m+kMatchPhase)!=0xFFFFFFFFu ||
      Load32(base,m+15832)!=0 || (shot.script==plan.script && shot.index>=15))) {
    plan.reset();
    checked=false;
    opening={};
  }
  // Match the active script with its observed camera ranges. Allocation order can vary.
  previousVenue=venue;previousEvent=event;
  if ((palette >= 1 && palette <= 3) && venue!=Look::Stock &&
      m && m == shot.match && shot.script && cam &&
      now-shot.stamp < std::chrono::milliseconds(120) && base[0x83541FE0+0x32922]==1 &&
      Readable(base,m,kMatchSize) && Load32(base,m+kMatchPhase)==0xFFFFFFFFu &&
      Load32(base,m+732)==0 && Load32(base,m+15832)==0 &&
      Readable(base,cam,576) && Load32(base,cam)==0x82135438) {
    const float fov = LoadF(base,cam+428);
    for (int i=0; i<3; ++i) {
      v.eye[i]=LoadF(base,cam+80+i*4);
      v.right[i]=LoadF(base,cam+32+i*4);
      v.down[i]=LoadF(base,cam+48+i*4);
      v.forward[i]=LoadF(base,cam+64+i*4);
    }
    step=bd::gpu::walkout::select(shot.index,v.eye[0],v.eye[1],v.eye[2],fov);
    v.tangent=std::tan(fov*.5f);
    const float range=step==1 ? 1150.f : step==2 ? 900.f : step==3 ? 226.f : 410.f;
    v.plane=LoadF(base,cam+216)+LoadF(base,cam+232)/range;
    v.seconds=shot.tick/30.f;
    if(step==1 && roll.match==m && roll.script==shot.script && !roll.skip && roll.elapsed<roll.duration()+1.0)
      v.seconds=roll.seconds();
    v.level=envelope(step,v.seconds);
    v.step=float(step);
    v.palette=float(palette);
    v.red=shot.index>=10 ? 1.f : 0.f;
    if (palette==3 && step>0) {
      const int fx=REXCVAR_GET(ufc3_walkout_stage_fx);
      v.stageFx=fx>=0 && fx<=15 ? uint32_t(fx) : 0u;
      if (!plan.current(m,shot.script)) {
        checked=false;
        finale=-1;
        opening={};
        // The confirmed corner record stores fighter ID * 100 plus attire.
        constexpr uint32_t settings=0x83541FE0;
        const auto red=Load32(base,settings)/100u;
        const auto blue=Load32(base,settings+20712)/100u;
        // The presentation owns this generator. Never consume game RNG.
        static thread_local std::minstd_rand rng(uint32_t(Clock::now().time_since_epoch().count()));
        plan={m,shot.script,choose(REXCVAR_GET(ufc3_walkout_overrides),blue,red,
                                 REXCVAR_GET(ufc3_walkout_pyro),rng)};
        const auto& b=plan.pair.blue;
        const auto& r=plan.pair.red;
        if (REXCVAR_GET(ufc3_photo_trace) || plan.pair.rejected || plan.pair.conflict)
          BD_INFO("[P5] plan blue={} {} {} red={} {} {} invalid={} conflict={}",
                  blue,colors[b.color],effects[b.pyro],red,colors[r.color],effects[r.pyro],
                  plan.pair.rejected,plan.pair.conflict);
      }
      const auto& look=plan.look(v.red!=0);
      // Reserve 1 and 2 for the original fixed shader paths.
      v.palette=float(8+look.color);
      v.burst=step==2 ? float(look.pyro) : 0.f;
      const bool directed=REXCVAR_GET(ufc3_gp_directed);
      if (((step==2 && shot.index==2) || (directed && step==1 && shot.index==1)) &&
          openingAllowed && REXCVAR_GET(ufc3_gp_opening) && !P().active && !P().restore_cam) {
        if (!checked) {
          skippedScript=skippedMatch=0;
          opening=OpeningField(base,shot.index); checked=true;
        }
        if (skippedScript==shot.script && skippedMatch==m) opening={};
        if (step==2 && directed && REXCVAR_GET(ufc3_gp_long) && REXCVAR_GET(ufc3_gp_models)
            && REXCVAR_GET(ufc3_pride_wings) && REXCVAR_GET(ufc3_pride_show)) opening={};
        v.entrants=opening.count;
        if (v.entrants) std::memcpy(v.labels,opening.labels,sizeof(v.labels));
        if (directed && v.entrants && v.seconds>=0.f && v.seconds<(step==1 && roll.script==shot.script && roll.match==m && !roll.skip ? gpWideSeconds+1. : 12.)) {
          // A randomly quiet entrance can still have the GP finale. Never override
          // either the master switch or an explicit per-fighter no-pyro preference.
          if ((step==2 || (step==1 && REXCVAR_GET(ufc3_gp_long))) && !v.burst && REXCVAR_GET(ufc3_walkout_pyro)) {
            if (finale<0) {
              constexpr uint32_t settings=0x83541FE0;
              const auto explicitLooks=parse(REXCVAR_GET(ufc3_walkout_overrides),
                  Load32(base,settings+20712)/100u,Load32(base,settings)/100u);
              finale=explicitLooks.blue.pyro!=0;
            }
            if (step==2 && finale) v.burst=2;
          }
          v.directed=1;
          if(REXCVAR_GET(ufc3_pride_wings) && REXCVAR_GET(ufc3_pride_show) && REXCVAR_GET(ufc3_gp_models)){
            v.directed=2;
            if(step==1 && REXCVAR_GET(ufc3_gp_long)){
              if(roll.script!=shot.script || roll.match!=m || shot.tick<roll.tick ||
                 now-roll.stamp>std::chrono::milliseconds(450))roll={};
              if(roll.script && !roll.skip)roll.elapsed+=std::clamp(std::chrono::duration<double>(now-roll.stamp).count(),0.,.12);
              roll.pairs=v.entrants/2;
              roll.script=shot.script;roll.match=m;roll.stamp=now;roll.tick=shot.tick;
              v.seconds=roll.seconds();
              // Complete the wide before releasing event 2001 to the native announcer.
              if(roll.elapsed>=roll.reveal()){
                v.step=2;
                v.burst=float(look.pyro);
                if(!v.burst && finale>0)v.burst=2;
              }
            }
          }
            if (REXCVAR_GET(ufc3_gp_models)) {
              const auto modePtr=Load32(base,0x83574A00);
              v.models=Readable(base,modePtr,13) && base[modePtr+12]==11 ? 2u : 1u;
              v.generation=opening.generation;
              std::memcpy(v.records,opening.id,sizeof(v.records));
            }
          v.level=1.f;
          ceremony.stage(ctx,base,cam,v);
          if(REXCVAR_GET(ufc3_photo_trace) && (shot.tick<=1.1f || std::fmod(shot.tick,30.f)<.6f))
            BD_INFO("[GP8] cut={} sec={:.2f} count={} eye={:.1f} {:.1f} {:.1f} lens={:.3f}",step,v.seconds,v.entrants,v.eye[0],v.eye[1],v.eye[2],fov);
        }
      }
      // Bit 4 is shared with the GP clock only in mutually exclusive shots.
      if(!v.entrants && step==2 && look.shells) v.stageFx|=16u;
    } else {
      v.burst=step==2 && REXCVAR_GET(ufc3_walkout_sparks) ? 1.f : 0.f;
    }
  }
  static thread_local int prior=-1;
  if (step!=prior && REXCVAR_GET(ufc3_photo_trace))
    BD_INFO("[P5] shot={} step={} tick={:.2f} cam={:08X} palette={} red={} selected={} pyro={} xyz={:.1f},{:.1f},{:.1f}",
      shot.index,step,shot.tick,cam,palette,int(v.red),int(v.palette>8?v.palette-8:v.palette),int(v.burst),v.eye[0],v.eye[1],v.eye[2]);
  prior=step;
  // Keep the hood through the second walk and corner introductions.
  // Drop it on the first live frame, skip to gameplay or change of bout.
  static thread_local uint32_t hoodMatch{},hoodOffset{};
  const bool beforeBell=m && Readable(base,m,kMatchSize) && Load32(base,m+kMatchPhase)==0xFFFFFFFFu &&
    !Load32(base,m+732) && !Load32(base,m+15832) && base[0x83541FE0+0x32922]==1;
  if(!beforeBell || hoodMatch!=m || Load32(base,0x83541FE0u+hoodOffset)/100u!=335)hoodMatch=0;
  if(beforeBell && step>=2 && !v.entrants && !v.directed &&
     Load32(base,0x83541FE0u+(v.red?0u:20712u))/100u==335){
    hoodMatch=m;
    hoodOffset=v.red?0u:20712u;
  }
  saku_walk::set(hoodMatch!=0);
  static thread_local unsigned crewMatch=0,crewScript=0,crewGen=0,crewFlags=0,crewLast=0;
  const auto redCrewId=Load32(base,0x83541FE0u)/100,blueCrewId=Load32(base,0x83541FE0u+20712)/100;
  auto sak=[](unsigned id){return id==335||id==339;};
  const unsigned flags=(sak(blueCrewId)?4:0)|(sak(redCrewId)?8:0);
  if(!beforeBell || !flags || v.entrants || v.directed || m!=crewMatch || flags!=crewFlags ||
     (step>=1 && (shot.script!=crewScript || shot.index<crewLast))){
    crewMatch=0;crewLast=0;
  }
  if(beforeBell && flags && !v.entrants && !v.directed && step>=1){
    if(!crewMatch){crewMatch=m;crewScript=shot.script;crewFlags=flags;++crewGen;}
    crewLast=shot.index;
  }
  const unsigned capture=step==6?(shot.index==6?1u:shot.index==14?2u:0u):0u;
  saku_walk::validUntil.store(crewMatch?saku_walk::nowMs()+350:0);
  saku_walk::scene.store(crewMatch?(crewGen<<4)|flags|capture:0);
  audienceView(v,roll.skip);
  static thread_local uint32_t wideMatch{},wideScript{};
  static thread_local float motionBase{};
  static thread_local Clock::time_point wideStamp{};
  const bool ceremonyModel=v.directed==2 && v.models && !v.red && !roll.skip;
  if (ceremonyModel && step==1) motionBase=roll.script ? float(roll.elapsed) : v.seconds;
  if (ceremonyModel) {
    const float local=step==1 ? motionBase : motionBase+v.seconds;
    v.stageFx|=uint32_t(local*1000.f)<<4;
  }
  const bool wide=ceremonyModel && v.step==2;
  if (wide && v.seconds>=(step==1?float(gpWideSeconds-1.0):3.70f)) {
    wideMatch=m; wideScript=shot.script; wideStamp=now;
  }
  const bool entrance=step==(REXCVAR_GET(ufc3_gp_long)?2:3) && !v.red && m && m==wideMatch && shot.script==wideScript &&
      !skippedScript && now-wideStamp<std::chrono::milliseconds(1200) && v.seconds<.74f;
  if (!wide && !entrance) wideMatch=wideScript=0;
  if (wide || entrance) {
    const float fadeAt=step==1?float(gpWideSeconds-1.75):2.96f;
    const float alpha=wide ? ease((v.seconds-fadeAt)/.82f) : 1.f-ease((v.seconds-.02f)/.46f);
    gpCurtain.store((gpMilliseconds()<<9)|(1u+uint32_t(alpha*255.f+.5f)));
    if (wide && v.seconds<fadeAt) EnsureOverlay();
  } else gpCurtain.store(0);
  if(step!=1 || v.directed!=2 || !REXCVAR_GET(ufc3_gp_long))roll={};
  if ((venue!=Look::Stock || event) && REXCVAR_GET(ufc3_pride_wings)) WingView(base,m,v,event,opening.title);
  else if (openingAllowed && REXCVAR_GET(ufc3_gp_opening)) (void)bd::gpu::wings::cards();
  if (v.level>0) {
    std::lock_guard guard(lock);
    sample=v;sampleEvent=event;
    stamp=now;
  }
  active.store(v.level>0);
}

static void DecisionView(uint8_t* base, uint32_t cam) {
  using namespace bd::gpu;
  using namespace decision;
  using Clock = std::chrono::steady_clock;
  static thread_local Cue cue;
  static thread_local Clock::time_point previous;
  const auto now = Clock::now();
  const float dt = std::clamp(std::chrono::duration<float>(now-previous).count(),0.f,.07f);
  previous = now;
  const auto old = cue.state;
  decision::Input in{};
  const uint32_t m = Load32(base,kMatchPtr);
  const bool ring=pride_lighting::presentationRing(pride_lighting::active.load());
  const bool whiteResult=pride_lighting::loadedWhite.load() && REXCVAR_GET(ufc3_pride_show) && REXCVAR_GET(ufc3_pride_wings);
  if (m && (ring || whiteResult) && Readable(base,m,kMatchSize) &&
      Load32(base,m+kMatchPhase)==315 && Readable(base,cam,576)) {
    in = {true, REXCVAR_GET(ufc3_decision_spots) || (REXCVAR_GET(ufc3_pride_show) && REXCVAR_GET(ufc3_pride_wings)), m, lineupMatch.load(),
          base[0x83541FE0+0x32922],315,Load32(base,m+14920),Load32(base,m+14924),
          Load32(base,m+14928),Load32(base,m+14944),
          LoadF(base,cam+80),LoadF(base,cam+84),LoadF(base,cam+88),LoadF(base,cam+428)};
  }
  const float observed = cue.step(in,dt);
  announcedMatch=cue.state==Cue::Release || cue.state==Cue::Done ? in.match : 0;
  const float level=ring && REXCVAR_GET(ufc3_decision_spots)?observed:0;
  if (cue.state != old && REXCVAR_GET(ufc3_photo_trace))
    BD_INFO("[P7] state={} level={:.3f} match={:08X} armed={:08X} rule={} phase={} type={} reason={} winner={} code={} cam={:.2f},{:.2f},{:.2f} fov={:.4f}",
      int(cue.state),level,in.match,in.armed,in.rule,in.phase,in.type,in.reason,in.winner,in.code,in.x,in.y,in.z,in.fov);
  if (level>0) {
    const float zoom = in.wide() ? 270.f/in.z : 1.f;
    const float plane = in.wide() ? LoadF(base,cam+216)+LoadF(base,cam+232)/(in.z+68.f) : .9948f;
    std::lock_guard lock(guard);
    light = {level,zoom,plane,cue.state==Cue::Release ? 1.f : 0.f};
    stamp = now;
  }
  live.store(level>0);
}
#endif


// The scene's view hand-off: r3 scene, r4 camera, r5 view index (-1 = all views).
extern "C" REX_FUNC(sub_8273BD00) {
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  if (ctx.r5.s32 == -1) {
    const int palette=REXCVAR_GET(ufc3_walkout_lights);
    bd::gpu::walkout::requested.store((palette>=1 && palette<=3) &&
        bd::gpu::pride_lighting::entranceLook()!=bd::gpu::pride_lighting::Look::Stock, std::memory_order_relaxed);
    if(auto title=ActiveTitle()){
      const auto camera=ctx.r4.u32;
      const auto age=bd::gpu::walkout::gpMilliseconds()-(title>>8);
      const bool arena=age>450 && camera && Readable(base,camera,576) &&
        Load32(base,camera)==0x82135438 && LoadF(base,camera+428)>.24f &&
        LoadF(base,camera+84)>450 && std::abs(LoadF(base,camera+80))>400;
      if(arena || bd::gpu::walkout::gpAudience.load() || Load32(base,kMatchPtr)==0){
        gpTitle.store(0);BD_INFO("[GP27] title release ms={} arena={}",age,arena);
      }else EnsureOverlay();
    }
    ceremony.release(ctx,base,ctx.r4.u32);
    if (palette || bd::gpu::walkout::active.load() || REXCVAR_GET(ufc3_pride_wings))
      WalkoutView(ctx,base,ctx.r4.u32,palette);
  }
  // Observe the actual game camera independently of photo mode.
  if (ctx.r5.s32 == -1 && (REXCVAR_GET(ufc3_decision_spots) || bd::gpu::decision::live.load() ||
      (REXCVAR_GET(ufc3_pride_show) && REXCVAR_GET(ufc3_pride_wings))))
    DecisionView(base,ctx.r4.u32);
#endif
  if (Enabled()) {
    Tick(base);
    Photo &p = P();
    const uint32_t cam = ctx.r4.u32;
    const int32_t view = ctx.r5.s32;
    const bool trace = REXCVAR_GET(ufc3_photo_trace);
    if (!p.active && !p.restore_cam && !trace) {   // idle: nothing per call beyond the throttled Tick
      __imp__sub_8273BD00(ctx, base);
      return;
    }
    const bool camok = Readable(base, cam, 576);
    if (trace) {
      static auto last = std::chrono::steady_clock::now();
      const auto now = std::chrono::steady_clock::now();
      if (now - last > std::chrono::seconds(1)) {
        last = now;
        const char *why = "live";
        const bool live = RoundLive(base, now, &why);
        BD_INFO("[photo] view hand-off scene 0x{:08X} cam 0x{:08X} vt 0x{:08X} view {} pos {:.1f} {:.1f} "
                "{:.1f} fov {:.3f} timescale {:.3f} match 0x{:08X} round {} ({})",
                ctx.r3.u32, cam, camok ? Load32(base, cam) : 0, view,
                camok ? LoadF(base, cam + 80) : 0.f, camok ? LoadF(base, cam + 84) : 0.f,
                camok ? LoadF(base, cam + 88) : 0.f, camok ? LoadF(base, cam + 428) : 0.f,
                LoadF(base, kTimeScale), Load32(base, kMatchPtr), live ? 1 : 0, why);
      }
    }
    if (!p.active && p.restore_cam) {
      if (std::chrono::steady_clock::now() > g_restore_until) {
        p.restore_cam = false;
      } else if (view == -1 && cam == p.game_cam && camok) {
        WriteCameraValues(ctx, base, cam, p.game_row, p.game_pos, p.game_fov);
        p.restore_cam = false;
        BD_INFO("[photo] game camera 0x{:08X} restored", cam);
      }
    }
    if (p.active && view == -1 && camok) {
      const auto now = std::chrono::steady_clock::now();
      const int32_t vw = int32_t(Load32(base, cam + 392)), vh = int32_t(Load32(base, cam + 396));
      const int area = (vw > 0 && vw < 16384 && vh > 0 && vh < 16384) ? vw * vh : 0;
      if (p.cam_lock && cam != p.cam_lock && now - p.lock_seen > std::chrono::milliseconds(500)) {
        BD_INFO("[photo] camera 0x{:08X} gone: picking the main camera again", p.cam_lock);
        p.cam_lock = 0;
        p.cam_cands.clear();
      }
      if (!p.cam_lock) {
        if (p.cam_cands.empty())
          p.cands_start = now;
        p.cam_cands[cam] = area;
        if (now - p.cands_start > std::chrono::milliseconds(150)) {
          for (const auto &[c, a] : p.cam_cands) {
            BD_INFO("[photo] camera candidate 0x{:08X} viewport area {}", c, a);
            if (!p.cam_lock || a > p.cam_cands[p.cam_lock])
              p.cam_lock = c;
          }
          p.lock_seen = now;
          BD_INFO("[photo] following camera 0x{:08X}", p.cam_lock);
        }
      }
      if (cam == p.cam_lock) {
        p.lock_seen = now;
        if (p.need_capture || !p.have_cam)
          CaptureGameCamera(base, cam);
        WriteCamera(ctx, base, cam);
      }
    }
    __imp__sub_8273BD00(ctx, base);
    return;
  }
  __imp__sub_8273BD00(ctx, base);
}

// ---- PRIDE-venue fighter reels (ufc_photo.h, src/venues.h): layers skipped while our reel plays ----
std::atomic<uint64_t> g_ufc_reel_start_ms{0};
std::atomic<uint64_t> g_ufc_reel_len_ms{0};
extern "C" __declspec(dllimport) unsigned long long __stdcall GetTickCount64(void);
REXCVAR_DEFINE_STRING(ufc3_reel_hide_layers,
                      "Chara0,Chara1,Chara2,Chara3,Chara0_Second,Chara1_Second,Chara2_Second,Chara3_Second,Chara1_Third,Chara2_Third,Chara3_Third,CharaTrans2,Items,ItemsAdd",
                      "ufc3",
                      "PRIDE-venue fighter reels: comma list of render layers skipped while a reel plays (the 3D characters, e.g. the ring announcer, draw after the Movie layer; trace 2026-11-13)");
REXCVAR_DEFINE_BOOL(ufc3_reel_trace_layers, false, "ufc3",
                    "PRIDE-venue fighter reels: log the render layers called while a reel plays (research)");
namespace {
bool ReelLayerSkip(uint8_t *base, uint32_t layer) {
  const uint64_t t0 = g_ufc_reel_start_ms.load(std::memory_order_relaxed);
  const uint64_t len = g_ufc_reel_len_ms.load(std::memory_order_relaxed);
  // len = movie length + stream start (src/venues.h BoutHideMs); 0 = the old fixed window (11.0 s reels, ~13.5 s measured)
  if (!t0 || GetTickCount64() - t0 > (len ? len : 14000)) return false;
  const bool trace = REXCVAR_GET(ufc3_reel_trace_layers);
  const std::string list = REXCVAR_GET(ufc3_reel_hide_layers);
  if (!trace && list.empty()) return false;
  const std::string name = LayerName(base, layer);
  bool skip = false;
  if (!list.empty() && !name.empty()) {
    std::stringstream ss(list);
    std::string item;
    while (std::getline(ss, item, ','))
      if (item == name) skip = true;
  }
  if (trace) {
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1) < 400)
      BD_INFO("[reel] layer 0x{:08X} '{}' t={} ms{}", layer, name, GetTickCount64() - t0, skip ? " SKIPPED" : "");
  }
  return skip;
}
}  // namespace

// Render layer runner (r3 = layer): skipped for the 2D layers while the HUD is hidden.
// ---- footage recorder (dev, venue movies: 2026-11-13) ----
// --ufc3_record_dir=<dir>: every ufc3_record_every-th presented frame between ufc3_record_start and +ufc3_record_secs
// seconds after boot is saved as <dir>/f<NNNNNN>.png at 1280x720 (box-filtered, display curve applied, PNG level 1),
// with the HUD's 2D layers hidden (ufc3_photo_hide_layers) unless ufc3_record_hud. Native renderer only; frames that
// arrive while the previous one is still being written are skipped (the file numbers count presented frames, so the
// gaps show). Off by default; no effect on play.
REXCVAR_DEFINE_STRING(ufc3_record_dir, "", "ufc3", "Dev: save presented frames (1280x720 PNG) into this folder");
REXCVAR_DEFINE_DOUBLE(ufc3_record_start, 0.0, "ufc3", "Dev: seconds after boot when ufc3_record_dir starts");
REXCVAR_DEFINE_DOUBLE(ufc3_record_secs, 60.0, "ufc3", "Dev: how many seconds ufc3_record_dir records");
REXCVAR_DEFINE_INT32(ufc3_record_every, 2, "ufc3", "Dev: record every Nth presented frame");
REXCVAR_DEFINE_BOOL(ufc3_record_hud, false, "ufc3", "Dev: keep the HUD in recorded frames");
namespace {
std::atomic<int> g_rec_inflight{0};
std::atomic<uint64_t> g_rec_frame{0};
const auto g_rec_t0 = std::chrono::steady_clock::now();

bool RecordingNow() {
  if (!g_ufc3_native || REXCVAR_GET(ufc3_record_dir).empty())
    return false;
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_rec_t0).count();
  return t >= REXCVAR_GET(ufc3_record_start) && t < REXCVAR_GET(ufc3_record_start) + REXCVAR_GET(ufc3_record_secs);
}

void SaveRecordFrame(const std::filesystem::path &path, uint32_t w, uint32_t h, int format, std::vector<uint8_t> &b) {
  if (format < 0 || !w || !h)
    return;
  constexpr uint32_t OW = 1280, OH = 720;
  static const auto lut = [] {
    std::array<uint8_t, 256> t{};
    for (int i = 0; i < 256; ++i)
      t[i] = To8(DisplayCurve(i / 255.0f));
    return t;
  }();
  auto px = [&](uint32_t x, uint32_t y, float o[3]) {
    const size_t i = size_t(y) * w + x;
    switch (format) {
    case 0: { const uint8_t *s = b.data() + i * 4; o[0] = lut[s[2]], o[1] = lut[s[1]], o[2] = lut[s[0]]; break; }
    case 1: { const uint8_t *s = b.data() + i * 4; o[0] = lut[s[0]], o[1] = lut[s[1]], o[2] = lut[s[2]]; break; }
    case 2: { uint16_t c[3]; std::memcpy(c, b.data() + i * 8, 6);
              for (int k = 0; k < 3; ++k) o[k] = To8(DisplayCurve(HalfToFloat(c[k]))); break; }
    default: { uint16_t c[3]; std::memcpy(c, b.data() + i * 8, 6);
               for (int k = 0; k < 3; ++k) o[k] = To8(DisplayCurve(c[k] / 65535.0f)); break; }
    }
  };
  std::vector<uint8_t> rgb(size_t(OW) * OH * 3);
  for (uint32_t y = 0; y < OH; ++y) {
    const uint32_t y0 = y * h / OH, y1 = std::max(y0 + 1, (y + 1) * h / OH);
    for (uint32_t x = 0; x < OW; ++x) {
      const uint32_t x0 = x * w / OW, x1 = std::max(x0 + 1, (x + 1) * w / OW);
      float acc[3] = {0, 0, 0}, v[3];
      int n = 0;
      for (uint32_t yy = y0; yy < y1; yy += std::max(1u, (y1 - y0) / 2))
        for (uint32_t xx = x0; xx < x1; xx += std::max(1u, (x1 - x0) / 2)) {
          px(xx, yy, v);
          acc[0] += v[0], acc[1] += v[1], acc[2] += v[2];
          ++n;
        }
      uint8_t *o = rgb.data() + (size_t(y) * OW + x) * 3;
      for (int k = 0; k < 3; ++k) o[k] = uint8_t(std::min(255.0f, acc[k] / n + 0.5f));
    }
  }
  b.clear();
  b.shrink_to_fit();
  size_t len = 0;
  void *png = tdefl_write_image_to_png_file_in_memory_ex(rgb.data(), int(OW), int(OH), 3, int(OW * 3), &len, 1,
                                                          MZ_FALSE, nullptr, 0, nullptr, 0);
  if (png && len) {
    std::ofstream f(path, std::ios::binary);
    f.write(static_cast<const char *>(png), std::streamsize(len));
  }
  if (png)
    mz_free(png);
}

// Called once per frame from the layer runner hook (the first layer of a frame, name "First").
void RecordTick() {
  const uint64_t n = g_rec_frame.fetch_add(1);
  if (!RecordingNow() || n % uint64_t(std::max(1, REXCVAR_GET(ufc3_record_every))) || g_rec_inflight.load() >= 3)
    return;
  const std::filesystem::path dir(REXCVAR_GET(ufc3_record_dir));
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::filesystem::path path = dir / fmt::format("f{:06d}.png", n);
  ++g_rec_inflight;
  const bool queued = bd::gpu::UfcRequestScreenshot([path](uint32_t w, uint32_t h, int format, std::vector<uint8_t> &&bytes) {
    std::thread([path, w, h, format, b = std::move(bytes)]() mutable {
      SaveRecordFrame(path, w, h, format, b);
      --g_rec_inflight;
    }).detach();
  });
  if (!queued)
    --g_rec_inflight;
}

// Layer-runner part of the recorder: tick once per frame (layer "First") and hide the HUD's 2D layers while recording.
// True = skip this layer (r3 zeroed).
bool RecordSkipLayer(PPCContext &ctx, uint8_t *base) {
  if (REXCVAR_GET(ufc3_record_dir).empty())
    return false;
  const std::string rname = LayerName(base, ctx.r3.u32);
  if (rname == "First")
    RecordTick();
  if (RecordingNow() && !REXCVAR_GET(ufc3_record_hud) && !rname.empty()) {
    static const std::vector<std::string> rhide = HideNames();
    if (std::find(rhide.begin(), rhide.end(), rname) != rhide.end()) {
      ctx.r3.u64 = 0;
      return true;
    }
  }
  return false;
}
}  // namespace

extern "C" REX_FUNC(sub_82767DE0) {
  if (ReelLayerSkip(base, ctx.r3.u32)) { ctx.r3.u64 = 0; return; }   // PRIDE-venue fighter reels (block above)
  if (RecordSkipLayer(ctx, base)) return;  // footage recorder (block above)
  if (Enabled()) {
    Photo &p = P();
    const bool trace = REXCVAR_GET(ufc3_photo_trace);
    if ((p.active && p.hud_hidden) || trace) {
      const std::string name = LayerName(base, ctx.r3.u32);
      if (trace) {
        static std::mutex m;
        static std::map<std::string, int> seen;
        std::lock_guard lock(m);
        if (seen[name]++ == 0)
          BD_INFO("[photo] layer 0x{:08X} name '{}'", ctx.r3.u32, name);
      }
      if (p.active && p.hud_hidden && !name.empty()) {
        static const std::vector<std::string> hide = HideNames();
        if (std::find(hide.begin(), hide.end(), name) != hide.end()) {
          ctx.r3.u64 = 0;
          return;
        }
      }
    }
  }
  __imp__sub_82767DE0(ctx, base);
}

// Scene events for ufc3_photo_auto (dev; and [photo] SCENE log lines). sub_829A3520 fills one fighter's record
// panel; it runs every frame while a panel is up (the select screen's stats too). An event = the first call
// after a 2 s gap, inside a match only: from the tale-of-the-tape builder (return 0x829A9878 / 0x829A988C) =
// "tott", from the fighter card (0x82990368: walkouts, corner intros, referee) = "card".
REX_EXTERN(__imp__sub_829A3520);
extern "C" REX_FUNC(sub_829A3520) {
  if (Dev()) {
    const uint32_t lr = uint32_t(ctx.lr);
    const bool tott = lr == 0x829A9878u || lr == 0x829A988Cu;
    const bool card = lr == 0x82990368u;
    if ((tott || card) && Load32(base, kMatchPtr) != 0) {
      static std::chrono::steady_clock::time_point last[2];
      const auto now = std::chrono::steady_clock::now();
      auto &l = last[tott ? 0 : 1];
      if (now - l > std::chrono::seconds(2))
        SceneEvent(tott ? "tott" : "card");
      l = now;
    }
  }
  __imp__sub_829A3520(ctx, base);
}

namespace bd::gpu {

std::string UfcPhotoOutDir() { return OutDir().string(); }

void UfcPhotoQueueCommand(const std::string &line) {
  std::lock_guard lock(g_queue_mutex);
  g_queued.push_back(line);
}

// Blink proof grabs: the next presented frame to `path` (PNG), as photo mode's own shot.
bool UfcPhotoShotTo(const std::string &path) {
  if (g_shot_busy.exchange(true))
    return false;
  const std::filesystem::path fp = U8Path(path);
  const bool queued = bd::gpu::UfcRequestScreenshot(
      [fp](uint32_t w, uint32_t h, int format, std::vector<uint8_t> &&bytes) {
        std::thread([fp, w, h, format, b = std::move(bytes)]() mutable {
          SavePng(fp, w, h, format, b);
          g_shot_busy.store(false);
        }).detach();
      });
  if (!queued)
    g_shot_busy.store(false);
  return queued;
}

bool UfcPhotoDrawHook() { return g_ufc3_native && REXCVAR_GET(ufc3_photo_mode) && REXCVAR_GET(ufc3_photo_dev); }

bool UfcPhotoOnDraw(uint32_t device_guest, uint32_t count, uint32_t start, int32_t base_vertex,
                    bool indexed, bool skinned, uint64_t vs_hash, uint64_t ps_hash) {
  if (!UfcPhotoDrawHook())
    return false;

  if (g_watch_ps_armed.load(std::memory_order_relaxed) && !g_watch_hit.load(std::memory_order_relaxed)) {
    std::lock_guard lock(g_watch_mutex);
    if (g_watch_kind == 1 && ps_hash == g_watch_ps && !g_watch_hit.load()) {
      g_watch_hit_at = std::chrono::steady_clock::now();
      g_watch_hit.store(true);
      BD_INFO("[photo] watch: pixel shader {:016X} drawn", ps_hash);
    }
  }
  if (skinned && g_hide_on.load(std::memory_order_relaxed)) {
    u32 d0 = 0, d1 = 0, stride = 0;
    if (SvrStreamInfo(device_guest, 0, d0, d1, stride)) {
      const uint32_t addr = d0 & ~0xFFFu;
      std::lock_guard lock(g_hide_mutex);
      for (const auto &r : g_hide_ranges)
        if (addr >= r.first && addr <= r.second)
          return true;
    }
  }
  // timed logs (ufc3_photo_bones_at): seconds after the first draw
  {
    static const std::vector<double> times = [] {
      std::vector<double> t;
      const std::string list = REXCVAR_GET(ufc3_photo_bones_at);
      size_t pos = 0;
      while (pos < list.size()) {
        size_t end = std::min(list.find(',', pos), list.size());
        const double v = std::atof(list.substr(pos, end - pos).c_str());
        if (v > 0) t.push_back(v);
        pos = end + 1;
      }
      std::sort(t.begin(), t.end());
      return t;
    }();
    if (!times.empty()) {
      static const auto start_time = std::chrono::steady_clock::now();
      static size_t next = 0;
      if (next < times.size() &&
          std::chrono::duration<double>(std::chrono::steady_clock::now() - start_time).count() >= times[next]) {
        ArmBones(fmt::format("t{:.0f}", times[next]));
        ++next;
      }
    }
  }
  if (g_neutral.load(std::memory_order_relaxed) && skinned) {
    static bool map_loaded = [] {
      const std::string &m = REXCVAR_GET(ufc3_photo_neutral_map);
      return !m.empty() && LoadNeutralMap(m);
    }();
    (void)map_loaded;
    std::lock_guard lock(g_neutral_mutex);
    auto it = g_neutral_map.find(count);
    if (it != g_neutral_map.end()) {
      if (uint8_t *dev = bd::mem::try_at<uint8_t>(device_guest)) {
        uint8_t *head = dev + 0x780 + (74 + 3 * it->second.head) * 16;
        for (int slot : it->second.slots)
          if (slot >= 0 && slot < 21 && slot != it->second.head)
            std::memcpy(dev + 0x780 + (74 + 3 * slot) * 16, head, 48);
      }
    }
  }
  if (skinned && !REXCVAR_GET(ufc3_pose_rec).empty())
    PoseRecordDraw(device_guest, count, vs_hash, SvrFrameIndex());
  if (indexed && g_iso_on.load(std::memory_order_relaxed)) {
    std::lock_guard lock(g_iso_mutex);
    const bool listed = std::find(g_iso_counts.begin(), g_iso_counts.end(), count) != g_iso_counts.end();
    if (listed == g_iso_exclude)
      return true;
  }
  const int st = g_bone_state.load(std::memory_order_relaxed);
  if (st == 0)
    return false;
  std::lock_guard lock(g_bone_mutex);
  const uint64_t frame = SvrFrameIndex();
  if (g_bone_state.load() == 1) {
    // start at the next frame boundary
    if (!g_bone_frame) {
      g_bone_frame = frame + 1;
      return false;
    }
    if (frame < g_bone_frame)
      return false;
    g_bone_path = OutDir() / fmt::format("facebones_{:02d}_{}.txt", ++g_bone_count, g_bone_label);
    g_bone_file = std::fopen(g_bone_path.string().c_str(), "w");
    g_bone_draws = 0;
    g_bone_state.store(2);
    if (g_bone_file)
      std::fprintf(g_bone_file,
                   "# ufc3 face-bone log v1, label %s, frame %llu. Per skinned draw: 'draw' line, then "
                   "c50-c52 and c74-c136 (VS float constants, x y z w).\n",
                   g_bone_label.c_str(), (unsigned long long)frame);
  }
  if (frame > g_bone_frame) {
    FinishBonesLocked();
    g_bone_frame = 0;
    return false;
  }
  if (!g_bone_file || !skinned)
    return false;
  const uint8_t *dev = bd::mem::try_at<const uint8_t>(device_guest);
  if (!dev)
    return false;
  auto tex = [&](uint32_t slot) { return bd::mem::load<be<u32>>(device_guest + 3198u * 4u + slot * 4u); };
  std::fprintf(g_bone_file, "draw %d count %u start %u base_vertex %d indexed %d vs %016llX ps %016llX t0 %08X t1 %08X\n",
               g_bone_draws++, count, start, base_vertex, int(indexed), (unsigned long long)vs_hash,
               (unsigned long long)ps_hash, uint32_t(tex(0)), uint32_t(tex(1)));
  for (u32 n = 0; n < 4; ++n) {
    u32 d0 = 0, d1 = 0, stride = 0;
    if (SvrStreamInfo(device_guest, n, d0, d1, stride))
      std::fprintf(g_bone_file, "stream %u fetch %08X %08X stride %u\n", n, d0, d1, stride);
  }
  auto creg = [&](int r) {
    float v[4];
    for (int i = 0; i < 4; ++i) {
      uint32_t w;
      std::memcpy(&w, dev + 0x780 + r * 16 + i * 4, 4);
      w = _byteswap_ulong(w);
      std::memcpy(&v[i], &w, 4);
    }
    std::fprintf(g_bone_file, "c%d %.6g %.6g %.6g %.6g\n", r, v[0], v[1], v[2], v[3]);
  };
  for (int r = 50; r <= 52; ++r)
    creg(r);
  for (int r = 74; r <= 136; ++r)
    creg(r);
  return false;
}

}  // namespace bd::gpu
