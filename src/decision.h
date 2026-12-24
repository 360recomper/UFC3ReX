#pragma once
#include <atomic>
#include <cstdint>
#include <cmath>
#include <chrono>
#include <mutex>

namespace bd::gpu::decision {
// Only a native PRIDE take built for this match can arm the scene.
// Its creation happens well before playback, during the end-of-round shots.
inline std::atomic<uint32_t> lineupMatch{};
inline void take(uint32_t match, int scene, int index) {
  if (scene == 2430 || scene == 430 || scene == 431)
    lineupMatch.store(scene == 2430 && index >= 200 && index <= 203 ? match : 0);
}
struct Input {
  bool stock, enabled;
  uint32_t match, armed, rule, phase, type, reason, winner, code;
  float x, y, z, fov;
  bool eligible() const {
    return stock && enabled && match && match == armed && rule == 1 && phase == 315 &&
           type == 1 && reason == 100 && code < 6 && winner == code / 3;
  }
  bool wide() const {
    return std::abs(x) < 12 && y > 145 && y < 190 && z > 245 && z < 375 &&
           fov > .675f && fov < .695f;
  }
};
struct Cue {
  enum State { Idle, Hold, Release, Done } state = Idle;
  uint32_t match = 0;
  float age = 0, level = 0, from = 0;
  static float ease(float x) {
    return x >= 1 ? 1 : x*x*(3-2*x);
  }
  float step(const Input& in, float dt) {
    if (!in.eligible() || match != in.match) {
      *this = {};
      if (!in.eligible()) return 0;
      match = in.match;
    }
    if (state == Idle) {
      if (!in.wide()) return 0;
      state = Hold;
    }
    if (state == Hold && !in.wide()) {
      from = level;
      age = 0;
      state = Release;
    }
    age += dt;
    if (state == Hold) level = ease(age / 1.15f);
    if (state == Release) {
      level = from * (1 - ease(age / .72f));
      if (level == 0) state = Done;
    }
    return level;
  }
};

inline std::atomic<bool> live{};
struct Sample { float level, scale, depth, reveal; };
inline Sample light{};
inline std::mutex guard;
inline std::chrono::steady_clock::time_point stamp;
}
