// ufc3 - menu jukebox (--ufc3_menu_jukebox, MENU-JUKEBOX-BUILD): the player's own menu playlist in place of the game's
// menu music.
//
// The launcher's Music tab (MENU PLAYLIST) writes <mods_root>/music/menu_playlist.toml:
//   use = true / shuffle = true / include_game = true / volume = 0.8
//   [[song]] file = "menu_game/ufc2009_125BFCBE.m4a" (relative to the music folder, or absolute), title, source,
//            game = true (one of the games' own songs, decoded locally by mods_src/menu_music/menu_jukebox_songs.py),
//            hidden = true (left out)
// The list order is the play order (shuffle off) and the "n of N" on the toast.
//
// Menu music is Wwise: the title screen posts 9B439284 (play_title_music), the main menu 600CC396 or 84CEEE2B (also on
// SELECT FIGHTER after a fight), the PRIDE menus E7357D8C. With the playlist on, those events are not posted (PostEvent returns
// 0 = AK_INVALID_PLAYING_ID, as the PRIDE crowd layer does) and the jukebox plays the list on its own MusicPlayer voice
// (music_player.h; OnEnded -> next song). It stops when the game cues other music: any event the game's music cue
// helper posts (caller 82B31E00, e.g. the attract video EB2F5A01, the results music 08DF567A) or a fight event (fight
// load 6891CBA5, walkout / ring intro / tale of the tape / round start); the next menu music event starts the next
// song. pause_all / resume_all hold it.
//
// Every menu music event also stops what was playing (its first action). A swallowed one cannot, so StopNative runs that
// part when our music takes over: the game's own menu song (the Vale Tudo theme without a playlist) and the arena noise
// left from a fight. The Vale Tudo theme plays on the same voice. On the way out without a playlist the game's menu music
// is cued again. The game's cue helper 82B31BE8 skips an event that is still playing (827D6650), so it cannot do it.
//
// Skip: pad Back + RB or F8 (game window in front). Each new song shows a 3 s NOW PLAYING toast (bottom right, ImGui,
// the career reveal's drawer and fonts). Playlist off, missing or empty = the game's own menu music, untouched.

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>
#include <toml++/toml.hpp>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>

#include "career_reveal.h"
#include "fighter_music.h"
#include "music_player.h"
#include "ufc3_paths.h"

REXCVAR_DEFINE_BOOL(ufc3_menu_jukebox, true, "ufc3",
                    "Menu playlist: play music/menu_playlist.toml (launcher Music tab) in the menus when it is on");
REXCVAR_DEFINE_STRING(ufc3_menu_jukebox_file, "", "ufc3",
                      "Menu playlist file (default: <music folder>/menu_playlist.toml)");

