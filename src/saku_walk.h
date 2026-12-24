#pragma once
#include <atomic>
#include <chrono>
#include <bit>
namespace saku_walk {
inline std::atomic<long long> untilMs{};
inline long long nowMs(){
 return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline void set(bool visible){untilMs.store(visible?nowMs()+350:0);}
}

namespace saku_walk {

// PRIDE's paired walkout shots expose the active crew before the shared corner scene.
// Use only confirmed camera cuts. Never classify actors by PAC load order.
struct WalkTeam {
 unsigned blue{},red{};
 bool show(unsigned actor, unsigned scene){
   if(actor<581 || actor>593 || !scene)return false;
   unsigned bit=1u<<(actor-581);
   unsigned shot=scene&3;
   if(shot==1)blue|=bit;
   if(shot==2 && !(bit&blue))red|=bit;
   // During the dedicated shot the first member is visible before the second is drawn.
   // In shared shots require the complete pair. Reject ambiguous discoveries.
   const bool ownBlue=(scene&4) && (blue&bit) && (std::popcount(blue)==2 || (shot==1 && blue==bit));
   const bool ownRed=(scene&8) && (red&bit) && (std::popcount(red)==2 || (shot==2 && red==bit));
   return ownBlue || ownRed;
 }
};
inline std::atomic<unsigned> scene{};
inline std::atomic<long long> validUntil{};
// One decision per actor per rendered frame. The heartbeat can expire between
// two mesh sections, or a camera can switch before all four hood draws.
struct FrameChoice {
 unsigned long long last{};
 bool valid{},visible{};
 template<class F> bool get(unsigned long long frame,F sample){
   if(!valid || frame!=last){visible=sample();last=frame;valid=true;}
   return visible;
 }
};
inline bool hood(unsigned long long frame){
 static thread_local FrameChoice choice;
 return choice.get(frame,[]{return nowMs()<untilMs.load();});
}
inline bool masked(unsigned actor,unsigned long long frame){
 if(actor<581 || actor>593)return false;
 static thread_local FrameChoice choices[13];
 return choices[actor-581].get(frame,[actor]{
 static thread_local unsigned generation=0;
 static thread_local WalkTeam cast;
 const unsigned value=scene.load();
 if(generation!=(value>>4)){generation=value>>4;cast={};}
 return value && nowMs()<validUntil.load() && cast.show(actor,value&15);
 });
}
}
