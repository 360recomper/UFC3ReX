#pragma once
#include <algorithm>
#include <cstdint>
namespace bd::gpu::transition {
using Bytes = std::uint64_t;
constexpr Bytes MiB = 1024ull * 1024;
// A full-resolution color surface plus its resolve and a small working margin.
// Never request more than half a block. Smaller custom pools keep stock behavior.
constexpr Bytes Request(Bytes pixels, Bytes block) {
  if (pixels < 1920ull * 1080 || block < 64 * MiB) return 0;
  return std::min(block / 2, ((pixels * 10 + MiB - 1) / MiB) * MiB);
}
constexpr bool Fits(Bytes used, Bytes budget, Bytes additional) {
  const auto reserve = std::max<Bytes>(256 * MiB, budget / 8);
  return used < budget && budget - used >= reserve && budget - used - reserve >= additional;
}
} // namespace bd::gpu::transition