REX_EXTERN(__imp__sub_82F19390);  // AK::SoundEngine::PostEvent
REX_EXTERN(sub_827D68E0);         // the game's PostEvent wrapper (sound manager, event, game object)
namespace ufc3_vt { inline bool Preparing(); }
namespace ufc3_dc_crowd { inline void LeaveArena(); }
namespace ufc3_jukebox {

// Events -> playlists read from sound.pck (actions 0403 = play, 12-12):
constexpr uint32_t kTitleMusic = 0x9B439284;  // play_title_music (title playlist 082F6B94)
constexpr uint32_t kMenuMusic = 0x600CC396;   // main menu (playlist 1566234D)
// Also plays 1566234D, through the cue helper: by the title routine 8293C0AC once the main menu is up, and on
// SELECT FIGHTER after a fight (results screen -> select, jb-off3 trace 12-12).
constexpr uint32_t kMenuMusicAgain = 0x84CEEE2B;
constexpr uint32_t kPrideMenu = 0xE7357D8C;  // PRIDE menu playlist 03932E35: RULE_SELECT -> PRIDE (pvcr-56a trace)
// Only action: stop all but the UI sound bus and the results music, 1 s fade. The game posts it for "no music" (cue 0).
constexpr uint32_t kStopMusic = 0xEB2F5A01;
constexpr uint32_t kSoundPtr = 0x833DFA84;  // [this] + 72 = sound manager, as in 82B31BE8
constexpr uint32_t kMusicCue = 0x82B31E00;   // the game's music cue helper (caller of PostEvent wrapper 827D6920)
constexpr float kToastSeconds = 3.0f;

using ufc3_music::MusicPlayer;

struct Song {
  std::filesystem::path file;
  std::string title, source;
};

struct Config {
  std::filesystem::path file;
  std::filesystem::file_time_type mtime{};
  bool loaded = false;
  bool use = false, shuffle = true, include_game = true;
  float volume = 0.8f;
  std::vector<Song> songs;  // playable, in list order
};

struct Toast {
  std::string title, line;
  std::chrono::steady_clock::time_point start;
};

struct State {
  std::mutex mutex;
  Config cfg;
  std::atomic<bool> menus{false};      // the game wants menu music now (we swallowed its event)
  std::atomic<bool> want_next{false};  // start the next song (menu entered, skip, song ended)
  std::atomic<bool> skip{false};       // pad combo pressed (game thread)
  std::atomic<bool> ended{false};      // song ended (stream thread)
  std::atomic<bool> thread_up{false};
  std::atomic<bool> paused{false};  // pause_all (kept across song changes)
  // No song of this playlist version could be played: the game's own menu music until the file changes.
  std::optional<std::filesystem::file_time_type> gave_up;
  // This version of the Vale Tudo theme could not be played: the playlist or the game's music until the file changes.
  std::optional<std::filesystem::file_time_type> theme_failed;
  std::filesystem::file_time_type theme_mtime{};  // the theme version last started
  bool brazil = false;
  std::atomic<bool> recue{false};  // the theme is gone and nothing replaced it: cue the game's menu music (pad poll)
  bool matchup = false;  // released by arena exit or start of gameplay

