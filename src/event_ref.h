#pragma once
// Include after event_card.h. EVE_MS uses board #1, controls 1/2/3 for weight/title/ref.
// Keep the normal six-entry list and save layout intact. The single PRIDE choice
// uses native index 0 in the card. Stage and PerBout resolve it on each setup.
namespace ufc3_event_ref {
inline uint32_t Resolve(uint8_t* b, uint32_t native) {
  using namespace ufc3_event;
  if (!PrideCard(b)) return native;
  int vi = Index(Parse(Name(b,Card(b))).arena);
  int ref = vi < 0 ? 0 : v::Venues()[vi].default_ref;
  if (ref == ufc3_ref::kId && !ufc3_ref::Active()) ref = 500;
  return ref ? ref * 100u : 50700u;
}
inline void (*afterInit)(PPCContext&, uint8_t*, uint32_t) = nullptr;
inline const char* Caption(uint8_t* b){
  const int venue = ufc3_event::Parse(ufc3_event::Name(b,ufc3_event::Card(b))).arena;
  const auto ref = Resolve(b,0);
  return venue == 77 && ref == 50400 ? "IVC BRASIL" :
                        venue == 78 && ref == 50000 ? "RUI MOURA" :
                        venue == 79 && ref == 50700 ? "ALDO REIS" :
                        venue == 80 && ref == 50600 ? "BETO LIMA" :
                        ref == 50200 ? "BIG JOHN MCCARTHY" :
                        ref == 50700 ? "PRIDE REFEREE" : "VENUE REFEREE";
}
inline bool RefRow(PPCContext& ctx, uint8_t* b, uint32_t scene) {
  using ufc3_event::L32;
  using ufc3_tscreen::Call;
  const auto caption = Caption(b);
  const auto script = L32(b, scene + 224);
  if (!script) return false;
  const auto board = Call(sub_82921780, ctx, b, script, 1);
  const auto ctl = board ? Call(sub_82921030, ctx, b, board, 3) : 0;
  if (!ctl || L32(b,ctl) != ufc3_tour_ow::kRowCtlVt || L32(b,ctl + 56) != 1) return false;
  const auto name = ufc3_tscreen::GuestA(b, "REF_LIST");
  if (!name) return false;
  const auto lid = Call(sub_82921838, ctx, b, script, name);
  const auto list = Call(sub_829218C0, ctx, b, script, lid);
  if (!list || L32(b,list + 80) != 6) return false;
  const auto first = Call(sub_82969588, ctx, b, list, 0);
  if (!first || L32(b,first + 32) != 1 || !L32(b,first + 36)) return false;
  if (!ufc3_tscreen::GuestW(b, caption)) return false;
  ufc3_tour_arena::SetItemText(ctx, b, first, caption);
  // sub_82924078 uses the linked list count when +60 is nonnegative.
  // Use the local count instead. Keep list storage intact for destruction.
  ufc3_event::S32(b, ctl + 60, 0xffffffffu);
  ufc3_event::S32(b, ctl + 28, 1);
  Call(sub_82926D10, ctx, b, ctl, 0, 1);
  const auto info=Call(sub_82921838,ctx,b,script,ufc3_tscreen::GuestA(b,"DATA_INFO_LIST"));
  const auto data=info<128 ? Call(sub_829218C0,ctx,b,script,info):0;
  if(data && L32(b,data+80)==3) {
    auto item=Call(sub_82969588,ctx,b,data,2);
    if(item && L32(b,item+32)==1) ufc3_tour_arena::SetItemText(ctx,b,item,caption);
  }
  return true;
}
}  // namespace ufc3_event_ref
REX_EXTERN(__imp__sub_82A68820);
extern "C" REX_FUNC(sub_82A68820) {
  const uint32_t scene = ctx.r3.u32;
  __imp__sub_82A68820(ctx, base);
  if (!REXCVAR_GET(ufc3_event_options) || !scene || ufc3_venues::GameMode(base) != 11 ||
      ufc3_event::L32(base,scene) != ufc3_event::kMs) return;
  PPCContext copy = ctx;
  if (ufc3_event::PrideCard(base)) {
    const bool applied = ufc3_event_ref::RefRow(copy, base, scene);
    REXLOG_INFO("[event-ref] EVE_MS referee {} row {} bout {}", ufc3_event_ref::Resolve(base,0)/100, applied, ufc3_event::L32(base,scene + 304));
  }
  if (ufc3_event_ref::afterInit) ufc3_event_ref::afterInit(copy, base, scene);
}
