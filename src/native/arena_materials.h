#pragma once
#include <array>
#include <unordered_map>
#include "pride_lighting_active.h"
#include "pride_lighting.h"
REXCVAR_DEFINE_BOOL(ufc3_arena_lighting, false, "ufc3",
                    "Opt in to venue environments and PRIDE rigs with fighter lighting");
REXCVAR_DEFINE_BOOL(ufc3_saitama_rig, false, "ufc3", "Confirmed Saitama ring high square with arena lighting");
REXCVAR_DEFINE_BOOL(ufc3_saitama_rope, false, "ufc3", "Stock Saitama rope diffuse lift with arena lighting");
REXCVAR_DEFINE_BOOL(ufc3_octagon_white_surface, false, "ufc3", "Neutral mat and padding in PRIDE Octagon White");
REXCVAR_DEFINE_BOOL(ufc3_octagon_towers, false, "ufc3", "PRIDE Octagon White four-post rig");
namespace bd::gpu::pride_lighting {
static Rig& crownRig(){static Rig cage("crown.mesh");return cage;}
static bool useCrown(){
  return REXCVAR_GET(ufc3_octagon_towers) && !compareOld.load();
}
static bool suspended=false;
std::atomic<bool> bypassArena{false};
static const std::filesystem::path& directory() {
  static const auto dir=[]()->std::filesystem::path {
    wchar_t buf[32768]{};
    const auto n=GetModuleFileNameW(nullptr,buf,std::size(buf));
    if(!n || n>=std::size(buf)) return {};
    return std::filesystem::path(buf).parent_path()/L"arena6";
  }();
  return dir;
}
using skin_material::Route;
// One bounded file contains both alpha-test states for each pixel program.
// Each look references the programs it uses by index. A missing pair leaves
// the original draw intact. Never try to reopen a missing file each frame.
struct Materials {
  struct Pair : Route {
    unsigned offset[2]{}, size[2]{};
    bool tried = false;
  };
  using Table = std::unordered_map<u64, unsigned>;
  std::array<Table, unsigned(Look::White)+1> routes;
  std::vector<u8> bytes;
  std::unique_ptr<Pair[]> pairs;
  bool valid=false;
  explicit Materials(const std::filesystem::path& root,const char* file="lighting.bin") {
    bytes=Rig::read(root,file);
    if (bytes.size()<12 || std::memcmp(bytes.data(),"AL01",4)) return;
    unsigned pos=4;
    auto word=[&](){unsigned v; std::memcpy(&v,bytes.data()+pos,4);pos+=4;return v;};
    const auto count=word(),entries=word();
    if (!count || count>1024 || entries>4096 || entries*16+12>bytes.size()) return;
    for (unsigned i=0;i<entries;++i) {
      const auto look=word(), index=word();
      const auto lo=word(), hi=word();
      if (index>=count || !look || look>=routes.size() ||
          !routes[look].emplace((u64(hi)<<32)|lo,index).second) return;
    }
    pairs=std::make_unique<Pair[]>(count);
    for (unsigned i=0;i<count;++i) for (unsigned k=0;k<2;++k) {
      if (pos+4>bytes.size()) return;
      const auto size=word();
      if (size<32 || size>bytes.size()-pos || std::memcmp(bytes.data()+pos,"DXBC",4)) return;
      pairs[i].offset[k]=pos;
      pairs[i].size[k]=size;
      pos+=size;
    }
    valid=pos==bytes.size();
  }
  Route* get(VideoState& s, const PipelineState& state, Look look) {
    auto* old=state.pixelShader;
    if (!valid || !old || !state.vertexShader || !old->shaderCacheEntry ||
        old->shaderCacheEntry->specConstantsMask!=2u || state.occlusionCounting ||
        !(state.colorWriteEnable & 7u) || state.renderTargetFormat==plume::RenderFormat::UNKNOWN)
      return nullptr;
    const auto& map=routes[unsigned(look)];
    const auto hash=old->shaderCacheEntry->hash;
    const auto it=map.find(hash);
    if (it==map.end()) return nullptr;
    auto& pair=pairs[it->second];
    if (pair.failed) return nullptr;
    if (!pair.tried) {
      pair.tried=true;
      auto& ps=pair.shader;
      ps.type=ResourceType::PixelShader;
      ps.constantUse=old->constantUse;
      for (unsigned k=0;k<2;++k) {
        auto sh=s.device->createShader(bytes.data()+pair.offset[k],pair.size[k],"main",plume::RenderShaderFormat::DXIL);
        if (!sh) { pair.failed=true; BD_WARN("[arena6] shader fallback {:016X}",hash); return nullptr; }
        ps.linkedShaders.emplace(k*2,std::move(sh));
      }
      ps.shaderCacheEntry=old->shaderCacheEntry;
      BD_INFO("[arena] look={} shader={:016X}",unsigned(look),hash);
    }
    return pair.shader.shaderCacheEntry==old->shaderCacheEntry ? &pair : nullptr;
  }
};
static Look effective=Look::Stock;
static Materials& materials() {
  static Materials data(directory());
  return data;
}
static Look environment(Look requested) {
  if(requested==Look::Stock || requested==Look::Dojo) return Look::Stock;
  if(directory().empty() || !materials().valid) {
    static bool warned=false;
    if(!warned) BD_WARN("[arena6] invalid or missing arena6 pack, keeping Stage 5");
    warned=true;
    return Look::Stock;
  }
  return requested;
}
static Rig& tallSquare() {
  static Rig large("saitama.mesh");
  return large;
}
constexpr bool overheadStrip(u32 part,u32 count){
  switch(part){
   case 1: case 5:return count==23;
   case 2:return count==71;
   case 3:return count==119;
   case 4:return count==144;
   case 6:return count==3477;
   case 7:return count==431 || count==2215;
   case 8:return count==215;
   default:return false;
  }
}
static Materials& whiteDeck() {
  static Materials data(directory(),"deck.bin");
  return data;
}
static Materials& whitePads() {
  static Materials data(directory(),"pads.bin");
  return data;
}
static Materials& ropeMaterials() {
  static Materials data(directory(),"linen.bin");
  return data;
}
void submitRig(VideoState& s) {
  if(effective==Look::White) {
    if (useCrown()) {
      auto& crown=crownRig();
      crown.draw(s,directory(),2);
      if (!crown.attempted || crown.halo) return;
    }
    static Rig cage("octagon.mesh");
    cage.draw(s,directory(),2);
  } else if(effective>=Look::GP && effective<=Look::Bushido) {
    if (suspended) {
      auto& large=tallSquare();
      large.draw(s,directory(),2);
      if (!large.attempted || large.halo) return;
    }
    static Rig ring;
    ring.draw(s,directory(),2);
  }
}
}
