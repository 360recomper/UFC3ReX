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
// Bed + roar play at the venues listed in <mods>/pride_vibe/pride_crowd.toml (56/57/58/66/75, not the 68 Dojo);
// roar + clapper need PRIDE rules (state group 52F776B2 = 51B74D4D, seen through SetState). Event ids and the
// trace: UFC-tests/pv-crowd-sound/NOTES.md.
//
// Mixing: the guest audio driver hands each finished 6 x 256-sample frame (big-endian float, channel after channel,
// 48 kHz) to sub_83022270 right before submitting it (audio_capture.h). Our voices are added into that frame there,
// so they follow audio_mute, land in --ufc3_audio_capture recordings, and need no second audio engine. Clips:
// 48 kHz stereo 16-bit WAV (tools/pride_crowd/make_crowd_clips.py). Front L/R get the clip; the bed also goes
// quieter to the surrounds. pause_all / resume_all fade the layer out / in.

#pragma once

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
  bool loop = false, bed = false, react = false;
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

struct State {
  std::mutex m;
  std::vector<Voice> voices;
  bool paused = false;
  bool pride = false;  // PRIDE rules (state group 52F776B2)
  std::vector<std::string> venues{"v56", "v57", "v58", "v66", "v75", "stage20"};
  Slot bed, roar, clapper;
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
inline void Load() {
  auto dir = Dir();
  auto load_clip = [&](const std::string& clip) {
    auto path = dir / "crowd" / clip;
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
  float gap = 3, duck = 0.55f;
  bool ok = false;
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
    gap = float(t["reactions"]["gap"].value_or(3.0));
    duck = float(t["reactions"]["duck"].value_or(0.55));
    if (auto* arr = t["reaction"].as_array())
      for (auto& node : *arr) {
        auto* r = node.as_table();
        if (!r) continue;
        Reaction re;
        re.name = (*r)["name"].value_or(std::string("?"));
        re.cooldown = float((*r)["cooldown"].value_or(10.0));
        re.priority = (*r)["priority"].value_or(false);
        if (auto* cu = (*r)["cues"].as_array())
          for (auto& e : *cu)
            if (auto x = e.value<int64_t>()) re.cues.push_back(uint32_t(*x));
        const float vol = float((*r)["volume"].value_or(1.0));
        if (auto* ev = (*r)["events"].as_array())
          for (auto& e : *ev)
            if (auto x = e.value<std::string>()) re.events.push_back(uint32_t(std::stoul(*x, nullptr, 16)));
        if (auto* cl = (*r)["clips"].as_array())
          for (auto& c : *cl)
            if (auto x = c.value<std::string>()) {
              Slot sl;
              sl.clip = *x;
              sl.volume = vol;
              sl.data = load_clip(*x);
              if (sl.data) re.clips.push_back(std::move(sl));
            }
        if ((!re.events.empty() || !re.cues.empty()) && !re.clips.empty()) reactions.push_back(std::move(re));
      }
    ok = true;
  } catch (const std::exception& e) {
    static bool warned = false;
    if (!warned) REXLOG_INFO("[pride-crowd] no {} ({}): layer off", (dir / "pride_crowd.toml").string(), e.what());
    warned = true;
  }
  std::lock_guard lock(g.m);
  g.loaded = ok;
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
    if (!bed_only || v.bed) {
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

// A stock event (or crowd cue) was posted: layer the matching reaction (g.m held).
inline void React(uint8_t* base, uint32_t id, uint32_t cue) {
  if (!g.loaded || !CrowdVenue(base)) return;
  const double now = Now();
  for (auto& r : g.reactions) {
    if (std::find(r.events.begin(), r.events.end(), id) == r.events.end() &&
        (!cue || std::find(r.cues.begin(), r.cues.end(), cue) == r.cues.end()))
      continue;
    if (now < r.next_ok || (!r.priority && now < g.react_ok)) {
      REXLOG_INFO("[pride-crowd] reaction {} ({:08X} cue {}) skipped: cooldown", r.name, id, cue);
      return;
    }
    int pick = 0;
    if (r.clips.size() > 1) {
      pick = std::uniform_int_distribution<int>(0, int(r.clips.size()) - 2)(g.rng);
      if (r.last >= 0 && pick >= r.last) ++pick;  // never the same clip twice in a row
    }
    r.last = pick;
    r.next_ok = now + r.cooldown;
    g.react_ok = now + g.react_gap;
    Start(r.clips[pick], false, false, 0.3f);
    g.voices.back().react = true;
    REXLOG_INFO("[pride-crowd] reaction {} ({:08X} cue {}): {}{}", r.name, id, cue, r.clips[pick].clip,
                now < g.talk_until.load() ? " (ducked under dialogue)" : "");
    return;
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

inline void Roar(uint8_t* base, const char* why) {
  if (!g.loaded || !g.pride || !CrowdVenue(base)) return;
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
    case kEvFightLoad:
    case kEvRingIntro:
    case kEvRoundStart: {
      if (id == kEvFightLoad || !g.loaded) Load();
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
      if (!g.voices.empty()) {
        FadeOut(false, 1.5f);
        REXLOG_INFO("[pride-crowd] back to the menus: fade out{}", g.paused ? " (paused)" : "");
      }
      return false;
    }
    case kEvTenSeconds: {
      if (!g.loaded) Load();
      std::lock_guard lock(g.m);
      if (!g.loaded || !g.pride || !g.clapper.data) return false;
      Start(g.clapper, false, false, 0.0f);
      REXLOG_INFO("[pride-crowd] 10 seconds: {} (stock sound not posted)", g.clapper.clip);
      return true;
    }
    case kEvPauseAll:
    case kEvResumeAll: {
      std::lock_guard lock(g.m);
      if (g.paused != (id == kEvPauseAll)) REXLOG_INFO("[pride-crowd] {}", id == kEvPauseAll ? "pause_all" : "resume_all");
      g.paused = id == kEvPauseAll;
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
    return;
  }
  if (g.voices.empty()) return;
  float out[4][kSamples] = {};  // L, R, Ls, Rs
  // reactions duck under dialogue (ramp ~0.15 s)
  const float duck_to = Now() < g.talk_until.load() ? g.duck : 1.0f;
  for (uint32_t i = 0; i < kSamples; ++i) {
    pause_gain += g.paused ? -1.0f / 12000.0f : 1.0f / 12000.0f;
    pause_gain = std::clamp(pause_gain, 0.0f, 1.0f);
    if (pause_gain == 0.0f) continue;
    for (auto& v : g.voices) {
      if (!v.clip || v.pos >= v.clip->frames()) continue;
      if (v.cur < v.target) v.cur = std::min(v.target, v.cur + v.step);
      else if (v.cur > v.target) v.cur = std::max(v.target, v.cur - v.step);
      float k = v.gain * v.cur * pause_gain * (v.react ? g.duck_cur : 1.0f);
      float l = v.clip->lr[2 * v.pos] * k, r = v.clip->lr[2 * v.pos + 1] * k;
      out[0][i] += l;
      out[1][i] += r;
      out[2][i] += l * v.surround;
      out[3][i] += r * v.surround;
      if (++v.pos >= v.clip->frames() && v.loop) v.pos = 0;
    }
    g.duck_cur += std::clamp(duck_to - g.duck_cur, -1.0f / 7200.0f, 1.0f / 7200.0f);
  }
  std::erase_if(g.voices, [](const Voice& v) {
    return !v.clip || v.pos >= v.clip->frames() || (v.target == 0 && v.cur == 0);
  });
  static constexpr uint32_t kCh[4] = {0, 1, 4, 5};
  for (int c = 0; c < 4; ++c)
    for (uint32_t i = 0; i < kSamples; ++i) {
      uint8_t* p = base + frame + 4 * (kCh[c] * kSamples + i);
      StoreF(p, LoadF(p) + out[c][i]);
    }
}

}  // namespace ufc3_pride_crowd
