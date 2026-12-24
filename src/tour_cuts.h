// GP2. Included by cut_look.h after SetCutLevel's original is declared.
// Game flow thread only. Addresses are identities, rechecked against the current guest objects.
#pragma once

REXCVAR_DEFINE_BOOL(ufc3_tour_cuts, true, "ufc3", "Grand Prix: show treated cuts with native PRIDE carryover");
REXCVAR_DEFINE_BOOL(ufc3_tour_ufc_marks, false, "ufc3",
                    "Opt in to cosmetic cut continuity in UFC GP (no stock face carry)");

namespace ufc3_gp2 {
using ufc3_cutlook::L32;
using ufc3_cutlook::LF;
using ufc3_cutlook::Trace;
using U = uint32_t;
struct Entry {
  U index = ~0u, id = 0;
  bool operator==(const Entry&) const = default;
};
struct Marks {
  Entry who;
  float level[12]{};
};
struct Corner {
  U fighter = 0, dmg = 0, cut = 0;
  U foreMeter = 0;
  Entry bound;
  unsigned observed=0, attempts=0, severity=0, wet=0;
  double noSuccess=1.0;
  Marks incoming, outgoing;
};
struct Bracket {
  U tour = 0, pride = 0, size = 0, match = ~0u;
  Marks next[15][2]{};  // destination match and bracket side, populated only by confirmed advances
  Corner live[2]{};
};
inline Bracket gp;

inline U slot(U t, U m, U side) { return t + 1920 + 264 * m + 116 * side; }
inline Entry entry(uint8_t* b, U t, U m, U side) {
  U p = slot(t, m, side);
  return {L32(b, p), L32(b, p + 4)};
}
inline bool enabled(uint8_t* b, U t) {
  if (!t || t != gp.tour || !ufc3_pack::Active() || !REXCVAR_GET(ufc3_tour_cuts)) return false;
  U mo = L32(b, 0x83574A00);
  return mo && b[mo + 12] == 8 && t == L32(b, 0x8335D5B8) && gp.size <= 2 && gp.pride <= 1 &&
         gp.size == L32(b, t + 32) && gp.pride == L32(b, t + 20) && (gp.pride || REXCVAR_GET(ufc3_tour_ufc_marks));
}
inline bool valid(uint8_t* b, U t, Entry e) {
  if (e.index >= (4u << gp.size) || !e.id || e.id == ~0u) return false;
  U row = t + 64 + e.index * 116;
  return L32(b, row) == e.index && L32(b, row + 4) == e.id && !L32(b, row + 12);
}
inline void reset(U t) {
  if (t == gp.tour) gp = {};
}

// Called AFTER stock sub_8231FC80. PRIDE reverses both slots in 82321CD8.
// Never write severity, meters, alternate selectors, points, doctor or score data.
inline void load(uint8_t* b, U t, U f, U c) {
  if (c > 1) return;
  auto& a = gp.live[c];
  a = {};
  if (!f || !t || t != L32(b, 0x8335D5B8)) return;
  if (t != gp.tour) {
    gp = {};
    gp.tour = t;
    gp.size = L32(b, t + 32);
    gp.pride = L32(b, t + 20);
  }
  if (!enabled(b, t)) return;
  U m = L32(b, t + 8), s = c ^ gp.pride;
  if (m >= 15 || m < 16 - (4u << gp.size)) return;
  if (gp.match != m) {
    gp.live[0] = gp.live[1] = {};
    gp.match = m;
  }
  Entry e = entry(b, t, m, s);
  if (!valid(b, t, e) || entry(b, t, m, s ^ 1).index == e.index) return;
  // The bracket keeps Rickson's roster ID when the fight uses the separate gi model.
  const U code=L32(b, 0x83541FE0 + 20712 * c);
  if (code / 100 != e.id && !(e.id==344 && code==34500 && ::ufc3_rickson_pair(b))) return;
  U d = L32(b, f + 3820), cut = L32(b, f + 3780);
  if (!d || !cut || L32(b, d) != f) return;
  a.bound = e;
  a.fighter = f;
  a.dmg = d;
  a.cut = cut;
  const auto& saved = gp.next[m][s];
  bool carry = L32(b, t + 16) == 1 && saved.who == e;
  U treated = 0;
  if (carry) {
    a.incoming = saved;
    if (gp.pride) {
      a.foreMeter = L32(b, d + 4);
      // 82C6F650's stopped state. 82C722C0 skips wet growth, 82C71FB8 permits a fresh hit.
      for (U i = 0; i < 11; ++i) {
        U p = d + 4 * i, state = L32(b, p + 0xB8);
        if (state >= 1 && state <= 3) {
          ++treated;
          ufc3_cuts::Store32(b, p + 0xB8, 3);
          ufc3_cuts::Store32(b, p + 0x8C, 1);
        }
      }
    }
  }
  if (L32(b,t+16)==1) {
    U sites=0;
    for (float level:a.incoming.level) sites+=level>0;
    REXLOG_INFO("[gp2] later bout={} id={} corner={} carry={} saved sites={} treated={}",m,e.id,c,carry,sites,treated);
  }
  if (Trace())
    REXLOG_INFO("[gp2] load t={:08X} m={} corner={} entry={} id={} pride={} later={} carry={} treated={} dmg={:08X}", t,
                m, c, e.index, e.id, gp.pride, L32(b, t + 16), carry, treated, d);
}

// At the native face snapshot, retain only the exact displayed sites, including the PC forehead side.
inline void capture(uint8_t* b, U t, U f, U c) {
  if (c > 1 || !enabled(b, t) || gp.match >= 15 || L32(b, t + 8) != gp.match) return;
  auto& a = gp.live[c];
  a.outgoing = {};
  if (!f || a.fighter != f || a.cut != L32(b, f + 3780) || a.dmg != L32(b, f + 3820)) return;
  auto& out = a.outgoing;
  out.who = entry(b, t, gp.match, c ^ gp.pride);
  if (out.who != a.bound || !valid(b, t, out.who)) {
    out = {};
    return;
  }
  for (U i = 0; i < 12; ++i) {
    float lv = LF(b, a.cut + 4 + 4 * i);
    if (lv > 0 && std::isfinite(lv)) {
      out.level[i] = lv;
      if (Trace()) REXLOG_INFO("[gp2] snapshot m={} entry={} site={} lv={:.3f}", gp.match, out.who.index, i, lv);
    }
  }
}

// 823203D8 has written the winner and eliminated the loser. A simulation can pass on
// previously confirmed marks but cannot mint any. Missing/unresolved slots stay empty.
inline void advance(uint8_t* b, U t, U m, bool played) {
  if (!enabled(b, t) || m >= 15) return;
  if (m == 14) {
    reset(t);
    return;
  }
  U w = L32(b, slot(t, m, 0) + 232), dest = 8 + m / 2, side = m % 2;
  auto& out = gp.next[dest][side];
  out = {};
  if (w <= 1) {
    Entry e = entry(b, t, m, w);
    const Marks& source = played ? gp.live[w ^ gp.pride].outgoing : gp.next[m][w];
    if ((!played || gp.match == m) && valid(b, t, e) && source.who == e && entry(b, t, dest, side) == e) out = source;
  }
  if (Trace())
    REXLOG_INFO("[gp2] advance m={} winner={} played={} dest={}/{} entry={}", m, w, played, dest, side, out.who.index);
  gp.live[0] = gp.live[1] = {};
  gp.match = ~0u;
}

// Before the first severity step, the forehead meter alone can drive wetness
// (82C7247C). Hide only that inherited level until the meter or state changes.
inline bool dryForehead(uint8_t* b, U dmg) {
  if (!gp.pride || gp.match >= 15) return false;
  for (U c = 0; c < 2; ++c) {
    const auto& a = gp.live[c];
    if (!a.foreMeter || a.dmg != dmg) continue;
    U t = gp.tour;
    return enabled(b, t) && L32(b, t + 8) == gp.match && entry(b, t, gp.match, c ^ 1) == a.bound &&
           L32(b, dmg) == a.fighter && L32(b, dmg + 4) == a.foreMeter && !L32(b, dmg + 0xB8);
  }
  return false;
}

// Called only from the face update, never on a reset. The normal update sends one
// site per zone. Repaint a missing alternate once, never lower a newer wound.
inline bool show(PPCContext& ctx, uint8_t* b, U cut, int site) {
  if (gp.match >= 15 || site < 0 || site >= 11 || !cut) return false;
  for (U c = 0; c < 2; ++c) {
    const auto& a = gp.live[c];
    const auto& x = a.incoming;
    if (!x.who.id || a.cut != cut || a.dmg != ctx.r28.u32) continue;
    U t = gp.tour;
    if (!enabled(b, t) || L32(b, t + 8) != gp.match || entry(b, t, gp.match, c ^ gp.pride) != x.who ||
        L32(b, a.dmg) != a.fighter || L32(b, a.fighter + 3780) != cut)
      return false;
    bool before = REXCVAR_GET(ufc3_rematch_clear) && ufc3_cutlook::PreFight(b);
    if (site == 0 && (x.level[0] > 0 || x.level[11] > 0)) {
      // Use the actual saved side before the normal forehead heuristic sees this bout's meters.
      bool right = x.level[11] > 0;
      ufc3_cutlook::ForeSide(cut) = right ? 1 : 0;
      if (right) {
        site = 11;
        ctx.r4.u64 = 11;
      }
    } else {
      constexpr int other[] = {-1, 3, 4, 1, 2, -1, -1, 8, 7, -1, -1};
      int alt = other[site];
      if (alt >= 0 && x.level[alt] > 0 && LF(b, cut + 4 + 4 * alt) < x.level[alt]) {
        PPCContext copy = ctx;
        copy.r4.u64 = alt;
        copy.f1.f64 = x.level[alt];
        __imp__sub_82C17A18(copy, b);
      }
    }
    if (!(x.level[site] > 0)) return false;
    if (before || ctx.f1.f64 < x.level[site]) ctx.f1.f64 = x.level[site];
    return true;
  }
  return false;
}
}  // namespace ufc3_gp2

