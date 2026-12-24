#pragma once
#include <atomic>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace bd::gpu::walkout {
using Clock = std::chrono::steady_clock;
struct Shot {
  uint32_t script{}, match{}, index{};
  float tick{};
  Clock::time_point stamp{};
};
// Both callbacks run on the script thread. A pause or a missing camera handoff
// also expires the data on the render thread.
inline thread_local Shot shot;
// One approved opening take. A different script, cut, stale view or skip drops the rate request.
inline constexpr double gpWideSeconds=10.00;
struct Roll {
 uint32_t script{},match{};
 Clock::time_point stamp{};
 double elapsed{};
 float tick{};
 bool skip{},waiting{},movie{}; unsigned pairs{};
 double reveal() const { return 2.5+9.5*pairs; }
 double duration() const { return reveal()+gpWideSeconds; }
 float seconds() const {
   if (elapsed>=reveal()) return float(elapsed-reveal());
   // Preserve presentation time for the shared camera, boards, labels and light keys.
   if (elapsed<2.5) return .035f+.465f*float(elapsed/2.5);
   return std::min(5.61f,.50f+5.05f*float((elapsed-2.5)/(9.5*pairs)));
 }
 bool eligible(uint32_t id,const Shot& s) const {
   return id && id==script && s.script==id && s.match==match && s.index==1 &&
          s.tick>=1 && s.tick>=tick && !skip && elapsed<duration() && Clock::now()-stamp<std::chrono::milliseconds(150);
 }
};
inline thread_local Roll roll;
struct Sample {
  float eye[3], tangent;
  float right[3], plane;
  float down[3], step;
  float forward[3], seconds;
  float palette, red, burst, level;
  uint32_t stageFx, entrants, directed, models;
  uint32_t labels[16][4];
  uint64_t generation{};
  uint32_t records[16]; // CPU-only ID check, after the shader constants.
  bool white{}; // Reject a queued sample if the arena changed before submission.
};
inline std::atomic<bool> active{}, requested{};
// Low byte is 0 idle, 1 music only, 2..9 pairs, 10 full field. One atomic snapshot.
inline std::atomic<uint64_t> gpAudience{};
// Audio only. Publish the actual finale effect, including a no-pyro override.
inline std::atomic<unsigned> gpPyro{};
inline uint64_t gpMilliseconds() {
  return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}
inline std::atomic<uint64_t> gpPress{};
inline thread_local uint32_t skippedScript{}, skippedMatch{};
inline uint16_t gpPad(uint16_t buttons) {
  // A ceremony skip belongs to this press through release. A new press
  // after the handoff still reaches the native solo entrance.
  static std::atomic<uint16_t> consumed{};
  static std::atomic<uint16_t> previous{};
  const auto edge=buttons & ~previous.exchange(buttons) & 0x1010; // A or Start
  const auto view=gpAudience.load();
  auto mask=uint16_t(consumed.load() & buttons);
  if (edge && view && gpMilliseconds()-(view>>8)<300) {
    mask|=uint16_t(edge);
    gpPress.store(view);
  }
  consumed.store(mask);
  return uint16_t(buttons & ~mask);
}
inline bool takeGpSkip(uint32_t self) {
  if (!self || shot.script!=self || !shot.match || (shot.index!=1 && shot.index!=2)) return false;
  const auto press=gpPress.exchange(0);
  if (!press || !gpAudience.load() || gpMilliseconds()-(press>>8)>=300) return false;
  skippedScript=self; skippedMatch=shot.match;
  roll.skip=true; roll.movie=roll.waiting=false;
  gpAudience.store(0);
  return true;
}
inline void audienceView(const Sample& v, bool skip) {
  unsigned cue=0;
  if (!skip && v.directed==2 && !v.red && (v.models==2 ? (v.entrants>=2 && v.entrants<=16 && v.entrants%2==0) : (v.entrants==4 || v.entrants==8 || v.entrants==16))) {
    if (v.step==1) {
      // Keep music and skip live on the boards. Open the crowd only at full push-in.
      const float beat=std::clamp((v.seconds-.50f)/5.05f,0.f,.99999f)*(v.entrants/2);
      const unsigned pair=unsigned(beat);
      const float settled=roll.pairs ? .44f : .61f;
      // Keep the outgoing tail alive on the boards. Start the swell on the push.
      const float rise=roll.pairs ? .37f : settled-.12f;
      cue=(beat-float(pair) >= rise) ? 2u+pair : 1u+pair;
    }
    if (v.step==2 && v.seconds<float(gpWideSeconds)) cue=10;
  }
  // Publish before the cue edge. A later camera update cannot change the effect.
  if (cue == 10 && (gpAudience.load() & 255) != 10) gpPyro.store(unsigned(v.burst));
  if (!cue) gpPress.store(0);
  gpAudience.store(cue ? (gpMilliseconds()<<8)|cue : 0);
}
inline std::mutex lock;
inline Sample sample{};
inline int sampleEvent{}; // Protected with sample under lock. No shader layout change.
inline Clock::time_point stamp;
inline int select(uint32_t index, float x, float y, float z, float fov) {
  if (!(fov > .24f && fov < 1.25f && std::abs(x) < 4000 && y > 0 && y < 1400)) return -1;
  if (index == 1 && y > 420 && z > -1500 && z < 50) return 1;
  if (index >= 10 && index <= 14) index -= 8;
  if (index == 2 && y > 600 && z > -1700 && z < -500) return 2;
  if (index >= 3 && index <= 5 && z < -2400 && z > -3900 && y < 520) return int(index);
  if (index == 6 && z < -1250 && z > -2600 && y < 350) return 6;
  return -1;
}
inline float ease(float t) {
  return t <= 0 ? 0 : t >= 1 ? 1 : t*t*(3-2*t);
}
inline float envelope(int step, float t) {
  if (!(t >= 0 && t < 12)) return 0;
  if (step == 1) return .72f * ease(t / 1.7f);
  if (step == 2) return .65f + .35f*ease(t / .85f);
  if (step == 6) return 1 - ease((t - 3.8f) / 2.f);
  return step >= 3 && step <= 5 ? 1.f : 0.f;
}
}

