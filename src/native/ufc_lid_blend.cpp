// Lid runtime T3 (native renderer): see ufc_lid_blend.h. Data, sidecar format and the vertex maths live in
// ufc_lid_keys.h / .cpp (also built alone by tools/lid_runtime for the offline unit check).
#include "ufc_lid_blend.h"
#include "fighter_kit.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>

#include "core/logging.h"
#include "core/memory_helpers.h"
#include "gpu/device.h"
#include "gpu/format.h"
#include "gpu/resources.h"
#include "ufc_geometry.h"
#include "ufc_lid_keys.h"
#include "ufc_native.h"
#include "ufc_photo.h"
#include "ufc_resources.h"

REXCVAR_DEFINE_INT32(ufc3_lid_blend, 0, "ufc3",
                     "Native renderer, lid runtime (T3): fighter id whose eyelids are drawn from the open / half / "
                     "shut keys of its lidkeys sidecar, driven by the game's lid-bone pose (0 = off)");
REXCVAR_DEFINE_STRING(ufc3_lid_blend_more, "", "ufc3",
                      "Lid runtime: more fighter ids blended at the same time (comma separated; ufc3_lid_blend stays "
                      "the one the cameras, triggers and grabs follow)");
REXCVAR_DEFINE_STRING(ufc3_lid_blend_file, "", "ufc3",
                      "Lid runtime: lidkeys sidecar files, comma separated in the order ufc3_lid_blend, "
                      "ufc3_lid_blend_more (empty / missing entry = lidblend\\lidkeys_<id>.txt beside the exe)");
REXCVAR_DEFINE_BOOL(ufc3_lid_blend_log, false, "ufc3",
                    "Lid runtime: log the per-eye blend weight when it changes (and once a second)");
REXCVAR_DEFINE_INT32(ufc3_lid_blend_test, 0, "ufc3",
                     "Lid runtime dev bits: 1 no vertex-buffer writes, 2 no lid-slot matrix writes, 4 no normal / "
                     "tangent writes (positions only), 8 no position deltas (normals only)");
REXCVAR_DEFINE_INT32(ufc3_lid_blend_shots, 0, "ufc3",
                     "Lid runtime: up to this many automatic frame grabs at blinks (w rising past 0.5, peak, "
                     "falling past 0.5), into ufc3_photo_out");

namespace bd::gpu {
bool SvrStreamInfo(u32 device_guest, u32 n, u32 &dword0, u32 &dword1, u32 &stride);  // ufc_geometry.cpp
}  // namespace bd::gpu