  int current = -1;
  std::vector<int> bag;  // shuffle: indices still to play
  int fails = 0;         // songs in a row that ended at once (unreadable files)
  std::chrono::steady_clock::time_point song_start;
  Toast toast;
  bool toast_on = false;
  rex::ui::ImGuiDialog* dialog = nullptr;  // UI thread only
};

inline State& S() {
  static State* s = new State;  // never destroyed: the detached worker may still run at exit
  return *s;
}

inline MusicPlayer& Player() {
  static MusicPlayer* p = [] {
    auto* m = new MusicPlayer;  // its own voice; walkout music and career stingers keep theirs
    m->SetOnEnded([] { S().ended.store(true); });
    return m;
  }();
  return *p;
}

inline std::filesystem::path PlaylistFile() {
  std::string f = REXCVAR_GET(ufc3_menu_jukebox_file);
  if (!f.empty()) return rex::to_path(f);
  return ufc3_fighter_music::MusicDir() / "menu_playlist.toml";
}

// (Re)reads menu_playlist.toml when it changed (launcher edits apply at the next song). Caller holds S().mutex.
inline void Refresh(Config& cfg) {
  auto file = PlaylistFile();
  std::error_code ec;
  // The launcher catalog is for discovery. Only an explicit playlist replaces native music.
  if (cfg.file != file) { cfg = Config{file}; S().bag.clear(); }
  auto mtime = std::filesystem::last_write_time(cfg.file, ec);
  if (ec) {
    if (cfg.loaded) REXLOG_INFO("[jukebox] {} gone: the game's menu music", cfg.file.string());
    cfg = Config{cfg.file};
    return;
  }
  if (cfg.loaded && mtime == cfg.mtime) return;
  cfg = Config{cfg.file};
  cfg.loaded = true;
  cfg.mtime = mtime;
  S().bag.clear();
  toml::table tbl;
#if TOML_EXCEPTIONS
  try {
    tbl = toml::parse_file(cfg.file.u8string());
  } catch (const toml::parse_error& e) {
    REXLOG_WARN("[jukebox] {}: {}", cfg.file.string(), e.description());
    return;
  }
#else
  auto result = toml::parse_file(cfg.file.u8string());
  if (!result) {
    REXLOG_WARN("[jukebox] {}: {}", cfg.file.string(), result.error().description());
    return;
  }
  tbl = std::move(result).table();
#endif
  cfg.use = tbl["use"].value_or(false);
  cfg.shuffle = tbl["shuffle"].value_or(true);
  cfg.include_game = tbl["include_game"].value_or(true);
  cfg.volume = std::clamp(static_cast<float>(tbl["volume"].value_or(0.8)), 0.0f, 2.0f);
  const std::filesystem::path dir = cfg.file.parent_path();
  if (auto* list = tbl["song"].as_array()) {
    for (auto&& node : *list) {
      auto* t = node.as_table();
      if (!t) continue;
      auto file = (*t)["file"].value<std::string>();
      if (!file || (*t)["hidden"].value_or(false)) continue;
      if ((*t)["game"].value_or(false) && !cfg.include_game) continue;
      std::filesystem::path p = rex::to_path(*file);
      if (p.is_relative()) p = dir / p;
      if (!std::filesystem::is_regular_file(p, ec)) {
        REXLOG_WARN("[jukebox] {} not found, left out", p.string());
        continue;
      }
      Song s{p, (*t)["title"].value_or(std::string()), (*t)["source"].value_or(std::string())};
      if (s.title.empty()) s.title = p.stem().string();
      cfg.songs.push_back(std::move(s));
    }
  }
  REXLOG_INFO("[jukebox] loaded {}: use {}, shuffle {}, game songs {}, {} song(s), volume {}", cfg.file.string(),
              cfg.use, cfg.shuffle, cfg.include_game, cfg.songs.size(), cfg.volume);
}

// Only the opener is shared across launches. Hash the resolved playlist file ID, never
// the contents, row number or display title. No paths or names in the profile sidecar.
inline uint64_t MenuFileId(const Song& song) {
  uint64_t id = 14695981039346656037ULL;
  for (auto ch : song.file.lexically_normal().generic_u8string()) {
#ifdef _WIN32
    if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
#endif
    id = (id ^ static_cast<unsigned char>(ch)) * 1099511628211ULL;
  }
  return id;
}

inline std::optional<uint64_t> PreviousOpener(const std::filesystem::path& path) {
  std::ifstream in(path);
  uint64_t id;
  if (in >> id && (in >> std::ws).eof()) return id;
  return std::nullopt;
}

inline bool RememberOpener(const std::filesystem::path& path, uint64_t id) {
  auto tmp = path;
  tmp += "." + std::to_string(GetCurrentProcessId()) + ".tmp";
  std::ofstream out(tmp, std::ios::noreplace);
  if (!out) return false;
  out << id << '\n';
  out.close();
  std::error_code ec;
  if (out) {
    std::filesystem::rename(tmp, path, ec);
    if (!ec) return true;
  }
  std::filesystem::remove(tmp, ec);
  return false;
}

// Called under the jukebox lock for a nonempty, enabled playlist. Refresh clears
// the bag on edits, but current stays set through skips, menu re-entry and reloads.
inline int NextIndex(State& st) {
  const Config& c = st.cfg;
  const int n = static_cast<int>(c.songs.size());
  const bool opening = st.current < 0;
  std::filesystem::path history;
  if (opening) {
    auto root = ufc3_paths::UserDataRoot();
    if (!root.empty()) history = root / "menu_opener.v1";
  }
  int pick;
  if (c.shuffle && n > 1) {
    if (st.bag.empty()) {
      for (int i = 0; i < n; ++i) st.bag.push_back(i);
      static std::mt19937 rng(static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
      std::shuffle(st.bag.begin(), st.bag.end(), rng);
      if (opening && !history.empty()) {
        if (auto last = PreviousOpener(history)) {
          // Take the first different ID in draw order, leaving every row in the bag.
          auto other = std::find_if(st.bag.rbegin(), st.bag.rend(), [&](int i) {
            return MenuFileId(c.songs[i]) != *last;
          });
          if (other != st.bag.rend()) std::iter_swap(st.bag.rbegin(), other);
        }
      } else if (st.bag.back() == st.current) {
        std::swap(st.bag.front(), st.bag.back());  // no song twice in a row
      }
    }
    pick = st.bag.back();
    st.bag.pop_back();
  } else {
    pick = (st.current + 1) % n;
  }
  if (pick < 0 || pick >= n) pick = 0;
  st.current = pick;
  if (opening && (history.empty() || !RememberOpener(history, MenuFileId(c.songs[pick]))))
    REXLOG_WARN("[jukebox] opener history unavailable, next launch may repeat");
  return pick;
}

// ---- toast ------------------------------------------------------------------------------------------------------

class ToastDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit ToastDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}

