#pragma once
#include <atomic>
namespace bd::gpu::pride_lighting {
// The low ring shares the PRIDE rope but keeps the gym environment and no rig.
constexpr bool dojoRing(int id, int base, int stage, int oct, bool ownRing) {
  return id == 68 && base == 30 && stage == 30 && oct == 3 && ownRing;
}
inline std::atomic<bool> loadedDojoRing{false};
}
