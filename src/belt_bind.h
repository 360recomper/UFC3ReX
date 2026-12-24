#pragma once
namespace ufc3_belt_choice {
inline int NamedProp(uint8_t* b){
 const int mode=ufc3_titles::GameMode(b);
 if(mode==3)return ufc3_titles::g_explicit_belt.load();
 if(mode==11&&ufc3_event::bout.live&&Load16(b,ufc3_event::kBlock)==2)
   return ufc3_event::bout.belt;
 return -1;
}
inline const bool propInstalled=(ufc3_venues::namedBelt=&NamedProp,true);
inline int simPromo=-1;
inline bool AllowSim(uint8_t* b,uint32_t card,int row,int red,int blue,int cls){
 const auto k=ufc3_event_defense::Resolve(b);
 simPromo=-1;
 if(k.red!=red||k.blue!=blue||k.cls!=cls||ufc3_event_defense::NativeOnly(b,k))return false;
 const int promo=Get(b,card,row);
 // An AUTO row can't count for a named belt left live by another bout.
 const bool named=ufc3_event::bout.live&&ufc3_event::bout.belt>=0;
 if(promo>=0?k.promo!=promo:named)return false;
 if(!ufc3_event_defense::owns||!ufc3_event_defense::pending.armed)return false;
 // Same rule as the played bout (event_defenses.h Tick): only the booked bout counts.
 const auto& booked=ufc3_event_defense::pending.bout;
 if(k.promo!=booked.promo||k.cls!=booked.cls||k.red!=booked.red||k.blue!=booked.blue)return false;
 simPromo=k.promo;
 return true;
}
inline void SimResult(uint8_t*,uint32_t,int,int red,int blue,int cls,int winner,int type){
 const int p=simPromo;simPromo=-1;
 if(ufc3_titles::ValidBelt(p,cls)&&(winner==0||winner==1))
   ufc3_titles::RecordResult(p,cls,red,blue,winner,type);
}
}
