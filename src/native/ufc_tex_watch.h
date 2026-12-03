// ufc3 - texture watch list for the native renderer's mirror re-check trace (shorts-blood proof, blood-cuts-1114).
// src/shorts_blood.h adds the shorts textures it paints; SvrResolveTexture (ufc_resources.cpp) logs [texwatch] lines
// for them: which step decided, and the hashes.

#pragma once

#include <atomic>
#include <cstdint>

namespace ufc3_texwatch {
constexpr int kMax = 16;
inline std::atomic<uint32_t> g_va[kMax] = {};
inline std::atomic<uint32_t> g_paints{0};  // bumped on every paint, so the trace can tie decisions to writes
inline void Add(uint32_t va) {
  for (auto& v : g_va) {
    uint32_t cur = v.load();
    if (cur == va) return;
    if (!cur && v.compare_exchange_strong(cur, va)) return;
  }
}
inline bool Watched(uint32_t va) {
  if (!va) return false;
  for (auto& v : g_va)
    if (v.load(std::memory_order_relaxed) == va) return true;
  return false;
}
}  // namespace ufc3_texwatch
