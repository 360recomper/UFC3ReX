#include "vt_gp_mode.h"
// ufc3 - attire picker on SELECT FIGHTER (FINDINGS-attire.md section 4).
//
// A fighter is loaded as code ID*100 + attire (0 = main, trunks_c; 1 = alternate,
// trunks_c2). sub_829A6EB0(select, side) decides the attire whenever a cursor
// lands on a fighter (called from sub_829A8EE8, which then loads the 3D preview
// via sub_8290A770 and the 2D render with that attire) and stores it at
// side+68; the match uses the same value. Stock exhibition only gives the
// alternate to the second fighter of a mirror match.
//
// In game: clicking the left stick (L3) flips the attire main <-> alt of the
// side whose cursor moved last. The choice is kept per side and fighter for the
// rest of the session, and sub_829A6EB0 applies it on top of the stock rule,
// so the fight (and a mirror match's other side) keeps it. The press is only
// queued by the pad hook (in bare_knuckle.h, which owns XamInputGetState); the
// select screen's own frame update (sub_829ABD80, vtable 0x82108DB0 slot 4)
// does the flip by calling sub_829A8EE8 again, so the 3D preview and 2D render
// reload at once. While that side's 3D preview is still loading, the press
// waits (and further presses are ignored). Online/lobby modes (+3504 = 3/4/5)
// keep the stock rule. Ports whose trunks_c2 is a copy of trunks_c show no change.
//
// More than two attires: <mods>/DAT/chara/attire_counts.txt lists "<id> <count>". A listed
// fighter cycles 0..count-1 on L3. The game itself only ever sees attire 0 or 1: a real attire 2
// in the fighter code crashed the walkout gear load at fight start (memcpy to NULL in sub_827A49E0,
// att3b runs). So side+68 and the code stay 0/1 and g_slot says which real attire each of the two
// stands for, per model id. Two different real attires in a mirror match take one engine value
// each. The loader (sub_82BD08A8) is steered by three mid-function hooks, stateless per call:
// it loads the real attire's _c/_c_b under the stock names and skips all the others, so memory
// stays one set. Unlisted fighters take the stock path untouched.

#pragma once
namespace ufc3_vt { inline bool Active(); }

#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <windows.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/filesystem.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>

#include "mod_pack.h"

REXCVAR_DEFINE_BOOL(ufc3_attire_trace, false, "ufc3", "Log attire picker calls ([attire] lines; debug)");
REXCVAR_DEFINE_BOOL(ufc3_attire_picker, true, "ufc3",
                    "L3 on SELECT FIGHTER switches attire (needs the mod pack marker; off without it whatever this says)");
REXCVAR_DEFINE_BOOL(ufc3_select_preview_trace, false, "ufc3", "Log the SELECT FIGHTER 3D preview slots ([selprev] lines; debug)");
REXCVAR_DEFINE_INT32(ufc3_select_caf_delay_ms, 1500, "ufc3",
                     "SELECT FIGHTER: ms a created fighter's 3D preview waits before its build starts (0 = stock, about 0.3 s). The build "
                     "cannot be cancelled, so flicking through the CAF category left the next fighter on its still picture until it finished.");
REXCVAR_DEFINE_STRING(ufc3_attire_test_pick, "", "ufc3",
                      "TEST ONLY (quick-fight proofs of extra attires): '<side>:<real attire 0-based>[,...]' = the first fighter "
                      "landed on that side starts on that real attire, as if L3 had been pressed (e.g. 0:2 = red in his third)");
REXCVAR_DEFINE_BOOL(ufc3_select_hints, true, "ufc3", "SELECT FIGHTER button legend also lists R3 bare knuckle (and L3 attire with ufc3_attire_picker)");

namespace ufc3_attire {

inline uint32_t Load32(uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return _byteswap_ulong(v);
}
inline void Store32(uint8_t* base, uint32_t addr, uint32_t v) {
  v = _byteswap_ulong(v);
  std::memcpy(base + addr, &v, 4);
}

// Select-screen layout (sub_829A6EB0 / sub_829A8EE8 / sub_8290A770).
constexpr uint32_t kSideObj[2] = {3448, 3452};  // side objects: +20 fighter index, +68 attire
constexpr uint32_t kMode = 3504;                // 3/4/5 = online/lobby modes
constexpr uint32_t kPreview = 4536;             // 3D preview manager; per side +side*96+52 = load state

inline bool OnlineMode(uint8_t* base, uint32_t select) {
  uint32_t m = Load32(base, select + kMode);
  return m == 3 || m == 4 || m == 5;
}

inline std::mutex g_mutex;
// quick_fight.h (test only): the real attire the select screen must land each side on (-1 = the player rule). A fight
// reuses the models the select screen already loaded, so a mirror match must be right from the first landing.
inline std::atomic<int> g_force_real[2] = {-1, -1};
inline std::unordered_map<uint32_t, uint32_t> g_pick[2];  // landed fighter ID -> attire, per side

// <mods>/DAT/chara/attire_counts.txt, one line per fighter: "<id> <count> [<colour hash> ...]".
// The hashes (hex, generic.ytx group 0x050C5D78: BLACK 17D6BE4C, OLIVE 17D6BE44...) name the
// trunks colour of attires 2, 3... for the fight caption; attires 0/1 keep the record's own.
struct AttireInfo {
  int count = 2;
  std::vector<uint32_t> colour;  // per extra attire (index 0 = attire 2)
};
inline const std::unordered_map<uint32_t, AttireInfo>& AttireTable() {
  static const std::unordered_map<uint32_t, AttireInfo> table = [] {
    std::unordered_map<uint32_t, AttireInfo> m;
    if (!ufc3_pack::Active()) return m;  // stock mode: two attires, as on the disc
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    if (mods.empty()) return m;
    std::ifstream f(pt6::input(rex::to_path(mods) / "DAT" / "chara" / "attire_counts.txt"));
    std::string line;
    while (std::getline(f, line)) {
      std::istringstream in(line);
      uint32_t id;
      int n;
      if (!(in >> id >> n) || n < 3 || n > 9) continue;
      AttireInfo a;
      a.count = n;
      std::string h;
      while (in >> h) a.colour.push_back(static_cast<uint32_t>(std::stoul(h, nullptr, 16)));
      m[id] = a;
    }
    REXLOG_INFO("[attire] {} fighters with more than 2 attires", m.size());
    return m;
  }();
  return table;
}
inline int AttireCount(uint32_t id) {
  auto it = AttireTable().find(id);
  return it == AttireTable().end() ? 2 : it->second.count;
}
inline uint32_t CheckedKit(uint32_t id, uint32_t real) {
  return real < 2 || real < uint32_t(AttireCount(id)) ? real : 0;
}
inline uint32_t ExtraColour(uint32_t id, uint32_t real) {  // 0 = not given
  auto it = AttireTable().find(id);
  if (it == AttireTable().end() || real < 2 || real - 2 >= it->second.colour.size()) return 0;
  return it->second.colour[real - 2];
}

// Last cursor landing per side: the select object and the grid entry sub_829A8EE8 got.
struct Landing {
  uint32_t select, entry;
};
inline Landing g_landing[2] = {};
inline std::atomic<int> g_last_side{0};
// SELECT FIGHTER with one pad: the screen side being picked now, as the stock input handler sub_829AA268 decides it.
// select +3480 counts from the PAD's side: 0 = that side, 1 = the other one (the COM pick after a confirm). The pad sits
// on screen side 1 when its corner is there: red under PRIDE rules (they swap the blocks), blue under UFC rules.
// Side object +0 = its pad (-1 = COM). Two pads or none: +3480 as it is. Above 1 = not known.
inline uint32_t ActiveSide(uint8_t* base, uint32_t select) {
  const uint32_t cur = Load32(base, select + 3480), o0 = Load32(base, select + kSideObj[0]), o1 = Load32(base, select + kSideObj[1]);
  const bool only1 = o0 && o1 && int32_t(Load32(base, o0)) < 0 && int32_t(Load32(base, o1)) >= 0;
  return only1 && cur <= 1 ? cur ^ 1 : cur;
}
// The screen side a press on this pad is for (as LB / RB, open_weight.h OnPad): two pads = its own side, one pad = ActiveSide.
// -1 = no side has a pad or +3480 is not known: the caller keeps its own rule.
inline int PadSide(uint8_t* base, uint32_t select, uint32_t user) {
  const uint32_t o0 = Load32(base, select + kSideObj[0]), o1 = Load32(base, select + kSideObj[1]);
  const int32_t p0 = o0 ? int32_t(Load32(base, o0)) : -1, p1 = o1 ? int32_t(Load32(base, o1)) : -1;
  if (p0 >= 0 && p1 >= 0 && p0 != p1) return p0 == int32_t(user) ? 0 : p1 == int32_t(user) ? 1 : -1;
  if (p0 < 0 && p1 < 0) return -1;
  const uint32_t cur = ActiveSide(base, select);
  return cur <= 1 ? int(cur) : -1;
}
inline std::atomic<uint32_t> g_side_id[2] = {};  // the model id the 3D preview last got (+20 of the side object is a list index)
inline std::atomic<uint32_t> g_real[2] = {};     // the real attire on each side
struct Slot {
  uint8_t real[2] = {0, 1};  // engine attire -> real attire
};
inline std::unordered_map<uint32_t, Slot> g_slot;  // by model id, under g_mutex
inline uint32_t RealAttire(uint32_t id, uint32_t engine) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_slot.find(id);
  return it == g_slot.end() ? engine : it->second.real[engine & 1];
}

