// ufc3 - per-fighter walkout music (--ufc3_fighter_music).
//
// Audio is Wwise 2011 (bank version 62): DAT/sound/sound.pck holds the banks
// and the streamed XMA music. Every sound goes through
// AK::SoundEngine::PostEvent (sub_82F19390: r3 event, r4 game object, r5
// callback flags), called only by the game's sound manager (0x827D68E0 ff.).
//
// Walkouts (Wwise names recovered from their FNV-1 hashes):
//   sub_82C35938(corner) prepares a corner's walkout: it reads the fighter
//   record at 0x83541FE0 + corner * 20712 (corner 0 red, 1 blue; +0 = fighter
//   id * 100) and sets the Wwise state group "fighter_entrance_music"
//   (0x2C5E9999) to that fighter's track (record +160, or +172 for some id
//   ranges; created fighters use their CAF choice, default "caf_random_music").
//   The walkout then posts "play_fighter_entrance_red" (0xDA3E260E) or
//   "play_fighter_entrance_blue" (0x6891CBA5): a music switch container on
//   that state group (297 states, the licensed soundtrack). So the game already
//   picks music per fighter; it is just limited to the disc's tracks.
//
// With the option on and a track mapped for the fighter, we set the state to
// "none" (no music node: the container plays nothing, which the game already
// does for many states) right before the play event, post the event as usual
// so the walkout's timing and callbacks are untouched, and stream the user's
// file on the host (music_player.h). The track fades out to end 34 s after
// the walkout starts, like the game's own song (kWalkoutMusicEnd; toml
// walkout_end overrides). As fallbacks it stops when Wwise reports the end
// of that playing ID to the game's event callback (sub_827D6740), or at the
// tale-of-the-tape / ring intro / round start events, and pauses with
// the game's "pause_all" / "resume_all" events. Fighters without a mapping keep the
// vanilla track.

#pragma once

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

#include <toml++/toml.hpp>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "music_player.h"

REXCVAR_DEFINE_BOOL(ufc3_fighter_music, false, "ufc3",
                    "Play your own walkout music per fighter (music/fighter_music.toml)");
REXCVAR_DEFINE_STRING(ufc3_fighter_music_dir, "", "ufc3",
                      "Folder with fighter_music.toml and the tracks (default: <mods_root>/music, "
                      "or music next to the exe)");
REXCVAR_DEFINE_BOOL(ufc3_trace_sound, false, "ufc3",
                    "Log every Wwise PostEvent (event id, game object, caller chain)");

REX_EXTERN(__imp__sub_82F19390);  // AK::SoundEngine::PostEvent(id, obj, flags, cb, cookie, ...)
REX_EXTERN(__imp__sub_827D6740);  // game's Wwise event callback(type, info)
REX_EXTERN(__imp__sub_82F16520);  // AK::SoundEngine::SetState(group, state)

