// ufc3 - dried blood look after the fight, on the native renderer (blood-cuts-1114 part 5).
//
// The blood tint g_f4BSSBldClr (pixel constant c222 = red, 0, 0, 1) and the wet target c142.y (0.3; FINDINGS-blood-wet.md)
// sit in the skin material, but the model buffer they load from is temporary (dmg4z20 dropped the old guest-side dried
// look: writes at the fight end reached nothing). The native renderer uploads every draw's pixel constants itself, so the
// fighter skin shaders get the dried values there instead, blended in over kRampMs from the fight end so the blood
// darkens instead of switching. src/blood.h turns it on at the fight end (the kept map, the post-fight wipe) and off
// when the next fight's blood starts over; the renderer only reads.

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

namespace ufc3_dried {
constexpr int64_t kRampMs = 12000;
inline std::atomic<bool> g_on{false};
inline std::atomic<int64_t> g_since{0};                       // steady-clock ms when it turned on
inline std::atomic<float> g_tint[3] = {0.30f, 0.05f, 0.02f};  // blood tint r, g, b once dried
inline std::atomic<float> g_wet{0.25f};                       // c142.y (the wet spec target) x this once dried
// Which skin shaders get it: bit 0-3 the body / head family (E3E6BFE1, 9AAE805C, 8F1C444E, 3C773B6F), bit 4 2F2A0C6C.
inline std::atomic<uint32_t> g_mask{0x1F};
// Hands only (bare knuckle): the hands share their shader with the body (bc5-hdry-green: the 2F2A0C6C zone alone did
// nothing), so blood.h marks the hand material's blood tint at model load: alpha 1 -> kHandMark (unused by the look,
// FINDINGS-blood-wet c222 = red, 0, 0, 1). With g_hands_only the override applies only to draws carrying the mark.
constexpr float kHandMark = 0.996f;
inline std::atomic<bool> g_hands_only{false};
inline int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// 0 = wet (off), 1 = fully dried.
inline float Amount() {
  if (!g_on.load(std::memory_order_relaxed)) return 0.0f;
  const int64_t t = NowMs() - g_since.load(std::memory_order_relaxed);
  return t <= 0 ? 0.0f : t >= kRampMs ? 1.0f : static_cast<float>(t) / static_cast<float>(kRampMs);
}
}  // namespace ufc3_dried