// Select 3D preview trace (SELECT-PREVIEW-FROZEN): per side, the preview manager's slot
// (mgr + side*96 + 52: +0 state, +4 reload, +8 entry, +12 pending, +20 model, +32 id, +52 attire,
// +56 fade, +84 shown, +92 ready), its queued request (mgr + side*24 + 4) and the side object.
// One line whenever any of it changes.
inline void TracePreview(uint8_t* base, uint32_t select) {
  static uint32_t last[2][24] = {};
  static uint64_t frame = 0;
  ++frame;
  uint32_t mgr = Load32(base, select + kPreview);
  if (!mgr) return;
  for (int sd = 0; sd < 2; ++sd) {
    uint32_t sb = mgr + sd * 96 + 52, q = mgr + sd * 24 + 4;
    uint32_t obj = Load32(base, select + kSideObj[sd]);
    uint32_t model = Load32(base, sb + 20);
    uint32_t speed = model ? Load32(base, model + 11732) : 0;
    uint32_t v[24] = {Load32(base, sb), Load32(base, sb + 4), Load32(base, sb + 8), Load32(base, sb + 12), model,
                      Load32(base, sb + 28), Load32(base, sb + 32), Load32(base, sb + 52), Load32(base, sb + 56),
                      Load32(base, sb + 84), Load32(base, sb + 92), speed, Load32(base, q), Load32(base, q + 4),
                      Load32(base, q + 8), Load32(base, mgr + 292), Load32(base, mgr + 296),
                      obj ? Load32(base, obj + 20) : 0, obj ? Load32(base, obj + 1588) : 0, obj ? Load32(base, obj + 1592) : 0,
                      obj ? Load32(base, obj + 28) : 0, obj ? Load32(base, obj + 32) : 0, obj ? Load32(base, obj + 64) : 0,
                      Load32(base, select + 208)};
    if (std::memcmp(v, last[sd], sizeof(v)) == 0) continue;
    std::memcpy(last[sd], v, sizeof(v));
    float sp;
    std::memcpy(&sp, &speed, 4);
    REXLOG_INFO("[selprev] f{} side {} st {} rel {} cur {:08X} pend {:08X} model {:08X} vis {} id {} att {} fade {} shown {} "
                "ready {} speed {:.3f} | q {} {:08X} {} | mgr292 {} 296 {} | obj idx {} 1588 {} 1592 {} 28 {} 32 {} 64 {} | sel208 {}",
                frame, sd, v[0], v[1], v[2], v[3], v[4], v[5], static_cast<int32_t>(v[6]), v[7], v[8], v[9], v[10], sp, v[12],
                v[13], static_cast<int32_t>(v[14]), v[15], v[16], v[17], v[18], v[19], v[20], v[21], v[22], v[23]);
  }
}

// SELECT-PREVIEW-FROZEN: a created fighter (preview id 1200-1239) is built on the CPU once its preview slot leaves state 0,
// and that build cannot be stopped: a later landing waits in state 11 until it is done, showing the next fighter's still
// picture (looks like a 3D model frozen on its first frame) for seconds. Stock waits a 10-tick countdown (+24) in state 0
// before starting a load; for CAF entries keep that countdown up until the cursor has rested ufc3_select_caf_delay_ms, so a
// flick through the CAF category never starts a build. Select frame hook, after the preview update.
struct CafWait {
  uint32_t pend = 0;
  uint64_t since = 0;
};
inline CafWait g_caf_wait[2];
inline void DelayCafBuild(uint8_t* base, uint32_t select) {
  int ms = REXCVAR_GET(ufc3_select_caf_delay_ms);
  uint32_t mgr = Load32(base, select + kPreview);
  if (!mgr || ms <= 0) return;
  uint64_t now = GetTickCount64();
  for (int sd = 0; sd < 2; ++sd) {
    uint32_t sb = mgr + sd * 96 + 52;
    uint32_t st = Load32(base, sb), pend = Load32(base, sb + 12), id = Load32(base, sb + 32);
    CafWait& w = g_caf_wait[sd];
    if (st != 0 || !pend || id < 1200 || id >= 1240) {
      w.pend = 0;
      continue;
    }
    if (w.pend != pend) w = {pend, now};
    if (now - w.since < static_cast<uint64_t>(ms) && static_cast<int32_t>(Load32(base, sb + 24)) < 4) Store32(base, sb + 24, 4);
  }
}

