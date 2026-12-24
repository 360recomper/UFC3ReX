// ufc3 - per-fighter CPU strike choice (owner 11-22: an AI-controlled legend must throw his signature strikes, about as
// often as Fedor's overhand). The AI strikes through acts: Player.Act(n) and Player.Combo(id) in ai_script.pac (combo_table
// rows are act sequences). Every act, from the Lua binding, the combo runner or the reserved-act queue, goes through
// sub_82D9FC20(act, arg, ai object) (callers sub_82D95E10 = the Player.Act binding, sub_82BB50E8, sub_82BBDE28,
// sub_82D99638); the ai object's +1636 is its corner (0 red, 1 blue). A rule fires only for a CPU corner (match settings
// 0x83541FE0, corner records +0 / +20712, +4 = pad: 0xFFFFFFFF = CPU), so a human player's moves are never touched.
//
// Acts 0..59 = range_key.dat rows (ai.pac): groups of four buttons (X, Y, A, B) per modifier code; e.g. act 42 = D030+A =
// slot 89 'LB + left stick left + A' (Bas's liver kick), act 40 = D030+X = slot 69 'LB + left stick left + X' (empty on
// every disc fighter; Bas's spec puts his liver hook there, proven lm_idle_cpu40: 43 forced acts -> 20 hook plays).
//
// Rules (cvar, or 'aiact' lines in <mods_root>/DAT/motion/legend_strikes.txt while the cvar is empty):
//   <fighter id>:<act>:<new act>:<percent>[:<script>][;...]
// <script> (optional): only while that AI script runs (0 stand-up, 1 clinch, ...: Script() below), e.g. PT-FEDOR-THROWS
// keeps Fedor's 'fewer shots' rule on act 64 off his clinch throw presses (act 64 in the clinch script too).
// When that fighter's CPU issues act <act>, <percent> of those acts (evenly spread: a running accumulator, no random
// draw, so it stays deterministic) become <new act>. No rule = the stock function runs untouched.
// Test aids: --ufc3_ai_act_trace logs [aiact] act lines for the rule fighters; --ufc3_ai_act_sweep=<fighter id>
// replaces each of that fighter's acts below 106 with the next number of a lo..hi cycle and logs it (with
// move_trace.h's request hook logging the clip each resulting request plays) to map act numbers to inputs.
// sub_82D9FC20 was a cs60_trace.h call counter (tools/gen_cs60_trace.py SKIP); its counter is kept here.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "legend_power.h"  // PackSpec: legend_strikes.txt

REXCVAR_DEFINE_STRING(ufc3_ai_act_rules, "", "ufc3",
                      "CPU strike choice: '<fighter id>:<act>:<new act>:<percent>[;...]' (src/ai_act_rules.h); empty = "
                      "pack file rules or stock");
REXCVAR_DEFINE_STRING(ufc3_ai_no_shoot_ids, "", "ufc3",
                      "CPU fighter ids (comma list) that never shoot or clinch-enter from stand-up (acts 64/65/66/72 "
                      "in script 0 become ufc3_ai_no_shoot_act); empty = pack 'noshoot' line or stock");
REXCVAR_DEFINE_INT32(ufc3_ai_no_shoot_act, 0, "ufc3", "Act that replaces a refused shot / clinch entry (0 = jab row)");
REXCVAR_DEFINE_BOOL(ufc3_ai_act_trace, false, "ufc3", "Debug: log [aiact] lines for the acts of rule fighters");
REXCVAR_DEFINE_INT32(ufc3_ai_act_sweep, 0, "ufc3",
                     "Test: fighter id whose CPU acts below 106 are replaced by a cycle (act -> input map)");
REXCVAR_DEFINE_INT32(ufc3_ai_act_sweep_lo, 0, "ufc3", "Test: first act of the sweep cycle");
REXCVAR_DEFINE_INT32(ufc3_ai_act_sweep_hi, 105, "ufc3", "Test: last act of the sweep cycle");

REX_EXTERN(__imp__sub_82D9FC20);

