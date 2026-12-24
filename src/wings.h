#pragma once
#include <atomic>
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <cstring>
namespace bd::gpu::wings {
using Clock=std::chrono::steady_clock;
using Label=std::array<uint32_t,4>;
using Pixels=std::array<uint16_t,112*128>;
using Mark=std::array<uint16_t,180*100>;
using Flag=std::array<uint16_t,24*16>;
inline std::array<Flag,46> flags{};
inline std::array<bool,46> flagValid{};
inline std::atomic<bool> flagsLoaded{};
inline Mark emblem{};
inline std::atomic<bool> available{};
struct Data {
 float seconds{};
 uint32_t mode{},color{},photo{};
 Label name{},nation{},opponent{};
 uint32_t flagId{};float local{};uint32_t fx{};float accent{};
 Label eventName{};
 Mark logo{};
 Flag flag{};
 Pixels pixels{};
};
static_assert(sizeof(Data)==96+sizeof(Mark)+sizeof(Flag)+sizeof(Pixels) && sizeof(Data)<=65536);
enum Scene : uint32_t { Dim, House, Single, Matchup, Fight, Interval, Winner, Champion, Pair, Panorama, Intro, Hold, Opening };
struct Panel {
 uint32_t id{},flagId{};
 Label name{},nation{};
 std::shared_ptr<const Pixels> portrait;
};
struct Cue {
 uint32_t mode{},color{},id{},flagId{};
 int event{};
 bool white{};
 float local{},accent{};
 uint32_t fx{};
 Label eventName{};
 Panel panels[2]{};
 Label name{},nation{},opponent{};
 std::shared_ptr<const Pixels> portrait;
 Clock::time_point stamp{};
};
inline std::mutex guard;
inline Cue current{};
inline bool finalBout(unsigned mode,unsigned pride,unsigned gp,unsigned last,unsigned bracket,unsigned cursor){
 return mode==8 && pride==1 && gp==1 && last==1 && bracket<=2 && cursor==(4u<<bracket)-1;
}
inline unsigned interlude(int phase,unsigned round,float elapsed){
 if(phase>=101 && phase<=116)return Interval;
 if((phase==-1 || phase==0) && (round || elapsed>0))return Fight;
 return Dim;
}
inline unsigned result(int phase,unsigned type,unsigned corner,bool released,bool final){
 if(!type || type>32 || corner>1)return Dim;
 if((phase==315 && released) || phase==215)return final?Champion:Winner;
 return Dim;
}
inline void post(Cue v){
 v.stamp=Clock::now();
 std::lock_guard lock(guard);current=std::move(v);
}
inline constexpr uint32_t fightPalette(int event,bool white){
 return white || event==56 || event==66 ? 4u : 2u;
}
inline Cue snapshot(bool white,int event=0){
 std::lock_guard lock(guard);
 if (current.white!=white || current.event!=event || Clock::now()-current.stamp>std::chrono::milliseconds(200))return {};
 return current;
}
inline const char* country(unsigned id){
 // plpm +0x56, lower six bits. Unknown flags get no caption.
 static constexpr const char* words[46]={
 "","USA","BRAZIL","CANADA","UK","MEXICO","BELARUS","CROATIA","NETHERLANDS","DENMARK",
 "FRANCE","JAPAN","ARMENIA","CZECH REPUBLIC","FINLAND","AUSTRIA","GERMANY","GREECE","HUNGARY","ITALY",
 "NORWAY","POLAND","PORTUGAL","ROMANIA","RUSSIA","SERBIA","SPAIN","SWEDEN","UKRAINE","CYPRUS",
 // In PRD_winflag, pwf_034 is byte-identical to pwf_001.
 "CHILE","CHINA","SOUTH KOREA","SOUTH AFRICA","USA","BAHAMAS","LEBANON","AUSTRALIA","COSTA RICA","CUBA",
 "IRAN","NEW ZEALAND","SURINAME","PHILIPPINES","VIETNAM","CAMEROON"};
 return id<46?words[id]:"";
}
inline Label caption(const char* text){
 Label v{};unsigned n=0;
 for(;n<15 && text[n];++n)v[n/4]|=uint32_t(uint8_t(text[n]))<<((n%4)*8);
 v[3]|=n<<24;return v;
}
}