inline std::atomic<uint64_t> g_select_tick{0};  // last frame of the select screen
inline std::atomic<bool> g_select_online{false};  // that screen is an online/lobby one
inline void (*g_on_preview_ready)(PPCContext& ctx, uint8_t* base, int side) = nullptr;  // bare_knuckle.h: re-hide gloves
inline uint32_t g_prev_state[2] = {0, 0};
inline std::atomic<uint32_t> g_pad{0};
inline std::atomic<int> g_pending{0};           // L3 presses not applied yet (applied together once the preview is idle)

// Pad hook (bare_knuckle.h, XamInputGetState): queue an L3 press while the
// select screen runs.
inline void OnPad(uint32_t user, uint16_t buttons) {
  if (!REXCVAR_GET(ufc3_attire_picker) || !ufc3_pack::Active()) return;
  static bool held[4] = {};
  bool l3 = (buttons & 0x0040) != 0;  // XINPUT_GAMEPAD_LEFT_THUMB
  bool pressed = l3 && !held[user & 3];
  held[user & 3] = l3;
  if (!pressed) return;
  if (GetTickCount64() - g_select_tick.load(std::memory_order_relaxed) > 500) return;
  g_pad.store(user);
  int n = ++g_pending;
  if (REXCVAR_GET(ufc3_attire_trace)) REXLOG_INFO("[attire] L3 (pad {}), side {}, {} queued", user, g_last_side.load(), n);
}

}  // namespace ufc3_attire

REX_EXTERN(__imp__sub_829A6EB0);
REX_EXTERN(__imp__sub_829A8EE8);
REX_EXTERN(__imp__sub_829ABD80);
REX_EXTERN(__imp__sub_8290A770);

// Fight caption ("Trunks  VELASQUEZ OLIVE"): the fighter record's gear block, 24 bytes per attire at +0x80,
// whose first three words are the trunks colour names. With an extra attire behind an engine value the
// record's words for that value are swapped for the real attire's while it is picked. The record lives
// in the table legacy_roster.h builds; its save copy-back runs between CaptionsForSave(false) and (true),
// so the save never keeps a swapped caption.
namespace ufc3_attire {
constexpr uint32_t kFighterDb = 0x83576FC8, kTableHeader = 16, kRecordSize = 276, kGear = 0x80;
struct Caption {
  uint32_t rec = 0;
  uint32_t orig[2][3] = {};
  uint32_t want[2][3] = {};
  bool on = false;
};
inline std::unordered_map<uint32_t, Caption> g_caption;  // by record id, under g_mutex
inline uint32_t FindRecord(uint8_t* base, uint32_t id) {
  uint32_t db = Load32(base, kFighterDb);
  if (!db) return 0;
  uint32_t table = Load32(base, db);
  if (!table) return 0;
  uint32_t n = Load32(base, table);
  for (uint32_t i = 0; i < n && i < 2048; ++i) {
    uint32_t rec = table + kTableHeader + i * kRecordSize;
    if ((Load32(base, rec) >> 16) == id) return rec;
  }
  return 0;
}
// attire_counts.txt and g_slot go by model. A fighter in his second weight class is another record (1000-1199) with the
// same model, e.g. Wanderlei's PRIDE look 319 is 1021 on the UFC list: the record id gave him 2 attires (v1.4.0).
inline uint32_t ModelOf(uint8_t* base, uint32_t id) {
  if (id < 1000 || id >= 1200) return id;
  const uint32_t rec = FindRecord(base, id);
  const uint32_t look = rec ? Load32(base, rec + 4) >> 16 : 0;
  return look && look < 1000 ? look : id;
}
inline void WriteCaption(uint8_t* base, const Caption& c, bool want) {
  for (int e = 0; e < 2; ++e)
    for (int w = 0; w < 3; ++w) Store32(base, c.rec + kGear + 24 * e + 4 * w, want ? c.want[e][w] : c.orig[e][w]);
}
// Under g_mutex: the slot of `model`, worn by record `id`, changed.
inline void UpdateCaption(uint8_t* base, uint32_t id, uint32_t model, const Slot& slot) {
  uint32_t rec = FindRecord(base, id);
  if (!rec) return;
  Caption& c = g_caption[id];
  if (c.rec != rec || !c.on) {  // first time, or the table was rebuilt: take the record as it is now
    c.rec = rec;
    for (int e = 0; e < 2; ++e)
      for (int w = 0; w < 3; ++w) c.orig[e][w] = Load32(base, rec + kGear + 24 * e + 4 * w);
  }
  for (int e = 0; e < 2; ++e) {
    uint32_t real = slot.real[e];
    for (int w = 0; w < 3; ++w) c.want[e][w] = real < 2 ? c.orig[real][w] : 0;
    if (real >= 2) {
      uint32_t colour = ExtraColour(model, real);
      c.want[e][0] = colour ? colour : c.orig[e][0];
    }
  }
  c.on = true;
  WriteCaption(base, c, true);
  if (REXCVAR_GET(ufc3_attire_trace))
    REXLOG_INFO("[attire] caption id {} rec {:08X}: engine 0 = {:08X}, engine 1 = {:08X}", id, rec, c.want[0][0], c.want[1][0]);
}
// A select screen outside exhibition (career, event, title...: select flag +4516 = 0 gives attire 0 by the
// stock rule) must not inherit an extra attire: every slot back to engine = real, captions back.
inline void ResetSlots(uint8_t* base, const char* why) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_slot.empty() && g_caption.empty()) return;
  for (auto& [id, c] : g_caption)
    if (c.on && c.rec && (Load32(base, c.rec) >> 16) == id) WriteCaption(base, c, false);
  g_caption.clear();
  g_slot.clear();
  g_real[0] = g_real[1] = 0;
  REXLOG_INFO("[attire] extra attires reset ({})", why);
}
// quick_fight.h (attire_red/blue 2+, test only): engine attire `engine` of model `id` stands for `real`, as if picked
// with L3. A listed fighter only (false = not listed / no such attire, nothing changed); the code keeps engine 0/1.
// `id` is the corner code's id.
inline bool ForceExtra(uint8_t* base, uint32_t id, uint32_t engine, uint32_t real) {
  const uint32_t model = ModelOf(base, id);
  if (AttireCount(model) <= 2 || real >= static_cast<uint32_t>(AttireCount(model))) {
    REXLOG_WARN("[attire] forced extra: id {} has no attire {} (attire_counts.txt), engine {} left as is", id, real, engine);
    return false;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  auto& slot = g_slot[model];
  slot.real[engine & 1] = static_cast<uint8_t>(real);
  UpdateCaption(base, id, model, slot);
  REXLOG_INFO("[attire] forced extra: id {} engine {} -> real {}", id, engine & 1, real);
  return true;
}
// legacy_roster.h, around its save copy-back: originals out, then ours back.
inline void CaptionsForSave(uint8_t* base, bool after) {
  std::lock_guard<std::mutex> lock(g_mutex);
  for (auto& [id, c] : g_caption)
    if (c.on && c.rec && (Load32(base, c.rec) >> 16) == id) WriteCaption(base, c, after);
}
}  // namespace ufc3_attire

