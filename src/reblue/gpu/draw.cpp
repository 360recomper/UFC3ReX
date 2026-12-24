#include "brazil_wrap.h"
/**
 * @file    gpu/draw.cpp
 * @brief   What every draw flushes: the guest render state read, the PSO
 *          lookup, and the constant buffer uploads.
 *
 * @copyright Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *            All rights reserved.
 * @license   BSD 3-Clause License
 *            See LICENSE file in the project root for full license text.
 */
#if defined(SVR_NATIVE_RENDERER)
#include "ufc_frame_diag.h"
#endif
#include "gpu/frame.h"
#if defined(SVR_NATIVE_RENDERER)
#include "ufc_resources.h"
#endif

#include <chrono>
#include <cstddef>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <cstring>
#include <mutex>

#include <plume_render_interface.h>

#include "core/logging.h"
#include "core/memory_helpers.h"
#include "core/profiling.h"
#include "gpu/backend.h"
#include "gpu/constant_buffers.h"
#include "gpu/format.h"
#include "gpu/pipeline/pipeline_cache.h"
#include "gpu/pipeline/pso_recorder.h"

#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
#include "skin_material.h"
#include "arena_materials.h"
#include "pride_rope.h"
#include "decision_pass.h"
#include "walkout_pass.h"
#include "wings_pass.h"
#include "ufc_geometry.h"
namespace bd::gpu::pride_lighting {
bool replaceRoof(VideoState& s,u32 count,u32 dev,u32 base,u32 first) {
  const bool cage=effective==Look::White && useCrown();
  if(!cage && (!suspended || !presentationRing(effective)))return false;
  auto& r=cage ? crownRig() : tallSquare();
  switch(count){
   case 248:case 23:case 71:case 119:case 144:case 215:case 431:case 2215:case 3477:break;
   default:return false;
  }
  u32 part=s.textures[0]?s.textures[0]->saitamaPart:0;
  const bool same=r.halo && r.prior==arenaFrame && r.sceneColor==s.render_target && r.sceneDepth==s.depth_stencil;
  if(!same)return false;
  if(count==248){
    // The legacy cable strip includes the distant stage too. Replay the three
    // original, even-parity stage ranges only for the exact stock sequence.
    std::vector<u8> v;
    u32 stride=0;
    if(!SvrReadStream0Vertices(dev,base,1,v,stride)||stride<12)return false;
    float xyz[3];
    std::memcpy(xyz,v.data(),12);
    if(!(std::abs(xyz[0]+180.00781f)<.015f && std::abs(xyz[1]+2839.87158f)<.015f &&
         std::abs(xyz[2]-3324.31421f)<.015f))return false;
    std::vector<u32> indices;
    if(!SvrReadDeviceIndices(dev,first,count,indices))return false;
    u64 tag=14695981039346656037ull;
    for(auto k:indices) tag=(tag^k)*1099511628211ull;
    if(tag!=0xdbdc8dafdfcad613ull)return false;
    s.command_list->drawIndexedInstanced(30,1,first,static_cast<i32>(base),0);
    s.command_list->drawIndexedInstanced(9,1,first+40,static_cast<i32>(base),0);
    s.command_list->drawIndexedInstanced(9,1,first+60,static_cast<i32>(base),0);
    static bool logged=false;
    if(!logged) BD_INFO("[roof5] retained entrance cables only frame={}",arenaFrame);
    logged=true;
    return true;
  }
  struct Test {u32 id,n,vertexCount; float ends[6];};
  static constexpr Test tests[]={
    {4,144,96,{360.00040f,-1065.40833f,-401.99921f,-515.99957f,-994.01727f,-515.99969f}},
    {5,23,16,{402.00012f,-1017.40881f,-401.99930f,558.00012f,-946.01776f,-515.99921f}},
    {7,431,288,{316.99982f,-933.01697f,-553.49066f,-314.77713f,-906.20673f,-508.48151f}},
    {8,215,144,{255.00026f,-929.34271f,-531.49084f,-572.26807f,-886.92334f,-543.98401f}},
    {6,3477,2560,{-393.99963f,-1061.40967f,-394.00012f,-482.69293f,-990.01862f,-522.00018f}},
    {7,2215,1452,{316.99832f,-933.01855f,-553.49097f,370.17133f,-962.03851f,-563.67584f}},
    {8,215,144,{225.00017f,-916.48816f,-516.17023f,-531.17920f,-929.62567f,-502.89481f}},
  };
  // Different scenery can have identical materials. Fingerprint its actual local positions.
  static unsigned hits[9]={};
  if(!overheadStrip(part,count) && count!=71 && count!=119){
    static thread_local std::vector<u8> buf;
    u32 step=0;
    if(!SvrReadStream0Vertices(dev,base,1,buf,step) || step<12)return false;
    float p[6]={};
    std::memcpy(p,buf.data(),12);
    for(auto& t:tests) {
      if(count!=t.n || std::abs(p[0]-t.ends[0])>.015f || base>0x7fffffffu)continue;
      if(!SvrReadStream0Vertices(dev,base+t.vertexCount-1,1,buf,step) || step<12)continue;
      std::memcpy(p+3,buf.data(),12);
      bool exact=true;
      for(unsigned i=0;i<6;++i)exact &= std::abs(p[i]-t.ends[i])<.015f;
      if(exact){part=t.id;break;}
    }
  }
  const bool hide=same && overheadStrip(part,count);
  if(part<9 && part && hits[part]++<1)
    BD_INFO("[roof5] part={} count={} same={} removed={} frame={} on={}",part,count,same,hide,arenaFrame,r.prior);
  return hide;
}
}
#endif

