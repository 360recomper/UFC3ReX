// ufc3 - UFC arena crowd layer, Dreamcast UFC crowd sounds (--ufc3_dc_crowd, QUEUE DC-CROWD-BUILD).
//
// Second layer beside pride_crowd.h (same mixing path, same hooks, the PRIDE layer's clip/voice types and helpers):
// Dreamcast UFC crowd clips (tools/dc_crowd/make_dc_clips.py) added to the game's own mix at every arena EXCEPT the
// ones listed under `except` in <mods>/dc_crowd/dc_crowd.toml (the PRIDE / Pancrase venues, which have their own layer).
//   bed       a quiet crowd loop under the stock crowd, fight load until the game goes back to the menus;
//   roar      each round start (event F73D6511 round 1, crowd cue 9043 every round);
//   reactions the PRIDE layer's [[reaction]] format (crowd cues 9001-9099 / stock events, clip pool, cooldown, gap, duck).
// No clapper slot. Its own cvar ufc3_dc_crowd = false gives the stock crowd for an A/B. Venue test: VenueMediaDir
// ("v54"), or "stage<N>" for a stock stage.

#pragma once

#include "pride_crowd.h"

REXCVAR_DEFINE_BOOL(ufc3_dc_crowd, false, "ufc3",
                    "UFC arenas: Dreamcast UFC crowd bed, start roar and reactions (<mods>/dc_crowd/dc_crowd.toml)");