namespace ufc3_ai_act {

struct Rule {
  int fid, act, to;
  double pct;
  int script = -1;  // -1 = any
  double acc = 0.0;
};

inline uint32_t R32(uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return _byteswap_ulong(v);
}
inline bool Ptr(uint32_t a) { return a >= 0x30000000u && a < 0xF0000000u; }

inline std::mutex g_mu;
inline std::string g_src = "\x01";
inline std::vector<Rule> g_rules;
inline int g_sweep_next = 0;

inline std::vector<Rule>& Rules() {  // caller holds g_mu
  std::string c = REXCVAR_GET(ufc3_ai_act_rules);
  if (c.empty()) c = ufc3_legend_power::PackSpec("aiact");
  if (c != g_src) {
    g_src = c;
    g_rules.clear();
    size_t i = 0;
    while (i <= c.size()) {
      size_t j = c.find(';', i);
      std::string it = c.substr(i, j == std::string::npos ? std::string::npos : j - i);
      Rule r{};
      if (std::sscanf(it.c_str(), "%d:%d:%d:%lf:%d", &r.fid, &r.act, &r.to, &r.pct, &r.script) >= 4 && r.fid > 0) {
        if (r.pct < 0) r.pct = 0;
        if (r.pct > 100) r.pct = 100;
        g_rules.push_back(r);
        REXLOG_INFO("[aiact] rule: fighter {} act {} -> {} on {:.0f}% of calls, script {}", r.fid, r.act, r.to, r.pct,
                    r.script);
      }
      if (j == std::string::npos) break;
      i = j + 1;
    }
  }
  return g_rules;
}

// The AI object whose script is running and its fighter id (match characters by corner).
inline uint32_t Ai(uint8_t* base) {
  uint32_t a = R32(base, 0x83532B60);
  if (!Ptr(a)) return 0;
  uint32_t cur = R32(base, a + 68);
  if (!Ptr(cur)) return 0;
  uint32_t ai = R32(base, cur + 1984);
  return Ptr(ai) ? ai : 0;
}
inline int FidOfAi(uint8_t* base, uint32_t ai) {
  uint32_t idx = R32(base, ai + 1636);
  if (idx >= 2) return -1;
  uint32_t m = R32(base, 0x83574A08);
  if (!Ptr(m)) return -1;
  uint32_t ch = R32(base, m + 380 + 4 * idx);
  if (!Ptr(ch)) return -1;
  int fid = int(R32(base, ch + 1644) / 100);
  return (fid >= 1 && fid < 2000) ? fid : -1;
}

// Corner of an ai object (0 red, 1 blue) or -1; CPU = its match-settings pad field is 0xFFFFFFFF.
inline int CornerOfAi(uint8_t* base, uint32_t ai) {
  uint32_t idx = R32(base, ai + 1636);
  return idx < 2 ? int(idx) : -1;
}
inline bool CpuCorner(uint8_t* base, int corner) {
  return corner >= 0 && R32(base, 0x83541FE0 + uint32_t(corner) * 20712 + 4) == 0xFFFFFFFFu;
}

// The AI script the running brain is in (sub_82D9A6D0, FINDINGS-cpu-takedowns.md): [brain+3348] != 0 -> 5 (C1_BJJ);
// [brain+14728] >= 1 -> 14728 + 5 (G1 / GrdAction / MG / P1); else [brain+1992] (0 stand-up, 1 clinch, 2 ground ...).
inline int Script(uint8_t* base) {
  uint32_t a = R32(base, 0x83532B60);
  if (!Ptr(a)) return -1;
  uint32_t brain = R32(base, a + 68);
  if (!Ptr(brain)) return -1;
  if (R32(base, brain + 3348) != 0) return 5;
  int32_t mode = int32_t(R32(base, brain + 14728));
  if (mode >= 1) return mode + 5;
  return int32_t(R32(base, brain + 1992));
}

// Owner 12-12: young Tyson (275/276) must never shoot or clinch-enter. Stand-up acts 64 (shot), 65 / 66 (clinch entry),
// 72 (alt shot) of a listed fighter become a strike act; ground / clinch scripts untouched (defending, getting up ok).
inline std::string g_ns_src = "";
inline std::vector<int> g_ns_ids;
inline int g_ns_blocked = 0;
inline bool NoShoot(int fid) {  // caller holds g_mu
  std::string c = REXCVAR_GET(ufc3_ai_no_shoot_ids);
  if (c.empty()) c = ufc3_legend_power::PackSpec("noshoot");
  if (c != g_ns_src) {
    g_ns_src = c;
    g_ns_ids.clear();
    size_t i = 0;
    while (i < c.size()) {
      size_t j = c.find_first_of(",;", i);
      int v = std::atoi(c.substr(i, j == std::string::npos ? std::string::npos : j - i).c_str());
      if (v > 0) g_ns_ids.push_back(v);
      if (j == std::string::npos) break;
      i = j + 1;
    }
    REXLOG_INFO("[aiact] no-shoot fighters: '{}'", c);
  }
  return std::find(g_ns_ids.begin(), g_ns_ids.end(), fid) != g_ns_ids.end();
}

inline int Map(uint8_t* base, int fid, int act) {
  std::lock_guard<std::mutex> lk(g_mu);
  if ((act == 64 || act == 65 || act == 66 || act == 72) && NoShoot(fid) && Script(base) == 0) {
    const int to = REXCVAR_GET(ufc3_ai_no_shoot_act);
    ++g_ns_blocked;
    REXLOG_INFO("[aiact] noshoot fighter {} act {} -> {} (blocked {})", fid, act, to, g_ns_blocked);
    return to;
  }
  int sweep = REXCVAR_GET(ufc3_ai_act_sweep);
  if (sweep > 0 && fid == sweep && act >= 0 && act < 106) {
    const int lo = REXCVAR_GET(ufc3_ai_act_sweep_lo), hi = std::max(lo, int(REXCVAR_GET(ufc3_ai_act_sweep_hi)));
    if (g_sweep_next < lo || g_sweep_next > hi) g_sweep_next = lo;
    int to = g_sweep_next;
    g_sweep_next = to + 1 > hi ? lo : to + 1;
    REXLOG_INFO("[aiact] sweep fighter {} act {} -> {}", fid, act, to);
    return to;
  }
  auto& rules = Rules();
  const int script = Script(base);
  for (auto& r : rules) {
    if (r.fid != fid || r.act != act || (r.script >= 0 && r.script != script)) continue;
    r.acc += r.pct;
    const bool fire = r.acc >= 100.0;
    if (fire) r.acc -= 100.0;
    if (REXCVAR_GET(ufc3_ai_act_trace))
      REXLOG_INFO("[aiact] fighter {} act {} -> {} script {}", fid, act, fire ? r.to : act, script);
    return fire ? r.to : act;
  }
  if (REXCVAR_GET(ufc3_ai_act_trace) && !rules.empty()) {
    for (auto& r : rules)
      if (r.fid == fid) {
        REXLOG_INFO("[aiact] fighter {} act {} script {}", fid, act, script);
        break;
      }
  }
  return act;
}

inline bool Active() {
  if (REXCVAR_GET(ufc3_ai_act_sweep) > 0) return true;
  std::lock_guard<std::mutex> lk(g_mu);
  return !Rules().empty() || !(REXCVAR_GET(ufc3_ai_no_shoot_ids).empty() &&
                               ufc3_legend_power::PackSpec("noshoot").empty());
}

}  // namespace ufc3_ai_act

extern "C" REX_FUNC(sub_82D9FC20) {
  namespace aa = ufc3_ai_act;
  if (REXCVAR_GET(ufc3_cs60_trace)) ufc3_cs60_trace::g_calls[532].fetch_add(1, std::memory_order_relaxed);
  const uint32_t ai = ctx.r5.u32;
  if (aa::Ptr(ai) && aa::Active()) {
    const int corner = aa::CornerOfAi(base, ai);
    if (aa::CpuCorner(base, corner)) {
      const int32_t act = ctx.r3.s32;
      const int32_t to = aa::Map(base, aa::FidOfAi(base, ai), act);
      if (to != act) ctx.r3.s64 = to;
    }
  }
  __imp__sub_82D9FC20(ctx, base);
}
