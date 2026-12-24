#pragma once
// Included once by the D3D12 native pipeline lookup. All mutable state except
// the photo control is confined to the existing render-state lock.
#include "gpu/shaders/shader_cache.h"
#include <rex/cvar.h>
#include "../pride_lighting_active.h"

REXCVAR_DEFINE_BOOL(ufc3_fighter_lighting, false, "ufc3",
                    "Use venue lighting on supported skin with ufc3_skin_material");

REXCVAR_DEFINE_BOOL(ufc3_skin_material, false, "ufc3",
                    "Opt in to the shared adaptive fighter skin response");
namespace bd::gpu::skin_material {
std::atomic<bool> bypass{false};
std::atomic<bool> bypassLight{false};
using pride_lighting::Skin;

struct Blob { const unsigned char *data; size_t size; };
struct Program { u64 hash; Blob pair[3][2]; };
#include "skin_material_dxil.inc"
#include "br77.inc"
struct Route {
  GuestShader shader;
  bool failed = false;
  unsigned seen = 0;
};

// Only modify the sanitized PSO lookup. Guest bindings, the fighter kit's
// texture overrides, damage constants and the persistent recorder stay native.
static Route *Select(const PipelineState &state, Skin mode, bool brazil=false) {
  const unsigned index = unsigned(mode);
  if (index >= 3) return nullptr;
  auto *ps = state.pixelShader;
  if (!ps || !state.vertexShader || !ps->shaderCacheEntry ||
      state.occlusionCounting || !(state.colorWriteEnable & 7u) ||
      state.renderTargetFormat == plume::RenderFormat::UNKNOWN)
    return nullptr;
  const auto *entry = ps->shaderCacheEntry;
  if (entry->specConstantsMask != 2u) return nullptr;
  for (size_t i = 0; i < std::size(programs); ++i) {
    const auto &program = programs[i];
    if (entry->hash != program.hash) continue;
    const bool wrap = brazil && index<2 &&
        (entry->hash==0xE3E6BFE1E3027967ull || entry->hash==0xB9E93444318EF76Eull);
    static Route routes[std::size(programs)][5];
    auto &route = routes[i][wrap ? 3u+index : index];
    if (route.failed) return nullptr;
    auto &shader = route.shader;
    if (!shader.shaderCacheEntry) {
      auto *device = Video::HostDevice();
      if (!device) return nullptr;
      for (unsigned j = 0; j < 2; ++j) {
        const Blob &blob = wrap ? brazilWrap[index][unsigned(entry->hash==0xB9E93444318EF76Eull)][j] : program.pair[index][j];
        auto sh = device->createShader(blob.data, blob.size, "main", plume::RenderShaderFormat::DXIL);
        if (!sh) {
          shader.linkedShaders.clear();
          route.failed = true;
          BD_WARN("[skin4] shader fallback {:016X}", entry->hash);
          return nullptr;
        }
        shader.linkedShaders.emplace(2u*j, std::move(sh));
      }
      if (wrap) BD_INFO("[wrapBR] shader={:016X} skin={} tape",entry->hash,index);
      shader.type = ResourceType::PixelShader;
      shader.constantUse = ps->constantUse;
      shader.shaderCacheEntry = entry;
    }
    return shader.shaderCacheEntry == entry ? &route : nullptr;
  }
  return nullptr;
}
} // namespace bd::gpu::skin_material