REX_EXTERN(__imp__sub_8231FC08);
extern "C" REX_FUNC(sub_8231FC08) {
  ufc3_career_hot::HitName("sub_8231FC08");
  ufc3_gp2::capture(base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  __imp__sub_8231FC08(ctx, base);
}

REX_EXTERN(__imp__sub_8231FC80);
extern "C" REX_FUNC(sub_8231FC80) {
  ufc3_career_hot::HitName("sub_8231FC80");
  const auto t = ctx.r3.u32, f = ctx.r4.u32, c = ctx.r5.u32;
  __imp__sub_8231FC80(ctx, base);
  ufc3_gp2::load(base, t, f, c);
}

REX_EXTERN(__imp__sub_823203D8);
extern "C" REX_FUNC(sub_823203D8) {
  ufc3_career_hot::HitName("sub_823203D8");
  const auto t = ctx.r3.u32, m = ctx.r4.u32;
  const auto caller = uint32_t(ctx.lr);
  const bool played = caller == 0x8294F510;
  __imp__sub_823203D8(ctx, base);
  if (t && m < 15 && (played || caller == 0x82950A60) && t == ufc3_gp2::L32(base,0x8335D5B8)) {
    using namespace ufc3_gp2;
    const auto first = entry(base,t,m,0), second = entry(base,t,m,1);
    const auto winner = L32(base,slot(t,m,0)+232);
    REXLOG_INFO("[gp-result] {} bout={} pair={}/{} winnerSide={} current={}",
                played ? "play" : "sim",m,first.id,second.id,winner,L32(base,t+8));
  }
  ufc3_gp2::advance(base, t, m, played);
}

REX_EXTERN(__imp__sub_82320B08);
extern "C" REX_FUNC(sub_82320B08) {
  ufc3_career_hot::HitName("sub_82320B08");
  ufc3_gp2::reset(ctx.r3.u32);  // initial bracket and restart
  __imp__sub_82320B08(ctx, base);
}

REX_EXTERN(__imp__sub_8231FEA8);
extern "C" REX_FUNC(sub_8231FEA8) {
  ufc3_career_hot::HitName("sub_8231FEA8");
  ufc3_gp2::reset(ctx.r3.u32);  // destruction
  __imp__sub_8231FEA8(ctx, base);
}

inline void ufc3_cuts::AuditGP(uint8_t* b,uint32_t dmg,int zone,int chance,int slot) {
  auto& state=ufc3_gp2::gp;
  if (!state.tour || Load32(b,0x8335D5B8)!=state.tour) return;
  for(auto& lane:state.live){
    if(lane.dmg!=dmg || lane.fighter!=Load32(b,dmg) || !lane.bound.id) continue;
    unsigned severity=0, wet=0, points=0;
    for(int i=0;i<kSlots;i++){
      severity+=Load32(b,dmg+0x60+4*i);
      auto value=Load32(b,dmg+0x110+4*i);
      points+=value;
      if(value) wet|=1u<<i;
    }
    if(chance>=0){
      lane.attempts++;
      lane.noSuccess*=1.0-std::clamp(chance,0,100)*.01;
    }
    ++lane.observed;
    if(lane.observed<=3 || lane.observed%10==0 || severity!=lane.severity || wet!=lane.wet)
      REXLOG_INFO("[gp-cut] id={} bout={} contacts={} zone={} slot={} chance={} rolls={} rollMissProduct={:.4f} severity={} bleedMask={:X} points={} forehead={:.1f}",
       lane.bound.id,state.match,lane.observed,zone,slot,chance,lane.attempts,lane.noSuccess,severity,wet,points,LoadF(b,dmg+4));
    lane.severity=severity;lane.wet=wet;
    return;
  }
}
