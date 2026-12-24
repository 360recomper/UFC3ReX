// ufc3 - signature strike power for one fighter's one move (owner 11-22: the legends' new strikes "should be powerful",
// a clear step above their other punches, not a one-hit kill). Used by gameplay_sliders.h's zone damage hook.
//
// --ufc3_legend_power="<fighter id>:<move6>:<k>[;...]", e.g. "334:A021a0:1.3;260:A021a0:1.3". At every strike's
// per-zone damage (sub_82EDB768 at the three zone-loop calls; r31 = defender character, r21 = the attacking move's
// sys/wdat entry), the attacker = the other character of the match. If his fighter id (character +1644 = id * 100 +
// attire) is listed and r21 is the wdat entry (+28) of one of his own merged move-table entries ([character +29256] ->
// u32 count, 32-byte entries {slot[8], move[8], +24 motion request, +28 wdat entry}) whose move code starts with the
// listed move6 (any level), the zone damage is multiplied by k (clamped 1-2). Everyone else, and his other moves: 1.0.
// Zone damage feeds the head/body health that drives rocked and knockout, so rock / KO chance rise with it.
// Level alone (FINDINGS-movesets.md "levels"): level 3 raises three per-move wdat bytes (+0x18..+0x1A) by ~12-18 %
// over level 1 (median of 280 three-level strikes), measured in game ~+11 % head damage on Overhand Right.

#pragma once

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(ufc3_legend_power, "", "ufc3",
                      "Signature strike power: '<fighter id>:<move6>:<k>[;...]' multiplies that fighter's move's strike "
                      "damage by k (1-2); empty = stock (src/legend_power.h)");
REXCVAR_DEFINE_BOOL(ufc3_legend_power_trace, false, "ufc3", "Debug: log [legendpower] lines for boosted hits");

