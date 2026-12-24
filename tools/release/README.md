# Ultimate Dream Battle

<a href="https://recomplauncher.com/game/ufc3rex"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

**RecompLauncher on Windows** - Choose your USA Xbox 360 disc image (.iso) in Easy Setup. The first run copies the game files and builds the shader cache. Keep the copy under RecompLauncher for updates. Use Open Game Folder to run UFC3 Launcher.exe for optional DLC and mod packs.

A native Windows PC port of a **2012 Xbox 360 MMA game**, made by static recompilation with the
[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk). It runs the original game code natively. It is not an emulator.

**This download contains no game files.** You need your own legally obtained copy of the game
(USA Xbox 360 disc, title ID 5451087D) as a disc image (`.iso`). DLC is optional and also comes from your own copy.

`ufc3.exe` is the game's own code translated to native PC code, which is how a recompilation works.

> **v1.4.1 - Ultimate Dream Battle**
> If you have v1.3.1 or v1.4.0, use its updater or download the [Windows release](https://github.com/360recomper/UFC3ReX/releases/latest).
> The optional mod pack is distributed separately.
> When reporting an issue, include the game version, mode, fighters, venue and steps to reproduce it.
> Remove personal paths from logs before sharing them.

## Features

- Runs natively at any resolution (render scale up to 4K-class and beyond)
- Native Direct3D 12 renderer: the game draws directly through Direct3D 12 instead of an emulated GPU
  (needs a Direct3D 12 feature level 12_0 graphics card). Optional AMD FSR 1 upscaling.
- **F4 in game:** quick settings and Quit
- Bloom off and depth-of-field blur off (optional)
- 60 fps cutscenes, walkouts and replays (optional)
- First-run prompts are saved properly (no repeat grappling/tutorial questions)
- Working DLC from your own packages
- **Mods folder:** files laid over the game without touching your game files
- Roster beyond the game's 600-fighter table (up to 1024), for roster mods
- Optional cheats: unlock everything, free unlock points (off by default)
- Optional per-fighter walkout music from your own audio files
- Alt-tab and focus switches are instant (no black screen from exclusive fullscreen)
- Blood stays where it lands on the mat at higher render scales
- Career mode opponents and referees render properly (no black or invisible fighters)
- Career mode playable start to finish: no crash at the end of the first fight or at the first main-card fight
- Created fighters: correct skin, portraits, magazine covers and walkout shirts, at any render scale
- Career mode: opponents' shorts logos and tattoos stay sharp at higher render scales

With the mod pack installed (separate download, see below), the same exe also turns on:

- **Event Mode** lets you select the presentation, venue and rules for a custom card.
- **Championships** carry over between Exhibition and Event Mode when title saving is enabled.
- **Tournaments** let you take control of later matchups even after an earlier loss.
- **Fighters and arenas:** new skin and venue lighting, detailed hair and skin for supported fighters.
- **Ring shows:** entrances with random lights, flames, sparks, fog and side screens, plus an opening ceremony in Grand Prix and Event Mode.
- **Blood and Guts:** bare-knuckle fights (right stick click, R3, on SELECT FIGHTER switches gloves and bare fists,
  where supported) with heavy blood that builds over the fight; gloved fights stay close to the original
  (amounts in the launcher's Settings > Gameplay)
- **Attire picker:** left stick click (L3) on SELECT FIGHTER cycles through more than two attires per fighter

Without the mod pack the game plays like the original: no Blood and Guts, no bare knuckle, no attire picker.

The pack turns these on by itself. To switch one off, add its line to `ufc3.toml` next to `ufc3.exe`:

| Line | Turns off |
|---|---|
| `ufc3_skin_material = false` | the new fighter skin, with its venue and arena lighting |
| `ufc3_arena_lighting = false` | arena lighting and the ring entrance show |
| `ufc3_walkout_pyro = false` | flames and sparks in ring entrances |
| `ufc3_gp_opening = false` | the opening ceremony |

## Install

1. Download `UFC3-Recomp-<version>.zip` from [Releases](../../releases) and unzip anywhere, for example
   `C:\Games\UDB\` (not Program Files).
2. Run **UFC3 Launcher.exe**.
3. **Setup** tab: choose your game `.iso`. The launcher checks it and copies the game files into `assets\` (about 6.5 GB).
   Optionally point it at your DLC packages.
4. Pick your settings in the **Settings** tab, then press **Play**. The first Play builds the native renderer's
   shader cache from your own game files (only once).

Close the game and open **Home > Version and updates > Check for updates**.
Choose **Install update** to download and apply the latest stable program release, then reopen the launcher.
The launcher verifies the GitHub release digest and keeps a recovery copy. Your mod pack updates separately.
If you use RecompLauncher, manage updates there.

## Mod packs

Mod packs are zips with a `modpack.json` and a `mods\` folder. Install them from the launcher's **Mod Pack** tab;
uninstall removes exactly the files the pack added. Mod packs are separate downloads and are not part of this repository.

**Updating a mod pack:** the launcher doesn't download mod packs for you. When a new version comes out, download the new zip and
install it from the **Mod Pack** tab. The launcher removes the old version first, then installs the new one. Your saves and created
fighters are kept. Update the game (launcher) first if the pack's notes ask for a newer version.

## Controls

An Xbox controller is recommended. Press **F4** at any time for quick settings and Quit.
With the mod pack installed, on SELECT FIGHTER: click the right stick (**R3**) to switch between gloves and bare fists,
and the left stick (**L3**) for the next attire.

## Building from source

See [BUILDING.md](BUILDING.md).

## Credits and licences

This project is licensed under the GNU General Public License v3.0 ([LICENSE](LICENSE)). The native renderer comes
from the SmackDown vs. Raw 2010 recomp by nefariousjosiah (GPL-3.0), which builds on re:Blue's renderer core
(BSD 3-Clause), plume and XenosRecomp (MIT). These and the SDK's libraries keep their own licences: see
[CREDITS.md](CREDITS.md) and `licenses\`.

Not affiliated with or endorsed by the game's publisher, its developer or any sports league. All trademarks
belong to their owners. No game code, assets or DLC are distributed
in this repository. Please support official releases.
