// ufc3 - PRIDE arena crowd layer (--ufc3_pride_crowd, QUEUE PV-CROWD-SOUND).
//
// PS2 PRIDE crowd sounds added to the game's own mix at the PRIDE arenas:
//   bed      a quiet Japanese crowd loop under the stock crowd bed, from fight load until the game goes back to
//            the menus (508A8443 stops the stock bed too: its Stop action targets the venue bed switch 05714B4B);
//   roar     at each round start (F73D6511 round 1, crowd cue 9043 every round). Not on A1FB522C: that PRIDE crowd
//            swell repeats about every 32 s through a round (traced 12-02, pvcr-56a);
//   clapper  the stock 10-second warning (DA7B0B7D -> switch 2267DBD6, one sound, not PRIDE-switched) is not posted
//            under PRIDE rules; the hyoshigi plays instead;
//   reactions (QUEUE PV-CROWD-REACTIONS) PS2 cheers layered on the stock crowd reactions: each [[reaction]] in the toml
//            lists the crowd cues (command ids 9001-9099) and/or stock events it follows, a clip pool (random, never the
//            same clip twice in a row), volume and a per-type cooldown; a global gap keeps them from piling up
//            (priority reactions ignore it), and they duck under the commentary/announcer (any dialogue item playing).
//            Cues: the crowd director sub_82BDF430 runs commands from its queue (table in game_x.mpc: 16-byte rows,
//            u16 id, u8 type, u8 corner, u32 event) and posts the row's event with the command in r24, so the PostEvent
//            hook reads the cue id there (checked: word [2] = the event). Cue -> moment map:
//            UFC-tests/pv-crowd-reactions/NOTES.md.
// Bed + roar play at the venues listed in <mods>/pride_vibe/pride_crowd.toml (56/57/58/66/75/90, not the 68 Dojo);
// roar + clapper need PRIDE rules (state group 52F776B2 = 51B74D4D, seen through SetState). Event ids and the
// trace: UFC-tests/pv-crowd-sound/NOTES.md.
//
// Mixing: the guest audio driver hands each finished 6 x 256-sample frame (big-endian float, channel after channel,
// 48 kHz) to sub_83022270 right before submitting it (audio_capture.h). Our voices are added into that frame there,
// so they follow audio_mute, land in --ufc3_audio_capture recordings, and need no second audio engine. Clips:
// 48 kHz stereo 16-bit WAV (tools/pride_crowd/make_crowd_clips.py). Front L/R get the clip; the bed also goes
// quieter to the surrounds. pause_all / resume_all fade the layer out / in.

#pragma once

#include "walkout.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <toml++/toml.hpp>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(ufc3_pride_crowd, true, "ufc3",
                    "PRIDE arenas: PS2 crowd bed, start roar and 10-second clapper (<mods>/pride_vibe/pride_crowd.toml)");

namespace ufc3_pride_crowd {

constexpr uint32_t kEvFightLoad = 0x0DC95C19;   // fight load: stock crowd bed starts
constexpr uint32_t kEvRingIntro = 0x9DE3B203;
constexpr uint32_t kEvRoundStart = 0xF73D6511;
constexpr uint32_t kEvMenus = 0x508A8443;       // back to the menus: stops the stock bed
constexpr uint32_t kEvTenSeconds = 0xDA7B0B7D;  // 10-second warning
constexpr uint32_t kEvPauseAll = 0xE6517101;
constexpr uint32_t kEvResumeAll = 0xDB54B788;
constexpr uint32_t kCueRoundStart = 9043;    // crowd cue at every round start
constexpr uint32_t kGroupRules = 0x52F776B2;
constexpr uint32_t kStatePride = 0x51B74D4D;
constexpr uint32_t kSamples = 256;

struct Clip {
  std::vector<float> lr;  // interleaved stereo
  size_t frames() const { return lr.size() / 2; }
};

struct Voice {
  std::shared_ptr<Clip> clip;
  size_t pos = 0;
  float gain = 1, cur = 0, target = 1, step = 1;  // cur ramps to target by step per sample
  float surround = 0;                             // share sent to Ls/Rs
  unsigned delay = 0;
  bool gpStop = false;
  unsigned finishDucked = 0;  // PRIDE finish playback audit, in 256-frame blocks
  float finishPeak = 0;
  bool loop = false, bed = false, react = false, walkout = false;
};

struct Slot {
  std::string clip;
  float volume = 1, fade_in = 0;
  std::shared_ptr<Clip> data;
};

// A crowd reaction type: plays one of its clips when one of its stock events is posted.
struct Reaction {
  std::string name;
  std::vector<uint32_t> events, cues;
  std::vector<Slot> clips;
  float cooldown = 10;
  bool priority = false;  // ignores the global gap
  int last = -1;
  double next_ok = 0;  // Now() before which this type stays quiet
};

inline double Now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// P2 is opt-in per pack. All fields below are owned by the crowd mutex.
struct Fight {
  bool live = false, pressure = false;
  double clapper_end = 0, hold_end = 0, quiet_until = 0;
  // A returning fighter must have suffered a scored knockdown this round.
  // Read the existing card counts, never infer the fighter from command word 3.
  struct Rally {
    int round = -1, breaks = -1, down = -1;
    uint32_t drops[2] = {}, hits[2] = {};
    double until = 0, streak_start = 0;
    unsigned streak = 0;
    // Correlate multiple director commands for a single impact. A new
    // round or referee break clears this evidence with the other counters.
    double standing_rock = 0, ground_hit = 0;
    int last_top = -1;
    double last_heavy = 0;
  } rally;
  double answering_until = 0, gasp_until = 0, drop_until = 0;
  struct Watch {
    uint32_t id = 0, cue = 0;
    int top = -1;
    double deadline = 0, changed = 0;
  } watch;
};

struct State {
  Fight fight;
  std::vector<Slot> walkouts;
  std::vector<Slot> nameCheers, gpFinishes;
  struct RingIntro {
    bool open = false;
    unsigned count = 0;
    uint32_t seq = 0, line = 0;
    double since = 0;
  } intro;
  unsigned corners = 0;  // remaining individual entrances before the intro
  bool follow = false;
  std::string last_clip;
  std::mutex m;
  std::vector<Voice> voices;
  bool paused = false;
  bool pride = false;  // PRIDE rules (state group 52F776B2)
  std::vector<std::string> venues{"v56", "v57", "v58", "v66", "v75", "stage20"};
  Slot bed, roar, clapper;
  std::shared_ptr<Clip> gpReactions[9];
  std::shared_ptr<Clip> gpMenu;
  std::shared_ptr<Clip> ignition;
  size_t gpFireAt = 0;
  size_t gpMusicPos{}, gpFinalPos{};
  float gpBed{};
  float gpGain[8]{};
  unsigned gpCue{};
  size_t gpPos{};
  std::vector<Reaction> reactions;
  float react_gap = 3, duck = 0.55f;  // seconds between any two reactions; their gain under dialogue
  double react_ok = 0, roar_ok = 0;
  std::atomic<double> talk_until{0};  // a dialogue item is playing (sub_82F1AE28 polls) until this Now()
  float duck_cur = 1;
  std::mt19937 rng{std::random_device{}()};
  std::atomic<bool> loaded{false};
};
inline State g;

inline std::shared_ptr<Clip> LoadWav(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return nullptr;
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
  if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) return nullptr;
  uint32_t riff_size;
  std::memcpy(&riff_size, d.data() + 4, 4);
  if (riff_size != d.size() - 8) return nullptr;
  uint16_t ch = 0, bits = 0;
  uint32_t rate = 0;
  size_t data = 0, n = 0;
  for (size_t o = 12; o < d.size();) {
    if (d.size() - o < 8) return nullptr;
    uint32_t sz;
    std::memcpy(&sz, d.data() + o + 4, 4);
    const uint64_t advance = 8ull + sz + (sz & 1);
    if (advance > d.size() - o) return nullptr;
    if (!std::memcmp(d.data() + o, "fmt ", 4)) {
      if (sz < 16) return nullptr;
      std::memcpy(&ch, d.data() + o + 10, 2);
      std::memcpy(&rate, d.data() + o + 12, 4);
      std::memcpy(&bits, d.data() + o + 22, 2);
    } else if (!std::memcmp(d.data() + o, "data", 4)) {
      if (sz % 4) return nullptr;
      if (!data) {
        if (ch != 2 || bits != 16 || rate != 48000) return nullptr;
        data = o + 8;
        n = sz / 2;
      }
    }
    o += static_cast<size_t>(advance);
  }
  if (!data) return nullptr;
  auto c = std::make_shared<Clip>();
  c->lr.resize(n);
  for (size_t i = 0; i < n; ++i) {
    int16_t s;
    std::memcpy(&s, d.data() + data + 2 * i, 2);
    c->lr[i] = s / 32768.0f;
  }
  return c;
}

