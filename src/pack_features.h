// ufc3 - the mod pack's own features, switched on by the pack itself (v1.4.1).
//
// These settings default to off in the engine, so the program without the mod pack plays the stock game. v1.4.0 left them
// off with the pack installed too: neither the launcher nor the pack writes them to ufc3.toml. Now the game turns them
// on at boot when the pack is there (src/mod_pack.h) and is 1.4.0 or newer (kPackFile, a folder older packs lack).
//
// A value the player gave (ufc3.toml, environment or command line) always wins, "off" included. ufc3.toml is not
// written: remove the pack and the game is stock again.
//
// Only finished features belong here. Personal choices (unlocks, photo mode, depth of field, own music, resolution)
// stay with the launcher; test and trace settings stay off.

#pragma once

#include <filesystem>
#include <string>
#include <system_error>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>

#include "mod_pack.h"

namespace ufc3_pack {

inline constexpr const char* kPackFile = "DAT/hud/v80";  // Vale Tudo venues, new in the 1.4.0 pack

struct Feature {
  const char* name;
  const char* value;
};

inline constexpr Feature kFeatures[] = {
    // Fighters: skin, venue light, sidecar hair and skin, room for them, eyelids
    {"ufc3_skin_material", "true"},
    {"ufc3_fighter_lighting", "true"},
    {"ufc3_fighter_kits", "true"},
    {"ufc3_fighter_memory_mb", "128"},
    {"ufc3_lid_blend", "334"},
    {"ufc3_lid_blend_more", "336"},
    {"ufc3_lid_blend_file", "lidblend/334/lidkeys_334.txt,lidblend/336/ease.txt"},
    // Arenas
    {"ufc3_arena_lighting", "true"},
    {"ufc3_saitama_rig", "true"},
    {"ufc3_saitama_rope", "true"},
    {"ufc3_octagon_towers", "true"},
    {"ufc3_octagon_white_surface", "true"},
    {"ufc3_decision_spots", "true"},
    // PRIDE entrances: 3 = random by bout, 15 = beams, camera flashes, low fog and varied flames
    {"ufc3_walkout_lights", "3"},
    {"ufc3_walkout_stage_fx", "15"},
    {"ufc3_pride_wings", "true"},
    {"ufc3_pride_show", "true"},
    // Opening ceremony (Grand Prix and Event Mode)
    {"ufc3_gp_opening", "true"},
    {"ufc3_gp_directed", "true"},
    {"ufc3_gp_models", "true"},
    {"ufc3_gp_long", "true"},
    // Event Mode card options, added fighters in the UFC lists
    {"ufc3_event_options", "true"},
    {"ufc3_exhibition_unified_dlc", "true"},
};

// Once, at boot, after Latch() and before the guest or the renderer reads any of them.
inline void ApplyFeatures() {
  if (!Active()) return;
  std::error_code ec;
  if (!std::filesystem::exists(rex::to_path(rex::cvar::GetFlagByName("mods_root")) / kPackFile, ec)) {
    REXLOG_INFO("[pack] this mod pack is older than 1.4.0: its new features stay off until the pack is updated");
    return;
  }
  int on = 0;
  std::string kept;
  for (const Feature& f : kFeatures) {
    if (rex::cvar::GetFlagSource(f.name) != rex::cvar::Source::kDefault) {
      kept += std::string(kept.empty() ? "" : ", ") + f.name + "=" + rex::cvar::GetFlagByName(f.name);
    } else if (rex::cvar::SetFlagByName(f.name, f.value)) {
      ++on;
    } else {
      REXLOG_WARN("[pack] could not set {} = {}", f.name, f.value);
    }
  }
  REXLOG_INFO("[pack] {} pack features on; the player's own settings kept: {}", on, kept.empty() ? "none" : kept);
}

}  // namespace ufc3_pack