namespace {

using namespace ufc_lid;

constexpr u32 kVsConstants = 0x780;  // D3DDevice vsFloatConstants
constexpr int kPalette = 74;         // bone palette: slot k = c74 + 3k .. c76 + 3k
constexpr int kSwellConst = 227;     // g_f4Swell
// fingerprint tolerances (pac units = cm): a built head's buffer is the pac x one uniform load scale
constexpr float kFitMedian = 0.01f;
constexpr float kFitMax = 0.05f;

struct Fighter {
  int id = 0;
  bool loaded = false;
  Sidecar s;
  // the game's signal of this fighter, last read (any instance): triggers and logs
  float w[4]{};
  u64 w_frame = 0;
  float logged[2] = {NAN, NAN};
  u64 log_frame = 0;
  bool view_ok = false;
  float eye[3]{}, fwd[3]{}, up[3]{};
  float swell[4]{};
  u64 swell_frame = 0, swell_log_frame = 0;
  std::vector<float> scales;  // load scales accepted so far (one per loaded copy of the model)
};

// One buffer seen with an index count some sidecar lists: ours (a fighter's piece) or not (sample kept to notice
// when the memory gets new content).
struct Inst {
  bool ours = false;
  int fighter = -1, piece = -1;
  u32 vb = 0, vb_size = 0, count = 0;
  Layout lay;
  bool normals = false;
  float scale = 1.0f;
  std::vector<u8> live, wrote;  // kLiveBytes per listed vertex
  bool has_wrote = false;
  float written[4] = {NAN, NAN, NAN, NAN};
  u64 frame_written = ~u64{0};
  std::vector<u8> sample;  // not ours: the first bytes of the buffer when rejected
  u64 vs_logged = 0;
};

// Per-frame lid signal by instance: keyed by the head bone's skinning matrix (two fighters, or the same fighter
// twice, have different ones); a sub-piece whose palette lacks a lid bone takes that bone's value from another
// sub-piece of the same head drawn earlier this frame (or last frame, nearest head).
struct Sig {
  float head[12]{};
  int fighter = -1;
  float w[4]{};
  bool have[4]{};
};

std::mutex g_mutex;
std::vector<Fighter> g_fighters;  // [0] = ufc3_lid_blend, then ufc3_lid_blend_more
std::vector<u32> g_counts;        // sorted index counts of every listed piece (fast reject)
std::map<u64, Inst> g_inst;       // (vb << 32) | index count
std::vector<Sig> g_sig, g_sig_prev;
u64 g_sig_frame = ~u64{0};
bool g_loaded = false;
std::atomic<bool> g_any{false};
std::atomic<int> g_mode{1};
std::atomic<float> g_forced{0.0f};
std::atomic<int> g_view_fighter{0};
std::atomic<int> g_test_bits{0};  // photo 'lidblend test <bits>', OR-ed with ufc3_lid_blend_test

// lid-slot constants overwritten for the current draw (ride_head), restored after it
struct SlotSave {
  u32 offset;
  u8 bytes[48];
};
std::vector<SlotSave> g_restore;
u32 g_restore_device = 0;
// the buffer written for the current draw (restored after it)
struct RestoreVb {
  u8 *vbp = nullptr;
  int fighter = -1, piece = -1;
  const Inst *inst = nullptr;
};
RestoreVb g_restore_vb;
std::atomic<bool> g_restore_pending{false};

// triggers / shots (primary fighter)
u64 g_trig_frame = 0;
int g_shots = 0;
float g_prev_side = 0;
bool g_rising_shot = false, g_peak_shot = false, g_armed = false;
float g_peak = 0;
int g_closed_frames = 0, g_open_frames = 0;
bool g_closed_logged = false;
std::atomic<bool> g_freeze_armed{false}, g_swell_armed{false};
bool g_freeze_ready = false;
int g_conflicts = 0, g_rejects_logged = 0, g_nosig_logged = 0;

std::vector<std::string> SplitList(const std::string &list) {
  std::vector<std::string> out;
  size_t pos = 0;
  while (pos <= list.size()) {
    const size_t end = std::min(list.find(',', pos), list.size());
    out.push_back(list.substr(pos, end - pos));
    pos = end + 1;
  }
  return out;
}

void ReadMat(const u8 *dev, int slot, float m[3][4]) {
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 4; ++c)
      m[r][c] = LoadBE(dev + kVsConstants + (kPalette + 3 * slot + r) * 16 + c * 4);
}

bool Inverse3x4(const float m[3][4], float o[3][4]) {
  const float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0],
              h = m[2][1], i = m[2][2];
  const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
  const float det = a * A + b * B + c * C;
  if (std::fabs(det) < 1e-12f)
    return false;
  const float inv = 1.0f / det;
  o[0][0] = A * inv, o[0][1] = -(b * i - c * h) * inv, o[0][2] = (b * f - c * e) * inv;
  o[1][0] = B * inv, o[1][1] = (a * i - c * g) * inv, o[1][2] = -(a * f - c * d) * inv;
  o[2][0] = C * inv, o[2][1] = -(a * h - b * g) * inv, o[2][2] = (a * e - b * d) * inv;
  for (int r = 0; r < 3; ++r)
    o[r][3] = -(o[r][0] * m[0][3] + o[r][1] * m[1][3] + o[r][2] * m[2][3]);
  return true;
}

void Mul3x4(const float a[3][4], const float b[3][4], float o[3][4]) {
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 4; ++c)
      o[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
    o[r][3] += a[r][3];
  }
}

void Xform(const float m[3][4], const float p[3], float o[3], bool point) {
  for (int r = 0; r < 3; ++r)
    o[r] = m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + (point ? m[r][3] : 0.0f);
}

void Shot(const char *what, float w) {
  if (g_shots >= REXCVAR_GET(ufc3_lid_blend_shots))
    return;
  const std::string path =
      (std::filesystem::path(bd::gpu::UfcPhotoOutDir()) /
       fmt::format("lidshot_{:03d}_{}_w{:.2f}_f{}.png", g_shots, what, w, bd::gpu::SvrFrameIndex()))
          .string();
  if (bd::gpu::UfcPhotoShotTo(path)) {
    ++g_shots;
    BD_INFO("[lid] shot {} (w {:.2f}, mode {}) -> {}", what, w, g_mode.load(), path);
  }
}

