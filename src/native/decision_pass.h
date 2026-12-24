#pragma once
#include "decision.h"
#include "src/gpu/shaders/hlsl/decision_ps.hlsl.dxil.h"

namespace bd::gpu::decision {
struct Lighting {
  std::unique_ptr<plume::RenderShader> ps;
  std::unique_ptr<plume::RenderPipeline> front, rear;
  plume::RenderFormat color, depth;
  plume::RenderSampleCounts samples;
  explicit Lighting(VideoState& s) {
    auto& state=s.pipelineState;
    color=state.renderTargetFormat;
    depth=state.depthStencilFormat;
    samples=state.sampleCount;
    ps=s.device->createShader(REBLUE_SHADER_BLOB(decision_ps),"main",kHostShaderFormat);
    if (!ps) return;
    plume::RenderGraphicsPipelineDesc d{};
    d.pipelineLayout=s.pipeline_layout.get();
    d.vertexShader=s.copy_vs.get();
    d.pixelShader=ps.get();
    d.depthEnabled=true;
    d.depthWriteEnabled=false;
    d.depthTargetFormat=depth;
    d.cullMode=plume::RenderCullMode::NONE;
    d.primitiveTopology=plume::RenderPrimitiveTopology::TRIANGLE_LIST;
    d.renderTargetCount=1;
    d.renderTargetFormat[0]=color;
    d.multisampling.sampleCount=samples;
    auto& b=d.renderTargetBlend[0];
    b=plume::RenderBlendDesc::Copy();
    b.renderTargetWriteMask=7;
    b.blendEnabled=true;
    b.srcBlend=plume::RenderBlend::DEST_COLOR;
    b.dstBlend=plume::RenderBlend::ZERO;
    d.depthFunction=plume::RenderComparisonFunction::GREATER;
    front=CreateHostGraphicsPipeline(s.device.get(),d,"decision key");
    d.depthFunction=plume::RenderComparisonFunction::LESS_EQUAL;
    rear=CreateHostGraphicsPipeline(s.device.get(),d,"decision house");
    BD_INFO("[P7] depth light ready={} fmt={} ds={}",bool(front && rear),int(color),int(depth));
  }
};
inline void submit(VideoState& s) {
  static u32 last=~0u;
  const auto frame=pride_lighting::arenaFrame;
  if (frame==last || !s.pixel_shader || !s.pixel_shader->shaderCacheEntry ||
      !s.render_target || !s.depth_stencil || !s.current_pso ||
      s.render_target->width < 960 || s.pipelineState.occlusionCounting) return;
  // The paired late character passes share the full-size scene depth and
  // precede the additive flashes, post effects and independent score panel.
  const auto shader = s.pixel_shader->shaderCacheEntry->hash;
  if (shader != 0x602684961A86F142ull && shader != 0x8FBDE19E3F039C87ull) return;
  Sample values;
  {
    std::lock_guard lock(guard);
    if (std::chrono::steady_clock::now()-stamp > std::chrono::milliseconds(150)) return;
    values = light;
  }
  static Lighting pass(s);
  if (!pass.front || !pass.rear || pass.color!=s.pipelineState.renderTargetFormat ||
      pass.depth!=s.pipelineState.depthStencilFormat || pass.samples!=s.pipelineState.sampleCount) return;
  static unsigned count=0;
  if (last+1!=frame || (count%60)==0 || values.reveal>0) {
    BD_INFO("[P7] frame={} previous={} count={} level={:.3f} reveal={} plane={:.6f}",frame,last,count,values.level,int(values.reveal),values.depth);
  }
  ++count;
  last=frame;
  auto* cmd=s.command_list;
  static_assert(sizeof(Sample)==16);
  for (int i=0;i<2;i++) {
    cmd->setPipeline(i ? pass.rear.get() : pass.front.get());
    cmd->setGraphicsPushConstants(kCopyPushConstantRangeIndex,&values,kCopyPushConstantByteOffset,sizeof(values));
    cmd->drawInstanced(3,1,0,0);
    values.level=-values.level;
  }
  cmd->setPipeline(s.current_pso);
}
} // namespace bd::gpu::decision