// 3D preview load (preview, side, entry, id, other id, attire, ...): the model id AttireCount needs,
// and what this engine attire stands for from now on. Runs right after sub_829A6EB0 on the same landing.
extern "C" REX_FUNC(sub_8290A770) {
  uint32_t mgr = ctx.r3.u32, side = ctx.r4.u32 ? 1 : 0, id = ctx.r6.u32, engine = ctx.r8.u32 & 1;
  uint32_t sb = mgr + side * 96 + 52;
  uint32_t st = ufc3_attire::Load32(base, sb);
  uint32_t rel = ufc3_attire::Load32(base, sb + 4);
  uint32_t cur_id = ufc3_attire::Load32(base, sb + 32);
  uint32_t norm_id = (id >= 1500 && id < 2000) ? (id - 1500) : id;
  if (REXCVAR_GET(ufc3_select_preview_trace))
    REXLOG_INFO("[selprev] load side {} entry {:08X} id {} other {} attire {} r9 {} lr {:08X} st {}", side, ctx.r5.u32, ctx.r6.s32,
                ctx.r7.s32, ctx.r8.s32, ctx.r9.s32, static_cast<uint32_t>(ctx.lr), st);
  const uint32_t model = ufc3_attire::ModelOf(base, id);
  ufc3_attire::g_side_id[side].store(model);
  bool slot_changed = false;
  if (ufc3_attire::AttireCount(model) > 2) {
    const uint32_t real = ufc3_attire::CheckedKit(model, ufc3_attire::g_real[side].load());
    std::lock_guard<std::mutex> lock(ufc3_attire::g_mutex);
    auto& slot = ufc3_attire::g_slot[model];
    slot_changed = slot.real[engine] != real;
    slot.real[engine] = static_cast<uint8_t>(real);
    ufc3_attire::UpdateCaption(base, id, model, slot);
  }
  if (st == 0 || st == 6) {
    // sub_8290A0A0 loads directly into sb without clearing the queued request (mgr + side*24 + 4); a stale
    // q->valid == 1 left by a just-finished cancel would overwrite this fresh load on the next sub_8290A830 tick.
    ufc3_attire::Store32(base, mgr + side * 24 + 4, 0);
    // In state 6, sub_8290A0A0 early-returns if cur_entry == entry && old_attire == attire: invalidate old_attire
    // when an extra-attire slot changed, when an in-place list rebuild reused the entry address for a different id,
    // or when a teardown (rel != 0) was already armed. Never write 0xFFFFFFFF in states 1..5.
    if (st == 6 && (slot_changed || cur_id != norm_id || rel != 0))
      ufc3_attire::Store32(base, sb + 52, 0xFFFFFFFFu);
  }
  __imp__sub_8290A770(ctx, base);
}

// Attire for (select, side): the stock rule, then the player's pick for that
// fighter on that side.
namespace ufc3_ow {
inline bool Tournament(uint8_t* base);
inline bool Exhibition(uint8_t* base);
inline bool CrossClass();
}
namespace ufc3_attire {
inline bool GrandPrix(uint8_t* base) {
  return ufc3_ow::Tournament(base) && ufc3_pack::Active() && REXCVAR_GET(ufc3_attire_picker);
}
// GP rows change index across classes. Keep drafts by fighter ID and pin confirmed
// picks for this bracket independently of the next select screen and corner.
inline std::unordered_map<uint32_t, uint32_t> g_gpDraft[2];
// Side +16 is the confirmed ID and stays -1 while browsing. sub_829A8EE8
// already loaded the hovered row's +396 into r31 before its attire call.
// Keep that exact ID for L3, independent of screen side, class or row order.
inline uint32_t g_cursorId[2]{};
inline uint32_t LandId(uint32_t side, uint32_t lr, uint32_t rowId) {
  return g_cursorId[side] = lr == 0x829A8F58 && rowId < 9999 ? rowId : 0;
}
struct GpChoice { uint32_t model, real; };
inline std::unordered_map<uint32_t, GpChoice> g_gpChoices;
inline uint32_t g_gpTour = 0;
inline void BeginBracket(uint8_t* base, uint32_t tour) {
  ResetSlots(base, "new GP");
  std::lock_guard lock(g_mutex);
  g_gpTour = tour;
  g_gpChoices.clear();
  g_cursorId[0] = g_cursorId[1] = 0;
  for (auto& draft : g_gpDraft) draft.clear();
  g_pending.store(0);
  for (auto& real : g_real) real.store(0);
}
// Under g_mutex. Reopening a bracket entrant also redraws its passive opponent.
inline uint32_t GpSaved(uint32_t id) {
  auto it = g_gpChoices.find(id);
  return it == g_gpChoices.end() ? 0 : it->second.real;
}
inline void ConfirmGp(uint32_t tour, uint32_t side, uint32_t id) {
  std::lock_guard lock(g_mutex);
  if (!tour || tour != g_gpTour || side > 1) return;
  const auto& draft = g_gpDraft[side];
  const uint32_t model = g_side_id[side].load();
  const uint32_t real = CheckedKit(model, draft.count(id) ? draft.at(id) : GpSaved(id));
  // Include the primary kit. Otherwise stock forces blue to attire 1.
  g_gpChoices[id] = {model, real};
  // Both cursors can have a look selected before either side confirms.
  // Keep only the opposite cursor's current draft. Discard old hover history.
  g_gpDraft[side].clear();
  auto& other = g_gpDraft[side ^ 1];
  const auto hovered = g_cursorId[side ^ 1];
  for (auto it = other.begin(); it != other.end();) {
    if (hovered && hovered != id && it->first == hovered) ++it;
    else it = other.erase(it);
  }
  g_pending.store(0);
  REXLOG_INFO("[gp-attire] confirmed id {} model {} real {}", id, model, real);
}
uint32_t FieldKit(uint32_t tour,uint32_t id){
  std::lock_guard lock(g_mutex);
  return tour && tour==g_gpTour ? GpSaved(id) : 0;
}
inline void ApplyGp(uint8_t* base, uint32_t tour) {
  if (!GrandPrix(base) || !tour) return;
  std::lock_guard lock(g_mutex);
  if (tour != g_gpTour) return;
  constexpr uint32_t red = 0x83541FE0, stride = 20712;
  if (Load32(base, red)/100 == Load32(base, red+stride)/100) return;
  for (uint32_t corner : {red, red+stride}) {
    // sub_8231FFB0 supplies ID * 100 + corner, and may reverse the two fighters.
    const uint32_t code = Load32(base, corner), id = code / 100;
    // Match gp_reader::add's record ranges. Alternate IDs must resolve to a
    // standard model, but the bracket and corner still use the record ID.
    if (!id || code % 100 > 1 || (id >= 1200 && (id < 1300 || id > 1314))) continue;
    if (id >= 1000 && id < 1200) {
      const uint32_t rec = FindRecord(base, id);
      const uint32_t look = rec ? Load32(base, rec + 4) >> 16 : 0;
      if (!look || look >= 1000) continue;
    }
    auto it = g_gpChoices.find(id);
    // Auto-filled or random entrant with no confirmed choice gets primary in either corner.
    const GpChoice kit = it == g_gpChoices.end() ? GpChoice{id, 0} : it->second;
    const auto [model, real] = kit;
    const uint32_t engine = real ? 1 : 0;
    if (real >= uint32_t(AttireCount(model))) continue;
    if (AttireCount(model) > 2) {
      auto& slot = g_slot[model];
      slot.real[engine] = uint8_t(real);
      UpdateCaption(base, id, model, slot);
    }
    if(id==344 && real==1 && ::ufc3_rickson_pair(base)){Store32(base,corner,34500);continue;}
    Store32(base, corner, id*100 + engine);
    REXLOG_INFO("[gp-attire] bout code {} -> {} real {}", code, id*100 + engine, real);
  }
}
}  // namespace ufc3_attire