 protected:
  void OnClose() override { S().dialog = nullptr; }

  void OnDraw(ImGuiIO& io) override {
    State& st = S();
    Toast t;
    {
      std::lock_guard lock(st.mutex);
      if (!st.toast_on) {
        Close();
        return;
      }
      t = st.toast;
    }
    const float age = std::chrono::duration<float>(std::chrono::steady_clock::now() - t.start).count();
    if (age >= kToastSeconds) {
      std::lock_guard lock(st.mutex);
      if (st.toast.start == t.start) st.toast_on = false;
      return;
    }
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (W < 16 || H < 16) return;
    const float a = std::min({1.0f, age / 0.25f, (kToastSeconds - age) / 0.6f});
    const float s = std::min(H / 1080.0f, W / 1600.0f) * 0.72f;
    ufc3_reveal::State& rv = ufc3_reveal::S();
    ImFont* head = rv.head ? rv.head : ImGui::GetFont();
    ImFont* text = rv.text ? rv.text : ImGui::GetFont();
    const float bw = 640 * s, bh = 150 * s;
    const float x0 = W - bw - 48 * s, y0 = H - bh - 56 * s + (1 - a) * 18 * s;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({W, H});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##menu_jukebox", nullptr, flags)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImU32 red = IM_COL32(226, 40, 40, int(255 * a));
      dl->AddRectFilled({x0, y0}, {x0 + bw, y0 + bh}, IM_COL32(6, 6, 8, int(235 * a)), 10 * s);
      dl->AddRect({x0, y0}, {x0 + bw, y0 + bh}, red, 10 * s, 0, 3 * s);
      const float tx = x0 + 30 * s, max_w = bw - 60 * s;
      dl->AddText(head, 30 * s, {tx, y0 + 16 * s}, red, "NOW PLAYING");
      // Title: shrink to fit the box.
      float size = 50 * s;
      float w = head->CalcTextSizeA(size, FLT_MAX, 0, t.title.c_str()).x;
      if (w > max_w && w > 0) size *= max_w / w;
      dl->AddText(head, size, {tx, y0 + 52 * s + (50 * s - size) * 0.5f}, IM_COL32(255, 255, 255, int(255 * a)),
                  t.title.c_str());
      dl->AddText(text, 23 * s, {tx, y0 + 110 * s}, IM_COL32(200, 200, 200, int(255 * a)), t.line.c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
  }
};

inline void ShowToast(const std::string& title, const std::string& line) {
  State& st = S();
  {
    std::lock_guard lock(st.mutex);
    if (!st.menus.load() || st.brazil) return;  // the theme can take over after PlayNext unlocks
    st.toast = Toast{title, line, std::chrono::steady_clock::now()};
    st.toast_on = true;
  }
  ufc3_reveal::State& rv = ufc3_reveal::S();
  if (!rv.post || !rv.drawer) return;
  rv.post([] {
    State& s = S();
    rex::ui::ImGuiDrawer* drawer = ufc3_reveal::S().drawer;
    if (!s.dialog && drawer) s.dialog = new ToastDialog(drawer);
  });
}

// ---- playing ----------------------------------------------------------------------------------------------------

inline bool Muted() { return rex::cvar::GetFlagByName("audio_mute") == "true"; }

// Worker thread: picks and starts the next song.
inline void PlayNext(const char* why, bool manual) {
  State& st = S();
  std::string title, line;
  {
    std::lock_guard lock(st.mutex);
    if (!st.menus.load()) return;  // the game cued other music meanwhile (OnEvent stops under the same lock)
    if (st.brazil) return;  // Dedicated loop owns the voice, including during skip and stale EOF.
    Refresh(st.cfg);
    const Config& c = st.cfg;
    const int n = static_cast<int>(c.songs.size());
    if (!c.use || n == 0) {
      REXLOG_INFO("[jukebox] playlist off or empty: nothing to play");
      st.menus.store(false);
      Player().Stop(1.0f);
      return;
    }
    const int previous=st.current;
    int pick=NextIndex(st);
    if (manual && n>1 && pick==previous) pick=NextIndex(st);
    st.song_start = std::chrono::steady_clock::now();
    const Song& s = c.songs[pick];
    REXLOG_INFO("[jukebox] track {} of {} ({}): {} [{}] {}", pick + 1, n, why, s.title, s.source,
                s.file.filename().string());
    // pause_all still on: the new song waits too, from its first sample.
    Player().Play(s.file, Muted() ? 0.0f : c.volume, false, 0.0f, 1.0f, st.paused.load());
    title = s.title;
    line = std::to_string(pick + 1) + " of " + std::to_string(n) + "    Next   Share + R1   /   Back + RB   /   F8";
  }
  ShowToast(title, line);
}

inline bool OwnWindowInFront() {
  HWND fg = GetForegroundWindow();
  DWORD pid = 0;
  if (fg) GetWindowThreadProcessId(fg, &pid);
  return pid == GetCurrentProcessId();
}

inline void LeaveBrazil();

inline void Worker() {
  State& st = S();
  bool f8_held = false;
  while (true) {
    Sleep(25);
    const bool f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0 && OwnWindowInFront();
    const bool f8_press = f8 && !f8_held;
    f8_held = f8;
    const bool pad = st.skip.exchange(false);
    if (!st.menus.load()) {
      st.ended.store(false);  // want_next is only set together with menus (and cleared by the stop under the lock)
      continue;
    }
    const char* why = nullptr;
    if (f8_press || pad) {
      why = f8_press ? "skip F8" : "skip Share+R1 / Back+RB";
      st.fails = 0;
      st.ended.store(false);  // the song the skip replaces
      st.want_next.store(false);
    } else if (st.ended.exchange(false)) {
      if (Player().IsPlaying()) continue;  // old EOF racing a replacement
      // A song that ends at once could not be read: after every song failed in a row, give up until the next menu event.
      const float played = std::chrono::duration<float>(std::chrono::steady_clock::now() - st.song_start).count();
      int n;
      bool theme;
      {
        std::lock_guard lock(st.mutex);
        if (!st.menus.load() || (st.brazil && Player().IsPlaying())) continue;
        theme = st.brazil;
        if (theme) st.theme_failed = st.theme_mtime;
        n = static_cast<int>(st.cfg.songs.size());
      }
      if (theme) {  // it loops, so an end means it could not be read
        REXLOG_WARN("[jukebox] Vale Tudo menu theme could not be played: other menu music until the file changes");
        LeaveBrazil();
        continue;
      }
      st.fails = played < 2.0f ? st.fails + 1 : 0;
      if (st.fails >= std::max(1, n)) {
        REXLOG_WARN("[jukebox] no song could be played: the game's own menu music until the playlist changes");
        std::lock_guard lock(st.mutex);
        st.fails = 0;
        if (st.brazil || !st.menus.load()) continue;
        st.gave_up = st.cfg.mtime;
        st.menus.store(false);
        continue;
      }
      why = "song ended";
    } else if (st.want_next.exchange(false)) {
      why = "menu music";
    }
    if (why) PlayNext(why, f8_press || pad);
  }
}

inline void EnsureThread() {
  if (!S().thread_up.exchange(true)) std::thread(Worker).detach();
}

// ---- hooks ------------------------------------------------------------------------------------------------------

// PostEvent hook (fighter_music.h), game thread, before the event is posted. `caller` = who called the PostEvent
// wrapper 827D6920 (0 for other paths). True = do not post it (we play the menu music).
inline void StopLocked(State& st) {
  st.want_next.store(false);
  st.skip.store(false);
  st.ended.store(false);
  st.toast_on = false;
  if (st.menus.exchange(false)) Player().Stop(st.brazil ? 0.0f : 0.08f);
  st.brazil = false;
}

inline void StopForMatchup() {
  auto& st = S();
  std::lock_guard lock(st.mutex);
  if (st.menus.load()) REXLOG_INFO("[jukebox] stopped at matchup");
  st.matchup = true;
  StopLocked(st);
}

// The stop half of a menu music event, without its song. 84CEEE2B stops all but the UI sounds (0.5 s fade), resets the
// buses and starts its song 0.6 s later. The music stop right behind it takes that song back. Never hold the lock here.
inline void StopNative(const PPCContext& parent, uint8_t* base) {
  for (uint32_t id : {kMenuMusicAgain, kStopMusic}) {
    PPCContext c = parent;
    c.r1.u64 = (parent.r1.u32 - 0x200) & ~0xFull;
    c.r3.u64 = id;
    c.r4.u64 = 3;  // the music game object
    c.r5.u64 = c.r6.u64 = c.r7.u64 = c.r8.u64 = c.r9.u64 = c.r10.u64 = 0;
    __imp__sub_82F19390(c, base);
  }
  REXLOG_INFO("[jukebox] the game's own sound stopped for our menu music");
}

// Starts or keeps the Vale Tudo theme. False = no usable file. Caller holds the lock and, when `stop` is set, calls
// StopNative after releasing it.
inline bool ThemeLocked(State& st, bool& stop) {
  // The pack is independent of the player's walkout and playlist folders.
  const auto mods = rex::cvar::GetFlagByName("mods_root");
  const auto root = mods.empty() ? rex::filesystem::GetExecutableFolder() / "mods" : rex::to_path(mods);
  const auto track = root / "DAT/sound/vale_tudo/pridegp_main.m4a";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(track, ec) || std::filesystem::file_size(track, ec) == 0 || ec) return false;
  if (st.brazil && Player().IsPlaying()) return true;
  // The worker may not have seen the failed start yet.
  if (st.brazil && st.ended.load()) st.theme_failed = st.theme_mtime;
  const auto mtime = std::filesystem::last_write_time(track, ec);
  if (st.theme_failed == mtime) return false;
  stop = !st.menus.load();  // else our own music is what plays now
  const bool paused = !stop && st.paused.load();
  StopLocked(st);
  st.brazil = true;
  st.theme_mtime = mtime;
  st.paused.store(paused);
  st.menus.store(true);
  Player().Play(track, Muted() ? 0.0f : 0.8f, true, 0.0f, 1.0f, paused);
  REXLOG_INFO("[jukebox] Vale Tudo menu theme");
  EnsureThread();  // sees a theme that cannot be played
  return true;
}

