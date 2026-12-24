#pragma once
#include "walkout.h"
#include "wings.h"
#include "src/gpu/shaders/hlsl/fountain_vs.hlsl.dxil.h"
#include "src/gpu/shaders/hlsl/fountain_ps.hlsl.dxil.h"
#include "src/gpu/shaders/hlsl/walkout_ps.hlsl.dxil.h"
#include "gp_stage.h"

REXCVAR_DECLARE(bool, ufc3_walkout_sparks);
REXCVAR_DECLARE(bool, ufc3_walkout_pyro);
REXCVAR_DECLARE(int32_t, ufc3_walkout_lights);
namespace bd::gpu::walkout {
struct Lights {
  std::unique_ptr<plume::RenderShader> ps, sparkVs, sparkPs;
  std::unique_ptr<plume::RenderPipeline> house,key, fountain;
  plume::RenderFormat color, depth;
  plume::RenderSampleCounts samples;
  explicit Lights(VideoState& s) {
    const auto& state = s.pipelineState;
    color = state.renderTargetFormat;
    depth = state.depthStencilFormat;
    samples = state.sampleCount;
    ps = s.device->createShader(REBLUE_SHADER_BLOB(walkout_ps),"main",kHostShaderFormat);
    if (!ps) return;
    plume::RenderGraphicsPipelineDesc d{};
    d.pipelineLayout = s.pipeline_layout.get();
    d.vertexShader = s.copy_vs.get();
    d.pixelShader = ps.get();
    d.depthEnabled = true;
    d.depthWriteEnabled = false;
    d.depthTargetFormat = depth;
    d.cullMode = plume::RenderCullMode::NONE;
    d.primitiveTopology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
    d.renderTargetCount = 1;
    d.renderTargetFormat[0] = color;
    d.multisampling.sampleCount = samples;
    auto& b = d.renderTargetBlend[0];
    b = plume::RenderBlendDesc::Copy();
    b.renderTargetWriteMask = 7;
    b.blendEnabled = true;
    b.srcBlend = plume::RenderBlend::ONE;
    b.dstBlend = plume::RenderBlend::INV_SRC_ALPHA;
    d.depthFunction = plume::RenderComparisonFunction::LESS_EQUAL;
    house = CreateHostGraphicsPipeline(s.device.get(),d,"walkout spill");
    b.srcBlend = plume::RenderBlend::DEST_COLOR;
    b.dstBlend = plume::RenderBlend::ONE;
    d.depthFunction = plume::RenderComparisonFunction::GREATER;
    key = CreateHostGraphicsPipeline(s.device.get(),d,"walkout key");
    if (REXCVAR_GET(ufc3_walkout_lights)==3 ? REXCVAR_GET(ufc3_walkout_pyro) : REXCVAR_GET(ufc3_walkout_sparks)) {
      sparkVs=s.device->createShader(REBLUE_SHADER_BLOB(fountain_vs),"main",kHostShaderFormat);
      sparkPs=s.device->createShader(REBLUE_SHADER_BLOB(fountain_ps),"main",kHostShaderFormat);
      if (sparkVs && sparkPs) {
        d.vertexShader=sparkVs.get();
        d.pixelShader=sparkPs.get();
        b.srcBlend=plume::RenderBlend::ONE;
        b.dstBlend=plume::RenderBlend::INV_SRC_COLOR;
        d.depthFunction=plume::RenderComparisonFunction::LESS_EQUAL;
        fountain=CreateHostGraphicsPipeline(s.device.get(),d,"walkout sparks");
      }
    }
    BD_INFO("[P5] pipelines ready={} sparks={}",bool(house && key),bool(fountain));
  }
};
// The late translucent draw appears in both stage wides and performer shots.
// Run before the guest shared CBV upload so b2 is rebound by the ordinary path.
inline void submit(VideoState& s,int event=0) {
  static u32 previous = ~0u, count = 0;
  const u32 frame = pride_lighting::arenaFrame;
  if (frame == previous || !s.current_pso || !s.pixel_shader || !s.pixel_shader->shaderCacheEntry ||
      !s.render_target || s.render_target->width < 960 || !s.depth_stencil ||
      !s.pipelineState.zEnable || s.pipelineState.occlusionCounting) return;
  // The ring pass is absent in White. Its cage shader also runs earlier
  // with depth writes on. Only the late translucent pass has the final depth.
  const auto hash=s.pixel_shader->shaderCacheEntry->hash;
  const bool white=pride_lighting::effective==pride_lighting::Look::White;
  if (white ? (hash!=0x7FF942126E458F6Aull || s.pipelineState.zWriteEnable)
            : (hash!=0x7C0903918C14191Bull)) return;
  Sample v;
  {
    std::lock_guard guard(lock);
    if (Clock::now()-stamp > std::chrono::milliseconds(150)) return;
    if(sampleEvent!=event)return;
    v = sample;
  }
  if (v.white != white) return;
  static Lights pass(s);
  if (!pass.key || !pass.house || pass.color != s.pipelineState.renderTargetFormat ||
      pass.depth != s.pipelineState.depthStencilFormat || pass.samples != s.pipelineState.sampleCount) return;
  static_assert(offsetof(Sample,generation)==352);
  static Stage stage;
  auto restore=stage.prepare(s,v);
  // Never submit the procedural lineup when a full-model pass is unavailable.
  if (v.entrants && v.models && !restore) return;
  v.models=restore ? (v.models==2 ? 2u : 1u) : 0u;
  if (v.burst==1 && !pass.fountain) v.burst = 0;
  constexpr size_t bytes=offsetof(Sample,generation);
  static std::array<uint8_t,bytes+sizeof(wings::Mark)> branded{};
  static bool copied=false;
  if(v.entrants){
    if(!copied && wings::available.load(std::memory_order_acquire)){
      std::memcpy(branded.data()+bytes,wings::emblem.data(),sizeof(wings::Mark));copied=true;
    }
    std::memcpy(branded.data(),&v,bytes);
  }
  auto data = v.entrants ? UploadHostBytes(branded.data(),branded.size(),256) : UploadHostBytes(&v,bytes,256);
  if (!data.size) return;
  auto* cmd = s.command_list;
  cmd->setGraphicsRootDescriptor(data.ref, 2);
  for (unsigned i = 0; i < (v.step >= 3 ? 2u : 1u); ++i) {
    const u32 flags[4] = {i,0,0,0};
    cmd->setPipeline(i ? pass.key.get() : pass.house.get());
    cmd->setGraphicsPushConstants(kCopyPushConstantRangeIndex,flags,kCopyPushConstantByteOffset,sizeof(flags));
    cmd->drawInstanced(3,1,0,0);
  }
  // The GP salute begins with audience cue 10. No solo fountain over the field.
  const bool wide=v.directed==2 && v.models && v.entrants && v.step==2 && !v.red;
  if (wide && pass.fountain && v.burst>0 && v.seconds<float(gpWideSeconds-.90)) {
    cmd->setPipeline(pass.fountain.get());
    cmd->drawInstanced(6,8192,0,0);
  } else if (!wide && v.burst==1 && v.seconds>1.04f && v.seconds<3.30f) {
    cmd->setPipeline(pass.fountain.get());
    cmd->drawInstanced(6,832,0,0);
  }
  if(!v.entrants && v.step==2 && (v.stageFx&16u) && v.burst>0 &&
     pass.fountain && v.seconds>.78f && v.seconds<3.80f){
    // Distinguish the extra volley from a simultaneous spark fountain.
    const u32 volley[4]={0,35,0,0};
    cmd->setGraphicsPushConstants(kCopyPushConstantRangeIndex,volley,kCopyPushConstantByteOffset,sizeof(volley));
    cmd->setPipeline(pass.fountain.get());
    cmd->drawInstanced(6,1536,0,0);
  }
  if(restore)stage.draw(s,restore,v);
  if(restore && v.directed==2){
    // Stage changed the framebuffer. Rebind the shared constants for the HUD.
    const u32 hud[4]={2,0,0,0};
    cmd->setPipeline(pass.house.get());
    cmd->setGraphicsRootDescriptor(data.ref,2);
    cmd->setGraphicsPushConstants(kCopyPushConstantRangeIndex,hud,kCopyPushConstantByteOffset,sizeof(hud));
    cmd->drawInstanced(3,1,0,0);
  }
  cmd->setPipeline(s.current_pso);
  InvalidateSharedBinding();
  if (previous+1 != frame || count%30 == 0)
    BD_INFO("[P5] frame={} prior={} count={} step={} red={} time={:.3f} amount={:.2f} pyro={} palette={} fx={}",
        frame,previous,count,int(v.step),int(v.red),v.seconds,v.level,int(v.burst),int(v.palette>8?v.palette-8:v.palette),v.stageFx);
  previous = frame;
  ++count;
}
}