extern "C" REX_FUNC(sub_829A6EB0) {
  uint32_t select = ctx.r3.u32, side = ctx.r4.u32 ? 1 : 0;
  const uint32_t caller = uint32_t(ctx.lr), rowId = ctx.r31.u32;
  __imp__sub_829A6EB0(ctx, base);
  const bool gp = ufc3_attire::GrandPrix(base);
  ufc3_attire::g_cursorId[side] = 0;
  if (!gp && ufc3_attire::Load32(base, select + 4516) == 0) {
    ufc3_attire::ResetSlots(base, "select screen outside exhibition");
    return;
  }
  if (ufc3_attire::OnlineMode(base, select)) {
    ufc3_attire::ResetSlots(base, "online select screen");
    return;
  }
  uint32_t obj = ufc3_attire::Load32(base, select + ufc3_attire::kSideObj[side]);
  const uint32_t id = ufc3_attire::LandId(side, caller, rowId);
  const uint32_t stock = ctx.r3.u32;
  if (!id) {
    ufc3_attire::g_real[side].store(stock);
    return;
  }
  const uint32_t other = side ^ 1, oobj = ufc3_attire::Load32(base, select + ufc3_attire::kSideObj[other]);
  const bool mirror = !gp && oobj && ufc3_attire::g_landing[other].select == select &&
                      ufc3_attire::g_cursorId[other] == id;
  uint32_t real = stock;
  // Stock 829A6F20 compares +20 indices. Across classes, apply its mirror
  // rule by identity, retaining the mode 1 and category 4 exceptions.
  if (!gp && ufc3_ow::CrossClass() && ufc3_ow::Exhibition(base) && ufc3_pack::Active() &&
      REXCVAR_GET(ufc3_attire_picker) &&
      ufc3_attire::Load32(base, select + ufc3_attire::kMode) != 1)
    real = mirror && ufc3_attire::Load32(base, obj + 40) != 4 && !ufc3_attire::Load32(base, oobj + 68);
  {
    std::lock_guard<std::mutex> lock(ufc3_attire::g_mutex);
    static bool test_done[2] = {false, false};  // ufc3_attire_test_pick: once per side, on its first landing
    const std::string& tp = REXCVAR_GET(ufc3_attire_test_pick);
    if (!test_done[side] && !tp.empty()) {
      test_done[side] = true;
      std::istringstream in(tp);
      std::string tok;
      while (std::getline(in, tok, ','))
        if (tok.size() == 3 && tok[1] == ':' && tok[0] - '0' == static_cast<int>(side) && tok[2] >= '0' && tok[2] <= '8') {
          (gp ? ufc3_attire::g_gpDraft : ufc3_attire::g_pick)[side][id] = static_cast<uint32_t>(tok[2] - '0');
          REXLOG_INFO("[attire] test pick: side {} fighter {} -> real {}", side, id, tok[2] - '0');
        }
    }
    auto& picks = (gp ? ufc3_attire::g_gpDraft : ufc3_attire::g_pick)[side];
    auto it = picks.find(id);
    if (it != picks.end()) real = it->second;
    else if (gp) real = ufc3_attire::GpSaved(id);
    if (ufc3_attire::g_force_real[side].load() >= 0) real = static_cast<uint32_t>(ufc3_attire::g_force_real[side].load());
  }
  const uint32_t model = ufc3_attire::ModelOf(base, id);
  real = ufc3_attire::CheckedKit(model, real);
  uint32_t attire = real ? 1 : 0;  // what the game sees
  const bool same_model = !gp && oobj && ufc3_attire::g_landing[other].select == select &&
                          ufc3_attire::ModelOf(base, ufc3_attire::g_cursorId[other]) == model;
  if (same_model && (real >= 2 || ufc3_attire::g_real[other].load() >= 2) &&
      ufc3_attire::Load32(base, oobj + 68) == attire && ufc3_attire::g_real[other].load() != real)
    attire ^= 1;
  ufc3_attire::g_real[side].store(real);
  if (gp || attire != stock) {
    ufc3_attire::Store32(base, obj + 68, attire);
    ctx.r3.u64 = attire;
  }
  if (REXCVAR_GET(ufc3_attire_trace))
    REXLOG_INFO("[attire] side {} fighter {} stock {} -> real {} engine {} (mode {}, flag {})", side, id, stock, real, attire,
                ufc3_attire::Load32(base, select + ufc3_attire::kMode), ufc3_attire::Load32(base, select + 4516));
}

// Cursor landed on a fighter (select, entry, side): remember it; a landing that
// isn't the screen's first-frame load of both sides marks the active side.
namespace ufc3_ow {
inline uint32_t LandingSlot(uint8_t* base, uint32_t select, uint32_t side, uint32_t lr, uint32_t addr);  // open_weight.h
}
extern "C" REX_FUNC(sub_829A8EE8) {
  uint32_t side = ctx.r5.u32 ? 1 : 0;
  uint32_t lr = static_cast<uint32_t>(ctx.lr);
  ctx.r4.u64 = ufc3_ow::LandingSlot(base, ctx.r3.u32, side, lr, ctx.r4.u32);
  if (REXCVAR_GET(ufc3_select_preview_trace)) REXLOG_INFO("[selprev] landing side {} list {:08X} lr {:08X}", side, ctx.r4.u32, lr);
  ufc3_attire::g_landing[side] = {ctx.r3.u32, ctx.r4.u32};
  if (lr < 0x829ABD80 || lr >= 0x829ABFD8) ufc3_attire::g_last_side.store(static_cast<int>(side));
  __imp__sub_829A8EE8(ctx, base);
}