namespace bd::gpu {
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
thread_local bool cornerHand = false;
#endif
namespace {

// BD g_renderStateCache: DWORD array indexed by D3DRS byte offset, written
// only by bdSetRenderState.
constexpr u32 kRenderStateCacheVa = 0x82DBE1A8;

// Guest D3DRENDERSTATETYPE byte offsets. Only the fields
// ReadDeviceRenderState consumes are modeled.
struct BdRenderStateCache {
  u8 pad_0000[40];            // +0x00
  be_u32 zEnable;             // +0x28 (40)  D3DRS_ZENABLE
  be_u32 zFunc;               // +0x2C (44)  D3DRS_ZFUNC
  be_u32 zWriteEnable;        // +0x30 (48)  D3DRS_ZWRITEENABLE
  be_u32 fillMode;            // +0x34 (52)  D3DRS_FILLMODE
  be_u32 cullMode;            // +0x38 (56)  D3DRS_CULLMODE
  u8 pad_003C[48];            // +0x3C
  be_u32 stencilEnable;       // +0x6C (108) D3DRS_STENCILENABLE
  be_u32 twoSidedStencilMode; // +0x70 (112) D3DRS_TWOSIDEDSTENCILMODE
  be_u32 stencilFail;         // +0x74 (116) D3DRS_STENCILFAIL
  be_u32 stencilZFail;        // +0x78 (120) D3DRS_STENCILZFAIL
  be_u32 stencilPass;         // +0x7C (124) D3DRS_STENCILPASS
  be_u32 stencilFunc;         // +0x80 (128) D3DRS_STENCILFUNC
  be_u32 stencilRef;          // +0x84 (132) D3DRS_STENCILREF
  // Cache 0 means never-set and must read as the X360 runtime default
  // 0xFFFFFFFF (BD never writes STENCILMASK/STENCILWRITEMASK).
  be_u32 stencilMask;      // +0x88 (136) D3DRS_STENCILMASK
  be_u32 stencilWriteMask; // +0x8C (140) D3DRS_STENCILWRITEMASK
  u8 pad_0090[212 - 144];  // +0x90
  be_u32 colorWriteEnable; // +0xD4 (212) D3DRS_COLORWRITEENABLE
};
static_assert(offsetof(BdRenderStateCache, zEnable) == 40);
static_assert(offsetof(BdRenderStateCache, zFunc) == 44);
static_assert(offsetof(BdRenderStateCache, zWriteEnable) == 48);
static_assert(offsetof(BdRenderStateCache, fillMode) == 52);
static_assert(offsetof(BdRenderStateCache, cullMode) == 56);
static_assert(offsetof(BdRenderStateCache, stencilEnable) == 108);
static_assert(offsetof(BdRenderStateCache, twoSidedStencilMode) == 112);
static_assert(offsetof(BdRenderStateCache, stencilFail) == 116);
static_assert(offsetof(BdRenderStateCache, stencilZFail) == 120);
static_assert(offsetof(BdRenderStateCache, stencilPass) == 124);
static_assert(offsetof(BdRenderStateCache, stencilFunc) == 128);
static_assert(offsetof(BdRenderStateCache, stencilRef) == 132);
static_assert(offsetof(BdRenderStateCache, stencilMask) == 136);
static_assert(offsetof(BdRenderStateCache, stencilWriteMask) == 140);
static_assert(offsetof(BdRenderStateCache, colorWriteEnable) == 212);

// Blend state comes from the Xenos register shadow, where the guest SDK folds
// AlphaBlendEnable and friends together across many call sites.
// RB_BLENDCONTROL0: COLOR_SRCBLEND[4:0] COLOR_COMB_FCN[7:5]
// COLOR_DESTBLEND[12:8] ALPHA_SRCBLEND[20:16] ALPHA_COMB_FCN[23:21]
// ALPHA_DESTBLEND[28:24], raw D3DBLEND/D3DBLENDOP. RB_COLORCONTROL bit 31 is
// the alpha master enable.
#if defined(SVR_NATIVE_RENDERER)
// SvR (2008 and 2009 share this layout): render state comes from the Xenos register values SvR's
// D3D library keeps in the device, one dword per register, in the blocks its draw functions flush
// (2008: sub_825AB3E8 -> sub_8223BDD8 / sub_8223D740): 0x2000.. at +0x2880 (16 regs), 0x2080.. at +0x28C0 (3: window
// offset, window scissor TL/BR), 0x2100.. at +0x28CC (21), 0x2180.. at +0x2920 (5), 0x2200.. at
// +0x2934 (12), 0x2280.. at +0x2964 (21), 0x2300.. at +0x29B8 (38), 0x2380.. at +0x2A50 (8). The
// SetRenderState_* setters write them immediately, so they are current when the SVR_HOOK_BEFORE
// draw hook runs. Xbox 360 D3D enums are the hardware encodings, which is what the Convert*
// helpers take.
u32 SvrRegisterOffset(u32 reg) {
  struct Block {
    u32 first;
    u32 count;
    u32 offset;
  };
  static constexpr Block kBlocks[] = {
      {0x2000, 16, 0x2880}, {0x2080, 3, 0x28C0},  {0x2100, 21, 0x28CC}, {0x2180, 5, 0x2920},
      {0x2200, 12, 0x2934}, {0x2280, 21, 0x2964}, {0x2300, 38, 0x29B8}, {0x2380, 8, 0x2A50},
  };
  for (const Block &b : kBlocks) {
    if (reg >= b.first && reg < b.first + b.count)
      return b.offset + (reg - b.first) * 4;
  }
  return 0;
}

u32 SvrRegister(u32 device_guest, u32 reg) {
  const u32 offset = SvrRegisterOffset(reg);
  if (!offset)
    return 0;
  const auto *value = bd::mem::at<const be_u32>(device_guest + offset);
  return value ? u32(*value) : 0;
}

void ReadDeviceRenderState(VideoState &s, u32 device_guest) {
  if (!device_guest)
    return;
  bool &dirty = s.dirtyStates.pipelineState;
  PipelineState &ps = s.pipelineState;
  const auto *dev = bd::mem::at<const D3DDevice>(device_guest);

  // RB_BLENDCONTROL0. The XDK writes ONE/ZERO/ADD for both color and alpha when blending is off.
  const u32 blend = SvrRegister(device_guest, 0x2201);
  Video::SetDirtyValue(dirty, ps.alphaBlendEnable, blend != 0x00010001u);
  Video::SetDirtyValue(dirty, ps.srcBlend, ConvertBlendMode(blend & 0x1Fu));
  Video::SetDirtyValue(dirty, ps.blendOp, ConvertBlendOp((blend >> 5) & 0x7u));
  Video::SetDirtyValue(dirty, ps.destBlend, ConvertBlendMode((blend >> 8) & 0x1Fu));
  Video::SetDirtyValue(dirty, ps.srcBlendAlpha, ConvertBlendMode((blend >> 16) & 0x1Fu));
  Video::SetDirtyValue(dirty, ps.blendOpAlpha, ConvertBlendOp((blend >> 21) & 0x7u));
  Video::SetDirtyValue(dirty, ps.destBlendAlpha, ConvertBlendMode((blend >> 24) & 0x1Fu));

  // RB_DEPTHCONTROL. Front-face stencil in [19:8], back face (TWOSIDEDSTENCILMODE, the CCWSTENCIL*
  // setters sub_8223E360/E390/E3C8/E400) func [22:20], fail [25:23], zpass [28:26], zfail [31:29].
  const u32 depth = SvrRegister(device_guest, 0x2200);
  Video::SetDirtyValue(dirty, ps.zEnable, (depth & 0x2u) != 0);
  Video::SetDirtyValue(dirty, ps.zWriteEnable, (depth & 0x4u) != 0);
  Video::SetDirtyValue(dirty, ps.zFunc, ConvertCompareFunc((depth >> 4) & 0x7u));
  Video::SetDirtyValue(dirty, ps.stencilEnable, (depth & 0x1u) != 0);
  Video::SetDirtyValue(dirty, ps.stencilTwoSided, (depth & 0x80u) != 0);
  Video::SetDirtyValue(dirty, ps.stencilFunc, ConvertCompareFunc((depth >> 8) & 0x7u));
  Video::SetDirtyValue(dirty, ps.stencilFail, ConvertStencilOp((depth >> 11) & 0x7u));
  Video::SetDirtyValue(dirty, ps.stencilPass, ConvertStencilOp((depth >> 14) & 0x7u));
  Video::SetDirtyValue(dirty, ps.stencilZFail, ConvertStencilOp((depth >> 17) & 0x7u));
  Video::SetDirtyValue(dirty, ps.stencilFuncCCW, ConvertCompareFunc((depth >> 20) & 0x7u));
  Video::SetDirtyValue(dirty, ps.stencilFailCCW, ConvertStencilOp((depth >> 23) & 0x7u));
  Video::SetDirtyValue(dirty, ps.stencilPassCCW, ConvertStencilOp((depth >> 26) & 0x7u));
  Video::SetDirtyValue(dirty, ps.stencilZFailCCW, ConvertStencilOp((depth >> 29) & 0x7u));

  // RB_STENCILREFMASK: ref [7:0], mask [15:8], write mask [23:16].
  const u32 stencil = SvrRegister(device_guest, 0x210D);
  Video::SetDirtyValue(dirty, ps.stencilRef, static_cast<u8>(stencil & 0xFFu));
  Video::SetDirtyValue(dirty, ps.stencilMask, static_cast<u8>((stencil >> 8) & 0xFFu));
  Video::SetDirtyValue(dirty, ps.stencilWriteMask, static_cast<u8>((stencil >> 16) & 0xFFu));

  // PA_SU_SC_MODE_CNTL: cull_front [0], cull_back [1], face [2] (0: front faces are CCW); the X360
  // D3DCULL values are exactly these bits (NONE 0, CW 2, CCW 6; sub_8223DA20). The host front face
  // follows the face bit (as Xenia's pipeline caches do): the same triangles are culled, and the
  // back-face stencil ops and SV_IsFrontFace match the hardware. Dual polygon mode with line fill
  // means wireframe.
  const u32 mode = SvrRegister(device_guest, 0x2205);
  const bool cull_front = (mode & 0x1u) != 0;
  const bool cull_back = (mode & 0x2u) != 0;
  Video::SetDirtyValue(dirty, ps.frontFace,
                       (mode & 0x4u) != 0 ? plume::RenderFrontFace::CLOCKWISE
                                          : plume::RenderFrontFace::COUNTER_CLOCKWISE);
  Video::SetDirtyValue(dirty, ps.cullMode,
                       cull_front == cull_back ? plume::RenderCullMode::NONE
                       : cull_front           ? plume::RenderCullMode::FRONT
                                              : plume::RenderCullMode::BACK);
  const bool wireframe = ((mode >> 3) & 0x3u) == 1 && ((mode >> 5) & 0x7u) == 1;
  Video::SetDirtyValue(dirty, ps.fillMode, wireframe ? plume::RenderFillMode::WIREFRAME
                                                     : plume::RenderFillMode::SOLID);

  // RB_COLOR_MASK, render target 0. A null pixel shader is a depth-only draw on Xenos (the XDK's
  // shader flush sub_8223CF10 programs RB_MODECONTROL = kDepth when device+0x318C is null): without
  // a fragment shader the host would write undefined color, so color writes are masked off.
  const bool depth_only = dev && u32(dev->pixelShader) == 0;
  Video::SetDirtyValue(dirty, ps.colorWriteEnable,
                       depth_only ? 0u : (SvrRegister(device_guest, 0x2104) & 0xFu));

  // Alpha test is fixed-function on the Xbox 360: RB_COLORCONTROL ALPHA_FUNC [2:0] (X360 D3DCMP =
  // Xenos CompareFunction) and ALPHA_TEST_ENABLE [3]; RB_ALPHA_REF is a float (the AlphaRef setter
  // sub_8223DEE0 stores ref / 255). The recompiled pixel shaders can only clip(oC0.w - threshold),
  // i.e. pass when alpha >= threshold, so each function is folded into that test. SvR's engine
  // init (sub_82471898) enables the test with ALPHAFUNC = ALWAYS.
  const u32 color_control = SvrRegister(device_guest, 0x2202);
  const u32 alpha_ref_bits = SvrRegister(device_guest, 0x210E);
  float alpha_ref;
  std::memcpy(&alpha_ref, &alpha_ref_bits, sizeof(alpha_ref));
  //
  // The comparison is made at 8-bit precision, as D3D9's integer ALPHAREF (0..255) intends: alpha
  // counts as round(a * 255), so the threshold sits half a step below that step. An exact float
  // compare fails on interpolation rounding: SvR 2010's Road to WrestleMania locker-room door and
  // magazine test alpha >= 1.0 (ALPHAREF 255) with a constant vertex alpha of 1.0, and NVIDIA
  // interpolates that constant to 0.99999994 at about half the pixels, which were discarded (the
  // corridor behind showed through, speckled). AMD interpolates it to exactly 1.0.
  bool alpha_test = (color_control & 0x8u) != 0;
  const float ref8 = std::round(std::clamp(alpha_ref, 0.0f, 1.0f) * 255.0f);
  float alpha_threshold = alpha_ref;
  if (alpha_test) {
    switch (color_control & 0x7u) {
    case 7: // ALWAYS
      alpha_test = false;
      break;
    case 6: // GREATEREQUAL: round(a * 255) >= ref8
      // Never below zero: a negative threshold is the inverted test (cases 1 and 3 below), and
      // UFC's text draws use GREATEREQUAL with reference 0.
      alpha_threshold = std::max(0.0f, (ref8 - 0.5f) / 255.0f);
      break;
    case 4: // GREATER: round(a * 255) > ref8
      alpha_threshold = (ref8 + 0.5f) / 255.0f;
      break;
    case 0: // NEVER
      alpha_threshold = std::numeric_limits<float>::infinity();
      break;
    // UFC: LESS and LESSEQUAL (the menus cut their stencil masks with alpha <= ref). The
    // recompiled test takes the inverted form as a threshold below zero, -1 - R, and passes
    // when alpha <= R (patches/xenosrecomp-ufc2.patch).
    case 3: // LESSEQUAL: round(a * 255) <= ref8
      alpha_threshold = -1.0f - (ref8 + 0.5f) / 255.0f;
      break;
    case 1: // LESS: round(a * 255) < ref8
      alpha_threshold = -1.0f - (ref8 - 0.5f) / 255.0f;
      break;
    default: { // EQUAL, NOTEQUAL: not expressible as one clip()
      static std::atomic<u32> s_warned{0};
      if (s_warned.fetch_add(1, std::memory_order_relaxed) < 4)
        BD_WARN("[svr] alpha func {} not supported by the recompiled alpha test; drawing "
                "without it",
                color_control & 0x7u);
      alpha_test = false;
      break;
    }
    }
  }
  Video::SetAlphaTestMode(alpha_test);
  Video::SetAlphaThreshold(alpha_threshold);
}

// The window scissor SvR's D3D sends with each draw: SetScissorRect (sub_8225A500) folds the
// viewport and, when D3DRS_SCISSORTESTENABLE is set, the scissor rect into PA_SC_WINDOW_SCISSOR
// TL/BR (registers 0x2081/0x2082): x in [14:0], y in [30:16], BR exclusive. Applied after the
// viewport flush (which resets the host scissor to the viewport).
void SvrApplyScissor(VideoState &s, u32 device_guest) {
  if (!s.command_list)
    return;
  Video::FlushViewport();
  const u32 tl = SvrRegister(device_guest, 0x2081);
  const u32 br = SvrRegister(device_guest, 0x2082);
  if (tl == 0 && br == 0)
    return;  // never programmed yet
  const GuestTexture *target = s.render_target ? s.render_target : s.depth_stencil;
  const i32 left = i32(tl & 0x7FFFu);
  const i32 top = i32((tl >> 16) & 0x7FFFu);
  const i32 right = std::max(left, i32(br & 0x7FFFu));
  const i32 bottom = std::max(top, i32((br >> 16) & 0x7FFFu));
  const plume::RenderRect rc{SvrScalePx(left, target), SvrScalePx(top, target),
                             SvrScalePx(right, target), SvrScalePx(bottom, target)};
  s.command_list->setScissors(&rc, 1);
}
#else
void ReadDeviceRenderState(VideoState &s, u32 device_guest) {
  const auto *dev = bd::mem::at<const D3DDevice>(device_guest);
  if (!dev)
    return;
  const u32 blend = dev->rbBlendControl0;
  const u32 color_control = dev->rbColorControl;

  bool &dirty = s.dirtyStates.pipelineState;
  PipelineState &ps = s.pipelineState;

  Video::SetDirtyValue(dirty, ps.alphaBlendEnable,
                       (color_control & 0x80000000u) != 0);
  Video::SetDirtyValue(dirty, ps.srcBlend, ConvertBlendMode(blend & 0x1Fu));
  Video::SetDirtyValue(dirty, ps.blendOp, ConvertBlendOp((blend >> 5) & 0x7u));
  Video::SetDirtyValue(dirty, ps.destBlend,
                       ConvertBlendMode((blend >> 8) & 0x1Fu));
  Video::SetDirtyValue(dirty, ps.srcBlendAlpha,
                       ConvertBlendMode((blend >> 16) & 0x1Fu));
  Video::SetDirtyValue(dirty, ps.blendOpAlpha,
                       ConvertBlendOp((blend >> 21) & 0x7u));
  Video::SetDirtyValue(dirty, ps.destBlendAlpha,
                       ConvertBlendMode((blend >> 24) & 0x1Fu));

  // Depth/cull/fill/color-write come from BD's own render state cache, not the
  // register shadow, whose enable bits BD suppresses behind regs[3046]==0.
  const auto *rs = bd::mem::at<const BdRenderStateCache>(kRenderStateCacheVa);
  if (rs) {
    Video::SetDirtyValue(dirty, ps.zEnable, rs->zEnable != 0u);
    // bdEngineInit seeds the cache from device getters reblue never fills, so
    // an unwritten slot reads 0 rather than its runtime default, and ZFUNC 0 is
    // D3DCMP_NEVER. Take the X360 defaults for the depth pair until it is set.
    const u32 z_func = rs->zFunc;
    Video::SetDirtyValue(dirty, ps.zFunc,
                         z_func ? ConvertCompareFunc(z_func)
                                : plume::RenderComparisonFunction::LESS_EQUAL);
    Video::SetDirtyValue(dirty, ps.zWriteEnable,
                         z_func == 0u || rs->zWriteEnable != 0u);
    Video::SetDirtyValue(dirty, ps.cullMode, ConvertCullMode(rs->cullMode));
    // The debug wireframe toggle (Shift+F3) and the Visual prim recorder both
    // reach the host only here: they bracket their draws in
    // bdSetRenderState(D3DRS_FILLMODE) with no other host-visible signal.
    Video::SetDirtyValue(dirty, ps.fillMode, ConvertFillMode(rs->fillMode));
    Video::SetDirtyValue(dirty, ps.colorWriteEnable,
                         rs->colorWriteEnable & 0xFu);

    auto mask_or_default = [](be_u32 v) -> u8 {
      return v ? static_cast<u8>(v & 0xFFu) : 0xFFu;
    };
    Video::SetDirtyValue(dirty, ps.stencilEnable, rs->stencilEnable != 0u);
    Video::SetDirtyValue(dirty, ps.stencilTwoSided,
                         rs->twoSidedStencilMode != 0u);
    Video::SetDirtyValue(dirty, ps.stencilFail,
                         ConvertStencilOp(rs->stencilFail));
    Video::SetDirtyValue(dirty, ps.stencilZFail,
                         ConvertStencilOp(rs->stencilZFail));
    Video::SetDirtyValue(dirty, ps.stencilPass,
                         ConvertStencilOp(rs->stencilPass));
    Video::SetDirtyValue(dirty, ps.stencilFunc,
                         ConvertCompareFunc(rs->stencilFunc));
    Video::SetDirtyValue(dirty, ps.stencilRef,
                         static_cast<u8>(rs->stencilRef & 0xFFu));
    Video::SetDirtyValue(dirty, ps.stencilMask,
                         mask_or_default(rs->stencilMask));
    Video::SetDirtyValue(dirty, ps.stencilWriteMask,
                         mask_or_default(rs->stencilWriteMask));
  }
}
#endif  // SVR_NATIVE_RENDERER
} // namespace

bool Video::FlushRenderState(u32 device_guest) {
  std::lock_guard lock(state().mutex);
  return FlushRenderStateLocked(device_guest);
}

bool Video::FlushRenderStateLocked(u32 device_guest) {
  auto &s = state();
  // A confirmed device-removed event is terminal: stop recording so the render
  // thread cannot race the fatal dialog into a crash.
  if (DeviceIsLost())
    return false;
  if (!s.command_list_open)
    return false;
  if (!s.draw_framebuffer_bound)
    return false;
  // CPU zone: a GPU zone here would add two GPU timestamps per draw.
  BD_CPU_ZONE("FlushRenderState");
  SvrZone zone(SvrZoneId::kRenderState);

  // Fold the Set*-hook mirrors into the pipelineState the PSO lookup reads.
  SetDirtyValue(s.dirtyStates.pipelineState, s.pipelineState.vertexShader,
                s.vertex_shader);
  SetDirtyValue(s.dirtyStates.pipelineState, s.pipelineState.pixelShader,
                s.pixel_shader);
  SetDirtyValue(s.dirtyStates.pipelineState, s.pipelineState.vertexDeclaration,
                s.vertex_declaration);

  for (u32 i = 0; i < 16; ++i) {
    SetDirtyValue(s.dirtyStates.pipelineState, s.pipelineState.vertexStrides[i],
                  static_cast<u8>(s.input_slots[i].stride));
  }

  // The PSO's formats must match the framebuffer BindDrawFramebuffer attached,
  // so they come from the same ResolveEffectiveTargets pair it binds.
  {
    GuestTexture *rt = nullptr;
    GuestTexture *ds = nullptr;
    ResolveEffectiveTargets(s, rt, ds);
    const auto rt_format = rt ? rt->format : plume::RenderFormat::UNKNOWN;
    const auto ds_format = ds ? ds->format : plume::RenderFormat::UNKNOWN;
    SetDirtyValue(s.dirtyStates.pipelineState,
                  s.pipelineState.renderTargetFormat, rt_format);
    SetDirtyValue(s.dirtyStates.pipelineState,
                  s.pipelineState.depthStencilFormat, ds_format);
  }

  // RB_DEPTHCONTROL + RB_BLENDCONTROL0 + RB_STENCILREFMASK + the color control
  // alpha enable bit. BD inlines its render state writes at LTCG-eligible sites
  // and routes the rest through bdSetRenderState's dispatch table, so the
  // register shadow merges both.
  ReadDeviceRenderState(s, device_guest);
#if defined(SVR_NATIVE_RENDERER)
  SvrApplyScissor(s, device_guest);
  // A guest pixel shader with no host shader would draw with no fragment shader (undefined color):
  // drop the draw (a null guest pixel shader is depth-only, see ReadDeviceRenderState).
  if (!s.pipelineState.pixelShader) {
    const auto *dev = bd::mem::at<const D3DDevice>(device_guest);
    if (dev && u32(dev->pixelShader) != 0) {
      static std::atomic<u32> s_dropped{0};
      const u32 k = s_dropped.fetch_add(1, std::memory_order_relaxed);
      if (k < 8 || (k & (k - 1)) == 0)
        BD_WARN("[svr] draw #{} dropped: guest pixel shader 0x{:08X} has no host shader", k,
                u32(dev->pixelShader));
      return false;
    }
  }
#endif

  // Anything missing here means the engine has not wired the pipeline up yet.
  if (!s.pipelineState.vertexShader || !s.pipelineState.vertexDeclaration) {
    u32 n;
    if (DiagShouldLog(3, s.render_target, &n)) {
      BD_DEV_WARN("[draw-diag] #{} draw dropped: vs={} decl={} ps={} rt={}x{}", n,
             static_cast<void *>(s.pipelineState.vertexShader),
             static_cast<void *>(s.pipelineState.vertexDeclaration),
             static_cast<void *>(s.pipelineState.pixelShader),
             s.render_target ? s.render_target->width : 0,
             s.render_target ? s.render_target->height : 0);
    }
    return false;
  }

  zone.Switch(SvrZoneId::kPipeline);
  // D3D12 retains the bound pipeline across draws in a command list, so a clean
  // pipelineState can skip both the cache lookup and the bind.
  // BeginCommandList force-dirties this on every command list reset.
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  const bool skinOn = REXCVAR_GET(ufc3_skin_material) &&
                      !skin_material::bypass.load(std::memory_order_relaxed);
  const auto look = pride_lighting::active.load(std::memory_order_relaxed);
  const bool lit = skinOn && REXCVAR_GET(ufc3_fighter_lighting) &&
                            !skin_material::bypassLight.load(std::memory_order_relaxed);
  const bool arenaOn = lit && REXCVAR_GET(ufc3_arena_lighting) &&
                       !pride_lighting::bypassArena.load(std::memory_order_relaxed);
  const auto env = arenaOn ? pride_lighting::environment(look) : pride_lighting::Look::Stock;
  const bool saitama = env == pride_lighting::Look::Pride && pride_lighting::loadedSaitama.load();
  const bool ringStage = pride_lighting::presentationRing(env);
  const bool large = ringStage && REXCVAR_GET(ufc3_saitama_rig) && !pride_lighting::compareOld.load();
  const bool dojoRope = arenaOn && look == pride_lighting::Look::Dojo &&
                        pride_lighting::loadedDojoRing.load() && pride_lighting::materials().valid;
  const bool linen = (ringStage || dojoRope) && s.textures[0] && s.textures[0]->prideRope &&
                     REXCVAR_GET(ufc3_saitama_rope) && !pride_lighting::compareRopeOff.load();
  const bool white90 = env==pride_lighting::Look::White && REXCVAR_GET(ufc3_octagon_white_surface) &&
                       !pride_lighting::compareOld.load();
  const bool pad90 = white90 && s.textures[0] && s.textures[0]->whitePad;
  static int lastSurface=0;
  const int surface=pad90 ? 2 : (white90 ? 1 : 0);
  if (lastSurface!=surface) {
    lastSurface=surface;
    s.dirtyStates.pipelineState=true;
  }
  static bool lastLinen = false;
  if (lastLinen != linen) {
    lastLinen = linen;
    s.dirtyStates.pipelineState = true;
  }
  if (env != pride_lighting::effective || large != pride_lighting::suspended) {
    pride_lighting::suspended = large;
    BD_INFO("[saitama] confirmed={} large={}",saitama,large);
    pride_lighting::effective = env;
    s.dirtyStates.pipelineState = true;
    BD_INFO("[arena6] look={} environment={} frame={}",unsigned(look),unsigned(env),pride_lighting::arenaFrame);
  }
  const auto mode = lit ? pride_lighting::skin(look)
                        : pride_lighting::Skin::Material;
  const auto br = pride_lighting::brazilTape.load(std::memory_order_relaxed);
  const bool brazil = lit && ((br==pride_lighting::Brazil::Vale && look==pride_lighting::Look::Stock) ||
                              (br==pride_lighting::Brazil::Cage && look==pride_lighting::Look::Classic));
  static bool lastBrazil=false;
  if (brazil!=lastBrazil) {
    lastBrazil=brazil;
    s.dirtyStates.pipelineState=true;
    BD_INFO("[wrapBR] active={} skin={}",brazil,unsigned(mode));
  }
  static auto previousMode = pride_lighting::Skin::Material;
  static bool previousSkin = false;
  if (previousSkin != skinOn || previousMode != mode) {
    previousMode = mode;
    previousSkin = skinOn;
    s.dirtyStates.pipelineState = true;
  }
#endif
  if (s.dirtyStates.pipelineState) {
    PipelineState lookup = s.pipelineState;
    SanitizePipelineState(lookup);
    bool built = false;
#if defined(SVR_NATIVE_RENDERER)
    const auto pso_start = std::chrono::steady_clock::now();
#endif
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
    auto *route = skinOn && !cornerHand ? skin_material::Select(lookup, mode, brazil) : nullptr;
    const bool arena = !cornerHand && !route && (env != pride_lighting::Look::Stock || linen);
    if (arena && white90) {
      route = (pad90 ? pride_lighting::whitePads() : pride_lighting::whiteDeck()).get(s,lookup,env);
      if (route) {
        static bool logged[2]={};
        if (!logged[pad90]) {
          BD_INFO("[white90] {} selected shader={:016X}",pad90 ? "pads" : "deck",lookup.pixelShader->shaderCacheEntry->hash);
          logged[pad90]=true;
        }
      }
    }
    if (arena && linen) {
      // Only linen.bin is indexed by the stock PRIDE profile. Keep the event for all other draws.
      route = pride_lighting::ropeMaterials().get(s,lookup,pride_lighting::Look::Pride);
      static int lastRing = -1;
      const int ring = dojoRope ? 68 : pride_lighting::exhibitionEvent(env);
      if (lastRing != ring && route) {
        BD_INFO("[linen] shader={:016X} selected=true ring={} look={}",
                lookup.pixelShader->shaderCacheEntry->hash,ring,unsigned(look));
        lastRing = ring;
      }
    }
    if (arena && !route && env != pride_lighting::Look::Stock)
      route = pride_lighting::materials().get(s,lookup,env);
    auto *guest = lookup.pixelShader;
    if (route) lookup.pixelShader = &route->shader;
#endif
    auto *pso = GetOrCreatePipeline(lookup, &built);
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
    if (route) {
      lookup.pixelShader = guest;
      if (!pso) {
        route->failed = true;
        BD_WARN("[{}] pipeline fallback {:016X}",arena?"arena6":"skin4", guest->shaderCacheEntry->hash);
        pso = GetOrCreatePipeline(lookup, &built);
      } else {
        const unsigned bit = lookup.specConstants & 2u;
        if (!(route->seen & (1u << bit))) {
          route->seen |= 1u << bit;
          if(arena) BD_INFO("[arena6] bound {:016X} alpha={} look={}", guest->shaderCacheEntry->hash, bit, unsigned(env));
        else BD_INFO("[skin4] bound {:016X} alpha={} skin={}", guest->shaderCacheEntry->hash, bit, unsigned(mode));
        }
      }
    }
#endif
#if defined(SVR_NATIVE_RENDERER)
    if (built)
      SvrDiagAdd(SvrDiag::kPipelineCompile,
                 u64(std::chrono::duration_cast<std::chrono::microseconds>(
                         std::chrono::steady_clock::now() - pso_start)
                         .count()));
#endif
    if (!pso) {
      u32 n;
      if (DiagShouldLog(4, s.render_target, &n)) {
        BD_DEV_WARN("[draw-diag] #{} draw dropped: PSO build failed (vs={} ps={} "
               "rt={}x{} fmt={})",
               n, static_cast<void *>(s.pipelineState.vertexShader),
               static_cast<void *>(s.pipelineState.pixelShader),
               s.render_target ? s.render_target->width : 0,
               s.render_target ? s.render_target->height : 0,
               u32(s.pipelineState.renderTargetFormat));
      }
      return false;
    }
    // 'built' means this draw compiled the PSO synchronously, so neither
    // residual nor predictor covered it. Warns once per pipeline, and
    // REBLUE_PSO_CAP builds also capture it for the residual/template tooling.
    RecordPipelineState(lookup, CurrentRenderPassId(), built);
    s.command_list->setPipeline(pso);
    s.current_pso = pso;
    SvrPerfCount(SvrCount::kPipelineBinds, 1);
  } else if (!s.current_pso) {
    // Clean dirty bits but no PSO bound: the first draw after a command list
    // reset that lost the force-dirty.
    return false;
  }

  zone.Switch(SvrZoneId::kShaderConstants);
  // The Set*ShaderConstant wrappers dirty-track these, so clean means the bound
  // constants are still live and the 4 KiB byte swap upload can be skipped.
  // Vulkan push offsets 0/8/16 follow the guest PushConstants member order
  // emitted by the recompiler.
  if (device_guest) {
#if defined(SVR_NATIVE_RENDERER)
    // SvR 2008: its engine also writes constants straight into the device (inline XDK
    // setters), which no hook sees, so upload both stages every draw until those writers
    // are covered.
    s.dirtyStates.vertexShaderConstants = true;
    s.dirtyStates.pixelShaderConstants = true;
#endif
    if (s.dirtyStates.vertexShaderConstants) {
      auto vs_alloc = UploadVertexShaderConstants(device_guest);
      if (vs_alloc.size) {
#if defined(REBLUE_D3D12)
        s.command_list->setGraphicsRootDescriptor(vs_alloc.ref, 0);
#else
        s.command_list->setGraphicsPushConstants(
            kGuestPushConstantRangeIndex, &vs_alloc.gpuAddress, 0, sizeof(u64));
#endif
      }
    }

    if (s.dirtyStates.pixelShaderConstants) {
      auto ps_alloc = UploadPixelShaderConstants(device_guest);
      if (ps_alloc.size) {
#if defined(REBLUE_D3D12)
        s.command_list->setGraphicsRootDescriptor(ps_alloc.ref, 1);
#else
        s.command_list->setGraphicsPushConstants(kGuestPushConstantRangeIndex,
                                                 &ps_alloc.gpuAddress,
                                                 sizeof(u64), sizeof(u64));
#endif
      }
    }

    zone.Switch(SvrZoneId::kSharedConstants);
    // SharedConstants rebuilds from live guest state every draw: the sampler
    // fetch constants are written by unhooked recompiled code, so there is no
    // dirty signal. The upload is skipped internally when the built block is
    // byte-identical to the one already bound on this list.
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
    const bool whiteStage=env==pride_lighting::Look::White && pride_lighting::loadedWhite.load();
    if (saitama || whiteStage) {
      if (REXCVAR_GET(ufc3_pride_wings)) wings::submit(s,whiteStage);
      if (walkout::active.load(std::memory_order_relaxed)) walkout::submit(s);
    } else if (const int event=pride_lighting::exhibitionEvent(env)) {
      if (REXCVAR_GET(ufc3_pride_wings) && REXCVAR_GET(ufc3_pride_show))
        wings::submit(s,false,event);
      if (walkout::active.load(std::memory_order_relaxed)) walkout::submit(s,event);
    }
#endif
    auto sc_alloc = UploadSharedConstants(device_guest);
    if (sc_alloc.size) {
#if defined(REBLUE_D3D12)
      s.command_list->setGraphicsRootDescriptor(sc_alloc.ref, 2);
#else
      s.command_list->setGraphicsPushConstants(kGuestPushConstantRangeIndex,
                                               &sc_alloc.gpuAddress,
                                               2 * sizeof(u64), sizeof(u64));
#endif
    }
    zone.Switch(SvrZoneId::kVertexBind);
#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
    // Computed fetches read the streams themselves. Root descriptors have no null state for the
    // shader's second buffer, so a declaration with one stream binds it twice.
    if (s.vertex_shader && s.vertex_shader->shaderCacheEntry &&
        (s.vertex_shader->shaderCacheEntry->flags & kShaderFlagComputedFetch) &&
        s.vertex_views[0].buffer.ref) {
      s.command_list->setGraphicsRootDescriptor(s.vertex_views[0].buffer, 4);
      s.command_list->setGraphicsRootDescriptor(
          s.vertex_views[1].buffer.ref ? s.vertex_views[1].buffer : s.vertex_views[0].buffer, 5);
    }
#endif
  }

  // Lens flare occlusion count: the counter UAV (root descriptor 3 on D3D12,
  // set 4 on Vulkan) for the sun test quad draw bracketed by D3DQuery_Issue
  // BEGIN/END. The pipeline cache swaps occlusion_count_ps in while counting.
  if (s.occlusion_counting) {
    const u32 slot = s.frame.load(std::memory_order_relaxed);
    if (s.occlusion_counter[slot]) {
#if defined(REBLUE_D3D12)
      s.command_list->setGraphicsRootDescriptor(
          s.occlusion_counter[slot]->at(0), 3);
#else
      s.command_list->setGraphicsDescriptorSet(
          s.occlusion_descriptor_set[slot].get(), kOcclusionDescriptorSetIndex);
#endif
    }
  }

  // Clean state is first=255, last=0, so 'first <= last' skips the call when
  // nothing changed. BeginCommandList force-dirties the full range every
  // command list reset: D3D12 IA bindings do not survive begin().
  if (s.dirtyStates.vertexStreamFirst <= s.dirtyStates.vertexStreamLast) {
    const u32 first = s.dirtyStates.vertexStreamFirst;
    const u32 count = u32{s.dirtyStates.vertexStreamLast} - first + 1u;
    s.command_list->setVertexBuffers(first, s.vertex_views + first, count,
                                     s.input_slots + first);
  }

  // Re-binds only when SetIndices changed buffer/size/format, or
  // BeginCommandList force-dirtied after a command list reset.
  if (s.dirtyStates.indices && s.index_view.buffer.ref != nullptr) {
    s.command_list->setIndexBuffer(&s.index_view);
  }

#if defined(SVR_NATIVE_RENDERER) && defined(REBLUE_D3D12)
  if (ringStage && decision::live.load(std::memory_order_relaxed))
    decision::submit(s);
#endif
  s.dirtyStates = DirtyStates(false);
  return true;
}

} // namespace bd::gpu