inline std::filesystem::path Dir() {
  return std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "pride_vibe";
}

// Reads pride_crowd.toml and the clips without holding g.m (the audio thread mixes under it), then swaps them in.
// Once per fight load, and on first use if the game was started mid-fight.
// Short stereo jet, low ignition thump and diffuse reflections. Generate
// once outside Mix with a private sequence. No additional files or voices.
inline std::shared_ptr<Clip> Ignition() {
  auto clip = std::make_shared<Clip>();
  clip->lr.resize(2 * 96000);
  std::minstd_rand rng(283);
  std::uniform_real_distribution<float> noise(-1.f, 1.f);
  for (int side = 0; side < 2; ++side) {
    float low = 0, high = 0;
    for (int n = 0; n < 96000; ++n) {
      const float t = n / 48000.f;
      const float x = noise(rng);
      low += .028f * (x - low);
      high += .38f * (x - high);
      const float body = std::sin(6.2831853f * (49*t + 3.8f*(1-std::exp(-19*t))));
      const float attack = std::min(1.f, t * 320.f);
      const float blast = (.37f*body + .54f*high)*std::exp(-9*t);
      const float jet = (.85f*low + .12f*high)*std::exp(-1.7f*t);
      const int p = 2*n + side, echo = p - 2*(4100+side*857);
      clip->lr[p] = (attack*(blast+jet) + (echo >= 0 ? .28f*clip->lr[echo] : 0.f))
                  * std::min(1.f, (2.f-t)*4.f);
    }
  }
  return clip;
}