#include "open_weight.h"  // LB / RB weight class flip per side (uses the landing / last side above)

// Select screen frame update: apply a queued L3 press once that side's 3D
// preview is idle (load state 0 or 6, as in sub_8290A770).
extern "C" REX_FUNC(sub_829ABD80) {
  uint32_t select = ctx.r3.u32;
  __imp__sub_829ABD80(ctx, base);
  uint64_t now = GetTickCount64();
  ufc3_attire::g_select_tick.store(now, std::memory_order_relaxed);
  ufc3_attire::DelayCafBuild(base, select);
  if (REXCVAR_GET(ufc3_select_preview_trace)) ufc3_attire::TracePreview(base, select);
  ufc3_attire::g_select_online.store(ufc3_attire::OnlineMode(base, select), std::memory_order_relaxed);
  ufc3_ow::OnFrame(ctx, base, select);
  // A 3D preview that finished loading after R3 kept the gloves it was built with: redo the hands then.
  if (uint32_t pv = ufc3_attire::Load32(base, select + ufc3_attire::kPreview)) {
    for (int sd = 0; sd < 2; ++sd) {
      uint32_t st = ufc3_attire::Load32(base, pv + sd * 96 + 52);
      bool idle = st == 0 || st == 6, was_idle = ufc3_attire::g_prev_state[sd] == 0 || ufc3_attire::g_prev_state[sd] == 6;
      if (idle && !was_idle && ufc3_attire::g_on_preview_ready) ufc3_attire::g_on_preview_ready(ctx, base, sd);
      ufc3_attire::g_prev_state[sd] = st;
    }
  }
  int pending = ufc3_attire::g_pending.load();
  if (!pending) return;
  int side = ufc3_attire::g_last_side.load();
  const bool gp = ufc3_attire::GrandPrix(base);
  if (gp) {
    // The other side shows a passive opponent, which can be the last landing.
    side = -1;
    for (int sd = 0; sd < 2; ++sd)
      if (uint32_t ob = ufc3_attire::Load32(base, select + ufc3_attire::kSideObj[sd]);
          ob && ufc3_attire::Load32(base, ob) == ufc3_attire::g_pad.load()) side = sd;
    if (side < 0) { ufc3_attire::g_pending.fetch_sub(pending); return; }
  } else if (const int own = ufc3_attire::PadSide(base, select, ufc3_attire::g_pad.load()); own >= 0) {
    side = own;  // before any cursor move the last landing was side 0, the other fighter's when the pad is on side 1
    const uint32_t so = ufc3_attire::Load32(base, select + ufc3_attire::kSideObj[side]);
    if (so && ufc3_attire::Load32(base, so + 24) == 3) { ufc3_attire::g_pending.fetch_sub(pending); return; }  // READY: no change
  }
  if (uint32_t sobj = ufc3_attire::Load32(base, select + ufc3_attire::kSideObj[side]);
      !gp && sobj && ufc3_attire::Load32(base, sobj + 24) == 3) {  // confirmed side (1-pad moved to opponent): follow the stock active side
    uint32_t active = ufc3_attire::ActiveSide(base, select);
    if (active <= 1 && static_cast<int>(active) != side && ufc3_attire::g_landing[active].select == select)
      side = static_cast<int>(active);
  }
  ufc3_attire::Landing landing = ufc3_attire::g_landing[side];
  if (landing.select != select || ufc3_attire::OnlineMode(base, select)) {  // another screen: the presses were for it
    if (REXCVAR_GET(ufc3_attire_trace))
      REXLOG_INFO("[attire] {} presses dropped (side {}, landing {:08X}, select {:08X})", pending, side, landing.select, select);
    ufc3_attire::g_pending.fetch_sub(pending);
    return;
  }
  uint32_t preview = ufc3_attire::Load32(base, select + ufc3_attire::kPreview);
  auto slot_idle = [&](int sd) {
    if (!preview) return true;
    uint32_t sb = preview + sd * 96 + 52;
    uint32_t st = ufc3_attire::Load32(base, sb);
    uint32_t rel = ufc3_attire::Load32(base, sb + 4);
    uint32_t pend = ufc3_attire::Load32(base, sb + 12);
    uint32_t qv = ufc3_attire::Load32(base, preview + sd * 24 + 4);
    return qv == 0 && rel == 0 && (st == 6 || (st == 0 && pend == 0));
  };
  uint32_t obj = ufc3_attire::Load32(base, select + ufc3_attire::kSideObj[side]);
  if (!obj || !slot_idle(side) || !slot_idle(side ^ 1) ||
      ufc3_attire::Load32(base, obj + 4) != 0 || ufc3_attire::Load32(base, obj + 76) != 0)
    return;  // preview still busy or cursor still scrolling to a new slot: keep them queued

  const uint32_t id = ufc3_attire::g_cursorId[side];
  uint32_t model_id = ufc3_attire::g_side_id[side].load();
  if (!id || model_id == 9999) {  // Random slot has no 3D fighter attire to flip
    ufc3_attire::g_pending.fetch_sub(pending);
    return;
  }
  uint32_t count = static_cast<uint32_t>(ufc3_attire::AttireCount(model_id));
  uint32_t next = (ufc3_attire::g_real[side].load() + static_cast<uint32_t>(pending)) % count;
  ufc3_attire::g_pending.fetch_sub(pending);
  {
    std::lock_guard<std::mutex> lock(ufc3_attire::g_mutex);
    (gp ? ufc3_attire::g_gpDraft : ufc3_attire::g_pick)[side][id] = next;
  }
  PPCContext c = ctx;  // own registers; the callee's frame goes below the caller's r1
  c.r3.u64 = select;
  c.r4.u64 = landing.entry;
  c.r5.u64 = static_cast<uint64_t>(side);
  __imp__sub_829A8EE8(c, base);  // the original, not the hook above: the landing stays as it was
  REXLOG_INFO("[attire] pick side {} fighter {} -> {} ({} presses)", side, id, next, pending);

  // Mirror match: the other side's preview still shows the stock rule's answer
  // from its own landing, while the match keeps the two apart by itself. If that
  // side holds the same fighter without a pick of its own, re-run its landing so
  // the stock rule sees this side's new attire.
  int other = 1 - side;
  ufc3_attire::Landing ol = ufc3_attire::g_landing[other];
  uint32_t oobj = ufc3_attire::Load32(base, select + ufc3_attire::kSideObj[other]);
  bool picked;
  {
    std::lock_guard<std::mutex> lock(ufc3_attire::g_mutex);
    picked = ufc3_attire::g_pick[other].count(id) != 0;
  }
  if (!gp && ol.select == select && oobj && ufc3_attire::g_cursorId[other] == id &&
      ufc3_attire::g_side_id[other].load() == model_id && !picked) {
    c = ctx;
    c.r3.u64 = select;
    c.r4.u64 = ol.entry;
    c.r5.u64 = static_cast<uint64_t>(other);
    __imp__sub_829A8EE8(c, base);
    REXLOG_INFO("[attire] mirror side {} fighter {} -> real {} engine {}", other, id, ufc3_attire::g_real[other].load(), ufc3_attire::Load32(base, oobj + 68));
  }
}