namespace ufc3_dc_crowd {

namespace pc = ufc3_pride_crowd;
using pc::Clip;
using pc::Reaction;
using pc::Slot;
using pc::Voice;

struct State {
  std::mutex m;
  std::vector<Voice> voices;
  bool paused = false;
  std::vector<std::string> except{"v56", "v57", "v58", "v66", "v68", "v75", "stage20"};
  Slot bed, roar;
  std::vector<Reaction> reactions;
  float react_gap = 3, duck = 0.55f;
  double react_ok = 0, roar_ok = 0;
  std::atomic<double> talk_until{0};
  float duck_cur = 1;
  std::mt19937 rng{std::random_device{}()};
  std::atomic<bool> loaded{false}, brasil{false};
};
inline State g;

inline std::filesystem::path Dir() {
  return std::filesystem::path(rex::cvar::GetFlagByName("mods_root")) / "dc_crowd";
}

// Same shape as pride_crowd.h Load(): parse + clips without holding g.m, then swap in.
inline void Load(bool brasil) {
  auto dir = brasil ? Dir().parent_path() / "brasil_crowd" : Dir();
  auto load_clip = [&](const std::string& clip) {
    auto path = dir / "crowd" / clip;
    auto data = pc::LoadWav(path);
    if (!data) {
      static std::mutex m;
      static std::set<std::filesystem::path> warned;
      std::lock_guard lock(m);
      if (warned.insert(path).second) REXLOG_WARN("[dc-crowd] cannot load crowd/{}", clip);
    }
    return data;
  };
  std::vector<std::string> except;
  bool have_except = false;
  Slot bed, roar;
  std::vector<Reaction> reactions;
  float gap = 3, duck = 0.55f;
  bool ok = false;
  try {
    auto t = toml::parse_file((dir / "dc_crowd.toml").string());
    if (auto* v = t["except"].as_array()) {
      have_except = true;
      for (auto& e : *v)
        if (auto s = e.value<std::string>()) except.push_back(*s);
    }
    for (auto [slot, key] : {std::pair{&bed, "bed"}, {&roar, "roar"}}) {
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
    static std::atomic<bool> warned{false};
    if (!warned.exchange(true)) REXLOG_INFO("[dc-crowd] no {} ({}): layer off", (dir / "dc_crowd.toml").string(), e.what());
  }
  std::lock_guard lock(g.m);
  if (g.brasil != brasil) {
    g.voices.clear();
    g.react_ok = g.roar_ok = 0;
    g.paused = false;
  }
  g.brasil = brasil;
  g.loaded = ok;
  if (!ok) return;
  g.except = have_except ? std::move(except) : std::vector<std::string>{"v56", "v57", "v58", "v66", "v68", "v75", "stage20"};
  g.bed = std::move(bed);
  g.roar = std::move(roar);
  g.reactions = std::move(reactions);
  g.react_gap = gap;
  g.duck = duck;
}

inline void StartVoice(const Slot& s, bool loop, bool bed, float surround) {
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

inline void FadeOut(float secs) {
  for (auto& v : g.voices) {
    v.target = 0;
    v.step = 1.0f / std::max(1.0f, secs * 48000.0f);
  }
}

inline bool BedPlaying() {
  for (auto& v : g.voices)
    if (v.bed && v.target > 0) return true;
  return false;
}

// Every arena that is not in `except` (a mode that blocks the venue media, e.g. the stock stages, names "stage<N>").
inline bool CrowdVenue(uint8_t* base) {
  std::string d = ufc3_venues::VenueMediaDir(base);
  if (g.brasil) return d == "v77" || d == "v78" || d == "v79" || d == "v80";
  if (d.empty()) d = "stage" + std::to_string(int32_t(ufc3_venues::Load32(base, ufc3_venues::kStage)));
  for (auto& v : g.except)
    if (v == d) return false;
  return true;
}

inline void React(uint8_t* base, uint32_t id, uint32_t cue) {
  if (!g.loaded || !CrowdVenue(base)) return;
  const double now = pc::Now();
  for (auto& r : g.reactions) {
    if (std::find(r.events.begin(), r.events.end(), id) == r.events.end() &&
        (!cue || std::find(r.cues.begin(), r.cues.end(), cue) == r.cues.end()))
      continue;
    if (now < r.next_ok || (!r.priority && now < g.react_ok)) return;
    int pick = 0;
    if (r.clips.size() > 1) {
      pick = std::uniform_int_distribution<int>(0, int(r.clips.size()) - (r.last >= 0 ? 2 : 1))(g.rng);
      if (r.last >= 0 && pick >= r.last) ++pick;
    }
    r.last = pick;
    r.next_ok = now + r.cooldown;
    g.react_ok = now + g.react_gap;
    StartVoice(r.clips[pick], false, false, 0.3f);
    g.voices.back().react = true;
    REXLOG_INFO("[dc-crowd] reaction {} ({:08X} cue {}): {}{}", r.name, id, cue, r.clips[pick].clip,
                now < g.talk_until.load() ? " (ducked under dialogue)" : "");
    return;
  }
}

// A swallowed menu event bypasses OnEvent below. Also retire on that
// route, before resume_all or a late crowd command can revive Brazil.
inline void LeaveArena() {
  std::lock_guard lock(g.m);
  if (!g.voices.empty()) {
    if (g.paused) g.voices.clear();
    else FadeOut(g.brasil ? 0.15f : 1.5f);
    REXLOG_INFO("[dc-crowd] retire crowd on return, paused={}", g.paused);
  }
  g.loaded = false;
  g.roar_ok = g.react_ok = 0;
}

inline void OnTalk() { g.talk_until.store(pc::Now() + 0.4); }

inline void Roar(uint8_t* base, const char* why) {
  if (!g.loaded || !CrowdVenue(base)) return;
  StartVoice(g.roar, false, false, 0.3f);
  REXLOG_INFO("[dc-crowd] start roar + {} ({}){}", g.roar.clip, why, g.paused ? " PAUSED: silent" : "");
}

// Only the rule-switched round cheer needs a separate guard. Preserve all other game events.
inline bool BrasilStart(uint8_t* base, uint32_t id) {
  if (id != 0xA1FB522Cu || !g.brasil) return false;
  std::lock_guard lock(g.m);
  if (!g.brasil || !g.loaded || !g.roar.data || !CrowdVenue(base)) return false;
  REXLOG_INFO("[dc-crowd] Brazilian venue replaces the PRIDE start cheer (A1FB522C)");
  return true;
}
inline void OnEvent(uint8_t* base, uint32_t id, uint32_t r24) {
  const bool setup = id == pc::kEvFightLoad || id == pc::kEvRingIntro || id == pc::kEvRoundStart;
  if (setup) {
    std::error_code ec;
    const auto venue = ufc3_venues::VenueMediaDir(base);
    const bool brasil = (venue == "v77" || (!venue.empty() && ufc3_vt::Historic(ufc3_venues::g_active))) &&
        std::filesystem::is_regular_file(Dir().parent_path() / "brasil_crowd" / "dc_crowd.toml", ec);
    if (!brasil && !REXCVAR_GET(ufc3_dc_crowd)) {
      if (g.brasil) {
        std::lock_guard lock(g.m);
        g.voices.clear();
        g.brasil = g.loaded = false;
        g.react_ok = g.roar_ok = 0;
        g.paused = false;
      }
      return;
    }
    if (id == pc::kEvFightLoad || !g.loaded || brasil != g.brasil) Load(brasil);
  } else if (!g.brasil && !REXCVAR_GET(ufc3_dc_crowd)) return;
  const uint32_t cue = pc::Cue(base, id, r24);
  if (cue == pc::kCueRoundStart) {
    std::lock_guard lock(g.m);
    if (pc::Now() > g.roar_ok) Roar(base, "round start cue");
    return;
  }
  switch (id) {
    case pc::kEvFightLoad:
    case pc::kEvRingIntro:
    case pc::kEvRoundStart: {
      std::lock_guard lock(g.m);
      if (id == pc::kEvFightLoad) {
        g.paused = false;  // quit / restart from the pause menu posts pause_all with no resume_all
        g.voices.clear();  // the last fight's voices (also a bed left over at a venue that is excluded now)
        g.roar_ok = 0;
      }
      if (!g.loaded || !CrowdVenue(base)) return;
      if (!BedPlaying()) {
        StartVoice(g.bed, true, true, 0.6f);
        REXLOG_INFO("[dc-crowd] bed start at {} ({:08X}), {}", ufc3_venues::VenueMediaDir(base), id, g.bed.clip);
      }
      if (id == pc::kEvRoundStart) {
        Roar(base, "round start");
        g.roar_ok = pc::Now() + 5;
      }
      return;
    }
    case pc::kEvMenus:
      LeaveArena();
      return;
    case pc::kEvPauseAll:
    case pc::kEvResumeAll: {
      std::lock_guard lock(g.m);
      g.paused = id == pc::kEvPauseAll;
      return;
    }
  }
  if (g.loaded) {
    std::lock_guard lock(g.m);
    React(base, id, cue);
  }
}

// Called by the audio driver hook (audio_capture.h) with the finished guest frame.
inline void Mix(uint8_t* base, uint32_t frame) {
  if (!frame) return;
  std::lock_guard lock(g.m);
  static float pause_gain = 1.0f;
  if (!g.brasil && !REXCVAR_GET(ufc3_dc_crowd)) {
    g.voices.clear();
    g.paused = false;
    pause_gain = 1.0f;
    return;
  }
  if (g.voices.empty()) return;
  float out[4][pc::kSamples] = {};
  const float duck_to = pc::Now() < g.talk_until.load() ? g.duck : 1.0f;
  for (uint32_t i = 0; i < pc::kSamples; ++i) {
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
    for (uint32_t i = 0; i < pc::kSamples; ++i) {
      uint8_t* p = base + frame + 4 * (kCh[c] * pc::kSamples + i);
      pc::StoreF(p, pc::LoadF(p) + out[c][i]);
    }
}

}  // namespace ufc3_dc_crowd