// Vale Tudo chosen (vale_tudo.h, pad poll). Normally the PRIDE menu event already started the theme. The game does not
// post it when the PRIDE song is still running (PRIDE, back, Vale Tudo).
inline void EnterBrazil(const PPCContext& ctx, uint8_t* base) {
  State& st = S();
  bool stop = false;
  {
    std::lock_guard lock(st.mutex);
    if (st.brazil || st.matchup) return;
    ThemeLocked(st, stop);
  }
  if (stop) StopNative(ctx, base);
}

inline bool OnEvent(uint32_t id, uint32_t caller, const PPCContext& ctx, uint8_t* base) {
  namespace fm = ufc3_fighter_music;
  State& st = S();
  const bool menu = id == kTitleMusic || id == kMenuMusic || id == kMenuMusicAgain || id == kPrideMenu;
  // Track transitions even when native Wwise owns the playlist.
  if (id == 0x0DC95C19) {
    StopForMatchup();
    return false;
  }
  if (id == 0x508A8443 || id == fm::kRoundStart) {
    std::lock_guard lock(st.mutex);
    st.matchup = false;
  }
  const bool enabled = REXCVAR_GET(ufc3_menu_jukebox);
  if (menu) {
    // A canceled matchup can post just the selector music. A stale latch
    // alone must never block it. Same match pointer as quick_fight.h.
    bool late;
    {
      std::lock_guard lock(st.mutex);
      late = st.matchup && (id == kMenuMusicAgain || id == kPrideMenu)
             && fm::Load32(base, 0x83574A08) != 0;
      if (!late) st.matchup = false;
    }
    if (!late) {
      ufc3_dc_crowd::LeaveArena();  // never hold the jukebox lock in the mixer
      if (fm::Get().playing_id.exchange(0)) fm::MusicPlayer::Get().Stop(0.08f);
    }
    std::unique_lock lock(st.mutex);
    st.recue.store(false);  // the game cues its own
    const bool target = ufc3_vt::Preparing() &&
        (id == kPrideMenu || (st.brazil && id == kMenuMusicAgain));
    bool stop = false;
    if (target && !late && !st.matchup && ThemeLocked(st, stop)) {
      lock.unlock();
      if (stop) StopNative(ctx, base);
      return true;
    }
    if (enabled) Refresh(st.cfg);
    if (st.gave_up && *st.gave_up != st.cfg.mtime) st.gave_up.reset();
    if (!enabled || !st.cfg.use || st.cfg.songs.empty() || st.gave_up) {
      StopLocked(st);
      return false;
    }
    if (late || st.matchup) {
      REXLOG_INFO("[jukebox] ignored late menu cue {:08X} at matchup", id);
      return true;
    }
    if (st.brazil) StopLocked(st);
    const bool was = st.menus.exchange(true);
    REXLOG_INFO("[jukebox] menu music event {:08X} swallowed ({})", id,
                was ? "playlist already playing" : "starting the playlist");
    if (!was) {
      st.paused.store(false);
      Player().Pause(false);
      st.want_next.store(true);
    }
    EnsureThread();
    lock.unlock();
    if (!was) StopNative(ctx, base);
    return true;
  }
  const bool fight = id == fm::kEntranceRed || id == fm::kEntranceBlue || id == fm::kEntranceRedAlt ||
                     id == fm::kEntranceBlueAlt || id == fm::kRingIntro || id == fm::kTaleOfTape ||
                     id == fm::kRoundStart;
  if (caller == kMusicCue || fight) st.recue.store(false);
  if (!st.menus.load()) return false;
  if (id == fm::kPauseAll || id == fm::kResumeAll) {
    std::lock_guard lock(st.mutex);
    st.paused.store(id == fm::kPauseAll);
    Player().Pause(id == fm::kPauseAll);
    REXLOG_INFO("[jukebox] {}", id == fm::kPauseAll ? "paused (pause_all)" : "resumed (resume_all)");
    return false;
  }
  if (caller == kMusicCue || fight) {
    std::lock_guard lock(st.mutex);
    StopLocked(st);
    REXLOG_INFO("[jukebox] stopped: the game cued {:08X} ({})", id, fight ? "fight event" : "other music");
  }
  return false;
}