namespace ufc3_fighter_music {

constexpr uint32_t kEntranceRed = 0xDA3E260E;     // play_fighter_entrance_red
constexpr uint32_t kEntranceBlue = 0x6891CBA5;    // play_fighter_entrance_blue
// Two more events play the red / blue entrance containers (from the heckle
// banks); treat them the same way.
constexpr uint32_t kEntranceRedAlt = 0x27F49BFD;
constexpr uint32_t kEntranceBlueAlt = 0x7A34B1DE;
constexpr uint32_t kPauseAll = 0xE6517101;        // pause_all
constexpr uint32_t kResumeAll = 0xDB54B788;       // resume_all
constexpr uint32_t kEntranceGroup = 0x2C5E9999;   // state group fighter_entrance_music
constexpr uint32_t kStateNone = 0;                // SetState maps "none" (0x2CA33BDB) to 0
constexpr uint32_t kCornerBase = 0x83541FE0;      // fight setup, one record per corner
constexpr uint32_t kCornerStride = 20712;
constexpr uint32_t kAkEndOfEvent = 1;
// PRIDE walkouts post the Alt events, and with the state at "none" their
// container keeps running (duration callbacks every few seconds through the
// whole fight), so end-of-event never comes. Two events end the walkout in
// every mode instead (ufc3_trace_sound runs, FINDINGS-pride-walkout-stop.md):
constexpr uint32_t kRingIntro = 0x9DE3B203;  // announcer opens the ring intro after the walkouts
                                             // (PRIDE: 35 s into the 2nd walkout; UFC: 8 s after
                                             // end-of-event)
constexpr uint32_t kRoundStart = 0xF73D6511;  // round start (with B2459618 / BF56DC37 on the corners)
// UFC: the tale-of-the-tape screen opens with 19152BAD (+ 9F300389, which
// starts the tape music, and 0DC95C19), 36.8 s into the red walkout.
constexpr uint32_t kTaleOfTape = 0x19152BAD;
// The game's own walkout music ends on a timer, not on any of the events
// above: every walkout event (red / blue, UFC and PRIDE Alt) holds a Stop
// action on its music switch container (038A7797 red, 3AE62EBC blue) with a
// 32 s delay and a 2 s fade, so the stock song is silent 34 s after the
// walkout starts, before the PRIDE ring intro (35.3 s) and the UFC
// tale-of-the-tape screen (36.8 s). Our track ends at the same moment.
constexpr float kWalkoutMusicEnd = 35.0f;  // user 2026-11-10: one second past the stock 34 s, still before PRIDE announcer / UFC tale of the tape

using ufc3_music::MusicPlayer;

inline uint32_t Load32(uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return _byteswap_ulong(v);
}

struct Config {
  std::filesystem::path dir;
  std::filesystem::path file;
  std::filesystem::file_time_type mtime{};
  bool loaded = false;
  float volume = 1.0f;
  float fade_out = 1.0f;
  float walkout_end = kWalkoutMusicEnd;  // 0 = no scheduled end (event stops only)
  bool loop = true;
  std::unordered_map<uint32_t, std::string> tracks;  // fighter id -> file
  std::string any;                                   // "*": every unmapped fighter
};

inline std::filesystem::path MusicDir() {
  std::string dir = REXCVAR_GET(ufc3_fighter_music_dir);
  if (!dir.empty()) return rex::to_path(dir);
  std::string mods = rex::cvar::GetFlagByName("mods_root");
  if (!mods.empty()) return rex::to_path(mods) / "music";
  return rex::filesystem::GetExecutableFolder() / "music";
}

// (Re)reads fighter_music.toml when it changed, so edits apply on the next
// walkout without restarting.
inline void Refresh(Config& cfg) {
  cfg.dir = MusicDir();
  cfg.file = cfg.dir / "fighter_music.toml";
  std::error_code ec;
  auto mtime = std::filesystem::last_write_time(cfg.file, ec);
  if (ec) {
    if (cfg.loaded || cfg.tracks.size()) {
      REXLOG_WARN("[fighter_music] {} not found", cfg.file.string());
    }
    cfg.loaded = false;
    cfg.tracks.clear();
    cfg.any.clear();
    return;
  }
  if (cfg.loaded && mtime == cfg.mtime) return;
  cfg.loaded = true;
  cfg.mtime = mtime;
  cfg.tracks.clear();
  cfg.any.clear();
  toml::table tbl;
#if TOML_EXCEPTIONS
  try {
    tbl = toml::parse_file(cfg.file.u8string());
  } catch (const toml::parse_error& e) {
    REXLOG_WARN("[fighter_music] {}: {}", cfg.file.string(), e.description());
    return;
  }
#else
  auto result = toml::parse_file(cfg.file.u8string());
  if (!result) {
    REXLOG_WARN("[fighter_music] {}: {}", cfg.file.string(), result.error().description());
    return;
  }
  tbl = std::move(result).table();
#endif
  cfg.volume = static_cast<float>(tbl["volume"].value_or(1.0));
  cfg.volume = std::clamp(cfg.volume, 0.0f, 4.0f);
  cfg.fade_out = std::clamp(static_cast<float>(tbl["fade_out"].value_or(1.0)), 0.0f, 10.0f);
  cfg.loop = tbl["loop"].value_or(true);
  cfg.walkout_end = std::clamp(
      static_cast<float>(tbl["walkout_end"].value_or(static_cast<double>(kWalkoutMusicEnd))), 0.0f,
      600.0f);
  if (auto* fighters = tbl["fighters"].as_table()) {
    for (auto&& [key, val] : *fighters) {
      auto file = val.value<std::string>();
      if (!file) continue;
      std::string k(key.str());
      if (k == "*") {
        cfg.any = *file;
        continue;
      }
      char* end = nullptr;
      unsigned long id = std::strtoul(k.c_str(), &end, 10);
      if (end == k.c_str() || *end) {
        REXLOG_WARN("[fighter_music] ignoring key \"{}\" (use the fighter id from the log)", k);
        continue;
      }
      cfg.tracks[static_cast<uint32_t>(id)] = *file;
    }
  }
  // [[track]] file = "x.mp3", fighters = [22, 309, 1005]: one file for every
  // version of a fighter (PRIDE, alternate-mode ids).
  if (auto* list = tbl["track"].as_array()) {
    for (auto&& node : *list) {
      auto* t = node.as_table();
      if (!t) continue;
      auto file = (*t)["file"].value<std::string>();
      auto* ids = (*t)["fighters"].as_array();
      if (!file || !ids) {
        REXLOG_WARN("[fighter_music] [[track]] needs file = \"...\" and fighters = [ids]");
        continue;
      }
      for (auto&& id : *ids) {
        if (auto v = id.value<int64_t>(); v && *v >= 0) {
          cfg.tracks[static_cast<uint32_t>(*v)] = *file;
        }
      }
    }
  }
  REXLOG_INFO("[fighter_music] loaded {}: {} fighter(s){}, volume {}, loop {}, walkout end {} s",
              cfg.file.string(), cfg.tracks.size(), cfg.any.empty() ? "" : " + default",
              cfg.volume, cfg.loop, cfg.walkout_end);
}

struct State {
  std::mutex mutex;
  Config cfg;
  std::atomic<uint32_t> playing_id{0};  // Wwise playing id our track follows
  std::atomic<float> fade_out{1.0f};
};

inline State& Get() {
  static State state;
  return state;
}

// Picks the file for `fighter`, or nothing (vanilla music).
inline std::optional<std::filesystem::path> TrackFor(Config& cfg, uint32_t fighter) {
  auto it = cfg.tracks.find(fighter);
  const std::string& name = it != cfg.tracks.end() ? it->second : cfg.any;
  if (name.empty()) return std::nullopt;
  std::filesystem::path path = rex::to_path(name);
  if (path.is_relative()) path = cfg.dir / path;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) {
    REXLOG_WARN("[fighter_music] fighter {}: {} not found, using the game's track", fighter,
                path.string());
    return std::nullopt;
  }
  return path;
}

