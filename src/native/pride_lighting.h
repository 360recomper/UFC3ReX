#pragma once
#include <string>
#include <filesystem>
#include <windows.h>
#include "gpu/host_resource_heap.h"
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "gpu/device.h"
#include "gpu/resources.h"
#include "gpu/shaders/shader_cache.h"
#include "core/logging.h"
namespace bd::gpu::pride_lighting {
// Optional PRIDE event rig. Borrow the active audience pass
// camera and depth buffer. Keep the original RT alpha, PSO, VB and IB intact.
extern u32 arenaFrame;
struct Rig {
 const char* meshName;
 explicit Rig(const char* file="rig.mesh") : meshName(file) {}
 using Format=plume::RenderFormat;
 std::unique_ptr<plume::RenderShader> vs,ps,glow;
 std::unique_ptr<plume::RenderPipeline> solid,halo;
 std::unique_ptr<plume::RenderBuffer> mesh,indices;
 u32 vertices=0;
 plume::RenderInputSlot slot{0,40};
 u32 count=0,extra=0,submitted=0,prior=~0u;
 Format rt{},ds{};
 plume::RenderSampleCounts samples{};
 plume::RenderComparisonFunction cmp{};
 bool attempted=false;
 u32 glowFrame=~0u,glows=0;
 const void* sceneColor=nullptr;
 const void* sceneDepth=nullptr;
 static std::vector<u8> read(const std::filesystem::path& root,const char* file){
  auto path=root/file;
  FILE* f=_wfopen(path.c_str(),L"rb");
  if(!f)return {};
  std::fseek(f,0,SEEK_END);auto size=std::ftell(f);std::rewind(f);
  if(size<=0||size>16000000){std::fclose(f);return {};}
  std::vector<u8> bytes(size);
  if(std::fread(bytes.data(),1,bytes.size(),f)!=bytes.size())bytes.clear();
  std::fclose(f);
  // Only load the expected sidecars from this build. Reject incomplete copies.
  u64 digest=14695981039346656037ull;
  for(auto x:bytes) digest=(digest^x)*1099511628211ull;
  if (std::string_view(file)=="saitama.mesh" && bytes.size()==5181660 && digest==0x577B2AC5ABF0D9D2ull) return bytes;
  if (std::string_view(file)=="saitama.vs" && bytes.size()==6584 && digest==0x9C3D89B9B3E9EC40ull) return bytes;
  if (std::string_view(file)=="linen.bin" && bytes.size()==407832 && digest==0x2FE2E692A126C01Eull) return bytes;
  if (std::string_view(file)=="glow.ps" && bytes.size()==3920 && digest==0x5718DDB1A46282B5ull) return bytes;
  if (std::string_view(file)=="lighting.bin" && bytes.size()==8241708 && digest==0xFD8D85F6144ADF71ull) return bytes;
  if (std::string_view(file)=="crown.mesh" && bytes.size()==4548188 && digest==0x59E8B310B07EB9C4ull) return bytes;
  if (std::string_view(file)=="crown.vs" && bytes.size()==7092 && digest==0x469A0756572D25DCull) return bytes;
  if (std::string_view(file)=="crown.ps" && bytes.size()==5900 && digest==0xCBA8D9B9D8E1333Full) return bytes;
  if (std::string_view(file)=="deck.bin" && bytes.size()==234780 && digest==0x46A652EA8A3443CEull) return bytes;
  if (std::string_view(file)=="pads.bin" && bytes.size()==433668 && digest==0xA1416461EC0DB39Dull) return bytes;
  if (std::string_view(file)=="octagon.mesh" && bytes.size()==1590972 && digest==0xA7E38C4C05369B30ull) return bytes;
  if (std::string_view(file)=="rig.mesh" && bytes.size()==1700740 && digest==0x3EB7342ACD9F8551ull) return bytes;
  if (std::string_view(file)=="truss.ps" && bytes.size()==5636 && digest==0x6DDBF08CD1DA6C1Cull) return bytes;
  if (std::string_view(file)=="truss.vs" && bytes.size()==6176 && digest==0x257684FE984D6352ull) return bytes;
  return {};
 }
 bool init(VideoState& s,const std::filesystem::path& root){
  auto data=read(root,meshName);
  if(data.size()<12)return false;
  std::memcpy(&count,data.data(),4);std::memcpy(&extra,data.data()+4,4);
  std::memcpy(&vertices,data.data()+8,4);
  if(!count||count%3||extra%6||12+40*size_t(vertices)+4*(size_t(count)+extra)!=data.size())return false;
  for(size_t i=12+40*vertices;i<data.size();i+=4){
   u32 ix;std::memcpy(&ix,data.data()+i,4);if(ix>=vertices)return false;
  }
  auto load=[&](auto& shader,const char* name){
   auto code=read(root,name);
   if(code.empty())return false;
   shader=s.device->createShader(code.data(),code.size(),"main",plume::RenderShaderFormat::DXIL);
   return bool(shader);
  };
  if(!load(vs,std::string_view(meshName)=="saitama.mesh" ? "saitama.vs" : (std::string_view(meshName)=="crown.mesh" ? "crown.vs" : "truss.vs"))||!load(ps,std::string_view(meshName)=="crown.mesh" ? "crown.ps" : "truss.ps")||!load(glow,"glow.ps"))return false;
  mesh=CreateHostBuffer(s.device.get(),plume::RenderBufferDesc::VertexBuffer(40*vertices,plume::RenderHeapType::UPLOAD),"pride towers");
  indices=CreateHostBuffer(s.device.get(),plume::RenderBufferDesc::IndexBuffer(4*(count+extra),plume::RenderHeapType::UPLOAD),"pride indices");
  if(!mesh||!indices)return false;
  auto* v=mesh->map();if(!v)return false;
  std::memcpy(v,data.data()+12,40*vertices);mesh->unmap();
  auto* i=indices->map();if(!i)return false;
  std::memcpy(i,data.data()+12+40*vertices,4*(count+extra));indices->unmap();
  auto& state=s.pipelineState;
  rt=state.renderTargetFormat;ds=state.depthStencilFormat;samples=state.sampleCount;cmp=state.zFunc;
  plume::RenderGraphicsPipelineDesc d{};
  d.pipelineLayout=s.pipeline_layout.get();
  d.vertexShader=vs.get();d.pixelShader=ps.get();
  d.depthEnabled=true;d.depthWriteEnabled=true;d.depthClipEnabled=true;
  d.depthFunction=cmp;d.depthTargetFormat=ds;
  d.cullMode=plume::RenderCullMode::NONE;
  d.primitiveTopology=plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  d.renderTargetCount=1;d.renderTargetFormat[0]=rt;d.multisampling.sampleCount=samples;
  plume::RenderInputElement elements[]={
   {"POSITION",0,0,Format::R32G32B32_FLOAT,0,0},
   {"COLOR",0,1,Format::R32G32B32A32_FLOAT,0,12},
   {"TEXCOORD",0,2,Format::R32G32B32_FLOAT,0,28}};
  d.inputElements=elements;d.inputElementsCount=3;d.inputSlots=&slot;d.inputSlotsCount=1;
  auto& b=d.renderTargetBlend[0];
  b=plume::RenderBlendDesc::Copy();b.renderTargetWriteMask=7;
  solid=CreateHostGraphicsPipeline(s.device.get(),d,"PRIDE truss");
  if(!solid)return false;
  d.pixelShader=glow.get();d.depthWriteEnabled=false;
  b.blendEnabled=true;b.dstBlend=plume::RenderBlend::ONE;
  halo=CreateHostGraphicsPipeline(s.device.get(),d,"PRIDE lamp glow");
  BD_INFO("[truss] mesh={} count={} glow={} target={}x{} zfunc={} sample={}",meshName,count,extra,s.render_target->width,s.render_target->height,int(cmp),int(samples));
  return bool(halo);
 }
 void draw(VideoState& s,const std::filesystem::path& root,unsigned mode){
  auto& state=s.pipelineState;
  const auto frame=arenaFrame;
  const bool late=prior==frame;
  if((late&&(glowFrame==frame||mode<2))||!s.current_pso||!s.render_target||!s.depth_stencil||
    s.render_target->width<960||!state.zEnable||state.renderTargetFormat==Format::UNKNOWN||
    state.depthStencilFormat==Format::UNKNOWN||!s.pixel_shader||!s.pixel_shader->shaderCacheEntry)return;
  auto hash=s.pixel_shader->shaderCacheEntry->hash;
  // The crowd overwrites glow drawn with the opaque lamps. Wait for
  // the late fighter pass with the same view layout and depth target.
  if(late){
   // In Saitama wides the late fighter pass can be entirely absent.
   // Use the walkout translucent pass once, on the same scene targets only.
   const bool wide=hash==0x7C0903918C14191Bull && std::string_view(meshName)=="saitama.mesh";
   if(!wide && hash!=0x602684961A86F142ull && hash!=0x8FBDE19E3F039C87ull)return;
   if(sceneColor!=s.render_target||sceneDepth!=s.depth_stencil)return;
  }else{
   // A portrait also has a torso. Only the live venue has the seating pass.
   // This also covers establishment shots before a fighter enters the view.
   switch(hash){
    case 0x792C95B4489ABC44ull: case 0x2600231B7F80E674ull:
    case 0xA2EFB11AC6BD7079ull: case 0x4F1CF87A3284A1ABull:
    case 0xCF1FC656CB9629D7ull: case 0xEF1DF4D89E61B7CEull: break;
    default:return;
   }
  }
  if(!attempted){
   attempted=true;
   if(!init(s,root)){BD_WARN("[truss] could not prepare {}",meshName);return;}
  }
  if(!halo||rt!=state.renderTargetFormat||ds!=state.depthStencilFormat||cmp!=state.zFunc||samples!=state.sampleCount)return;
  if(late)glowFrame=frame;
  else{prior=frame;sceneColor=s.render_target;sceneDepth=s.depth_stencil;}
  auto* cmd=s.command_list;
  plume::RenderVertexBufferView view(mesh->at(0),40*vertices);
  plume::RenderIndexBufferView iv(indices->at(0),4*(count+extra),Format::R32_UINT);
  cmd->setPipeline(late?halo.get():solid.get());
  cmd->setVertexBuffers(0,&view,1,&slot);
  cmd->setIndexBuffer(&iv);
  if(!late)cmd->drawIndexedInstanced(count,1,0,0,0);
  if(mode>=2 && late){
   cmd->drawIndexedInstanced(extra,1,count,0,0);
   if(hash==0x7C0903918C14191Bull){
     static unsigned alternate=0;
     if(++alternate%60==1) BD_INFO("[GP23] wide lamp pass frame={} count={}",frame,alternate);
   }
   ++glows;
  }
  cmd->setPipeline(s.current_pso);
  cmd->setIndexBuffer(&s.index_view);
  cmd->setVertexBuffers(0,s.vertex_views,1,s.input_slots);
  if(!late&&++submitted%60==1)BD_INFO("[truss] {} frame={} draws={} glows={} pass={:016X}",meshName,frame,submitted,glows,hash);
 }
};
}