void LoadAll() {
  g_loaded = true;
  const int id = REXCVAR_GET(ufc3_lid_blend);
  std::vector<int> ids{id};
  for (const auto &e : SplitList(REXCVAR_GET(ufc3_lid_blend_more)))
    if (std::atoi(e.c_str()) > 0)
      ids.push_back(std::atoi(e.c_str()));
  const auto files = SplitList(REXCVAR_GET(ufc3_lid_blend_file));
  for (size_t i = 0; i < ids.size(); ++i) {
    Fighter f;
    f.id = ids[i];
    const std::string path = i < files.size() && !files[i].empty()
                                 ? files[i]
                                 : fmt::format("lidblend\\lidkeys_{}.txt", ids[i]);
    std::string err;
    if (!LoadSidecar(path, f.s, err)) {
      BD_WARN("[lid] fighter {}: {} -> NOT blended", ids[i], err);
    } else {
      f.loaded = true;
      size_t nv = 0;
      for (const auto &pc : f.s.pieces)
        nv += pc.verts.size();
      BD_INFO("[lid] fighter {} sidecar {} (manifest {}): {} keys at w{}{}{}, interp {}, drive {}, ride_head {}, "
              "{} identities ({} EA, {} donor, {} not in any piece), manifest pieces {} ({} without lid vertices), "
              "{} pieces used, {} vertex slots",
              ids[i], path, f.s.manifest_path, f.s.nkeys, f.s.keyw[0], f.s.nkeys > 1 ? fmt::format(" {}", f.s.keyw[1]) : "",
              f.s.nkeys > 2 ? fmt::format(" .. {}", f.s.keyw[f.s.nkeys - 1]) : "", f.s.quadratic ? "quadratic" : "linear",
              f.s.drive_lid ? "lid" : "eye", int(f.s.ride_head), f.s.keys.size(), f.s.ids_ea, f.s.ids_donor,
              f.s.ids_unused, f.s.manifest_pieces, f.s.manifest_dropped, f.s.pieces.size(), nv);
      for (const auto &pc : f.s.pieces) {
        BD_INFO("[lid]   piece {} count {} verts {}: {} lid vertices, slots head {} lids {} {} {} {}", pc.name,
                pc.index_count, pc.nverts, pc.verts.size(), pc.head_slot, pc.lid_slot[0], pc.lid_slot[1],
                pc.lid_slot[2], pc.lid_slot[3]);
        g_counts.push_back(pc.index_count);
      }
    }
    g_fighters.push_back(std::move(f));
  }
  std::sort(g_counts.begin(), g_counts.end());
  g_counts.erase(std::unique(g_counts.begin(), g_counts.end()), g_counts.end());
  g_any.store(!g_counts.empty());
}

// Stream-0 layout of the bound declaration: float3/4 position at +0, 10:11:11 normal / tangent (false = no usable
// position).
bool ReadLayout(u32 stride, Layout &lay, std::string &desc) {
  lay = {};
  lay.stride = stride;
  const auto *decl = bd::gpu::state().vertex_declaration;
  if (!decl || !decl->vertexElements) {
    desc = "no declaration";
    return false;
  }
  bool pos = false;
  for (u32 i = 0; i < decl->vertexElementCount; ++i) {
    const auto &e = decl->vertexElements[i];
    const u32 stream = u32(e.stream), offset = u32(e.offset), type = u32(e.type);
    if (stream != 0 || e.usageIndex != 0)
      continue;
    const auto usage = bd::gpu::D3DDeclUsage(e.usage);
    const bool packed = type == u32(bd::gpu::D3DDeclType::kDec3NAlt) ||
                        type == u32(bd::gpu::D3DDeclType::kDec3NAlt2) ||
                        type == u32(bd::gpu::D3DDeclType::kDhen3N);
    if (usage == bd::gpu::D3DDeclUsage::kPosition) {
      pos = offset == 0 && (type == u32(bd::gpu::D3DDeclType::kFloat3) || type == u32(bd::gpu::D3DDeclType::kFloat4));
      desc += fmt::format(" pos+{} type {:06X}", offset, type);
    } else if (usage == bd::gpu::D3DDeclUsage::kNormal) {
      desc += fmt::format(" nrm+{} type {:06X}", offset, type);
      if (packed && offset + 4 <= stride)
        lay.nrm = int(offset);
    } else if (usage == bd::gpu::D3DDeclUsage::kTangent) {
      desc += fmt::format(" tan+{} type {:06X}", offset, type);
      if (packed && offset + 4 <= stride)
        lay.tan = int(offset);
    }
  }
  return pos && stride >= 12;
}