namespace ufc3_legend_power {

struct Rule {
  uint32_t fid;
  char move[7];
  double k;
};

inline uint32_t L32(uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return _byteswap_ulong(v);
}

// Pack data: <mods_root>/DAT/motion/legend_strikes.txt, one rule per line, '#' comments:
//   swap  <fighter id>:<clip id>:<clip id>     (src/move_trace.h ufc3_move_clip_swap)
//   power <fighter id>:<move6>:<k>             (ufc3_legend_power)
//   aiact <fighter id>:<act>:<act>:<percent>    (src/ai_act_rules.h ufc3_ai_act_rules: CPU strike choice)
//   leglock <fighter id>[,<fighter id>...]      (src/ai_sliders.h Player.GetSt 650: CPU leg-lock hunting)
//   clinchthrow <fighter id>[,<fighter id>...]  (src/ai_sliders.h Player.GetSt 651: CPU ties up at clinch range)
//   noshoot <fighter id>[,<fighter id>...]      (src/ai_act_rules.h ufc3_ai_no_shoot_ids: CPU never shoots / clinch-enters)
// Used only while the matching cvar is empty, so a pack that ships the new clips (move.mpc) also turns them on, and
// no pack = nothing changes. Read once.
inline std::string PackSpec(const char* kind) {
  static std::mutex mu;
  static bool loaded = false;
  static std::string swap, power, aiact, leglock, clinchthrow, noshoot;
  std::lock_guard<std::mutex> lk(mu);
  if (!loaded) {
    loaded = true;
    std::string mods = rex::cvar::GetFlagByName("mods_root");
    if (!mods.empty()) {
      std::ifstream f(std::filesystem::path(mods) / "DAT" / "motion" / "legend_strikes.txt");
      std::string line;
      while (std::getline(f, line)) {
        size_t h = line.find('#');
        if (h != std::string::npos) line.resize(h);
        std::string k, v;
        size_t sp = line.find_first_of(" \t");
        if (sp == std::string::npos) continue;
        k = line.substr(0, sp);
        size_t b = line.find_first_not_of(" \t", sp);
        if (b == std::string::npos) continue;
        v = line.substr(b);
        while (!v.empty() && (v.back() == '\r' || v.back() == ' ' || v.back() == '\t')) v.pop_back();
        std::string& dst = k == "swap"      ? swap
                           : k == "power"   ? power
                           : k == "aiact"   ? aiact
                           : k == "leglock" ? leglock
                           : k == "clinchthrow" ? clinchthrow
                           : k == "noshoot" ? noshoot
                                            : k;
        if (&dst == &k) continue;
        if (!dst.empty()) dst += (&dst == &noshoot ? ',' : ';');
        dst += v;
      }
      if (!swap.empty() || !power.empty() || !aiact.empty() || !leglock.empty() || !clinchthrow.empty())
        REXLOG_INFO("[legendpower] pack rules: swap '{}' power '{}' aiact '{}' leglock '{}' clinchthrow '{}'", swap,
                    power, aiact, leglock, clinchthrow);
    }
  }
  const std::string k(kind);
  return k == "swap"          ? swap
         : k == "aiact"       ? aiact
         : k == "leglock"     ? leglock
         : k == "clinchthrow" ? clinchthrow
         : k == "noshoot"     ? noshoot
                              : power;
}

inline std::string PowerSpec() {
  std::string c = REXCVAR_GET(ufc3_legend_power);
  return c.empty() ? PackSpec("power") : c;
}

inline const std::vector<Rule>& Rules() {
  static std::mutex mu;
  static std::string last = "\x01";
  static std::vector<Rule> rules;
  std::lock_guard<std::mutex> lk(mu);
  std::string cur = PowerSpec();
  if (cur != last) {
    last = cur;
    rules.clear();
    size_t i = 0;
    while (i < cur.size()) {
      size_t j = cur.find(';', i);
      std::string item = cur.substr(i, j == std::string::npos ? std::string::npos : j - i);
      size_t a = item.find(':'), b = a == std::string::npos ? a : item.find(':', a + 1);
      if (a != std::string::npos && b != std::string::npos && b - a - 1 == 6) {
        Rule r{};
        r.fid = static_cast<uint32_t>(std::strtoul(item.substr(0, a).c_str(), nullptr, 10));
        std::memcpy(r.move, item.c_str() + a + 1, 6);
        r.k = std::atof(item.c_str() + b + 1);
        if (r.k < 1.0) r.k = 1.0;
        if (r.k > 2.0) r.k = 2.0;
        rules.push_back(r);
      }
      if (j == std::string::npos) break;
      i = j + 1;
    }
  }
  return rules;
}

// k for one zone-damage call; 1.0 when nothing matches. readable(a, n) checks guest memory.
template <class Readable>
inline double K(uint8_t* base, uint32_t defender, uint32_t wdat_entry, Readable readable) {
  const auto& rules = Rules();
  if (rules.empty() || !wdat_entry || !readable(base, 0x83574A08, 4)) return 1.0;
  uint32_t match = L32(base, 0x83574A08);
  if (!match || !readable(base, match + 380, 8)) return 1.0;
  for (int i = 0; i < 2; ++i) {
    uint32_t ch = L32(base, match + 380 + 4 * i);
    if (!ch || ch == defender || !readable(base, ch + 1644, 4)) continue;
    uint32_t fid = L32(base, ch + 1644) / 100;
    for (const Rule& r : rules) {
      if (r.fid != fid) continue;
      if (!readable(base, ch + 29256, 4)) continue;
      uint32_t t = L32(base, ch + 29256);  // pointer to the merged table (src/move_trace.h kTableOff)
      if (!t || !readable(base, t, 4)) continue;
      uint32_t n = L32(base, t);  // the merged table: every master slot (13,734)
      if (n > 32768 || !readable(base, t + 4, n * 32) || !readable(base, wdat_entry, 4)) continue;
      // a per-fighter clip swap (src/move_trace.h) hands the hit a CLONE of the wdat entry: same key word (+0)
      const uint32_t hit_key = L32(base, wdat_entry);
      for (uint32_t e = 0; e < n; ++e) {
        uint32_t ea = t + 4 + e * 32;
        if (std::memcmp(base + ea + 8, r.move, 6) != 0) continue;
        uint32_t tw = L32(base, ea + 28);
        if (tw && (tw == wdat_entry || (readable(base, tw, 4) && L32(base, tw) == hit_key))) {
          if (REXCVAR_GET(ufc3_legend_power_trace))
            REXLOG_INFO("[legendpower] fighter {} move {:.8s} wdat {:08X} x{:.2f}", fid,
                        reinterpret_cast<const char*>(base + ea + 8), wdat_entry, r.k);
          return r.k;
        }
      }
    }
  }
  return 1.0;
}

}  // namespace ufc3_legend_power
