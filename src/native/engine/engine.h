// SvR 2008 stand-in for re:Blue's engine/engine.h.
//
// re:Blue's renderer reads a few Blue Dragon engine values (movie playback, sparse frames, the FPS
// limit setting). SvR's equivalents are wired here as they're found; until then these keep the
// renderer's default behaviour.

#pragma once

#include <rex/cvar.h>

REXCVAR_DECLARE(int32_t, ufc3_fps_limit);
REXCVAR_DECLARE(double, ufc3_high_fps_hz);

namespace bd::engine {

// Blue Dragon skips presenting some frames while its frame interpolation runs; SvR presents every
// frame the game swaps.
inline bool SparseFrame() { return false; }

// Sofdec movie playback (Blue Dragon letterboxes and unlocks FPS during movies). SvR plays Bink
// movies; detection can be added when the renderer needs it.
struct SofdecPlayer {
  static bool Playing() { return false; }
};

struct Settings {
  static Settings& Get() {
    static Settings settings;
    return settings;
  }
  // SvR's game logic runs at the 60 fps mode src/fps_hooks.cpp keeps it in, and its own vblank
  // pacing no longer gates presents (the null GPU skips swaps), so presents are capped at 60.
  // NR-F1: ufc3_fps_limit (default 60). In the high-fps mode (ufc3_high_fps_hz > 60) the guest
  // vblank alone paces: two pacers out of phase held the laptop fight at 112.6 fps, the vblank
  // alone at 119.8 with the game step exact (runs ufc-fps-pace-a/b).
  int FPSLimit() const {
    return REXCVAR_GET(ufc3_high_fps_hz) > 60.0 ? 0 : REXCVAR_GET(ufc3_fps_limit);
  }
};

}  // namespace bd::engine