// A fighter in his second weight class walks out as an alternate record (1000-1023; 1100-1199 in the title
// mode), e.g. Wanderlei: UFC 20 / PRIDE 319, alts 1003 (UFC look, UFC LHW) and 1021 (PRIDE look, UFC MW / PRIDE
// WW). The launcher maps a song to the 20 or 319 slot only, so an unmapped alt borrows the song of the record
// whose model it wears: plpm +4 high half = model id = that record's own id on the disc (1021 -> 319, 1003 -> 20).
// Roster table as in venues.h BoutWeight: [[0x83576FC8]] = u32 count, records of 276 bytes from +16.
inline uint32_t SongKey(uint8_t* base, const Config& cfg, uint32_t fighter) {
  if (cfg.tracks.count(fighter) || fighter < 1000 || fighter >= 1200) return fighter;
  uint32_t obj = Load32(base, 0x83576FC8);
  uint32_t tbl = obj ? Load32(base, obj) : 0;
  if (!tbl) return fighter;
  uint32_t n = Load32(base, tbl);
  for (uint32_t i = 0; i < n && i < 4096; ++i) {
    uint32_t rec = tbl + 16 + i * 276;
    if ((Load32(base, rec) >> 16) != fighter) continue;
    uint32_t look = Load32(base, rec + 4) >> 16;
    return look && look != fighter && cfg.tracks.count(look) ? look : fighter;
  }
  return fighter;
}

