#pragma once
#include <atomic>
#include <cstdint>

namespace ufc3_vt_gp {
// Tournament RULE_SELECT (flow 30595C03) has its own vtable. Never use Exhibition's pending/hand state.
inline constexpr uint32_t kSelector = 0x820FE840, kOptions = 0x820FE638;
inline std::atomic<bool> active{false};
inline std::atomic<int> venue{77}, highlight{-1};
inline bool Active() { return active.load(); }
inline int Venue() { return venue.load(); }
inline void SetVenue(int id) { venue.store(id); }
inline int Highlight() { return highlight.load(); }
// Exhibition RULE_SELECT. Both selectors keep their UFC (0) / PRIDE (1) cursor at flow +312.
inline constexpr uint32_t kExhibition = 0x8210D510;
// The third tile rides on the PRIDE cursor but draws its own photo. UI state only, never confirm state.
inline std::atomic<bool> valeTile{false};
inline bool RulesetScene(uint32_t vt, int mode) { return vt==kSelector || (vt==kExhibition && mode==3); }
inline void Reset() {
  active = false;
  venue = 77;
  highlight = -1;
}
inline void Accept(bool vale) {
  if (vale) active = true;
  else Reset();
}
}  // namespace ufc3_vt_gp
