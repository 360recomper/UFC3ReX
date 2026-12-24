#pragma once
#include "wings.h"
#include "src/gpu/shaders/hlsl/wings_vs.hlsl.dxil.h"
#include "src/gpu/shaders/hlsl/wings_ps.hlsl.dxil.h"

REXCVAR_DECLARE(bool, ufc3_pride_wings);
REXCVAR_DECLARE(bool, ufc3_pride_show);
namespace bd::gpu::wings {
struct Screens {
 std::unique_ptr<plume::RenderShader> vs,ps;
 std::unique_ptr<plume::RenderPipeline> pipeline,spill;
 plume::RenderFormat color,depth;
 plume::RenderSampleCounts samples;
 plume::RenderComparisonFunction cmp;
 Data payload{};
 bool hasLogo{};
 std::shared_ptr<const Pixels> prior;
 explicit Screens(VideoState& s){
   const auto& state=s.pipelineState;
   color=state.renderTargetFormat;depth=state.depthStencilFormat;
   samples=state.sampleCount;cmp=state.zFunc;
   vs=s.device->createShader(REBLUE_SHADER_BLOB(wings_vs),"main",kHostShaderFormat);
   ps=s.device->createShader(REBLUE_SHADER_BLOB(wings_ps),"main",kHostShaderFormat);
   if(!vs || !ps)return;
   plume::RenderGraphicsPipelineDesc d{};
   d.pipelineLayout=s.pipeline_layout.get();
   d.vertexShader=vs.get();d.pixelShader=ps.get();
   d.depthEnabled=true;d.depthWriteEnabled=true;d.depthClipEnabled=true;
   d.depthFunction=cmp;d.depthTargetFormat=depth;
   d.cullMode=plume::RenderCullMode::NONE;
   d.primitiveTopology=plume::RenderPrimitiveTopology::TRIANGLE_LIST;
   d.renderTargetCount=1;d.renderTargetFormat[0]=color;
   d.multisampling.sampleCount=samples;
   auto& b=d.renderTargetBlend[0];
   b=plume::RenderBlendDesc::Copy();b.renderTargetWriteMask=7;
   pipeline=CreateHostGraphicsPipeline(s.device.get(),d,"PRIDE side screens");
   d.depthWriteEnabled=false;
   b.blendEnabled=true;b.srcBlend=plume::RenderBlend::ONE;b.dstBlend=plume::RenderBlend::ONE;
   spill=CreateHostGraphicsPipeline(s.device.get(),d,"PRIDE stage wash");
   BD_INFO("[wings] ready={} target={}x{}",bool(pipeline),s.render_target->width,s.render_target->height);
 }
};
// Borrow only the verified audience camera. The two quads share one draw
// and the guest depth buffer. No change to guest index or vertex bindings.
inline void submit(VideoState& s,bool white,int event=0) {
 static u32 previous=~0u,mode=~0u,hero=0,portrait=0;
 const auto frame=pride_lighting::arenaFrame;
 const auto& state=s.pipelineState;
 static u32 lastSpill=~0u;
 static const void* sceneTarget=nullptr;
 static const void* sceneDepth=nullptr;
 const bool late=frame==previous;
 if((late && (lastSpill==frame || sceneTarget!=s.render_target || sceneDepth!=s.depth_stencil)) ||
    !s.current_pso || !s.pixel_shader || !s.pixel_shader->shaderCacheEntry ||
    !s.render_target || s.render_target->width<960 || !s.depth_stencil || !state.zEnable ||
    state.occlusionCounting || state.renderTargetFormat==plume::RenderFormat::UNKNOWN ||
    state.depthStencilFormat==plume::RenderFormat::UNKNOWN)return;
 const auto hash=s.pixel_shader->shaderCacheEntry->hash;
 const bool gpPass=white?(hash==0x7FF942126E458F6Aull && !state.zWriteEnable):hash==0x7C0903918C14191Bull;
 if(late){
   if(!gpPass && hash!=0x602684961A86F142ull && hash!=0x8FBDE19E3F039C87ull)return;
 }else switch(hash){
   case 0x792C95B4489ABC44ull: case 0x2600231B7F80E674ull:
   case 0xA2EFB11AC6BD7079ull: case 0x4F1CF87A3284A1ABull:
   case 0xCF1FC656CB9629D7ull: case 0xEF1DF4D89E61B7CEull:break;
   default:return;
 }
 static Screens boards(s);
 if(!boards.pipeline || state.renderTargetFormat!=boards.color || state.depthStencilFormat!=boards.depth ||
    state.sampleCount!=boards.samples || (!gpPass && state.zFunc!=boards.cmp))return;
 auto v=snapshot(white,event);
 const bool gp2003=event==56 && (v.mode==Intro || v.mode==Pair || v.mode==Panorama);
 if(event && !gp2003 && v.mode!=Fight && v.mode!=Interval && v.mode!=Winner && v.mode!=Champion && v.mode!=Opening && v.mode!=Single)return;
 // D3D12 SV_VertexID starts at zero even for a non-zero first vertex.
 // Supply the panel index explicitly for split cards and the separate glow draw.
 auto pieces=[&](u32 first,u32 count){
   const u32 args[4]={first,boards.payload.mode,0,0};
   s.command_list->setGraphicsPushConstants(kCopyPushConstantRangeIndex,args,kCopyPushConstantByteOffset,sizeof(args));
   s.command_list->drawInstanced(count*6,1,0,0);
 };
 if(late){
   const bool gp=boards.payload.mode==Pair || boards.payload.mode==Panorama || boards.payload.mode==Intro;
   const auto scene=boards.payload.mode;
   const bool opening=scene==Opening || (scene==Single && REXCVAR_GET(ufc3_pride_show));
   // Before fighters enter the frame only the arena pass may be present.
   // Accept either verified pass once, on the original color/depth pair.
   if(!boards.spill || scene!=v.mode)return;
   if(!opening && (gp!=gpPass || (!gp && scene!=Fight && scene!=Interval && scene!=Winner && scene!=Champion)))return;
   lastSpill=frame;
   if(gp && boards.payload.mode!=mode)return;
   auto lights=UploadHostBytes(&boards.payload,80,256);
   if(!lights.size)return;
   auto* cmd=s.command_list;
   cmd->setGraphicsRootDescriptor(lights.ref,2);
   cmd->setPipeline(boards.spill.get());
   // 16..22 are the audience. Keep the house dark through introductions.
   pieces(3,opening?13:20);
   pieces(24,4);
   static u32 lastMode=~0u,lastHero=0,lastLog=0;
   if(lastMode!=scene || lastHero!=hero || (opening && frame-lastLog>=300)){
     BD_INFO("[wings] lit frame={} mode={} hero={} audience={}",frame,scene,hero,!opening);
     lastMode=scene;lastHero=hero;lastLog=frame;
   }
   cmd->setPipeline(s.current_pso);
   InvalidateSharedBinding();
   return;
 }
 sceneTarget=s.render_target;sceneDepth=s.depth_stencil;
 auto& data=boards.payload;
 if(!boards.hasLogo && available.load(std::memory_order_acquire)){
   data.logo=emblem;boards.hasLogo=true;
 }
 static auto begin=Clock::now();
 data.seconds=std::chrono::duration<float>(Clock::now()-begin).count();
 data.mode=v.mode;data.local=v.local;data.accent=v.accent;data.fx=v.fx;
 // Low four bits remain the owner stage FX mask. Solo wash follows Show.
 if(v.mode==Single && REXCVAR_GET(ufc3_pride_show))data.fx|=16u;
 auto* cmd=s.command_list;
 const bool rotate=v.mode==Fight && v.accent>0.f;
 const bool split=v.mode==Pair || v.mode==Interval || rotate;
 const bool stage=v.mode==Pair || v.mode==Intro || v.mode==Panorama || v.mode==Champion;
 const bool lights=stage || v.mode==Opening || (v.mode==Single && REXCVAR_GET(ufc3_pride_show)) || v.mode==Fight || v.mode==Interval || v.mode==Winner;
 for(unsigned side=0;side<(split?2u:1u);++side){
   const Panel empty{};
   const auto& p=(v.mode==Fight && !rotate)?empty:v.panels[side];
   const auto& pic=p.id?p.portrait:v.portrait;
   data.color=split && !rotate?(side?3:1):v.color;
   data.photo=pic?1u:0u;
   data.name=p.id?p.name:v.name;data.nation=p.id?p.nation:v.nation;data.opponent=v.opponent;data.eventName=v.eventName;
   unsigned index=p.id?p.flagId:v.flagId;
   data.flagId=index<flags.size() && flagsLoaded.load(std::memory_order_acquire) && flagValid[index]?index:0;
   if(data.flagId)data.flag=flags[data.flagId];
   if(pic!=boards.prior){
     boards.prior=pic;
     if(pic)data.pixels=*pic;
   }
   auto length=data.photo?sizeof(Data):(data.flagId?offsetof(Data,pixels):offsetof(Data,flag));
   auto upload=UploadHostBytes(&data,length,256);
   if(!upload.size)break;
   cmd->setGraphicsRootDescriptor(upload.ref,2);
   cmd->setPipeline(boards.pipeline.get());
   pieces(side,split?1:2);
   if(side==0){
     pieces(28,8);
     pieces(36,3);
     if(stage)pieces(2,1);
   }
   if(!side && !stage && boards.hasLogo && v.mode!=Dim && v.mode!=Hold && REXCVAR_GET(ufc3_pride_show))
     pieces(23,1);
 }
 cmd->setPipeline(s.current_pso);
 InvalidateSharedBinding();
 if(mode!=data.mode || hero!=v.id || portrait!=data.photo || previous+1!=frame)
   BD_INFO("[wings] frame={} white={} mode={} slot={} color={} photo={} flag={} panels={}/{} images={}/{} wash={}",frame,white,data.mode,v.id,data.color,data.photo,data.flagId,v.panels[0].id,v.panels[1].id,bool(v.panels[0].portrait),bool(v.panels[1].portrait),lights && bool(boards.spill));
 previous=frame;mode=data.mode;hero=v.id;portrait=data.photo;
}
}