// The lid signal for one instance this frame.
void Signal(Fighter &F, const Piece &pc, const u8 *dev, u64 frame, float bw[4], bool &have_head, float head[3][4]) {
  if (frame != g_sig_frame) {
    g_sig_frame = frame;
    g_sig_prev.swap(g_sig);
    g_sig.clear();
  }
  have_head = pc.head_slot >= 0;
  float flat[12]{};
  if (have_head) {
    ReadMat(dev, pc.head_slot, head);
    std::memcpy(flat, head, sizeof(flat));
  }
  const int fi = int(&F - g_fighters.data());
  Sig *sig = nullptr;
  if (have_head) {
    for (auto &x : g_sig)
      if (x.fighter == fi) {
        float d = 0;
        for (int k = 0; k < 12; ++k)
          d = std::max(d, std::fabs(x.head[k] - flat[k]));
        if (d < 1e-3f) {
          sig = &x;
          break;
        }
      }
    if (!sig) {
      g_sig.emplace_back();
      sig = &g_sig.back();
      std::memcpy(sig->head, flat, sizeof(flat));
      sig->fighter = fi;
    }
    float hinv[3][4];
    if (Inverse3x4(head, hinv)) {
      const u8 *hs = dev + kVsConstants + (kPalette + 3 * pc.head_slot) * 16;
      for (int b = 0; b < 4; ++b) {
        const int slot = pc.lid_slot[b];
        if (slot < 0 || sig->have[b])
          continue;
        const u8 *ls = dev + kVsConstants + (kPalette + 3 * slot) * 16;
        if (!std::memcmp(ls, hs, 48))  // carries the head's matrix (ridden by us or the game): no signal
          continue;
        float lid[3][4], rel[3][4], rv[3];
        ReadMat(dev, slot, lid);
        Mul3x4(hinv, lid, rel);
        RotVec(rel, rv);
        const float *c = F.s.closed[b];
        const float cc = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
        sig->w[b] = cc > 1e-6f ? (rv[0] * c[0] + rv[1] * c[1] + rv[2] * c[2]) / cc : 0.0f;
        sig->have[b] = true;
      }
    }
  }
  // Every piece of a head uses LAST frame's complete signal of that head (nearest head of this fighter): pieces whose
  // palette lacks a lid bone are drawn before the piece that carries it (7.0 / 8.0 before 9.0 / 10.0, run lidrt_a),
  // so mixing "this frame where known, last frame elsewhere" gave copies of one lid two weights for a frame (a tear
  // in motion). One frame of latency for all instead. This frame's value only when last frame has none (first sight).
  for (int b = 0; b < 4; ++b) {
    const Sig *best = nullptr;
    float bd = 1e9f;
    for (const auto &x : g_sig_prev) {
      if (x.fighter != fi || !x.have[b])
        continue;
      const float dx = x.head[3] - flat[3], dy = x.head[7] - flat[7], dz = x.head[11] - flat[11];
      const float d = have_head ? std::sqrt(dx * dx + dy * dy + dz * dz) : 0.0f;
      if (d < bd)
        bd = d, best = &x;
    }
    if (best && bd < 20.0f) {
      bw[b] = best->w[b];
    } else if (sig && sig->have[b]) {
      bw[b] = sig->w[b];
    } else {
      bw[b] = F.w[b];
      if (g_nosig_logged < 8) {
        ++g_nosig_logged;
        BD_WARN("[lid] fighter {} piece {}: no lid bone {} signal for this head this frame or last (using the "
                "fighter's last value {:.3f})",
                F.id, pc.name, b, F.w[b]);
      }
    }
  }
  std::copy(bw, bw + 4, F.w);
  F.w_frame = frame;
}

