#pragma once
#include "src/gpu/shaders/hlsl/gp_stage_vs.hlsl.dxil.h"
#include "src/gpu/shaders/hlsl/gp_stage_ps.hlsl.dxil.h"
#include "gp_open.h"
#include <vector>
#include <cstring>

namespace bd::gpu::walkout {
// Consume an immutable, ordered native field exactly once per opening.
// No guest fighter slots, state writes, GPU readback or disk asset cache.
struct Stage {
  std::unique_ptr<plume::RenderShader> vs,ps;
  std::unique_ptr<plume::RenderPipeline> pipeline;
  std::unique_ptr<plume::RenderBuffer> data;
  std::unique_ptr<plume::RenderTexture> depth;
  std::unique_ptr<plume::RenderFramebuffer> fb;
  const plume::RenderTexture* color{};
  uint64_t generation{};
  bool tried{},transitioned{};
  u32 count{},ids[16]{},vertexCount{},textureStart{},priorShot{};

  struct Header {u32 magic,count,indices,geometry,material,id[16];};
  static constexpr u32 maxSize=144u<<20;
  static constexpr u32 atlas=7012352u;
  static bool valid(const Header& h,const Sample& v) {
    return h.magic==0x39305047u && h.count==v.entrants &&
        (v.models==2 ? (h.count>=2 && h.count<=16 && h.count%2==0) : (h.count==4 || h.count==8 || h.count==16)) &&
        !std::memcmp(h.id,v.records,sizeof(h.id)) && h.material==atlas*h.count &&
        h.indices>=3 && h.indices<=2400000 && !(h.indices%3) &&
        h.geometry>=4*h.indices+32 && h.geometry<=maxSize-256-h.material &&
        (h.geometry-4*h.indices)%32==0;
  }
  bool read(VideoState& s,const Sample& v){
    auto field=gp_open::consume(v.generation);
    if(!field || !v.generation || field->field.generation!=v.generation)return false;
    Header h{0x39305047u,field->field.count,field->indices,field->geometry,field->material,{}};
    std::memcpy(h.id,field->field.id,sizeof(h.id));
    const auto& bytes=field->bytes;
    if(!valid(h,v) || bytes.size()!=h.geometry+h.material)return false;
    // Validate on the immutable local snapshot before issuing GPU loads.
    for(u32 k=0;k<h.indices;++k){
      u32 ref;
      std::memcpy(&ref,bytes.data()+4*k,4);
      if(ref<4*h.indices || ref>h.geometry-32 || (ref-4*h.indices)%32)return false;
    }
    u32 seen=0;
    for(u32 k=4*h.indices;k<h.geometry;k+=32){
      u32 info[2]; float p[3],uv[2];
      std::memcpy(info,bytes.data()+k+24,8);
      std::memcpy(p,bytes.data()+k,12);
      std::memcpy(uv,bytes.data()+k+16,8);
      if((info[0]&255)>=h.count || (info[1]&255)>8 || !(std::abs(p[0])<55 && p[1]>=0 && p[1]<222 &&
          std::abs(p[2])<100 && std::abs(uv[0])<128 && std::abs(uv[1])<128))return false;
      seen|=1u<<(info[0]&255);
    }
    if(seen!=(1u<<h.count)-1)return false;
    textureStart=(h.geometry+255u)&~255u;
    data=CreateHostBuffer(s.device.get(),plume::RenderBufferDesc::UploadBuffer(
        textureStart+h.material,plume::RenderBufferFlag::VERTEX|plume::RenderBufferFlag::DEVICE_ADDRESSABLE),"GP static field");
    if(!data)return false;
    auto out=static_cast<u8*>(data->map());
    if(!out)return false;
    std::memcpy(out,bytes.data(),h.geometry);
    std::memcpy(out+textureStart,bytes.data()+h.geometry,h.material);
    data->unmap();
    vertexCount=h.indices;
    count=h.count;
    std::memcpy(ids,h.id,sizeof(ids));
    return true;
  }
  bool setup(VideoState& s,const Sample& v){
    if(!read(s,v))return false;
    if(pipeline && color==s.bound_fb_rt->texture && fb && depth)return true;
    // A different bout may have recreated the target.
    fb.reset();depth.reset();pipeline.reset();transitioned=false;
    vs=s.device->createShader(REBLUE_SHADER_BLOB(gp_stage_vs),"main",kHostShaderFormat);
    ps=s.device->createShader(REBLUE_SHADER_BLOB(gp_stage_ps),"main",kHostShaderFormat);
    if(!vs || !ps)return false;
    auto rt=s.bound_fb_rt;
    plume::RenderTextureDesc td{};
    td.dimension=plume::RenderTextureDimension::TEXTURE_2D;
    td.width=rt->width;td.height=rt->height;td.depth=1;td.mipLevels=1;td.arraySize=1;
    td.format=plume::RenderFormat::D32_FLOAT;
    td.flags=plume::RenderTextureFlag::DEPTH_TARGET;
    td.multisampling.sampleCount=s.pipelineState.sampleCount;
    td.committed=true;
    depth=CreateHostTexture(s.device.get(),td,"GP private depth");
    if(!depth)return false;
    color=rt->texture;
    plume::RenderFramebufferDesc fd{};
    fd.colorAttachments=&color;
    fd.colorAttachmentsCount=1;
    fd.depthAttachment=depth.get();
    fb=s.device->createFramebuffer(fd);
    if(!fb)return false;
    plume::RenderGraphicsPipelineDesc d{};
    d.pipelineLayout=s.pipeline_layout.get();
    d.vertexShader=vs.get();d.pixelShader=ps.get();
    d.depthEnabled=true;d.depthWriteEnabled=true;
    d.depthFunction=plume::RenderComparisonFunction::LESS;
    d.depthTargetFormat=td.format;
    d.cullMode=plume::RenderCullMode::NONE;
    d.primitiveTopology=plume::RenderPrimitiveTopology::TRIANGLE_LIST;
    d.renderTargetCount=1;
    d.renderTargetFormat[0]=s.pipelineState.renderTargetFormat;
    d.multisampling.sampleCount=td.multisampling.sampleCount;
    auto& b=d.renderTargetBlend[0];
    b=plume::RenderBlendDesc::Copy();b.renderTargetWriteMask=7;b.blendEnabled=true;
    b.srcBlend=plume::RenderBlend::ONE;b.dstBlend=plume::RenderBlend::INV_SRC_ALPHA;
    pipeline=CreateHostGraphicsPipeline(s.device.get(),d,"GP fixed stage");
    return bool(pipeline);
  }
  plume::RenderFramebuffer* prepare(VideoState& s,const Sample& v){
    if(data && (generation!=v.generation || !v.models)){
      s.buffer_graveyard[Video::RetireSlot("GP field")].push_back(std::move(data));
      count=vertexCount=priorShot=0;
    }
    if(generation!=v.generation){generation=v.generation;tried=false;}
    if(!v.models || !v.directed || !v.entrants || v.red || (v.step!=1 && v.step!=2) ||
       !s.draw_framebuffer_bound || !s.bound_fb_rt || !s.bound_fb_ds)return nullptr;
    if(!tried){
      tried=true;
      bool ok=setup(s,v);
      BD_INFO("[GP9] ready={} count={} triangles={} private_depth={}",ok,count,vertexCount/3,bool(depth));
    }
    if(!data || !pipeline || color!=s.bound_fb_rt->texture || v.entrants!=count ||
        std::memcmp(ids,v.records,sizeof(ids)))return nullptr;
    return GetFramebuffer(s,s.bound_fb_rt,s.bound_fb_ds);
  }
  void draw(VideoState& s,plume::RenderFramebuffer* restore,const Sample& v){
    auto cmd=s.command_list;
    if(!transitioned){
      plume::RenderTextureBarrier barrier(depth.get(),plume::RenderTextureLayout::DEPTH_WRITE);
      cmd->barriers(plume::RenderBarrierStage::GRAPHICS,&barrier,1);
      transitioned=true;
    }
    cmd->setFramebuffer(fb.get());
    cmd->clearDepthStencil(true,false,1.f,0);
    cmd->setPipeline(pipeline.get());
    cmd->setGraphicsRootDescriptor(data->at(0),4);
    cmd->setGraphicsRootDescriptor(data->at(textureStart),5);
    cmd->drawInstanced(vertexCount,1,0,0);
    cmd->setFramebuffer(restore);
    if(priorShot!=u32(v.step)){
      priorShot=u32(v.step);
      BD_INFO("[GP9] drew cut={} field={} triangles={} restored=true",priorShot,count,vertexCount/3);
    }
  }
};
}
