#pragma once
#include "gpu/shaders/shader_cache.h"
#include "gpu/device.h"
#include "gpu/texture_upload.h"
#include "fighter_select.h"
#include "fighter_views.h"
#include "fighter_split.h"
namespace bd::gpu {
bool SvrStreamInfo(u32,u32,u32&,u32&,u32&);
}
namespace bd::gpu::kit {
// The approved strand variants use the original vertex shader and palette.
// Only the verified material's pixel program is substituted.
inline bool GroomReady(VideoState& s,const Load& load,std::shared_ptr<Strands>& choice,u32 device){
  std::vector<u8> sample;
  u32 step=0;
  if(!SvrReadStream0Vertices(device,0,2,sample,step)||step!=56||sample.size()<56)return false;
  float xyz[3];std::memcpy(xyz,sample.data(),12);
  auto& ref=load.spec->anchor;
  float scale=xyz[1]/ref[1];
  if(!(scale>.90f && scale<1.10f && std::abs(xyz[0]-ref[0]*scale)<.003f && std::abs(xyz[2]-ref[2]*scale)<.003f))return false;
  // The preview and the loaded fight can use the same texture while
  // presenting differently scaled vertices. Recheck the anchor on every
  // lead draw. Keep at most two scales with the parent texture's fence.
  if(choice->attempted && std::abs(choice->scale-scale)>.000005f){
    if(!choice->alternate)choice->alternate=std::make_shared<Strands>();
    choice=choice->alternate;
  }
  auto& h=*choice;
  if(h.attempted)return h.ready && std::abs(h.scale-scale)<=.000005f;
  h.attempted=true;
  const auto& source=load.data[Groom];
  Data v(source.data(),source.data()+source.size());
  // The original finish.vb is checked by fighter_select before this upload.
  if(load.spec->slot==272 && v.size()==2769*56) {
    struct Offset {unsigned i;float x,z;};
    static constexpr Offset nape[]={
#include "nape.inc"
    };
    for(const auto& o:nape){
      float xyz[3];auto* dst=v.data()+56*o.i;
      std::memcpy(xyz,dst,12);xyz[0]+=o.x;xyz[2]+=o.z;std::memcpy(dst,xyz,12);
    }
  }
  const auto& ib=load.data[Indices];
  h.vertices=u32(v.size()/56);h.indices=u32(ib.size()/4);h.scale=scale;
  for(u32 i=0;i<h.vertices;i++){
    auto* dst=v.data()+56*i;
    float x[3];std::memcpy(x,dst,12);for(auto& f:x)f*=scale;std::memcpy(dst,x,12);
    std::memcpy(dst+12,sample.data()+12,28);std::memcpy(dst+44,sample.data()+44,8);
  }
  auto upload=[&](auto& buf,const auto& bytes,bool index){
    auto desc=index?plume::RenderBufferDesc::IndexBuffer(u32(bytes.size()),plume::RenderHeapType::UPLOAD)
                   :plume::RenderBufferDesc::VertexBuffer(u32(bytes.size()),plume::RenderHeapType::UPLOAD);
    buf=CreateHostBuffer(s.device.get(),desc,"fighter-strands");
    if(!buf)return false;
    auto* ptr=buf->map();if(!ptr)return false;
    std::memcpy(ptr,bytes.data(),bytes.size());buf->unmap();return true;
  };
  if(!upload(h.vb,v,false)||!upload(h.ib,ib,true)){h.vb.reset();h.ib.reset();return false;}
  BD_INFO("[kit] groom serial={} vertices={} indices={} scale={}",load.serial,h.vertices,h.indices,scale);
  h.ready=true;
  return true;
}
// The verified 2002 and 1993 kits share the same rigid temple strip.
// Require the matching slot and model before arming or consuming a ticket.
inline bool HasKenTempleStrip(const Spec& spec) {
  return (spec.slot == 272 && spec.model == 272) ||
         (spec.slot == 271 && spec.model == 271);
}
// Approved 271_t and 272_t mesh 21. Two other strips also contain 3832 indices,
// but use a different layout and different positions. Test both sides
// of the rigid strip in the same units as the submitted groom.
inline bool MatchTempleStrip(u32 dev, u32 fetch, float scale) {
  constexpr u32 vertices = 1278, stride = 36;
  if ((fetch & 0x03FFFFFCu) != vertices * stride) return false;
  constexpr float ends[2][3] = {
      {7.7178221f, -178.5516663f, -5.4522829f},
      {-9.3022146f, -178.0603790f, -3.0121655f}};
  std::vector<u8> sample;
  for (u32 i = 0; i < 2; ++i) {
    u32 step = 0;
    if (!SvrReadStream0Vertices(dev, i * (vertices - 1), 1, sample, step) ||
        step != stride || sample.size() != stride) return false;
    float xyz[3];
    std::memcpy(xyz, sample.data(), sizeof(xyz));
    for (u32 j = 0; j < 3; ++j)
      if (!(std::abs(xyz[j] - ends[i][j] * scale) < .003f)) return false;
  }
  return true;
}
struct Scope {
  VideoState& s;
  GuestTexture* saved[2]{};
  GuestShader* shader{};
  Active owner;
  std::shared_ptr<Strands> hair;
  std::shared_ptr<Strands> root;
  bool skip{},skin{},temple{};
  void bind(unsigned slot,GuestTexture* image){
    saved[slot]=s.textures[slot];s.textures[slot]=image;MarkTextureSlotDirty(slot);
  }
  void note(unsigned event,u32 count){
    if(!REXCVAR_GET(ufc3_kit_trace))return;
    static uint64_t last[2][7]{},hits[2][7]{};
    auto& id=last[owner->lane][event];
    auto& n=hits[owner->lane][event];
    if(id!=owner->serial){n=0;id=owner->serial;}
    if((++n==1)||n%600==0)
      BD_INFO("[kit] draw serial={} lane={} model={} attire={} event={} count={} calls={}",id,owner->lane,owner->spec->model,owner->attire,event,count,n);
  }
  Scope(VideoState& video,bool indexed,u32 count,u32 dev,u32 first):s(video){
    if(!indexed || !any.load(std::memory_order_relaxed) || !s.textures[0] || !s.pixel_shader || !s.vertex_shader)return;
    const bool candidate = count == 3832 && s.input_slots[0].stride == 36;
    bool barnettEyes=count==8349 && s.input_slots[0].stride==36;
    if (!candidate && !barnettEyes && s.input_slots[0].stride != 56) return;
    Binding color{},norm{};
    {
      std::lock_guard guard(links);
      auto it=bindings.find(s.textures[0]);if(it==bindings.end())return;
      color=it->second;
      auto ni=bindings.find(s.textures[1]);if(ni!=bindings.end())norm=ni->second;
    }
    owner=color.owner.lock();
    if(!owner || lanes[owner->lane].load()!=owner)return;
    auto& spec=*owner->spec;
    // A new lead invalidates the previous ticket even if preparation,
    // pipeline binding or submission of this lead subsequently fails.
    if (color.kind == Atlas && color.hair && count == spec.hair[0])
      color.hair->templeScale = 0;
    if (barnettEyes && ((spec.slot!=280 && spec.slot!=340 && spec.slot!=281 && spec.slot!=341) || color.kind!=EyeRef))return;
    if (candidate && (!HasKenTempleStrip(spec) ||
                      color.kind != Atlas || !color.hair)) return;
    u32 lo,hi,stride;
    if(!SvrStreamInfo(dev,0,lo,hi,stride) || stride!=((candidate||barnettEyes) ? 36u : 56u))return;
    auto pa=lo&0x1FFFFFFCu;
    if(pa<owner->lo || pa>=owner->hi){
      note(5,count);return;
    }
    auto* vs=s.vertex_shader->shaderCacheEntry;
    auto* ps=s.pixel_shader->shaderCacheEntry;
    if(!vs||!ps)return;
    if(color.kind==Atlas){
      if(ps->hash!=0x8FBDE19E3F039C87ull||vs->hash!=0xA607FED6BA9FDAABull||
         !count||std::find(std::begin(spec.hair),std::end(spec.hair),count)==std::end(spec.hair))return;
      if (candidate) {
        auto& atlas = *color.hair;
        const float scale = atlas.templeScale;
        atlas.templeScale = 0;  // consume once, fail open on any mismatch
        if (!first && atlas.visible && scale > 0 && atlas.templeFrame == SvrFrameIndex() &&
            owner->hi - pa >= 1278u * 36u && MatchTempleStrip(dev, hi, scale))
          temple = true;
        return;
      }
      if(count!=spec.hair[0]){// Never hide Barnett's fallback hair on the strength of an earlier frame.
        const bool barnett=spec.slot==280||spec.slot==340||spec.slot==281||spec.slot==341;
        skip=color.hair->visible && (!barnett || color.hair->templeFrame==SvrFrameIndex());
        if (barnett) color.hair->visible=false;
        return;}
      color.hair->visible=false;
      auto choice=color.hair;
      if(!GroomReady(s,*owner,choice,dev))return;
      static GuestShader shaders[std::size(indexTable)];
      auto& q=shaders[owner->spec-indexTable];
      if(!q.shader){
        auto& b=owner->data[Pixel];
        q.type=ResourceType::PixelShader;q.constantUse=s.pixel_shader->constantUse;
        q.shaderCacheEntry=ps;
        q.shader=s.device->createShader(b.data(),b.size(),"main",plume::RenderShaderFormat::DXIL);
        if(!q.shader)return;
      }
      shader=s.pixel_shader;s.pixel_shader=&q;s.dirtyStates.pipelineState=true;
      root=color.hair;hair=choice;return;
    }
    if(color.kind==EyeRef){
      if(count==((spec.slot==280||spec.slot==340||spec.slot==281||spec.slot==341)?8349:966) && vs->hash==0x289980DF8D83F8B9ull && ps->hash==0x797574E2FA8FFA78ull){
        bind(0,color.detail);note(2,count);
      }
      return;
    }
    if(color.kind!=ColorRef || !norm.map || norm.kind!=NormalRef || norm.owner.lock()!=owner)return;
    size_t off=0;bool head=false;
    for(auto size:spec.strip){
      if(size==count && count && (off+size)*4<=owner->data[Head].size()){
        std::vector<u32> indices;
        head=SvrReadDeviceIndices(dev,first,count,indices)&&indices.size()==count &&
          !std::memcmp(indices.data(),owner->data[Head].data()+4*off,count*4);
        if(head)break;
      }
      off+=size;
    }
    bind(0,head?color.detail:color.map);bind(1,head?norm.detail:norm.map);
    note(head?1:0,count);
    skin=REXCVAR_GET(ufc3_kit_subdivide) && vs->hash==0xD4EBF3BFAE1C73FFull;
  }
  bool submit(u32 dev,u32 first,u32 count,int base,u32 prim){
    if (temple) {
      // Recheck ownership at submission. Returning false keeps the guest draw.
      if (base || prim != 6 || lanes[owner->lane].load() != owner) return false;
      note(6,count);
      return true;
    }
    if(hair){
      auto& h=*hair;
      plume::RenderVertexBufferView v(h.vb->at(0),h.vertices*56);
      plume::RenderIndexBufferView i(h.ib->at(0),h.indices*4,plume::RenderFormat::R32_UINT);
      s.command_list->setVertexBuffers(0,&v,1,s.input_slots);
      s.command_list->setIndexBuffer(&i);
      s.command_list->drawIndexedInstanced(h.indices,1,0,0,0);
      s.dirtyStates.vertexStreamFirst=0;s.dirtyStates.vertexStreamLast=0;s.dirtyStates.indices=true;
      root->visible=true;
      root->templeFrame=SvrFrameIndex();
      if (HasKenTempleStrip(*owner->spec) && h.ready) {
        root->templeFrame = SvrFrameIndex();
        root->templeScale = h.scale;
      }
      note(3,count);
      return true;
    }
    if(!skin||count<64||count>40000||base||prim!=6)return false;
    std::vector<u8> raw;std::vector<u32> ii;u32 stride;
    if(!SvrReadWholeStream0(dev,2097152,raw,stride)||stride!=56||raw.size()%56||
       !SvrReadDeviceIndices(dev,first,count,ii)||ii.size()!=count||*std::max_element(ii.begin(),ii.end())>=raw.size()/56)return false;
    if(!refine(s,raw,ii))return false;
    note(4,count);return true;
  }
  ~Scope(){
    for(unsigned i=0;i<2;i++)if(saved[i]){s.textures[i]=saved[i];MarkTextureSlotDirty(i);}
    if(shader){s.pixel_shader=shader;s.dirtyStates.pipelineState=true;}
  }
};
}