// 2D select picture (r4 side, r5/r6 id, r7 attire): fgt_NNN_0v with v = attire + 2 x glove. Real attire
// n >= 2 reads v = 4(n-1) + 2 x glove: _04/_06, _08/_10... Listed fighters only.
REX_EXTERN(__imp__sub_8290C658);
extern "C" REX_FUNC(sub_8290C658) {
  uint32_t side = ctx.r4.u32 ? 1 : 0;
  if (ufc3_attire::AttireCount(ctx.r6.u32) > 2) {
    uint32_t real = ufc3_attire::g_real[side].load();
    if (REXCVAR_GET(ufc3_attire_trace)) REXLOG_INFO("[attire] picture side {} id {} engine {} real {}", side, ctx.r6.s32, ctx.r7.s32, real);
    ctx.r7.u64 = real < 2 ? real : 4 * (real - 1);
  }
  __imp__sub_8290C658(ctx, base);
}

// Loader: +24 code, +28 id, +32 attire.
namespace ufc3_attire {
constexpr int kMaxFmt = 10;
inline std::atomic<uint32_t> g_fmt{0};
inline bool Listed(uint8_t* mem, uint32_t loader) {
  uint32_t id = Load32(mem, loader + 28);
  return id < 1000 && AttireCount(id) > 2;
}
inline uint32_t LoaderReal(uint8_t* mem, uint32_t loader) {
  return RealAttire(Load32(mem, loader + 28), Load32(mem, loader + 24) % 100);
}
// The real attire each loader last loaded textures for (attire_shoes.h: the fighter body built from it shows
// that attire's shoes or not). Listed fighters only; others fall back to LoaderReal.
inline std::unordered_map<uint32_t, uint8_t> g_loader_real;  // under g_mutex
inline void NoteLoad(uint32_t loader, uint32_t real) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_loader_real[loader] = static_cast<uint8_t>(real);
}
inline uint32_t LoadedReal(uint8_t* mem, uint32_t loader) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_loader_real.find(loader);
    if (it != g_loader_real.end() && Load32(mem, loader + 28) < 1000) return it->second;
  }
  return LoaderReal(mem, loader);
}
// Guest strings, built once: per attire k >= 2, "%03d_trunks_c{k+1}" then "%03d_trunks_c_b{k+1}".
inline uint32_t Formats(uint8_t* mem) {
  uint32_t f = g_fmt.load();
  if (f) return f;
  uint32_t n = REX_KERNEL_MEMORY()->SystemHeapAlloc(40 * kMaxFmt);
  if (!n) return 0;
  std::memset(mem + n, 0, 40 * kMaxFmt);
  for (int k = 2; k < kMaxFmt; ++k) {
    std::snprintf(reinterpret_cast<char*>(mem + n + 40 * k), 20, "%%03d_trunks_c%d", k + 1);
    std::snprintf(reinterpret_cast<char*>(mem + n + 40 * k + 20), 20, "%%03d_trunks_c_b%d", k + 1);
  }
  uint32_t want = 0;
  if (g_fmt.compare_exchange_strong(want, n)) return n;
  REX_KERNEL_MEMORY()->SystemHeapFree(n);
  return want;
}
}  // namespace ufc3_attire

// 0x82BD0C30 (lwz r9,32(r31)): the real attire picks the path: 0 the main one, anything else the alternate one.
#include "native/fighter_kit.h"
void ufc3_attire_load_begin(PPCRegister& r31) {
  namespace at = ufc3_attire;
  uint8_t* mem = REX_KERNEL_MEMORY()->virtual_membase();
  const uint32_t code=at::Load32(mem,r31.u32+24);
  const uint32_t model=at::Load32(mem,r31.u32+28);
  uint32_t real = at::LoaderReal(mem, r31.u32);
  bd::gpu::kit::Loaded(mem,r31.u32,code/100,model,real);
  if (!at::Listed(mem, r31.u32)) return;
  at::NoteLoad(r31.u32, real);
  at::Store32(mem, r31.u32 + 32, real ? 1 : 0);
}

// 0x82BD0CA4 (li r6,0, after li r7,2 / addi r8,r1,192): the skip list = every attire but the real one.
// The buffer is per thread: the call that reads it returns before anything else on this thread does.
void ufc3_attire_load_skip(PPCRegister& r7, PPCRegister& r8, PPCRegister& r31) {
  namespace at = ufc3_attire;
  uint8_t* mem = REX_KERNEL_MEMORY()->virtual_membase();
  if (!at::Listed(mem, r31.u32)) return;
  uint32_t id = at::Load32(mem, r31.u32 + 28);
  int count = at::AttireCount(id);
  thread_local uint32_t buf = 0;
  if (!buf) buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(32 * at::kMaxFmt);
  if (!buf) return;
  int real = static_cast<int>(at::LoaderReal(mem, r31.u32));
  uint32_t out = 0;
  for (int k = 0; k < count && k < at::kMaxFmt; ++k) {
    if (k == real) continue;
    char a[17] = {}, b[17] = {};
    if (k == 0) {
      std::snprintf(a, 17, "%03u_trunks_c", id);
      std::snprintf(b, 17, "%03u_trunks_c_b", id);
    } else if (k == 1) {
      std::snprintf(a, 17, "%03u_trunks_c2", id);
      std::snprintf(b, 17, "%03u_trunks_c_b2", id);
    } else {
      std::snprintf(a, 17, "%03u_trunks_c%d", id, k + 1);
      std::snprintf(b, 17, "%03u_trunks_c_b%d", id, k + 1);
    }
    std::memcpy(mem + buf + 16 * out++, a, 16);
    std::memcpy(mem + buf + 16 * out++, b, 16);
  }
  r7.u64 = out;
  r8.u64 = buf;
  if (REXCVAR_GET(ufc3_attire_trace))
    REXLOG_INFO("[attire] load id {} code {} real {} (of {}), {} names skipped", id, at::Load32(mem, r31.u32 + 24), real, count, out);
}