inline void Load(uint8_t* base) {
  auto dir = Dir();
  auto load_clip = [&](const std::string& clip) {
    auto path = rex::to_path(rex::cvar::GetFlagByName("mods_root")) / "pride_vibe" / "crowd" / clip;
    auto data = LoadWav(path);
    if (!data) {
      static std::mutex m;
      static std::set<std::filesystem::path> warned;
      std::lock_guard lock(m);
      if (warned.insert(path).second) REXLOG_WARN("[pride-crowd] cannot load crowd/{}", clip);
    }
    return data;
  };
  std::vector<std::string> venues;
  Slot bed, roar, clapper;
  std::vector<Reaction> reactions;
  std::vector<Slot> walkouts, nameCheers, gpFinishes;
  float gap = 3, duck = 0.55f;
  bool ok = false, follow = false;
  try {
    auto t = toml::parse_file((dir / "pride_crowd.toml").string());
    if (auto* v = t["venues"].as_array())
      for (auto& e : *v)
        if (auto s = e.value<std::string>()) venues.push_back(*s);
    for (auto [slot, key] : {std::pair{&bed, "bed"}, {&roar, "roar"}, {&clapper, "clapper"}}) {
      slot->clip = t[key]["clip"].value_or(std::string());
      slot->volume = float(t[key]["volume"].value_or(1.0));
      slot->fade_in = float(t[key]["fade_in"].value_or(0.0));
      slot->data = slot->clip.empty() ? nullptr : load_clip(slot->clip);
    }
    follow = t["reactions"]["follow_fight"].value_or(false);
    gap = float(t["reactions"]["gap"].value_or(3.0));
    duck = float(t["reactions"]["duck"].value_or(0.55));
    if (auto* arr = t["reaction"].as_array())
      for (auto& node : *arr) {
        auto* r = node.as_table();
        if (!r) continue;
        Reaction re;
        re.name = (*r)["name"].value_or(std::string("?"));
        // Do not bake extra crowd buffers for other venues.
        if (re.name == "gp_tournament_finish" && !follow) continue;
        re.cooldown = float((*r)["cooldown"].value_or(10.0));
        re.priority = (*r)["priority"].value_or(false);
        if (auto* cu = (*r)["cues"].as_array())
          for (auto& e : *cu)
            if (auto x = e.value<int64_t>()) re.cues.push_back(uint32_t(*x));
        const float vol = float((*r)["volume"].value_or(1.0));
        if (auto* ev = (*r)["events"].as_array())
          for (auto& e : *ev)
            if (auto x = e.value<std::string>()) re.events.push_back(uint32_t(std::stoul(*x, nullptr, 16)));
        size_t variant = 0;
        if (auto* cl = (*r)["clips"].as_array())
          for (auto& c : *cl)
            if (auto x = c.value<std::string>()) {
              Slot sl;
              sl.clip = *x;
              sl.volume = vol;
              sl.data = load_clip(*x);
              // Each WAV is loaded into its own buffer. Bake the timed crowd
              // layers once, so a burst ducks, fades and cancels as one voice.
              auto* waves = (*r)["waves"][variant++].as_array();
              if (follow && sl.data && waves) {
                for (const auto& wave : *waves) {
                  if (!wave.is_table()) continue;
                  const auto& layer = *wave.as_table();
                  auto file = layer["clip"].value_or(std::string());
                  const double at = layer["at"].value_or(-1.0);
                  const double gain = layer["gain"].value_or(0.0);
                  if (file.empty() || !(at >= 0 && at <= 12 && gain > 0 && gain <= 1)) continue;
                  auto tail = load_clip(file);
                  if (!tail) continue;
                  auto& out = sl.data->lr;
                  const size_t start = size_t(at * 48000 + .5) * 2;
                  if (out.size() < start + tail->lr.size()) out.resize(start + tail->lr.size());
                  for (size_t i = 0; i < tail->lr.size(); ++i)
                    out[start + i] += float(gain) * tail->lr[i];
                }
                // Soft knee on just this composite. Leave the stock mix alone.
                for (float& sample : sl.data->lr) {
                  const float a = std::abs(sample);
                  if (a > .55f) sample = std::copysign(.55f + .14f * std::tanh((a-.55f)/.14f), sample);
                }
              }
              if (sl.data) re.clips.push_back(std::move(sl));
            }
        if (re.name == "gp_tournament_finish") {
          if (follow && re.clips.size() == 2) gpFinishes = std::move(re.clips);
          continue;
        }
        if (re.name == "ring_name") {
          if (follow && re.clips.size() == 2) nameCheers = std::move(re.clips);
          continue;
        }
        if (re.name == "walkout") {
          if (follow && re.clips.size() == 2) walkouts = std::move(re.clips);
          continue;
        }
        if ((!re.events.empty() || !re.cues.empty() || (follow && re.name == "comeback")) && !re.clips.empty()) reactions.push_back(std::move(re));
      }
    ok = true;
  } catch (const std::exception& e) {
    static bool warned = false;
    if (!warned) REXLOG_INFO("[pride-crowd] no {} ({}): layer off", (dir / "pride_crowd.toml").string(), e.what());
    warned = true;
  }
  // Cache the short private menu excerpt across fights, outside the audio callback.
  static const auto menu = LoadWav(rex::to_path(rex::cvar::GetFlagByName("mods_root")) / "pride_vibe" / "crowd" / "gp_menu.wav");
  static const auto ignition = Ignition();
  std::shared_ptr<Clip> reveals[9];
  for (int i=0;i<9;++i)
    reveals[i]=LoadWav(rex::to_path(rex::cvar::GetFlagByName("mods_root")) / "pride_vibe" / "crowd" / ("gp_reveal_"+std::to_string(i)+".wav"));
  std::lock_guard lock(g.m);
  g.gpMenu = menu;
  g.ignition = ignition;
  g.gpBed = 0.f;
  // Choose once per load. Do not touch the gameplay or reaction RNG.
  std::minstd_rand audience(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
  for (unsigned i=0;i<8;++i)
    g.gpGain[i]=.86f+.012f*i+std::uniform_real_distribution<float>(-.012f,.012f)(audience);
  for (int i=0;i<9;++i) g.gpReactions[i]=std::move(reveals[i]);
  g.gpCue = 0;
  bd::gpu::walkout::gpAudience.store(0);
  g.loaded = ok;
  g.follow = follow && ok;
  g.walkouts = std::move(walkouts);
  g.nameCheers = std::move(nameCheers);
  g.gpFinishes = std::move(gpFinishes);
  g.intro = {};
  g.intro.open = g.follow && g.nameCheers.size() == 2;
  g.corners = 0;
  g.fight = {};
  g.last_clip.clear();
  if (g.follow) g.react_ok = 0;
  if (g.follow) REXLOG_INFO("[P2] follow_fight enabled gap {:.2f} duck {:.2f}", gap, duck);
  if (!ok) return;
  if (!venues.empty()) g.venues = std::move(venues);
  g.bed = std::move(bed);
  g.roar = std::move(roar);
  g.clapper = std::move(clapper);
  g.reactions = std::move(reactions);
  g.react_gap = gap;
  g.duck = duck;
}

inline void Start(const Slot& s, bool loop, bool bed, float surround) {
  if (!s.data) return;
  Voice v;
  v.clip = s.data;
  v.gain = s.volume;
  v.loop = loop;
  v.bed = bed;
  v.surround = surround;
  v.cur = s.fade_in > 0 ? 0.0f : 1.0f;
  v.step = s.fade_in > 0 ? 1.0f / (s.fade_in * 48000.0f) : 1.0f;
  g.voices.push_back(std::move(v));
}

inline void FadeOut(bool bed_only, float secs) {
  for (auto& v : g.voices)
    if ((!bed_only || v.bed) && !(v.walkout && !v.target)) {
      v.target = 0;
      v.step = 1.0f / std::max(1.0f, secs * 48000.0f);
    }
}

inline bool BedPlaying() {
  for (auto& v : g.voices)
    if (v.bed && v.target > 0) return true;
  return false;
}

inline bool CrowdVenue(uint8_t* base) {
  std::string d = ufc3_venues::VenueMediaDir(base);
  // A stock stage has no venue folder: name it "stage<N>" (owner 12-03: the stock PRIDE arena, stage 20, gets the crowd).
  if (d.empty()) d = "stage" + std::to_string(int32_t(ufc3_venues::Load32(base, ufc3_venues::kStage)));
  for (auto& v : g.venues)
    if (v == d) return true;
  return false;
}

// The crowd cue being posted: the director's command in r24 (0 = not a cue; the PostEvent hook passes 0 unless the
// director is the caller).
inline uint32_t Cue(uint8_t* base, uint32_t id, uint32_t r24) {
  if (r24 < 0x10000 || r24 >= 0xFFFF0000) return 0;
  uint32_t cue, ev;
  std::memcpy(&cue, base + r24, 4);
  std::memcpy(&ev, base + r24 + 8, 4);
  cue = _byteswap_ulong(cue);
  return _byteswap_ulong(ev) == id && cue >= 9001 && cue <= 9099 ? cue : 0;
}

// Use the existing per-frame PRIDE snapshot. Never wait on judging from the mixer.
// Both positions must be grounded. A clinch can retain a stale side marker.
inline int TopSide(const auto& y) {
  if (y.ended) return -1;
  for (int p : y.pos) if (p < 200 || p > 253) return -1;
  if (y.side[0] == -1 && y.side[1] >= 0) return 0;
  if (y.side[1] == -1 && y.side[0] >= 0) return 1;
  return -1;
}

inline int GroundTop() {
  if (!ufc3_judging::g_cards.load()) return -1;
  std::unique_lock lock(ufc3_rules::g_yc_mu, std::try_to_lock);
  if (!lock) return -2;
  return TopSide(ufc3_rules::g_yc);
}

inline void ReleaseReactions(bool sweep = false) {
  for (auto& v : g.voices) {
    if (!v.react || !v.target) continue;
    v.target = 0;
    if (!v.pos) {
      v.cur = 0;
      REXLOG_INFO("[P2] cancelled before mix frames={}", v.clip->frames());
    }
    v.step = 1.f / (sweep ? 26400.f : 13440.f);  // 550 ms into a sweep, otherwise 280 ms
  }
}

inline void Skip(const Reaction& r, uint32_t id, uint32_t cue, const char* why, double now) {
  REXLOG_INFO("[pride-crowd] reaction {} ({:08X} cue {}) skipped: {} type={:.2f} gap={:.2f}",
              r.name, id, cue, why, std::max(0., r.next_ok-now), std::max(0., g.react_ok-now));
}

inline void PlayReaction(Reaction& r, uint32_t id, uint32_t cue, double now, bool gpStop = false) {
  // A verified sweep or a new submission can replace a routine gasp.
  const bool build = g.follow && now < g.fight.gasp_until &&
                     (r.name == "ground_flurry" || r.name == "reversal" || r.name == "sub_locked");
  if (now < r.next_ok || (!r.priority && !build && now < g.react_ok))
    return Skip(r, id, cue, now < r.next_ok ? "cooldown" : "gap", now);

  int count = int(r.clips.size());
  int pick = 0;
  if (!g.follow && count > 1) {
    pick = std::uniform_int_distribution<int>(0, count - 2)(g.rng);
    if (r.last >= 0 && pick >= r.last) ++pick;
  } else if (g.follow) {
    pick = std::uniform_int_distribution<int>(0, count - 1)(g.rng);
  }
  for (int n = 0; g.follow && n < count; ++n) {
    if (pick != r.last && r.clips[pick].clip != g.last_clip) break;
    pick = (pick + 1) % count;
  }
  // If two overlapping pools leave no third choice, avoid an immediate repeat.
  if (g.follow && count > 1 && r.clips[pick].clip == g.last_clip) pick = (pick + 1) % count;
  // Select one composite with the existing finish RNG. Keep the regular cue identity.
  auto& slot = gpStop ? g.gpFinishes[pick] : r.clips[pick];
  if (g.follow) {
    ReleaseReactions(build && r.name == "reversal");
    g.last_clip = slot.clip;
  }
  r.last = pick;
  r.next_ok = now + r.cooldown;
  g.react_ok = now + g.react_gap;
  if (g.follow) g.fight.gasp_until = r.name == "big_strike" ? g.react_ok : 0;
  if (g.follow && (r.name == "rocked" || r.name == "knockdown" || r.name == "comeback")) {
    // Ordinary shots must not cut off the response. The clapper and
    // higher-priority events still have their own release path.
    g.react_ok = std::max(g.react_ok, now + slot.data->frames() / 48000.0);
    if (r.name == "comeback") g.fight.answering_until = g.react_ok;
    if (r.name == "knockdown") g.fight.drop_until = g.react_ok;
  }
  Start(slot, false, false, 0.3f);
  auto& v = g.voices.back();
  v.react = true;
  v.gpStop = gpStop;
  if (gpStop) REXLOG_INFO("[P2] PRIDE tournament finish variant={} frames={}", pick, v.clip->frames());
  // Leave one short arbitration window for simultaneous 9003/9015 and escape/bell pairs.
  if (g.follow && (cue == 9003 || cue == 9026)) v.delay = 3840;
  else if (g.follow && cue == 9015) v.delay = 1536;  // a same-impact stop wins
  REXLOG_INFO("[pride-crowd] reaction {} ({:08X} cue {}): {}{}", r.name, id, cue, slot.clip,
              now < g.talk_until.load() ? " (ducked under dialogue)" : "");
}

// A transition cue often precedes its outcome. Confirm that the new top fighter stays
// there for 150 ms. Stand-ups, clinches and missing position data fail closed.
inline void CheckReversal(double now) {
  auto& w = g.fight.watch;
  if (!w.cue) return;
  const int top = GroundTop();
  if (now >= w.deadline || top == -1) {
    REXLOG_INFO("[P2] cue {} skipped: no confirmed reversal", w.cue);
    w = {};
    return;
  }
  if (top == -2) return;
  if (top == w.top) { w.changed = 0; return; }
  if (!w.changed) w.changed = now;
  if (now - w.changed < 0.15) return;
  REXLOG_INFO("[P2] cue {} confirmed top {} -> {}", w.cue, w.top, top);
  for (auto& r : g.reactions)
    if (r.name == "reversal") { PlayReaction(r, w.id, w.cue, now); break; }
  w = {};
}

// Poll only on director commands and never block the score tracker. A quiet
// return to trading is insufficient. Require a knockdown in reply or a clean
// multi-hit reply culminating in a new big-strike signal.
struct Impact {
  bool flurry = false, scored_drop = false, grounded_reply = false, standing = false;
};
inline bool Answered(uint32_t cue, double now, Impact& impact) {
  auto& a = g.fight.rally;
  using namespace ufc3_rules;
  if (!ufc3_judging::g_cards.load()) { a = {}; return false; }
  std::unique_lock lock(g_yc_mu, std::try_to_lock);
  if (!lock || g_yc.ended || g_yc.round < 0) return false;
  if (a.round != g_yc.round || a.breaks != g_yc.breaks) {
    a = {};
    a.round = g_yc.round;
    a.breaks = g_yc.breaks;
  }
  bool drop[2], hit[2];
  for (int c = 0; c < 2; ++c) {
    const auto kd = g_yc.ev[c][ufc3_judging::kKnockdown];
    const auto dmg = g_yc.ev[c][ufc3_judging::kDamage];
    drop[c] = kd > a.drops[c];
    hit[c] = dmg > a.hits[c];
    a.drops[c] = kd;
    a.hits[c] = dmg;
  }
  const int top = TopSide(g_yc);
  impact.standing = g_yc.pos[0] >= 0 && g_yc.pos[0] < 100 &&
                    g_yc.pos[1] >= 0 && g_yc.pos[1] < 100;
  lock.unlock();
  impact.scored_drop = drop[0] != drop[1];
  // 9015 repeats on the ground. Promote only once after a standing rock,
  // with a separate heavy ground hit. This never changes comeback credit.
  if (top < 0) a.ground_hit = 0;
  if (cue == 9003 && top >= 0) a.ground_hit = now;
  impact.grounded_reply = cue == 9015 && top >= 0 && a.standing_rock > 0 &&
                          now - a.standing_rock >= .35 && now - a.standing_rock <= 5.5 &&
                          a.ground_hit > 0 && now - a.ground_hit <= .08;
  if (impact.scored_drop || impact.grounded_reply) a.standing_rock = 0;
  if (top < 0 || top != a.last_top || hit[1-top] || drop[0] || drop[1]) a.last_top = -1;
  if (top >= 0 && cue == 9003 && hit[top] && !hit[1-top] && !drop[0] && !drop[1]) {
    const double gap = now - a.last_heavy;
    impact.flurry = a.last_top == top && gap >= .28 && gap <= 2.5;
    a.last_top = impact.flurry ? -1 : top;
    a.last_heavy = now;
  }
  if (now > a.until) a.down = -1;
  if (drop[0] && drop[1]) { a.down = -1; return false; }
  if (drop[0] || drop[1]) {
    const int attacker = drop[0] ? 0 : 1;
    const bool reply = attacker == a.down;
    a.down = 1 - attacker;
    a.until = now + 30;
    a.streak = 0;
    return reply;
  }
  if (a.down < 0) return false;
  if (hit[1 - a.down] || now - a.streak_start > 6) a.streak = 0;
  if (!hit[a.down] || hit[1 - a.down]) return false;
  if (!a.streak) a.streak_start = now;
  ++a.streak;
  if (a.streak < 2 || (cue != 9003 && cue != 9015)) return false;
  a.down = -1;
  return true;
}

// A stock event (or crowd cue) was posted: layer the matching reaction (g.m held).
inline void React(uint8_t* base, uint32_t id, uint32_t cue) {
  if (!g.loaded || !CrowdVenue(base)) return;
  const double now = Now();
  auto& fight = g.fight;
  Impact impact;
  if (g.follow && cue && fight.live && !g.paused && cue != 9022 &&
      (cue == 9003 || cue == 9015 || cue == 9018 || cue == 9019) && Answered(cue, now, impact)) {
    for (auto& r : g.reactions) {
      if (r.name != "comeback") continue;
      if (now < fight.clapper_end) return Skip(r, id, cue, "clapper", now);
      if (now < r.next_ok) break;  // keep normal impact handling if this rally is cooling down
      fight.watch = {};
      return PlayReaction(r, id, cue, now);
    }
  }
  if (impact.scored_drop || impact.grounded_reply) {
    for (auto& r : g.reactions) {
      if (r.name != "knockdown") continue;
      if (now < fight.clapper_end) return Skip(r, id, cue, "clapper", now);
      if (now < fight.answering_until) return Skip(r, id, cue, "comeback-active", now);
      REXLOG_INFO("[P2] {} on cue {}", impact.scored_drop ? "scored drop" : "standing to ground", cue);
      fight.watch = {};
      return PlayReaction(r, id, cue, now);
    }
  }
  for (auto& r : g.reactions) {
    if (std::find(r.events.begin(), r.events.end(), id) == r.events.end() &&
        (!cue || std::find(r.cues.begin(), r.cues.end(), cue) == r.cues.end()))
      continue;
    if (g.follow) {
      auto& f = g.fight;
      if (r.name == "ground_flurry" && (!impact.flurry || now < r.next_ok)) continue;
      if (r.name == "deep_escape" && (now >= f.hold_end || !f.pressure)) continue;
      if (r.name == "finish" && cue != 9022) return Skip(r, id, cue, "shared-event", now);
      if (!f.live || g.paused) return Skip(r, id, cue, "outside-round", now);
      if (r.name == "round_end" || r.name == "finish") {
        f = {};
        // Both a tap and a knockout post live cue 9022. Use the tournament
        // mode byte from open_weight.h, independent of the score thread.
        if (cue == 9022 && r.name == "finish" && g.pride &&
            !g.gpFinishes.empty() && g.gpFinishes.size() == r.clips.size()) {
          const auto mode = ufc3_venues::Load32(base, ufc3_venues::kGameModePtr);
          if (mode && base[mode + 12] == 8) return PlayReaction(r, id, cue, now, true);
        }
      } else {
        if (cue != 9003 && cue != 9015) f.rally.last_top = -1;
        if (cue == 9023 && now < f.hold_end) return Skip(r, id, cue, "same-hold", now);
        if (cue == 9023) {
          f.hold_end = now + 24;
          f.pressure = false;
          f.watch = {};
        }
        if (cue == 9026) {
          if (now >= f.hold_end) return Skip(r, id, cue, "no-hold", now);
          f.hold_end = 0;
        }
        if (now < f.clapper_end) return Skip(r, id, cue, "clapper", now);
        if (cue == 9015 && now < f.answering_until)
          return Skip(r, id, cue, "comeback-active", now);
        if (cue == 9015 && now < f.drop_until) return Skip(r, id, cue, "drop-active", now);
        if (r.name == "rocked" && now >= r.next_ok)
          f.rally.standing_rock = impact.standing ? now : 0;
        if (cue == 9025) {
          if (now >= f.hold_end || f.pressure) return Skip(r, id, cue, "no-new-pressure", now);
          f.pressure = true;
        }
        if (!r.priority && now < f.quiet_until) return Skip(r, id, cue, "opening-roar", now);
        if (r.name == "reversal") {
          int top = GroundTop();
          if (top < 0 || f.watch.cue) return Skip(r, id, cue, "no-ground-or-pending", now);
          f.watch = {id, cue, top, now + 1.5, 0};
          REXLOG_INFO("[P2] cue {} waiting for change from top {}", cue, top);
          return;
        }
        if (r.priority) f.watch = {};
      }
    }
    return PlayReaction(r, id, cue, now);
  }
}

// Called by the PostEvent hook (fighter_music.h) when ufc3_trace_sound is on. The crowd director sub_82BDF430 keeps
// its command in r24 while it posts the command's event: words [0] id, [1] type 3..9 (crowd mood 21..27), [2] event,
// [3] corner selector, [8] flag. Logged when word [2] is this event, to map the stock reactions to fight moments.
inline void TraceCommand(uint8_t* base, uint32_t id, uint32_t r24) {
  if (r24 < 0x10000 || r24 >= 0xFFFF0000) return;
  uint32_t w[10];
  for (int i = 0; i < 10; ++i) {
    std::memcpy(&w[i], base + r24 + 4 * i, 4);
    w[i] = _byteswap_ulong(w[i]);
  }
  if (w[2] != id) return;
  REXLOG_INFO("[crowd] cmd id {} type {} event {:08X} corner {} w4-9 {:X} {:X} {:X} {:X} {:X} {:X}", w[0], w[1], w[2],
              int32_t(w[3]), w[4], w[5], w[6], w[7], w[8], w[9]);
}

// Called by the dialogue poll hook (dialogue_trace.h) while a dialogue item is playing.
inline void OnTalk() { g.talk_until.store(Now() + 0.4); }

// Called by the SetState hook (fighter_music.h).
inline void OnState(uint32_t group, uint32_t state) {
  if (group == kGroupRules) {
    std::lock_guard lock(g.m);
    g.pride = state == kStatePride;
  }
}

// Both solo entrance and ring-name voices use this pre-fight release path under g.m.
inline void EndWalkout(float samples = 10560.f) {
  for (auto& v : g.voices) {
    if (!v.walkout || !v.target) continue;
    v.target = 0;
    if (!v.pos) v.cur = 0;
    v.step = 1.f / samples;  // 220 ms by default
  }
}

// Real PRIDE director polls only. The ID used during walkouts (11BF2047)
// and the synthetic reports for missing dialogue never advance this state.
inline void OnRingLine(uint8_t* base, uint32_t seq, uint32_t line, uint32_t lr) {
  constexpr uint32_t lead = 0x7C92B3CC, name = 0xC1D92C97, tail = 0x7C92B3CF, done = 0xEB206619;
  if ((lr != 0x82C363A0 && lr != 0x82C363B0) || !seq) return;
  if (line != lead && line != name && line != tail && line != done) return;
  if (!REXCVAR_GET(ufc3_pride_crowd)) return;
  std::lock_guard lock(g.m);
  auto& r = g.intro;
  if (!r.open || g.paused || !g.pride || g.fight.live || (seq == r.seq && line == r.line)) return;
  if (line == done) {
    if (r.seq == seq) {
      if (r.line == tail) EndWalkout(31200.f);  // settle under the next introduction
      r.line = r.seq = 0;
    }
    return;
  }
  if (r.count >= 2 || bd::gpu::walkout::gpAudience.load() || g.gpCue) return;
  const double now = Now();
  if (line == lead) {
    if (!CrowdVenue(base)) return;
    g.corners = 0;
    EndWalkout();
    r.seq = seq;
    r.line = lead;
    r.since = now;
    return;
  }
  if (r.seq != seq) return;
  if (line == name && r.line == lead && now - r.since < 30) {
    r.line = name;
    r.since = now;
    return;
  }
  if (line != tail) return;
  // Consume even a skipped or stale name, so repeat polls cannot trigger it later.
  const bool heard = r.line == name && now - r.since >= .25 && now - r.since < 20;
  r.line = tail;
  if (!heard || !CrowdVenue(base)) return;
  const auto& slot = g.nameCheers[r.count++];
  Start(slot, false, false, .3f);
  auto& v = g.voices.back();
  v.react = v.walkout = true;
  REXLOG_INFO("[P2] ring name {} seq={:08X} length={:.2f} cheer={}", r.count, seq, now-r.since, slot.clip);
}

inline void Roar(uint8_t* base, const char* why) {
  g.intro = {};
  g.corners = 0;
  EndWalkout();
  if (!g.loaded || !CrowdVenue(base)) return;
  if (g.follow) {
    g.fight = {};
    g.fight.live = true;
    if (g.pride && g.roar.data) g.fight.quiet_until = Now() + 8;
  }
  if (!g.pride) return;
  Start(g.roar, false, false, 0.3f);
  REXLOG_INFO("[pride-crowd] start roar + {} ({}){}", g.roar.clip, why, g.paused ? " PAUSED: silent" : "");
}

// Called by the PostEvent hook before the event is posted (r24: the crowd director's command, if it is the caller).
// true = don't post it (the layer replaces it).
inline bool OnEvent(uint8_t* base, uint32_t id, uint32_t r24) {
  if (!REXCVAR_GET(ufc3_pride_crowd)) return false;
  const uint32_t cue = Cue(base, id, r24);
  if (cue == kCueRoundStart) {
    std::lock_guard lock(g.m);
    if (Now() > g.roar_ok) Roar(base, "round start cue");
    return false;
  }
  switch (id) {
    // Observe both forms of the stock corner event. Never consume it or
    // draw from the fight RNG. The GP reveal already has its own crowd.
    case 0x6891CBA5: case 0x7A34B1DE:  // blue
    case 0xDA3E260E: case 0x27F49BFD: { // red
      std::lock_guard lock(g.m);
      const unsigned corner = (id == 0x6891CBA5 || id == 0x7A34B1DE) ? 0u : 1u;
      const unsigned bit = 1u << corner;
      if (!g.loaded || !(g.corners & bit) || !g.pride || g.paused || !CrowdVenue(base)) return false;
      g.corners &= ~bit;
      EndWalkout();
      if (bd::gpu::walkout::gpAudience.load() || g.gpCue) return false;
      const auto& slot = g.walkouts[corner];
      Start(slot, false, false, .3f);
      auto& v = g.voices.back();
      v.react = v.walkout = true;
      v.delay = 8640;  // 180 ms for skips and the handoff to the GP wide shot
      REXLOG_INFO("[P2] walkout cheer {} ({:08X}) {}", corner ? "red" : "blue", id, slot.clip);
      return false;
    }
    case kEvFightLoad:
    case kEvRingIntro:
    case kEvRoundStart: {
      if (id == kEvFightLoad || !g.loaded) Load(base);
      std::lock_guard lock(g.m);
      if (id == kEvFightLoad) {
        // Quit / restart from the pause menu posts pause_all with no resume_all: the layer stayed paused (Mix holds every
        // voice at 0), so the next fight's bed and roar were silent though logged (owner ufc3.log 12-03, PRIDE-ROAR-EVERY-ROUND).
        if (g.paused) {
          REXLOG_INFO("[pride-crowd] fight load: pause left over from the last fight cleared");
          g.paused = false;
          g.voices.clear();  // the last fight's voices, frozen mid fade-out
        }
        g.roar_ok = 0;
        EndWalkout();
        if (g.follow && g.walkouts.size() == 2) g.corners = 3;
      } else if (id == kEvRingIntro) {
        g.corners = 0;
        EndWalkout();
      }
      if (!g.loaded || !CrowdVenue(base)) return false;
      if (!BedPlaying()) {
        Start(g.bed, true, true, 0.6f);
        REXLOG_INFO("[pride-crowd] bed start at {} ({:08X}), {} {}", ufc3_venues::VenueMediaDir(base), id, g.bed.clip,
                    g.pride ? "PRIDE rules" : "other rules");
      }
      if (id == kEvRoundStart) {  // round 1 (later rounds: cue 9043); the cue follows in the same frame
        Roar(base, "round start");
        g.roar_ok = Now() + 5;
      }
      return false;
    }
    case kEvMenus: {
      std::lock_guard lock(g.m);
      bd::gpu::walkout::gpAudience.store(0);
      g.gpCue = 0;
      g.intro = {};
      g.corners = 0;
      EndWalkout();
      g.fight = {};
      if (!g.voices.empty()) {
        if (g.paused) g.voices.clear();
        else FadeOut(false, 1.5f);
        REXLOG_INFO("[pride-crowd] back to the menus: fade out{}", g.paused ? " (paused)" : "");
      }
      return false;
    }
    case kEvTenSeconds: {
      if (!g.loaded) Load(base);
      std::lock_guard lock(g.m);
      if (!g.loaded || !g.pride || !g.clapper.data) return false;
      if (g.follow) {
        g.fight.watch = {};
        g.fight.rally.last_top = -1;
        g.fight.clapper_end = Now() + double(g.clapper.data->frames()) / 48000;
        ReleaseReactions();
      }
      Start(g.clapper, false, false, 0.0f);
      REXLOG_INFO("[pride-crowd] 10 seconds: {} (stock sound not posted)", g.clapper.clip);
      return true;
    }
    case kEvPauseAll:
    case kEvResumeAll: {
      std::lock_guard lock(g.m);
      if (g.paused != (id == kEvPauseAll)) REXLOG_INFO("[pride-crowd] {}", id == kEvPauseAll ? "pause_all" : "resume_all");
      g.fight.rally.last_top = -1;
      g.paused = id == kEvPauseAll;
      if (g.paused && g.intro.open) {
        if (g.intro.line) EndWalkout();
        g.intro.line = g.intro.seq = 0;
      }
      return false;
    }
  }
  if (g.loaded) {
    std::lock_guard lock(g.m);
    React(base, id, cue);
  }
  return false;
}

inline float LoadF(uint8_t* p) {
  uint32_t b;
  std::memcpy(&b, p, 4);
  b = _byteswap_ulong(b);
  float v;
  std::memcpy(&v, &b, 4);
  return std::isfinite(v) ? v : 0.0f;
}

inline void StoreF(uint8_t* p, float v) {
  uint32_t b;
  std::memcpy(&b, &v, 4);
  b = _byteswap_ulong(b);
  std::memcpy(p, &b, 4);
}

// Called by the audio driver hook (audio_capture.h) with the finished guest frame.
inline void Mix(uint8_t* base, uint32_t frame) {
  if (!frame) return;
  std::lock_guard lock(g.m);
  // pause: everything ramps to 0 over ~0.25 s and holds position
  static float pause_gain = 1.0f;
  if (!REXCVAR_GET(ufc3_pride_crowd)) {
    g.voices.clear();
    g.paused = false;
    pause_gain = 1.0f;
    g.gpCue = 0;
    return;
  }
  if (g.follow && !g.paused && g.fight.watch.cue) CheckReversal(Now());
  const auto view = bd::gpu::walkout::gpAudience.load();
  if (view) EndWalkout();
  static bool speaking=false;
  const bool talking=Now()<g.talk_until.load();
  if (view && talking!=speaking) REXLOG_INFO("[GP21] dialogue duck={} cue={}",talking,unsigned(view&255));
  speaking=view && talking;
  const bool fresh = view && bd::gpu::walkout::gpMilliseconds() - (view >> 8) < 300;
  const unsigned cue = fresh && g.loaded ? unsigned(view & 255) : 0;
  // Keep the last edge on a stale camera so a pause cannot replay a reveal.
  if (!view || (cue && cue != g.gpCue)) {
    // Only a roll call can start the theme. Never restart it on a direct skip to the wide.
    if (!cue || !g.gpCue || (cue < 10 && g.gpCue == 10)) {
      g.gpMusicPos = cue == 10 && g.gpMenu ? g.gpMenu->frames() : 0;
      g.gpFinalPos = 0;
    }
    if (cue) REXLOG_INFO("[GP20] cue={} theme={} reaction={}",cue,bool(g.gpMenu),
                         cue>=2 && cue<=10 && bool(g.gpReactions[cue-2]));
    g.gpCue = cue;
    // Freeze the sample offset for this wide, including an explicit no-pyro.
    const auto fx = cue == 10 ? bd::gpu::walkout::gpPyro.load() : 0u;
    g.gpFireAt = fx == 1 ? 49920 : fx == 2 ? 37440 : 0;
    g.gpPos = 0;
  }
  const Clip* applause = cue < 2 || cue > 10 ? nullptr : g.gpReactions[cue-2].get();
  const Clip* theme = cue && g.gpMenu && g.gpMusicPos < g.gpMenu->frames() ? g.gpMenu.get() : nullptr;
  if (g.voices.empty() && !applause && !theme) return;
  float out[4][kSamples] = {};  // L, R, Ls, Rs
  // reactions duck under dialogue (ramp ~0.15 s)
  const float duck_to = Now() < g.talk_until.load() ? g.duck : 1.0f;
  if (g.follow && REXCVAR_GET(ufc3_trace_sound) && !g.paused) {
    for (const auto& v : g.voices)
      if (v.pos == 0 && v.target && v.delay < kSamples)
        REXLOG_INFO("[P2] mixing {} frames={} gain={:.2f} duck={:.2f}", v.react ? "reaction" : v.loop ? "bed" : "cue",
                    v.clip->frames(), v.gain, v.react ? g.duck_cur : 1.f);
  }
  bool protect = applause != nullptr;
  for (auto& v : g.voices) {
    if (!v.gpStop || g.paused) continue;
    protect = true;
    if (talking) ++v.finishDucked;
  }
  for (uint32_t i = 0; i < kSamples; ++i) {
    pause_gain += g.paused ? -1.0f / 12000.0f : 1.0f / 12000.0f;
    pause_gain = std::clamp(pause_gain, 0.0f, 1.0f);
    if (pause_gain == 0.0f) continue;
    // Ease the existing continuous arena voice down under the ceremony, then back to stock.
    g.gpBed += std::clamp((cue ? 1.f : 0.f)-g.gpBed,-1.f/72000.f,1.f/60000.f);
    if (theme && g.gpMusicPos < theme->frames()) {
      // Run through pair changes. Resolve under the applause through the fade to black.
      float envelope = std::min(1.f, float(g.gpMusicPos) / 4800.f);
      envelope *= std::min(1.f, float(theme->frames() - g.gpMusicPos) / 24000.f);
      if (cue == 10) {
        envelope *= 1.f - bd::gpu::walkout::ease((float(g.gpFinalPos) / 48000.f - 7.16f) / 1.96f);
        ++g.gpFinalPos;
      }
      // Give each sustained cheer a little room during its crest.
      if (applause && g.gpPos < applause->frames()) {
        const float attack = bd::gpu::walkout::ease(float(g.gpPos)/34080.f);
        const float release = bd::gpu::walkout::ease(float(applause->frames()-g.gpPos)/100800.f);
        envelope *= 1.f - (cue==10 ? .48f : .32f)*attack*release;
      }
      const float level = .63f * envelope * pause_gain * (cue==10 ? g.duck_cur : .65f+.35f*g.duck_cur);
      out[0][i] += theme->lr[2*g.gpMusicPos] * level;
      out[1][i] += theme->lr[2*g.gpMusicPos+1] * level;
      ++g.gpMusicPos;
    }
    if (applause && g.gpPos < applause->frames()) {
      const float k = pause_gain * (cue==10 ? .33f+.67f*g.duck_cur : .60f+.40f*g.duck_cur) * (cue == 10 ? 1.20f : g.gpGain[cue-2]);
      out[0][i] += applause->lr[2*g.gpPos] * k;
      out[1][i] += applause->lr[2*g.gpPos+1] * k;
      out[2][i] += applause->lr[2*g.gpPos+1] * k * .26f;
      out[3][i] += applause->lr[2*g.gpPos] * k * .26f;
      // The same cue cursor obeys skip, a stale camera and pause. No
      // effect for ordinary reveals, solo walkouts or pyro disabled.
      const size_t fireAt = g.gpFireAt;
      if (cue == 10 && fireAt && g.gpPos >= fireAt && g.gpPos-fireAt < g.ignition->frames()) {
        const size_t p = 2*(g.gpPos-fireAt);
        for (int side = 0; side < 2; ++side)
          out[side][i] += g.ignition->lr[p+side] * pause_gain * g.duck_cur;
      }
      for(int side=0;side<2;side++){
        float& mix=out[side][i];
        if(std::abs(mix)>.82f)mix=std::copysign(.82f+.14f*std::tanh((std::abs(mix)-.82f)/.14f),mix);
      }
      ++g.gpPos;
    }
    for (auto& v : g.voices) {
      if (!v.clip || v.pos >= v.clip->frames()) continue;
      if (v.delay) { --v.delay; continue; }
      if (v.cur < v.target) v.cur = std::min(v.target, v.cur + v.step);
      else if (v.cur > v.target) v.cur = std::max(v.target, v.cur - v.step);
      float k = v.gain * v.cur * pause_gain * (v.react ? g.duck_cur : 1.0f);
      // Let the opening of a tournament stoppage cut through. Ease
      // back to the existing tail and full speech duck before results.
      if (v.gpStop) {
        float crest = 1.f - bd::gpu::walkout::ease((float(v.pos)-72000.f)/96000.f);
        k *= 1.f + .22f*crest;
      }
      if (v.bed) k *= 1.f-.55f*g.gpBed;
      float l = v.clip->lr[2 * v.pos] * k, r = v.clip->lr[2 * v.pos + 1] * k;
      if (v.gpStop) v.finishPeak = std::max(v.finishPeak, std::max(std::abs(l), std::abs(r)));
      out[0][i] += l;
      out[1][i] += r;
      out[2][i] += l * v.surround;
      out[3][i] += r * v.surround;
      if (++v.pos >= v.clip->frames() && v.loop) v.pos = 0;
    }
    // Include the bed and rear channels when checking a stereo fold.
    // Apply one gain to the four added channels. Never touch native audio.
    if (protect) {
      const float peak = std::max(std::abs(out[0][i]) + .707107f*std::abs(out[2][i]),
                                  std::abs(out[1][i]) + .707107f*std::abs(out[3][i]));
      if (peak > .78f) {
        const float scale = (.78f + .16f*std::tanh((peak-.78f)/.16f))/peak;
        for (auto& channel : out) channel[i] *= scale;
      }
    }
    g.duck_cur += std::clamp(duck_to - g.duck_cur, -1.0f / 7200.0f, 1.0f / 7200.0f);
  }
  std::erase_if(g.voices, [](const Voice& v) {
    const bool ended = !v.clip || v.pos >= v.clip->frames() || (v.target == 0 && v.cur == 0);
    if (ended && v.gpStop && v.clip)
      REXLOG_INFO("[P2] PRIDE finish mixed={}/{} frontPeak={:.3f} talkBlocks={}",
                  v.pos, v.clip->frames(), v.finishPeak, v.finishDucked);
    return ended;
  });
  static constexpr uint32_t kCh[4] = {0, 1, 4, 5};
  for (int c = 0; c < 4; ++c)
    for (uint32_t i = 0; i < kSamples; ++i) {
      uint8_t* p = base + frame + 4 * (kCh[c] * kSamples + i);
      StoreF(p, LoadF(p) + out[c][i]);
    }
}

}  // namespace ufc3_pride_crowd