void Triggers(Fighter &F, u64 frame) {
  if (g_trig_frame == frame)
    return;
  g_trig_frame = frame;
  const float wmax = std::max(F.w[0], F.w[2]);
  if (g_freeze_armed.load(std::memory_order_relaxed)) {
    if (wmax < 0.3f)
      g_freeze_ready = true;
    else if (g_freeze_ready && wmax >= 0.5f) {
      g_freeze_armed.store(false);
      bd::gpu::UfcPhotoQueueCommand("enter");
      bd::gpu::UfcPhotoQueueCommand("freeze 1");
      BD_INFO("[lid] BLINK FREEZE f{} game w ltop {:.3f} llow {:.3f} rtop {:.3f} rlow {:.3f}", frame, F.w[0], F.w[1],
              F.w[2], F.w[3]);
    }
  }
  if (g_swell_armed.load(std::memory_order_relaxed) && F.swell_frame == frame &&
      std::max(std::fabs(F.swell[0]), std::fabs(F.swell[1])) > 0.05f) {
    g_swell_armed.store(false);
    bd::gpu::UfcPhotoQueueCommand("enter");
    bd::gpu::UfcPhotoQueueCommand("freeze 1");
    BD_INFO("[lid] SWELL FREEZE f{} c227 {:.3f} {:.3f} {:.3f} {:.3f} | game w ltop {:.3f} rtop {:.3f}", frame,
            F.swell[0], F.swell[1], F.swell[2], F.swell[3], F.w[0], F.w[2]);
  }
  if (wmax > 0.7f) {
    g_open_frames = 0;
    if (++g_closed_frames == 30 && !g_closed_logged) {
      g_closed_logged = true;
      BD_INFO("[lid] SUSTAINED CLOSE f{} game w ltop {:.3f} rtop {:.3f}", frame, F.w[0], F.w[2]);
    }
    if (g_closed_frames == 90)  // 1.5 s at 60 fps: a KO, not a flinch
      BD_INFO("[lid] LONG CLOSE f{} game w ltop {:.3f} llow {:.3f} rtop {:.3f} rlow {:.3f}", frame, F.w[0], F.w[1],
              F.w[2], F.w[3]);
  } else {
    g_closed_frames = 0;
    if (wmax < 0.3f && ++g_open_frames > 30)
      g_closed_logged = false;
  }
  if (REXCVAR_GET(ufc3_lid_blend_shots) > 0) {
    const float w = std::clamp(F.w[0], -0.25f, 1.0f);
    if (w < 0.3f)
      g_armed = true;
    if (g_armed && w >= 0.5f) {
      g_armed = false;
      Shot("rise", w);
      g_peak = w;
      g_peak_shot = false;
      g_rising_shot = true;
    } else if (g_rising_shot && !g_peak_shot && w < g_peak - 0.02f) {
      Shot("peak", g_peak);
      g_peak_shot = true;
    } else if (g_rising_shot && g_prev_side >= 0.5f && w < 0.5f) {
      Shot("fall", w);
      g_rising_shot = false;
    }
    g_peak = std::max(g_peak, w);
    g_prev_side = w;
  }
}

