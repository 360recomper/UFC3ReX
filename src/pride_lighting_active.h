#pragma once
#include <atomic>
#include <string_view>
namespace bd::gpu::pride_lighting {
// Only enable extra events on their matching stage. A custom venue wins
// over its base even when it has no lighting override.
enum class Look : unsigned { Stock, Classic, Modern, GP, Dome, Pride, Bushido, Dojo, White };
constexpr Look choose(int venue, int stage) {
  switch (venue) {
    case 71: case 51: case 92: return stage == 2 ? Look::Classic : Look::Stock;
    case 54: return stage == 7 ? Look::Classic : Look::Stock;
    case 55: return stage == 3 ? Look::Classic : Look::Stock;
    case 91: return stage == 20 ? Look::Classic : Look::Stock;
    case 70: return stage == 7 ? Look::Modern : Look::Stock;
    case 56: return stage == 20 ? Look::GP : Look::Stock;
    case 57: return stage == 20 ? Look::Dome : Look::Stock;
    case 58: return stage == 20 ? Look::Pride : Look::Stock;
    case 66: return stage == 20 ? Look::Bushido : Look::Stock;
    case 68: return stage == 30 ? Look::Dojo : Look::Stock;
    case 90: return stage == 20 ? Look::White : Look::Stock;
    case -1:
      if (stage == 20) return Look::Pride;
      if (stage >= 0 && stage <= 7 && stage != 4) return Look::Modern;
      return Look::Stock;
    default: return Look::Stock;
  }
}
// The approved classic and modern cage profiles share the same fighter fill.
// Their environment lighting is separate. No arena resources in this path.
enum class Skin : unsigned { Material, Cage, Ring };
constexpr Skin skin(Look look) {
  switch (look) {
    case Look::Classic: case Look::Modern: case Look::Dojo: case Look::White:
      return Skin::Cage;
    case Look::GP: case Look::Dome: case Look::Pride: case Look::Bushido:
      return Skin::Ring;
    default: return Skin::Material;
  }
}
constexpr Look resolve(int venue, int baseStage, int stage) {
  return (venue != -1 && (venue < 0 || baseStage != stage)) ? Look::Stock : choose(venue,stage);
}
constexpr bool stockRing(int event, int stage, int oct) {
  return event == -1 && stage == 20 && oct == 2;
}
inline std::atomic<bool> loadedSaitama{false};
constexpr bool whiteCage(int event, int baseStage, int stage, int oct, bool ownCage) {
  return event == 90 && resolve(event, baseStage, stage) == Look::White && oct == 0 && ownCage;
}
inline std::atomic<bool> loadedWhite{false};
// Confirm the event's own stage-20 ring before any solo entrance effects.
constexpr int exhibitionStage(int id,int base,int stage,int oct,bool ownRing) {
  return (id==56 || id==57 || id==58 || id==66) && base==20 && stage==20 && oct==2 && ownRing ? id : 0;
}
inline std::atomic<int> loadedExhibition{0};
inline int exhibitionEvent(Look look) {
  const int id=loadedExhibition.load(std::memory_order_relaxed);
  return id && choose(id,20)==look ? id : 0;
}
inline bool presentationRing(Look look) {
  return (look==Look::Pride && loadedSaitama.load()) || exhibitionEvent(look)!=0;
}
inline std::atomic<Look> active{Look::Stock};
inline Look entranceLook() {
  const auto look = active.load();
  if (exhibitionEvent(look)) return look;
  if (look == Look::White && loadedWhite.load()) return look;
  if (look == Look::Pride && loadedSaitama.load()) return look;
  return Look::Stock;
}
inline bool stockOpening(Look look,int event) {
  return !event && look==Look::Pride && loadedSaitama.load();
}
inline std::atomic<bool> compareOld{false}, compareRopeOff{false};
}