inline void TraceEvent(PPCContext& ctx, uint8_t* base, uint32_t id, uint32_t obj, uint32_t flags,
                       uint32_t lr, uint32_t result) {
  // Saved LRs up the guest stack: each frame's back chain at [sp], the
  // caller's LR at [back chain - 8].
  uint32_t chain[4] = {};
  uint32_t sp = ctx.r1.u32;
  for (auto& c : chain) {
    uint32_t back = Load32(base, sp);
    if (back <= sp || back - sp > 0x100000) break;
    c = Load32(base, back - 8);
    sp = back;
  }
  REXLOG_INFO("[snd] PostEvent {:08X} obj={:X} flags={:X} -> {:X} lr={:08X} {:08X} {:08X} {:08X} {:08X}",
              id, obj, flags, result, lr, chain[0], chain[1], chain[2], chain[3]);
}

// Added PLPM keys without a playlist in all three disc entrance switches.
// Keep the original key for commentary, callouts and every other state group.
constexpr uint32_t DiscEntranceState(uint32_t group, uint32_t state) {
  if (group != kEntranceGroup) return state;
  switch (state) {
    case 0x0274303Au:  // 43
    case 0x047EEC4Eu:  // 58
    case 0x05573160u:  // 280, 281, 340, 341
    case 0x0604CADEu:  // 14
    case 0x0677953Eu:  // 344, 345
    case 0x0A7434ACu:  // 99
    case 0x0AD428D3u:  // 335, 339
    case 0x1123DF62u:  // 192
    case 0x126C3738u:  // 271, 272
    case 0x13D987E5u:  // 336
    case 0x17B0B05Au:  // 273, 286
    case 0x1BD5FB2Eu:  // 108
    case 0x1D01E37Bu:  // 37
    case 0x2370B39Bu:  // 175
    case 0x2A546967u:  // 343
    case 0x2F3F3A57u:  // 18
    case 0x320B29ABu:  // 86
    case 0x353E1F94u:  // 66
    case 0x411D5A59u:  // 114
    case 0x41E76D4Fu:  // 70
    case 0x434861CAu:  // 85
    case 0x438636F9u:  // 61
    case 0x464B4834u:  // 90
    case 0x50387F95u:  // 191
    case 0x55B52180u:  // 80
    case 0x570483FDu:  // 50
    case 0x59436451u:  // 94
    case 0x5A796B6Eu:  // 71
    case 0x5D556CDCu:  // 161
    case 0x5F513F9Fu:  // 30
    case 0x60E1C709u:  // 342
    case 0x6415A5ACu:  // 190
    case 0x645450F2u:  // 55
    case 0x6C459F79u:  // 275, 276
    case 0x72582088u:  // 283
    case 0x73FD6869u:  // 65
    case 0x8CCEB9F1u:  // 88
    case 0x8F8DB1B9u:  // 277, 278
    case 0x8FD2003Cu:  // 106
    case 0x9C123511u:  // 96
    case 0x9DCD371Du:  // 56
    case 0xA6516784u:  // 334
    case 0xA8E30FB6u:  // 91, 201
    case 0xB228C7F1u:  // 46
    case 0xB889F9C1u:  // 52
    case 0xBDC411D6u:  // 53
    case 0xC03751A9u:  // 49
    case 0xC1720E4Eu:  // 263
    case 0xCC69FFA1u:  // 174
    case 0xD311AB3Fu:  // 83
    case 0xD3E4BF6Du:  // 125
    case 0xD9183F2Du:  // 82
    case 0xDA7A8B66u:  // 93
    case 0xDAE57F9Du:  // 97
    case 0xDF67E532u:  // 76
    case 0xE94A059Cu:  // 41
    case 0xF4AA3FC3u:  // 75
    case 0xF83BFB9Eu:  // 59
    case 0xF95E0D92u:  // 107
    case 0xFA6246EAu:  // 143
    case 0xFBF5D8AAu:  // 142
    case 0xFC7EC3EAu:  // 78
      return 0xF1367885u;  // caf_random_music
    default: return state;
  }
}

}  // namespace ufc3_fighter_music