// First sight of a buffer (or new content): is it one of the listed pieces? Fills inst.
void Capture(Inst &inst, u32 device_guest, u32 vb, u32 vb_size, u32 stride, u32 count, const u8 *vbp) {
  inst = {};
  inst.vb = vb, inst.vb_size = vb_size, inst.count = count;
  const u32 nverts = stride ? vb_size / stride : 0;
  Layout lay;
  std::string desc;
  const bool lay_ok = ReadLayout(stride, lay, desc);
  float best_med = 1e9f;
  std::string best;
  for (size_t fi = 0; fi < g_fighters.size() && !inst.ours; ++fi) {
    Fighter &F = g_fighters[fi];
    if (!F.loaded)
      continue;
    for (size_t pi = 0; pi < F.s.pieces.size(); ++pi) {
      const Piece &pc = F.s.pieces[pi];
      if (pc.index_count != count || pc.nverts != nverts)
        continue;
      if (!lay_ok) {
        best = fmt::format("fighter {} piece {}: declaration{} has no float position at stream 0 +0", F.id, pc.name,
                           desc);
        continue;
      }
      std::vector<u8> live;
      CaptureLive(pc, lay, vbp, live);
      float scale, med, mx, p90;
      FitScale(F.s, pc, live, scale, med, mx, &p90, &F.scales);
      if (med < best_med) {
        best_med = med;
        best = fmt::format("fighter {} piece {}: rest median {:.4f} p90 {:.4f} max {:.4f} at scale {:.5f}", F.id,
                           pc.name, med, p90, mx, scale);
      }
      if (med > kFitMedian || mx > kFitMax) {
        // near miss: the whole stream-0 buffer to <photo out>/lidmiss_*.bin for offline study (the game changes
        // some fighters' head buffers at fight load)
        static int dumps = 0;
        if (med < 1.0f && dumps < 24) {
          ++dumps;
          const std::string path =
              (std::filesystem::path(bd::gpu::UfcPhotoOutDir()) /
               fmt::format("lidmiss_{}_{}_{:08X}_s{}_f{}.bin", F.id, pc.name, vb, stride, bd::gpu::SvrFrameIndex()))
                  .string();
          if (FILE *fp = std::fopen(path.c_str(), "wb")) {
            std::fwrite(vbp, 1, vb_size, fp);
            std::fclose(fp);
            BD_INFO("[lid] near miss dumped: {} ({} bytes)", path, vb_size);
          }
        }
        continue;
      }
      inst.ours = true;
      inst.fighter = int(fi);
      inst.piece = int(pi);
      inst.lay = lay;
      inst.scale = scale;
      if (std::find(F.scales.begin(), F.scales.end(), scale) == F.scales.end())
        F.scales.push_back(scale);
      inst.live = std::move(live);
      inst.normals = (lay.nrm >= 0 || lay.tan >= 0) && UnitNormals(pc, lay, inst.live);
      BD_INFO("[lid] fighter {} piece {} count {} verts {} vb {:08X} stride {}: {} lid verts, live = {:.5f} x "
              "sidecar open (file scale {:.5f}), rest median {:.5f} max {:.5f} cm; decl{}; normals {}",
              F.id, pc.name, count, nverts, vb, stride, pc.verts.size(), scale, F.s.scale, med, mx, desc,
              inst.normals ? (F.s.turn_normals ? "turned" : "kept (sidecar 'normals keep')") : (lay.nrm < 0 && lay.tan < 0 ? "none packed (positions only)"
                                                                      : "NOT unit length -> positions only"));
      break;
    }
  }
  if (!inst.ours) {
    inst.sample.assign(vbp, vbp + std::min<u32>(vb_size, 256));
    if (g_rejects_logged < 40) {
      ++g_rejects_logged;
      BD_INFO("[lid] vb {:08X} count {} verts {}: not a listed piece (closest: {})", vb, count, nverts,
              best.empty() ? "no piece with this vertex count" : best);
    }
  }
}

}  // namespace

