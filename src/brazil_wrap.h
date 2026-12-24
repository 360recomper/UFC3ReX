#pragma once
#include <atomic>
#include <cstdint>
namespace bd::gpu::pride_lighting {
enum class Brazil : unsigned { Off, Vale, Cage };
constexpr Brazil brazilProfile(int event,int base,int stage) {
  if (base!=stage) return Brazil::Off;
  if (stage==20 && event>=77 && event<=80) return Brazil::Vale;
  if (stage==2 && event==92) return Brazil::Cage;
  return Brazil::Off;
}
inline std::atomic<Brazil> brazilTape{Brazil::Off};
}