namespace ufc3_pride_crowd {  // pride_crowd.h (included after venues.h)
inline bool OnEvent(uint8_t* base, uint32_t id, uint32_t r24);
inline void OnState(uint32_t group, uint32_t state);
inline void TraceCommand(uint8_t* base, uint32_t id, uint32_t r24);
}  // namespace ufc3_pride_crowd

namespace ufc3_dc_crowd {  // dc_crowd.h
inline bool BrasilStart(uint8_t* base, uint32_t id);
inline void OnEvent(uint8_t* base, uint32_t id, uint32_t r24);
}  // namespace ufc3_dc_crowd

namespace ufc3_venues {  // venues.h
inline uint32_t VenueWwiseState(uint8_t* base, uint32_t group, uint32_t state);
}  // namespace ufc3_venues

namespace ufc3_jukebox {  // menu_jukebox.h
inline bool OnEvent(uint32_t id, uint32_t caller, const PPCContext& ctx, uint8_t* base);
}  // namespace ufc3_jukebox

extern "C" REX_FUNC(sub_82F19390) {
  namespace fm = ufc3_fighter_music;
  const uint32_t id = ctx.r3.u32, obj = ctx.r4.u32, flags = ctx.r5.u32;
  const uint32_t lr = static_cast<uint32_t>(ctx.lr);
  const uint32_t sp = ctx.r1.u32;
  // The crowd director's command (r24) when it is the poster: PostEvent wrapper 827D6920 called from 82BDF6D8
  // (pride_crowd.h). Other callers' r24 can be anything (an unmapped guest address crashed pvcr-56b).
  uint32_t r24 = 0, caller = 0;
  if (lr == 0x827D6920) {
    const uint32_t back = fm::Load32(base, sp);
    if (back > sp && back - sp <= 0x100000) caller = fm::Load32(base, back - 8);
    if (caller == 0x82BDF6D8) r24 = ctx.r24.u32;
  }

  // Menu playlist (menu_jukebox.h): plays the player's songs in place of the game's menu music.
  if (ufc3_jukebox::OnEvent(id, caller, ctx, base)) {
    ctx.r3.u64 = 0;
    if (REXCVAR_GET(ufc3_trace_sound)) {
      PPCContext t = ctx;
      fm::TraceEvent(t, base, id, obj, flags, lr, 0);
    }
    return;
  }

  ufc3_dc_crowd::OnEvent(base, id, r24);  // UFC arenas: Dreamcast crowd layer (never replaces the event)

  // PRIDE crowd layer: plays its own sound in place of this event (0 = AK_INVALID_PLAYING_ID, as for a missing event).
  if (ufc3_dc_crowd::BrasilStart(base, id) || ufc3_pride_crowd::OnEvent(base, id, r24)) {
    ctx.r3.u64 = 0;
    if (REXCVAR_GET(ufc3_trace_sound)) {
      PPCContext t = ctx;
      fm::TraceEvent(t, base, id, obj, flags, lr, 0);
    }
    return;
  }

  int corner = -1;
  if (REXCVAR_GET(ufc3_fighter_music)) {
    if (id == fm::kEntranceRed || id == fm::kEntranceRedAlt) corner = 0;
    if (id == fm::kEntranceBlue || id == fm::kEntranceBlueAlt) corner = 1;
    if (id == fm::kPauseAll) fm::MusicPlayer::Get().Pause(true);
    if (id == fm::kResumeAll) fm::MusicPlayer::Get().Pause(false);
    if (id == fm::kRingIntro || id == fm::kRoundStart || id == fm::kTaleOfTape) {
      fm::State& s = fm::Get();
      if (s.playing_id.exchange(0) && fm::MusicPlayer::Get().IsPlaying()) {
        REXLOG_INFO("[fighter_music] stopped at {} ({:08X})",
                    id == fm::kRingIntro    ? "ring intro"
                    : id == fm::kTaleOfTape ? "tale of the tape"
                                            : "round start",
                    id);
        fm::MusicPlayer::Get().Stop(s.fade_out.load());
      }
    }
  }

  std::optional<std::filesystem::path> track;
  fm::State& st = fm::Get();
  std::unique_lock lock(st.mutex, std::defer_lock);
  if (corner >= 0) {
    lock.lock();
    fm::Refresh(st.cfg);
    st.fade_out.store(st.cfg.fade_out);
    uint32_t raw = fm::Load32(base, fm::kCornerBase + corner * fm::kCornerStride);
    uint32_t fighter = raw / 100;
    uint32_t key = fm::SongKey(base, st.cfg, fighter);
    track = fm::TrackFor(st.cfg, key);
    REXLOG_INFO("[fighter_music] {} corner walkout: fighter {} (raw {}{}): {}",
                corner ? "blue" : "red", fighter, raw,
                key != fighter ? ", song of look " + std::to_string(key) : std::string(),
                track ? track->filename().string() : std::string("game track"));
    // A new walkout always ends the previous one's music.
    st.playing_id.store(0);
    fm::MusicPlayer::Get().Stop(st.cfg.fade_out);
    if (track) {
      // Mute the game's track: "none" has no music node in the container.
      PPCContext c = ctx;
      c.r1.u64 = (sp - 0x200) & ~0xFull;
      c.r3.u64 = fm::kEntranceGroup;
      c.r4.u64 = fm::kStateNone;
      __imp__sub_82F16520(c, base);
    }
    lock.unlock();
  }

  __imp__sub_82F19390(ctx, base);

  if (track) {
    st.playing_id.store(ctx.r3.u32);
    std::lock_guard relock(st.mutex);
    fm::MusicPlayer::Get().Play(*track, st.cfg.volume, st.cfg.loop, st.cfg.walkout_end,
                                st.cfg.fade_out);
  }
  if (REXCVAR_GET(ufc3_trace_sound)) {
    ufc3_pride_crowd::TraceCommand(base, id, r24);
    PPCContext t = ctx;
    t.r1.u64 = sp;
    fm::TraceEvent(t, base, id, obj, flags, lr, ctx.r3.u32);
  }
}

