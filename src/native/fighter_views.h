#pragma once
#include "gpu/resources.h"
namespace bd::gpu::kit {
struct Strands {
  std::shared_ptr<Strands> alternate;
  bool visible{};
  // One ticket per successful Nape93 submission on this specific atlas.
  // A zero scale is unarmed, including on a newly attached texture.
  uint64_t templeFrame{};
  float templeScale{};
  std::unique_ptr<plume::RenderBuffer> vb,ib;
  u32 vertices{},indices{};
  float scale{};
  bool attempted{},ready{},submitted{};
};
struct Binding {
  std::weak_ptr<const Load> owner;
  Asset kind;
  GuestTexture *map{}, *detail{};
  std::shared_ptr<Strands> hair;
};
inline std::unordered_map<GuestTexture*,Binding> bindings;
inline std::mutex links;
inline std::vector<std::shared_ptr<Strands>> pendingHair[kNumFrames];
struct Match {Active owner;Asset kind=Count;};
// Read the complete base before Stage 2 may move the staging vector. The
// texture is an identifier for an already validated package, never a source
// of identity for another fighter or permission to share a mutable resource.
#ifdef UFC3_KIT_IMPL
inline Match Identify(u32 physical,u32 w,u32 h,const Data& stage){
  if(w!=512 && w!=1024 && w!=2048 && w!=128)return {};
  auto owner=Find(physical);
  if(!owner)return {};
  const auto& spec=*owner->spec;
  for(Asset a:{Atlas,ColorRef,NormalRef,EyeRef}){
    if(a>=spec.files)continue;
    const auto& data=owner->data[a];
    if(a==Atlas){
      if(w!=((spec.slot==280||spec.slot==340||spec.slot==281||spec.slot==341)?512:1024) || h!=spec.atlasHeight || stage.size()!=size_t(w)*h || data.size()<stage.size())continue;
      if(!std::memcmp(stage.data(),data.data(),stage.size()))return {owner,a};
    }else if(w==h && data==stage)return {owner,a};
  }
  return {};
}
#endif
}
