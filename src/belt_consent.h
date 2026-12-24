#pragma once
// Exhibition: a title fight whose reigning champion is in neither corner needs a second, separate accept on the venue
// screen. The first one is taken off the pads and the header asks; B then only withdraws. Vacant belts never ask.
// sub_829C3180 (every frame of that screen) tests pad +12 with the accept, then the cancel mask.
namespace ufc3_belt_consent {
using ufc3_titles::L32;
using ufc3_titles::S32;
constexpr uint32_t kPadRoot = 0x833DEE60, kAnyPad = 0x8333A048, kAccept = 0x83322404, kCancel = 0x83322408;
constexpr uint32_t kCorner1Pad = 20716, kPadSize = 640, kPressed = 12;
struct Bout {
  int promo = 0, cls = 0, red = 0, blue = 0, venue = 0;
  bool operator==(const Bout&) const = default;
};
inline bool armed = false, released = false, eatCancel = false;
inline Bout asked;
inline uint64_t seen = 0;
inline void Ask(bool on) {
  if (armed != on) ufc3_titles::g_belt_header_dirty = true;
  armed = on;
  released = false;
  ufc3_titles::g_belt_prompt = on;
}
// The bout under the venue cursor; true = its title is held by someone who is in neither corner.
inline bool Absent(PPCContext& ctx, uint8_t* b, Bout& k) {
  using namespace ufc3_titles;
  const uint8_t* rules = b + kSettings + kRules;
  k.cls = BoutClass(rules[3]);
  k.red = CornerId(b, 0);
  k.blue = CornerId(b, 1);
  k.venue = 0;
  const uint32_t m = ufc3_quick::CallVt(ctx, b, ctx.r3.u32, 84, 0);
  if (!m || !ufc3_quick::Readable(b, m, 1600) || L32(b, m) != ufc3_quick::kVenueVt) return false;
  if (ufc3_venues::Ours(m)) {
    const auto& sc = ufc3_venues::g_screen;
    const auto& all = ufc3_venues::Venues();
    if (sc.v >= 0 && sc.v < int(sc.list.size())) {
      const int i = sc.list[sc.v].venue;
      if (i >= 0 && i < int(all.size())) k.venue = all[i].id;
    }
  }
  k.promo = ExplicitPromo();
  if (k.promo < 0) {
    k.promo = rules[2] == 1 ? kPride : kUfc;
    if (k.promo == kUfc)
      for (const VenueBelt& v : kVenueBelts)
        if (v.venue == k.venue) k.promo = v.promo;
  }
  if (!WillBeTitleFight(k.red, k.blue, k.cls, k.promo, b)) return false;
  const auto belt = GetBelt(k.promo, k.cls);
  if (!belt.valid || !belt.champion_id) return false;
  for (int id : {k.red, k.blue})
    if (id == belt.champion_id || std::find(belt.also_ids.begin(), belt.also_ids.end(), id) != belt.also_ids.end())
      return false;
  return true;
}
inline void (*previous)(PPCContext&, uint8_t*) = nullptr;
inline void Before(PPCContext& ctx, uint8_t* b) {
  if (previous) previous(ctx, b);
  using namespace ufc3_titles;
  // a legend fight is made a non-title bout at its match start (legend_fights.h)
  if (!REXCVAR_GET(ufc3_titles) || ufc3_quick::On() || GameMode(b) != kModeExhibition ||
      ufc3_legend::RuleOf(ufc3_legend::Armed())) {
    Ask(false);
    return;
  }
  const uint64_t now = GetTickCount64();
  if (now - seen > 500) {   // the screen was left
    Ask(false);
    eatCancel = false;
  }
  seen = now;
  // the pads the stock code reads
  int32_t p0 = int32_t(L32(b, kSettings + 4)), p1 = int32_t(L32(b, kSettings + kCorner1Pad));
  if (p0 == -1) p0 = p1 != -1 ? p1 : int32_t(L32(b, kAnyPad));
  if (p1 == -1) p1 = p0;
  const uint32_t root = L32(b, kPadRoot), pads = root ? L32(b, root + 4) : 0;
  if (!pads || p0 < 0 || p0 > 3 || p1 < 0 || p1 > 3) return;
  const uint32_t at[2] = {pads + kPadSize * uint32_t(p0) + kPressed, pads + kPadSize * uint32_t(p1) + kPressed};
  const uint32_t accept = L32(b, kAccept), cancel = L32(b, kCancel), keys = L32(b, at[0]) | L32(b, at[1]);
  auto take = [&](uint32_t mask) { for (uint32_t a : at) S32(b, a, L32(b, a) & ~mask); };
  if (eatCancel) {          // the rest of the B press that withdrew
    if (keys & cancel) take(cancel);
    else eatCancel = false;
  }
  Bout k;
  const bool absent = Absent(ctx, b, k);
  if (armed && (!absent || !(k == asked))) Ask(false);
  if (!absent) return;
  if (!(keys & accept)) {
    if (!armed) return;
    if (keys & cancel) {
      take(cancel);
      eatCancel = true;
      Ask(false);
      REXLOG_INFO("[belt-consent] withdrawn, still on the venue screen");
    } else {
      released = true;
    }
    return;
  }
  if (armed && released) {
    REXLOG_INFO("[belt-consent] confirmed: {} class {} {} vs {}", kPromoKey[k.promo], k.cls, k.red, k.blue);
    Ask(false);
    return;
  }
  take(accept);
  if (!armed) {
    asked = k;
    Ask(true);
    REXLOG_INFO("[belt-consent] champion absent: {} class {} {} vs {}, asking", kPromoKey[k.promo], k.cls, k.red, k.blue);
  }
}
inline const bool installed = (previous = ufc3_venues::g_before_confirm, ufc3_venues::g_before_confirm = &Before, true);
}  // namespace ufc3_belt_consent