extern "C" REX_FUNC(sub_82F16520) {
  ctx.r4.u64 = ufc3_venues::VenueWwiseState(base, ctx.r3.u32, ctx.r4.u32);  // venue_ID_wwise.txt
  ctx.r4.u64 = ufc3_fighter_music::DiscEntranceState(ctx.r3.u32, ctx.r4.u32);
  ufc3_pride_crowd::OnState(ctx.r3.u32, ctx.r4.u32);
  if (REXCVAR_GET(ufc3_trace_sound)) {
    // Some groups are set every frame: log changes only.
    static std::mutex m;
    static std::unordered_map<uint32_t, uint32_t> last;
    std::lock_guard lock(m);
    auto [it, added] = last.try_emplace(ctx.r3.u32, ctx.r4.u32);
    if (added || it->second != ctx.r4.u32) {
      it->second = ctx.r4.u32;
      REXLOG_INFO("[snd] SetState {:08X} {:08X} lr={:08X}", ctx.r3.u32, ctx.r4.u32,
                  static_cast<uint32_t>(ctx.lr));
    }
  }
  __imp__sub_82F16520(ctx, base);
}

extern "C" REX_FUNC(sub_827D6740) {
  namespace fm = ufc3_fighter_music;
  if (REXCVAR_GET(ufc3_trace_sound) && ctx.r4.u32 && ctx.r3.u32 != 8) {  // 8 = duration, many
    REXLOG_INFO("[snd] callback type {} playing {:X} event {:08X}", ctx.r3.u32,
                fm::Load32(base, ctx.r4.u32 + 8), fm::Load32(base, ctx.r4.u32 + 12));
  }
  if (ctx.r3.u32 == fm::kAkEndOfEvent && ctx.r4.u32) {
    uint32_t playing = fm::Load32(base, ctx.r4.u32 + 8);
    uint32_t ours = fm::Get().playing_id.load();
    if (ours && playing == ours && fm::Get().playing_id.compare_exchange_strong(ours, 0) &&
        fm::MusicPlayer::Get().IsPlaying()) {
      REXLOG_INFO("[fighter_music] stopped at walkout end (game ended its walkout music)");
      fm::MusicPlayer::Get().Stop(fm::Get().fade_out.load());
    }
  }
  __imp__sub_827D6740(ctx, base);
}
