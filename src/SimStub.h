namespace ufc3_belt_choice {
inline int simPromo=-1;
inline bool AllowSim(uint8_t* b,uint32_t card,int row,int red,int blue,int cls){
 const auto k=ufc3_event_defense::Resolve(b);
 simPromo=-1;
 if(k.red!=red||k.blue!=blue||k.cls!=cls||ufc3_event_defense::NativeOnly(b,k))return false;
 const int promo=Get(b,card,row);
 if(promo>=0&&k.promo!=promo)return false;
 if(!ufc3_event_defense::owns||!ufc3_event_defense::pending.armed)return false;
 simPromo=k.promo;
 return true;
}
inline void SimResult(uint8_t*,uint32_t,int,int red,int blue,int cls,int winner,int type){
 const int p=simPromo;simPromo=-1;
 if(ufc3_titles::ValidBelt(p,cls)&&(winner==0||winner==1))
   ufc3_titles::RecordResult(p,cls,red,blue,winner,type);
}
}
#pragma once
// Event title bouts simulated from the pre-fight choice (scene 15, choice 1). Reports the simulator's own result once
// per bout setup; the belt itself is decided and recorded by ufc3_belt_choice. The native result is never changed.
#include <cstdint>

namespace ufc3_belt_choice {
bool AllowSim(uint8_t* b, uint32_t card, int row, int red, int blue, int cls);
void SimResult(uint8_t* b, uint32_t card, int row, int red, int blue, int cls, int winnerCorner, int endType);
}  // namespace ufc3_belt_choice

namespace ufc3_event_sim {
constexpr uint32_t kSimCall = 0x8234D78C;    // sub_8234D628, r4 != 0: the only simulator call for a card bout
constexpr uint32_t kChoiceCall = 0x822347C0; // sub_822346A8: scene 15 left with choice 1
constexpr uint32_t kCallerLr = 1056 - 8;     // sub_8234D628's saved lr, from its own stack frame
constexpr uint32_t kCursor = ufc3_titles::kSettings + 1000;
constexpr uint32_t kOrder = 10000;      // bout order -> card row, 8 words per card size

struct Bout {
  uint32_t card = 0;
  int row = -1, red = 0, blue = 0, cls = -1;
};
// One ticket per title bout setup, spent by its first simulation.
inline bool ticket = false;
inline auto previousDefense = ufc3_event::on_defense;
inline void Begin(uint8_t* b, bool title) {
  if (previousDefense) previousDefense(b, title);
  ticket = title;
}
inline const bool install = (ufc3_event::on_defense = &Begin, true);

inline bool SameFighter(uint32_t stored, int id) {
  return stored == uint32_t(id) || stored / 100 == uint32_t(id);
}
// nullptr = a normal title bout that matches the live corners and class.
inline const char* Resolve(uint8_t* b, Bout& k) {
  using namespace ufc3_titles;
  k.card = ufc3_event::Card(b);
  if (!k.card || !ufc3_quick::Readable(b, k.card, 580)) return "no card";
  const int n = (L16(b, k.card + 156) >> 4) & 15, cursor = int8_t(b[kCursor]);
  if (n < 1 || n > 8 || cursor < 0 || cursor >= n) return "bad cursor";
  const uint32_t slot = b[k.card + 496 + 8 * n + cursor];
  for (int i = 0; i < n; ++i)
    if (L32(b, kOrder + 32 * (n - 1) + 4 * i) == slot) k.row = i;
  if (k.row < 0) return "bad row";
  const uint32_t pair = k.card + 60 + 12 * k.row;
  const uint16_t flags = L16(b, pair + 8);
  if (!(flags & 7)) return "no title";
  if ((flags & 7) == 2) return "interim title";
  if (flags & 0x8000) return "open weight";
  k.cls = (flags >> 6) & 7;
  k.red = CornerId(b, 0);
  k.blue = CornerId(b, 1);
  if (k.red <= 0 || k.blue <= 0 || k.red == k.blue || k.red >= 2000 || k.blue >= 2000) return "unsupported corners";
  if (!SameFighter(L32(b, pair), k.red) || !SameFighter(L32(b, pair + 4), k.blue)) return "card and corners differ";
  if (k.cls >= kClasses || b[ufc3_event::kBlock + 3] != k.cls) return "division mismatch";
  return nullptr;
}
}  // namespace ufc3_event_sim

REX_EXTERN(__imp__sub_82EECA80);
extern "C" REX_FUNC(sub_82EECA80) {
  using namespace ufc3_event_sim;
  if (uint32_t(ctx.lr) != kSimCall || ufc3_titles::GameMode(base) != 11) {
    __imp__sub_82EECA80(ctx, base);
    return;
  }
  const uint32_t caller = ufc3_titles::L32(base, ctx.r1.u32 + kCallerLr), out = ctx.r4.u32;
  Bout k;
  const char* why = nullptr;
  if (caller != kChoiceCall)
    why = "not the pre-fight choice";
  else if (!REXCVAR_GET(ufc3_titles) || !REXCVAR_GET(ufc3_event_defenses))
    why = "tracking off";
  else if (!ticket)
    why = "no title setup, or already counted";
  else
    why = Resolve(base, k);
  if (!why && !ufc3_belt_choice::AllowSim(base, k.card, k.row, k.red, k.blue, k.cls)) why = "belt choice declined";
  __imp__sub_82EECA80(ctx, base);
  const int winner = int(int32_t(ufc3_titles::L32(base, out))), type = int(ufc3_titles::L32(base, out + 4));
  REXLOG_INFO("[event-sim] caller {:08X} row {} class {} {} vs {} winner {} method {}: {}", caller, k.row, k.cls, k.red,
              k.blue, winner, type, why ? why : "counts");
  if (why) return;
  ticket = false;
  // The played-bout observer must not see this bout as well.
  ufc3_event_defense::Clear();
  ufc3_belt_choice::SimResult(base, k.card, k.row, k.red, k.blue, k.cls, winner == 0 || winner == 1 ? winner : -1, type);
}