inline void LeaveBrazil(){
  auto& st=S();
  std::lock_guard lock(st.mutex);
  if(!st.brazil)return;
  StopLocked(st);
  const bool enabled = REXCVAR_GET(ufc3_menu_jukebox);
  if (enabled) Refresh(st.cfg);
  if (enabled && st.cfg.use && !st.cfg.songs.empty() && !st.gave_up) {
    st.menus.store(true);
    st.want_next.store(true);
    EnsureThread();
  } else {
    st.recue.store(true);  // the game's song was stopped for the theme
  }
}

// Pad poll (vale_tudo.h): the game's menu music again after the theme, unless the game cued some itself.
inline void Recue(const PPCContext& parent, uint8_t* base) {
  namespace fm = ufc3_fighter_music;
  if (!S().recue.exchange(false)) return;
  const uint32_t sound = fm::Load32(base, kSoundPtr), manager = sound ? fm::Load32(base, sound + 72) : 0;
  if (!manager) return;
  PPCContext c = parent;
  c.r1.u64 = (parent.r1.u32 - 0x200) & ~0xFull;
  c.lr = 0;
  c.r3.u64 = manager;
  c.r4.u64 = ufc3_vt::Preparing() ? kPrideMenu : kMenuMusicAgain;
  c.r5.u64 = 3;
  REXLOG_INFO("[jukebox] the game's own menu music again ({:08X})", c.r4.u32);
  sub_827D68E0(c, base);
}
// Pad hook (bare_knuckle.h XamInputGetState): Back + RB pressed together = next song.
inline uint16_t FilterPad(uint32_t user, uint16_t buttons) {
  // SDL Share / R1 and XInput Back / RB are the same guest bits.
  // Keep the surviving half masked on release so RB cannot flip a class.
  constexpr uint16_t chord = 0x0220;
  static std::atomic<uint16_t> held[4]{};
  static std::atomic<bool> down[4]{};
  auto& latch = held[user & 3];
  const auto bits = uint16_t(buttons & chord);
  const bool press = !down[user & 3].exchange(bits == chord) && bits == chord;
  const auto previous = latch.load();
  auto mask = uint16_t(previous & bits);
  if (bits == chord && S().menus.load()) {
    mask = chord;
    if (press) S().skip.store(true);
  }
  latch.store(mask);
  return uint16_t(buttons & ~mask);
}

}  // namespace ufc3_jukebox
