#pragma once
#include "pt6_data.h"
#include "fighter_kit.h"
#include "ufc_resources.h"
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <windows.h>
#include <bcrypt.h>
#include <rex/filesystem.h>
#include "../mod_pack.h"
#pragma comment(lib, "bcrypt.lib")
#ifdef UFC3_KIT_IMPL
REXCVAR_DEFINE_BOOL(ufc3_fighter_kits, false, "ufc3", "Use verified PC fighter sidecars in the active pack");
REXCVAR_DEFINE_BOOL(ufc3_kit_subdivide, false, "ufc3", "Subdivide eligible skin triangles in verified kits");
REXCVAR_DEFINE_BOOL(ufc3_kit_trace, false, "ufc3", "Log per-load fighter binding decisions");
#else
REXCVAR_DECLARE(bool, ufc3_kit_subdivide);
REXCVAR_DECLARE(bool, ufc3_kit_trace);
#endif
namespace bd::gpu::kit {
using Data=std::vector<u8>;
enum Asset : unsigned { Pac, Atlas, Groom, Indices, Pixel, ColorRef, NormalRef, EyeRef, Body, Bump, Face, Relief, Eyes, Head, Count };
struct File {const char* name; unsigned size; const char* hash;};
struct Spec {
  unsigned slot,model,attires;
  const char* name;
  unsigned atlasHeight;
  float anchor[3];
  unsigned hair[8],strip[18],files;
  File assets[Count];
};
inline constexpr Spec indexTable[]={
#include "fighter_index.inc"
};
// Keep validation and reads on one read-only mapping. Deny write and delete
// sharing while a kit is active. This avoids a committed private copy of each
// atlas and lets Windows reclaim clean pages under memory pressure.
class Blob {
  HANDLE file=INVALID_HANDLE_VALUE;
  const u8* view{};
  size_t length{};
public:
  Blob()=default;
  Blob(const Blob&)=delete;
  Blob& operator=(const Blob&)=delete;
  void reset(){
    if(view)UnmapViewOfFile(view);
    if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
    file=INVALID_HANDLE_VALUE;view=nullptr;length=0;
  }
  ~Blob(){reset();}
  bool open(const std::filesystem::path& path,unsigned expected){
    file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    LARGE_INTEGER size{};
    if(file==INVALID_HANDLE_VALUE || !GetFileSizeEx(file,&size) || !expected || size.QuadPart!=expected)return false;
    HANDLE map=CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr);
    if(!map)return false;
    view=static_cast<const u8*>(MapViewOfFile(map,FILE_MAP_READ,0,0,expected));
    CloseHandle(map);
    if(!view)return false;
    length=expected;return true;
  }
  size_t size()const{return length;}
  const u8* data()const{return view;}
  template<class Other> bool operator==(const Other& b)const{
    return view && length==b.size() && !std::memcmp(view,b.data(),length);
  }
};
struct Load {
  const Spec* spec;
  unsigned lane,attire,lo,hi;
  uint64_t serial;
  Blob data[Count];
};
using Active=std::shared_ptr<const Load>;
inline std::atomic<Active> lanes[2];
inline std::atomic<uint64_t> nextSerial{};
inline std::mutex loading[2];
inline std::atomic<bool> any{};
#ifdef UFC3_KIT_IMPL
inline bool ReadVerified(const std::filesystem::path& path,const File& f,Blob& data) {
  if(!data.open(path,f.size))return false;
  BCRYPT_ALG_HANDLE alg{};
  if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
  UCHAR digest[32];
  auto status=BCryptHash(alg,nullptr,0,const_cast<u8*>(data.data()),f.size,digest,sizeof digest);
  BCryptCloseAlgorithmProvider(alg,0);
  if(status<0)return false;
  constexpr char hex[]="0123456789abcdef";
  for(unsigned i=0;i<32;i++)
    if(hex[digest[i]>>4]!=f.hash[2*i] || hex[digest[i]&15]!=f.hash[2*i+1])return false;
  return true;
}
inline Active Find(unsigned pa){
  if(!any.load(std::memory_order_relaxed))return {};
  for(auto& cell:lanes){
    auto p=cell.load();
    if(p && pa>=p->lo && pa<p->hi)return p;
  }
  return {};
}
bool NativeLids(uint32_t pa){
  auto load=Find(pa);
  if(!load)return false;
  static std::atomic<uint64_t> seen[2]{};
  if(REXCVAR_GET(ufc3_kit_trace) && seen[load->lane].exchange(load->serial)!=load->serial)
    BD_INFO("[kit] native lids serial={} lane={} model={}",load->serial,load->lane,load->spec->model);
  return true;
}
// The caller has the actual load code and the attire picker translation. No
// preview preference or global fighter name participates in render selection.
void Loaded(uint8_t* mem,uint32_t loader,uint32_t slot,uint32_t model,uint32_t real){
  if(!REXCVAR_GET(ufc3_fighter_kits)||!ufc3_pack::Active())return;
  auto rd=[&](u32 va){u32 x;std::memcpy(&x,mem+va,4);return _byteswap_ulong(x);};
  // The loader object can live in the opposite corner's storage. Use
  // the game's destination heap field (also traced by sub_82BCF1D8).
  const auto heap=rd(loader+40);
  if(heap==19 || heap==20){
    const unsigned lane=heap-19;
    std::lock_guard guard(loading[lane]);
    if(auto old=lanes[lane].exchange({}))
      SvrMirrorsInvalidateRange(old->lo,old->hi-old->lo);
    auto gpu=0x8335a8c0u+64*heap;
    auto lo=rd(gpu+4),hi=rd(gpu+8);
    if(REXCVAR_GET(ufc3_kit_trace))
      BD_INFO("[kit] load lane={} loader={:08X} slot={} model={} attire={} gpu={:08X}-{:08X}",lane,loader,slot,model,real,lo,hi);
    if(hi<=lo || hi>0x20000000 || hi-lo<32u*1024*1024 || real>=32)return;
    for(auto& spec:indexTable){
      if(slot!=spec.slot || model!=spec.model || !(spec.attires&(1u<<real)))continue;
      try {
        const auto root=rex::to_path(rex::cvar::GetFlagByName("mods_root"));
        if(root.empty())return;
        auto dir=root/"DAT"/"chara"/std::to_string(slot);
        auto p=std::make_shared<Load>();
        p->spec=&spec;p->lane=lane;p->attire=real;p->lo=lo;p->hi=hi;p->serial=++nextSerial;
        for(unsigned i=0;i<spec.files;i++){
          auto& f=spec.assets[i];
          if(!ReadVerified(pt6::input((i==Pac?dir:dir/"pc"/std::to_string(real))/f.name),f,p->data[i])){
            BD_WARN("[kit] fallback lane={} slot={} attire={} invalid={}",lane,slot,real,f.name);
            return;
          }
          if(i==Pac)p->data[i].reset();
        }
        auto& ib=p->data[Indices];auto n=p->data[Groom].size()/56;
        if(!n || p->data[Groom].size()%56 || ib.size()%4)return;
        for(size_t off=0;off<ib.size();off+=4){
          u32 k;std::memcpy(&k,ib.data()+off,4);if(k>=n)return;
        }
        lanes[lane].store(p);
        any.store(true);
        // A reload can reuse a header and every byte, including both eye maps.
        // Invalidate renderer checks only, never free guest storage.
        SvrMirrorsInvalidateRange(lo,hi-lo);
        BD_INFO("[kit] ready serial={} lane={} slot={} model={} attire={} name={} vertices={}",p->serial,lane,slot,model,real,spec.name,n);
      }catch(const std::exception&){BD_WARN("[kit] validation failed slot={}",slot);}
      return;
    }
    return;
  }
  if(REXCVAR_GET(ufc3_kit_trace))BD_INFO("[kit] outside loader={:08X} slot={} model={} attire={}",loader,slot,model,real);
}
#endif
}