namespace bd::gpu {

void UfcLidBlendArmBlinkFreeze() {
  std::lock_guard lock(g_mutex);
  g_freeze_ready = false;
  g_freeze_armed.store(true);
  BD_INFO("[lid] blink freeze armed");
}

void UfcLidBlendArmSwellFreeze() {
  g_swell_armed.store(true);
  BD_INFO("[lid] swell freeze armed");
}

void UfcLidBlendSetTest(int bits) {
  g_test_bits.store(bits);
  BD_INFO("[lid] test bits {} (1 no vertex writes, 2 no lid-slot writes, 4 positions only)", bits);
}

void UfcLidBlendViewFighter(int index) {
  g_view_fighter.store(index < 0 ? 0 : index);
  BD_INFO("[lid] lidcam follows fighter #{}", index);
}

void UfcLidBlendSetMode(int mode, float forced_w) {
  g_mode.store(mode);
  g_forced.store(forced_w);
  BD_INFO("[lid] mode {} (0 off, 1 game signal, 2 forced) w {:.2f}", mode, forced_w);
}

bool UfcLidBlendEyeView(float eye[3], float forward[3], float up[3]) {
  std::lock_guard lock(g_mutex);
  const size_t i = size_t(g_view_fighter.load());
  if (i >= g_fighters.size() || !g_fighters[i].view_ok)
    return false;
  std::memcpy(eye, g_fighters[i].eye, sizeof(float) * 3);
  std::memcpy(forward, g_fighters[i].fwd, sizeof(float) * 3);
  std::memcpy(up, g_fighters[i].up, sizeof(float) * 3);
  return true;
}

void UfcLidBlendAfterDraw(uint32_t device_guest) {
  if (!g_restore_pending.load(std::memory_order_relaxed))
    return;
  std::lock_guard lock(g_mutex);
  if (u8 *dev = bd::mem::try_at<u8>(g_restore_device ? g_restore_device : device_guest))
    for (const auto &r : g_restore)
      std::memcpy(dev + r.offset, r.bytes, 48);
  g_restore.clear();
  // the game's own vertex bytes back: guest memory holds our keyed lids only while this draw is recorded
  if (g_restore_vb.vbp) {
    const Piece &pc = g_fighters[size_t(g_restore_vb.fighter)].s.pieces[size_t(g_restore_vb.piece)];
    const Inst *inst = g_restore_vb.inst;
    for (size_t i = 0; i < pc.verts.size(); ++i) {
      u8 *v = g_restore_vb.vbp + size_t(pc.verts[i].local) * inst->lay.stride;
      const u8 *lv = inst->live.data() + i * kLiveBytes;
      std::memcpy(v + inst->lay.pos, lv, 12);
      if (inst->lay.nrm >= 0)
        std::memcpy(v + inst->lay.nrm, lv + 12, 4);
      if (inst->lay.tan >= 0)
        std::memcpy(v + inst->lay.tan, lv + 16, 4);
    }
    SvrInvalidateGeometry(inst->vb, inst->vb_size);
    g_restore_vb = {};
  }
  g_restore_pending.store(false);
}

void UfcLidBlendBeforeDraw(uint32_t device_guest, uint32_t index_count) {
  static const int id = REXCVAR_GET(ufc3_lid_blend);
  if (!id || !g_ufc3_native)
    return;
  std::lock_guard lock(g_mutex);
  if (!g_loaded)
    LoadAll();
  if (!g_any.load(std::memory_order_relaxed) ||
      !std::binary_search(g_counts.begin(), g_counts.end(), u32(index_count)))
    return;
  u32 d0 = 0, d1 = 0, stride = 0;
  if (!SvrStreamInfo(device_guest, 0, d0, d1, stride) || stride < 12)
    return;
  u8 *dev = bd::mem::try_at<u8>(device_guest);
  auto *memory = REX_KERNEL_MEMORY();
  if (!dev || !memory)
    return;
  const u32 vb = d0 & 0x1FFFFFFCu;
  const u32 vb_size = d1 & 0x03FFFFFCu;
  u8 *vbp = memory->TranslatePhysical<u8 *>(vb);
  if (!vbp || !vb_size)
    return;
  if (kit::NativeLids(vb)) return;
  const u64 key = (u64(vb) << 32) | index_count;
  Inst &inst = g_inst[key];
  bool fresh = inst.vb == 0;
  if (!fresh && !inst.ours) {
    // rejected before: still the same content?
    if (inst.vb_size == vb_size && inst.sample.size() <= vb_size &&
        !std::memcmp(vbp, inst.sample.data(), inst.sample.size()))
      return;
    fresh = true;
  }
  if (!fresh && inst.ours) {
    // the game rewrote the buffer (new model in this memory, a reload): take it again
    const Piece &pc = g_fighters[size_t(inst.fighter)].s.pieces[size_t(inst.piece)];
    std::vector<u8> now;
    CaptureLive(pc, inst.lay, vbp, now);
    if (inst.vb_size != vb_size || now != inst.live) {
      BD_INFO("[lid] fighter {} piece {} vb {:08X}: the game rewrote the buffer, taken again",
              g_fighters[size_t(inst.fighter)].id, pc.name, vb);
      fresh = true;
    }
  }
  if (fresh) {
    Capture(inst, device_guest, vb, vb_size, stride, index_count, vbp);
    if (!inst.ours)
      return;
  }
  Fighter &F = g_fighters[size_t(inst.fighter)];
  const Piece &pc = F.s.pieces[size_t(inst.piece)];
  const u64 frame = SvrFrameIndex();
  const int mode = g_mode.load(std::memory_order_relaxed);
  const int test = REXCVAR_GET(ufc3_lid_blend_test) | g_test_bits.load(std::memory_order_relaxed);

  // facts for the log: the vertex shader of each piece (the swell variant reads c227)
  if (const auto *vs = bd::gpu::state().vertex_shader; vs && vs->shaderCacheEntry) {
    const u64 h = u64(vs->shaderCacheEntry->hash);
    if (h != inst.vs_logged) {
      inst.vs_logged = h;
      BD_INFO("[lid] fighter {} piece {} vb {:08X} drawn with vs {:016X}", F.id, pc.name, vb, h);
    }
  }
  float sw[4];
  for (int c = 0; c < 4; ++c)
    sw[c] = LoadBE(dev + kVsConstants + kSwellConst * 16 + 4 * c);
  // c227.xy = the two swell arrays' weights this draw (.zw are other constants: 200, 9.856 seen)
  if (std::max(std::fabs(sw[0]), std::fabs(sw[1])) > 0.0f) {
    if (F.swell_log_frame + 60 < frame && (F.swell_log_frame = frame))
      BD_INFO("[lid] fighter {} piece {} f{}: swell c227 {:.3f} {:.3f} {:.3f} {:.3f}", F.id, pc.name, frame, sw[0],
              sw[1], sw[2], sw[3]);
    std::copy(sw, sw + 4, F.swell);
    F.swell_frame = frame;
  }

  float game[4];
  bool have_head = false;
  float head[3][4];
  Signal(F, pc, dev, frame, game, have_head, head);
  float bw[4];
  for (int b = 0; b < 4; ++b)
    bw[b] = mode == 2 ? g_forced.load(std::memory_order_relaxed) : mode == 0 ? 0.0f : game[b];

  // Guest memory keeps the game's own bytes between draws: the keyed lids are written just before this draw is
  // recorded and the live bytes go back right after it (UfcLidBlendAfterDraw). The game transforms head buffers in
  // place after their first draws (pac -> load scale at fight load, run lidrt_a): lids left written in memory were
  // scaled with them, baked in and then failed the fingerprint for the rest of the fight.
  bool any = false;
  for (int b = 0; b < 4; ++b)
    any = any || std::clamp(bw[b], F.s.wlo, F.s.whi) != 0.0f;
  if (any && !(test & 1)) {
    WriteVerts(F.s, pc, bw, inst.scale, inst.lay, inst.normals && F.s.turn_normals && !(test & 4), inst.live, vbp,
               inst.wrote,
               !(test & 8));
    SvrInvalidateGeometry(vb, vb_size);
    g_restore_vb = {vbp, inst.fighter, inst.piece, &inst};
    g_restore_device = device_guest;
    g_restore_pending.store(true);
  }
  // Stock-lid heads: the lid bones' slots carry Bip Head's matrix for this draw (the keys replace their skinning).
  if (F.s.ride_head && mode != 0 && !(test & 2) && pc.head_slot >= 0) {
    const u32 hs = kVsConstants + u32(kPalette + 3 * pc.head_slot) * 16;
    for (int b = 0; b < 4; ++b) {
      const int slot = pc.lid_slot[b];
      if (slot < 0 || slot == pc.head_slot)
        continue;
      const u32 ls = kVsConstants + u32(kPalette + 3 * slot) * 16;
      SlotSave save;
      save.offset = ls;
      std::memcpy(save.bytes, dev + ls, 48);
      g_restore.push_back(save);
      std::memmove(dev + ls, dev + hs, 48);
    }
    if (!g_restore.empty()) {
      g_restore_device = device_guest;
      g_restore_pending.store(true);
    }
  }
  // logs
  if (F.log_frame != frame) {
    F.log_frame = frame;
    if (REXCVAR_GET(ufc3_lid_blend_log) &&
        (frame % 60 == 0 || std::fabs(bw[0] - F.logged[0]) > 0.05f || std::fabs(bw[2] - F.logged[1]) > 0.05f ||
         std::isnan(F.logged[0]))) {
      F.logged[0] = bw[0];
      F.logged[1] = bw[2];
      BD_INFO("[lid] {} f{} mode {} piece {} w ltop {:.3f} llow {:.3f} rtop {:.3f} rlow {:.3f} | game {:.3f} {:.3f} "
              "{:.3f} {:.3f}",
              F.id, frame, mode, pc.name, bw[0], bw[1], bw[2], bw[3], game[0], game[1], game[2], game[3]);
    }
  }
  // eye view for photo-mode cameras (sidecar view x this buffer's scale, through the head matrix)
  if (have_head && F.s.have_view) {
    float c[3], f3[3], u3[3];
    for (int k = 0; k < 3; ++k)
      c[k] = F.s.view[k] * inst.scale, f3[k] = F.s.view[3 + k], u3[k] = F.s.view[6 + k];
    Xform(head, c, F.eye, true);
    Xform(head, f3, F.fwd, false);
    Xform(head, u3, F.up, false);
    F.view_ok = true;
  }
  if (inst.fighter == 0)
    Triggers(F, frame);
}

}  // namespace bd::gpu