namespace ufc3_attire {
// Trace: the shorts textures the load just put in the fighter's texture list (+2372). List: +4 entries
// {handle, texture}, +8 count; a handle resolves through the table at [0x833C82FC]+8 = {begin, ?, end},
// 8 bytes per handle {handle, texture}; a texture's name is at +16 (sub_82758DE8).
inline std::string LoadedShorts(uint8_t* mem, uint32_t loader) {
  auto ok = [](uint32_t a) { return a >= 0x10000 && a < 0xE0000000u; };
  std::string out;
  uint32_t list = Load32(mem, loader + 2372);
  if (!ok(list)) return "?";
  uint32_t arr = Load32(mem, list + 4), n = Load32(mem, list + 8);
  uint32_t tbl = Load32(mem, 0x833C82FC);
  if (!ok(arr) || n > 4096 || !ok(tbl)) return "?";
  uint32_t begin = Load32(mem, tbl + 8), end = Load32(mem, tbl + 16);
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t h = Load32(mem, arr + 8 * i), idx = h & 0xFFFF;
    if (!ok(begin) || begin + idx * 8 + 8 > end || Load32(mem, begin + idx * 8) != h) continue;
    uint32_t tex = Load32(mem, begin + idx * 8 + 4);
    if (!ok(tex)) continue;
    char name[17] = {};
    std::memcpy(name, mem + tex + 16, 16);
    if (std::strstr(name, "_trunks_c")) out += std::string(out.empty() ? "" : " ") + name;
  }
  return out;
}
}  // namespace ufc3_attire

// 0x82BD0CC0 (lwz r9,28(r31), then stw r29,176 / stw r30,184): the names renamed to _c/_c_b.
void ufc3_attire_load_rename(PPCRegister& r29, PPCRegister& r30, PPCRegister& r31) {
  namespace at = ufc3_attire;
  uint8_t* mem = REX_KERNEL_MEMORY()->virtual_membase();
  if (!at::Listed(mem, r31.u32)) return;
  if (REXCVAR_GET(ufc3_attire_trace))
    REXLOG_INFO("[attire] loaded id {} code {}: {}", at::Load32(mem, r31.u32 + 28), at::Load32(mem, r31.u32 + 24),
                at::LoadedShorts(mem, r31.u32));
  uint32_t n = at::LoaderReal(mem, r31.u32);
  if (n < 2 || n >= at::kMaxFmt) return;
  uint32_t f = at::Formats(mem);
  if (!f) return;
  r29.u64 = f + 40 * n;
  r30.u64 = f + 40 * n + 20;
}

// SELECT FIGHTER legend: add L3 and R3, and LB / RB WEIGHT CLASS while open weight splits the screen (open_weight.h).
// sub_829669B0(bar, nav) rebuilds the UTF-16BE string at bar+20132 (128 chars, button tags count) when the page or screen changes, then sets it through
// vtable+124 with index 3. It runs every frame, so "already has our tag" is the normal way out.
// Exe only: the legend table and its labels are data files, and this update has no new mod pack.
REX_EXTERN(__imp__sub_829669B0);
namespace ufc3_attire {
// Another screen's extra legend pieces (game_menus.h: "<&Triangle_Y>CUSTOM RULES  " on MATCH OPTIONS); nullptr = none.
inline const char* (*g_legend_extra)(uint32_t nav) = nullptr;
// Our tags: the stock legend text ends where the first of them starts (a rebuilt legend has none).
inline const char* const kLegendTags[] = {"<&L1_LB>", "<&L3_LS>", "<&R3_RS>", "<&Triangle_Y>", "VALE TUDO   "};
// Put `add` after the stock legend text in bar+20132 and set it (vtable+124, index 3), unless it is already there.
inline void LegendAppend(PPCContext& ctx, uint8_t* base, uint32_t bar, uint32_t nav, const std::vector<const char*>& pieces) {
  constexpr uint32_t kText = 20132, kMax = 128;
  uint32_t str = bar + kText, len = 0;
  auto at = [&](uint32_t i) { return static_cast<uint16_t>((base[str + i * 2] << 8) | base[str + i * 2 + 1]); };
  while (len < kMax && at(len)) ++len;
  if (len == kMax) return;
  auto has = [&](uint32_t i, const char* t, uint32_t n) {
    uint32_t j = 0;
    while (j < n && i + j < len && at(i + j) == static_cast<uint8_t>(t[j])) ++j;
    return j == n;
  };
  uint32_t stock = len;
  for (uint32_t i = 0; i < len && stock == len; ++i)
    for (const char* t : kLegendTags)
      if (has(i, t, uint32_t(std::strlen(t)))) { stock = i; break; }
  std::string add;   // each piece that still fits
  for (const char* p : pieces)
    if (p && stock + add.size() + std::strlen(p) + 1 <= kMax) add += p;
  if (len - stock == add.size() && has(stock, add.c_str(), uint32_t(add.size()))) return;  // already ours
  if (REXCVAR_GET(ufc3_attire_trace) || ufc3_ow::Trace())
    REXLOG_INFO("[attire] legend nav {} page {} stock {} +{} '{}'", nav, Load32(base, bar + 20128), stock, add.size(), add);
  for (uint32_t i = 0; i <= add.size(); ++i) {
    base[str + (stock + i) * 2] = 0;
    base[str + (stock + i) * 2 + 1] = i < add.size() ? static_cast<uint8_t>(add[i]) : 0;
  }
  PPCContext saved = ctx;
  ctx.r3.u64 = bar;
  ctx.r4.u64 = 3;
  ctx.r5.u64 = str;
  uint32_t vtable = Load32(base, bar);
  ctx.ctr.u64 = Load32(base, vtable + 124);
  REX_CALL_INDIRECT_FUNC(ctx.ctr.u32);
  ctx = saved;
}
}  // namespace ufc3_attire
extern "C" REX_FUNC(sub_829669B0) {
  uint32_t bar = ctx.r3.u32, nav = ctx.r4.u32 & 0xFF;
  __imp__sub_829669B0(ctx, base);
  if (ufc3_attire::g_legend_extra) {
    if (const char* extra = ufc3_attire::g_legend_extra(nav)) {
      ufc3_attire::LegendAppend(ctx, base, bar, nav, {extra});
      return;
    }
  }
  if (GetTickCount64() - ufc3_attire::g_select_tick.load(std::memory_order_relaxed) > 500) return;
  ufc3_ow_plate::g_nav = int(nav);  // the class plates show only under the screen's own legend
  if (nav != 17) return;  // 17 = SELECT FIGHTER; 19 = venue screen, where the select frame still ticks
  if (ufc3_attire::g_select_online.load(std::memory_order_relaxed)) return;
  const bool hints = REXCVAR_GET(ufc3_select_hints) && ufc3_pack::Active();  // L3 / R3 need the pack; open weight doesn't
  const bool ow = ufc3_ow_plate::g_cls[0] >= 0;
  if (!hints && !ow) return;
  const bool picker = REXCVAR_GET(ufc3_attire_picker);
  // Our pieces in order, each starting with its button tag; open weight's LB / RB only while the screen is split.
  const char* pieces[3] = {ow ? "<&L1_LB><&R1_RB>WEIGHT CLASS  " : nullptr, hints && picker ? "<&L3_LS>ATTIRE  " : nullptr,
                           hints && !ufc3_vt::Active() && !ufc3_vt_gp::Active() ? "<&R3_RS>BARE KNUCKLE  " : nullptr};
  ufc3_attire::LegendAppend(ctx, base, bar, nav, {pieces[0], pieces[1], pieces[2]});
}
