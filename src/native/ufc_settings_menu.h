// ufc3 - the in-game settings menu for the native renderer (F4, or Back + Start on the pad).
//
// Replaces the SDK's F4 menu under native (owner 2026-11-12: "change it to only update the same
// settings as the launcher, or make a new one for our native version"). It shows only settings that
// work under native, the same ufc3.toml keys the launcher's Settings tab writes, each marked "now"
// (applied live) or "next start". Saving edits only the changed key's line in ufc3.toml (as the
// launcher's Toml.cs does) and never calls the SDK's cvar::SaveConfig, which rewrote the whole file
// with unescaped Windows paths (FINDINGS-settings-ignored.md). The emulated renderer keeps the SDK menu.
#pragma once

struct ImFont;
struct ImFontAtlas;
namespace rex::ui {
class Window;
}

namespace ufc3_settings_menu {

// Native only. Call from Ufc3App::OnPostSetup (after the SDK set its F4 bind and pad hook): takes
// over the F4 key, the Back + Start pad combo and the input gate while the menu is open.
void Install(rex::ui::Window* window);

// Bakes Segoe UI (regular + semibold, a ladder of sizes) into the ImGui atlas for the menu, which
// uses the launcher's look. Call from Ufc3App::OnConfigureFonts.
void ConfigureFonts(ImFontAtlas* atlas);

// The baked Segoe UI Semibold nearest to `px` (nullptr if the font was not found: keep the default).
// The photo-mode panels use it so they match the launcher.
ImFont* SemiboldFont(float px);

}  // namespace ufc3_settings_menu
