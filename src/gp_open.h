#pragma once
#include <cstdint>
#include <atomic>
#include <string>
#include <mutex>
#include <memory>
#include <vector>

namespace gp_open {
// A field is valid only after the game has resolved every first-round match.
// No stock state, game RNG or persistent flags belong to this presentation.
struct EventTitle { uint32_t line[2][4]{}; };
struct Field {
  uint32_t count{};
  uint32_t id[16]{};
  uint32_t labels[16][4]{};
  uint64_t generation{};
  EventTitle title{};
};
struct Packed {
 Field field{};
 uint32_t indices{},geometry{},material{};
 std::vector<uint8_t> bytes;
};
std::shared_ptr<const Packed> consume(uint64_t generation);
void beginTitle(unsigned count);
void drawTitle(unsigned count,float t,float w,float h);
void onBout(uint8_t* base,uint32_t tour);
inline uint32_t count(uint32_t size) { return size<3 ? 4u<<size : 0; }
inline bool valid(const Field& f,uint32_t blue,uint32_t red,bool event=false) {
  if (event ? (f.count<2 || f.count>16 || f.count%2) :
              (f.count!=4 && f.count!=8 && f.count!=16)) return false;
  if (!((blue==f.id[0] && red==f.id[1]) || (red==f.id[0] && blue==f.id[1]))) return false;
  for(unsigned i=0;i<f.count;++i) {
    if(!f.id[i] || f.id[i]>=9999) return false;
    for(unsigned k=0;k<i;++k) if (f.id[k]==f.id[i]) return false;
  }
  return true;
}
inline bool allow(uint32_t mode,uint32_t stage,uint32_t roundIndex,uint32_t pride,
                  uint32_t gp,uint32_t finalFlag,uint32_t camera) {
  return mode==8 && stage==20 && roundIndex==0 && pride==1 && gp==1 && !finalFlag && (camera==1 || camera==2);
}
// Extra venues that keep the stock Saitama stage and PRIDE walk the ceremony is staged on.
// 56 = GP 2003 ring. 90 = PRIDE Octagon White, whose cage only changes the later door and intro takes.
struct Venue { int id{}; bool pride{}; int base{}; bool pac{},cageEntrance{}; int oct{}; };
inline bool venue(const Venue& v) {
  if(!v.pride || v.base!=20 || !v.pac) return false;
  return (v.id==56 && v.oct==2) || (v.id==90 && v.oct==0 && v.cageEntrance);
}
inline void label(uint32_t (&dst)[4],std::string s,uint32_t fallback) {
  // Compact LED display. Keep a numeric fallback for unknown or non-Latin records.
  auto last=s.find_last_not_of(' ');
  if(last!=std::string::npos) s.resize(last+1);
  auto start=s.find(' ');
  if(start!=std::string::npos) s=s.substr(start+1);
  if(s.size()>15) s=s.substr(s.find_last_of(' ')+1);
  for(auto& c:s) {
    if(c>='a' && c<='z') c-=32;
    if((c<'A'||c>'Z') && (c<'0'||c>'9') && c!='-' && c!=' ' && c!='\'') {s.clear();break;}
  }
  if(s.empty() || s.size()>15) s=std::to_string(fallback);
  for(auto& v:dst) v=0;
  dst[3]=uint32_t(s.size())<<24;
  for(unsigned i=0;i<s.size();++i) dst[i/4]|=uint32_t(s[i])<<((i%4)*8);
}
std::string name(uint32_t id);
inline std::mutex guard;
inline Field lineup{};
inline std::atomic<uint64_t> readyTitle{};
inline uint32_t owner{};
inline void save(uint32_t tour,Field f) {
  std::lock_guard lock(guard);
  owner=tour;
  lineup=f;
}
inline Field read(uint32_t tour) {
  std::lock_guard lock(guard);
  return tour && owner==tour ? lineup : Field{};
}
}
