Ultimate Dream Battle
=====================

A native Windows PC port of a 2012 Xbox 360 MMA game, made by static
recompilation. It runs the original game's code natively. It is not an emulator.

NOTE: ufc3.exe is the game's own code translated to native code (that is how a
recompilation works), not an emulator and not new code written from scratch.

THIS DOWNLOAD CONTAINS NO GAME FILES. You need your own copy of the game (USA
Xbox 360 disc, title ID 5451087D) as a disc image (.iso). Nothing is included from the game.

INSTALL
1. Unzip anywhere, for example C:\Games\UDB\        (not Program Files).
2. Run "UFC3 Launcher.exe".
3. Setup tab: choose your game .iso.   The launcher extracts the game files
   into the assets\ folder next to it (about 6.5 GB, takes a few minutes).
4. Optional: Mod Pack tab > install "Ultimate Dream Battle" (a separate
   download). It adds 58 fighters (the ones cut from the game plus "second
   version" legends), extra attires, a red and white ring venue, and it unlocks
   Blood and Guts, bare knuckle and the attire picker. Without it the game
   plays like the original.
5. Pick your settings and press Play. The first Play builds the native
   renderer's shader cache from your game files (only once).

FOLDERS (all next to ufc3.exe)
  assets\    the extracted game files (made by Setup)
  mods\      replacement files, laid over the game without changing it
  userdata\  your saves, created on first run
  ufc3.toml  settings (F4 in game edits these)

GRAPHICS
  Render scale (launcher Settings tab): 1x = 720p, 2x = 1440p, 3x = 4K, 4x = 5K+. It is how sharp
  the picture is drawn, and how hard your GPU works.
  Window / output size is separate: the game window, or your screen in borderless fullscreen (F11).
  The picture is scaled to fit it, so a higher render scale on a smaller screen still looks sharper.
  The game draws with its own Direct3D 12 renderer (a graphics card with Direct3D 12 feature level
  12_0 or newer). If it can't start, the launcher says what failed and what to do (rebuild the shader
  cache, update the graphics driver, report it).
  Upscaling: Bilinear by default. AMD FSR 1 is optional: it sharpens a picture smaller
  than the window (for example 1x on a 1080p or bigger screen); a picture as big as the window is
  not changed.

WHAT'S NEW IN 1.3.1 (fix)
  - Fix: roster careers can now be saved with the imported fighters past the end of a weight class list ("Roster Career data may be corrupted").

WHAT'S NEW IN 1.3.0 (Ultimate Dream Battle update; needs the new mod pack for the legends and arenas)
  - LEGENDARY ENCOUNTERS: pick a legend from a board and fight him in his own era's arena with his era's rules. Mike Tyson (1988 and 2003) is on the board.
  - Tournament RULES row (standard or vale tudo), plus ARENA and REFEREE rows. Open weight works in every weight class.
  - PlayStation button icons when a PlayStation pad is connected at start. Photo Mode LIVE camera (Settings tab).
  - Launcher FIGHTERS tab: edit ratings and swap a fighter's CPU fighting style. Career length 48 / 96 / 144 / 192 fights (Settings tab).
  - Career Mode: DLC fighters work, real imported fighters replace generated filler fighters. Title Mode: fight 2 no longer hangs.
  - New fighters and looks, fixes for custom round length, long-session memory growth, crowd roar and menus. See the release notes.
  - Known: a few menu pictures are still Xbox style with PlayStation icons on; Photo Mode camera can pass through fighters.

WHAT'S NEW IN 1.2.2 (alpha fixes)
  - OPEN WEIGHT tournaments (hand-picked fighters): re-opening a filled slot to change a fighter from another
    weight class no longer locks UP / DOWN / A.
  - OPEN WEIGHT tournaments: later picks no longer open on the wrong weight class list (it could freeze the game
    with a blank fighter and a garbled name, mostly in bigger brackets).
  - MATCH OPTIONS: the weight class bars stay in step past OPEN WEIGHT (no more several yellow bars), and
    OPEN WEIGHT now has its own bar.

WHAT'S NEW IN 1.2.1 (alpha fixes)
  - Ring-mode crowd sounds no longer crackle (fixed in the mod pack: get the updated pack).
  - Leaving the VALE TUDO rules preset puts the gloves back on (R3 still switches gloves / bare).
  - LEGEND FIGHTS menu is locked for now while its flow is redone; legend encounters still happen in career.

WHAT'S NEW IN 1.2.0 (Ultimate Dream Battle, alpha)
  - The Ultimate Dream Battle release: see the release notes for the full list of fighters, arenas, rules and fixes.

WHAT'S NEW IN 1.1.10
  - Fix: careers could fail to load ("Career data loading failed") after a career save in 1.1.9 when using the
    mod pack. The crash-safe saves from 1.1.9 stay on.

WHAT'S NEW IN 1.1.9
  - Fix: saves are crash-safe. If the game closes, crashes or the PC loses power while it is saving, your last good
    save (careers and created fighters included) is put back on the next start instead of the "game data appears to
    be damaged" message. Closing the window during a save now waits for the save to finish.
  - Fix: a crash at the tale of the tape after skipping walkout parts with A.
  - Fix: changing a setting with F4 in game could make the game ignore all your settings on the next start
    (fullscreen, render scale, walkout music back to defaults). The settings file is now repaired automatically.
  - Title Defense and the Ultimate career difficulty can be picked from the start. Your save is not changed.
  - New launcher option, Settings > Unlocks: "Max stats for created fighters" (Create-A-Fighter stats cost no
    points, each stat still stops at its weight-class limit; not in career mode). Off by default.

WHAT'S NEW IN 1.1.8
  - Fix: the launcher's Music tab now lists DLC fighters (Alistair Overeem, Nick Diaz, Chan Sung Jung and the other
    downloadable fighters you installed), so you can give them a walkout song too. Launcher-only fix: the game itself
    is unchanged from 1.1.7.

WHAT'S NEW IN 1.1.7
  - New Music tab in the launcher: pick any fighter (both promotion versions, mod-pack fighters included), choose your
    own song (mp3, m4a, flac, wav, wma), drag the 35 s box to the part you want and hear it right away. Save cuts that
    part for the walkout; your own file is never changed.
  - Your walkout song now fades out at about 35 s, like the game's own walkout music, so it no longer runs into the
    announcer or the tale of the tape.
  - Fix: custom walkout music kept playing through ring-mode fights. It now stops when the ring intro starts.
  - Fix: on SELECT FIGHTER, flicking through created fighters and back could leave the next fighter's 3D model
    frozen for a few seconds. A created fighter's preview now loads once the cursor rests on it.

WHAT'S NEW IN 1.1.6
  - Fix: Steam Deck / Linux (Proton): picking the disc image said there was not enough free space even with plenty
    free. The launcher now checks the space of the folder the game goes into. The game itself is unchanged from 1.1.4.

WHAT'S NEW IN 1.1.5
  - New launcher look: dark black and red theme with a sidebar, new banner, dark dialogs. Every button and
    setting works as before. The game itself is unchanged from 1.1.4.

WHAT'S NEW IN 1.1.4
  - Fix: with the mod pack, the game crashed on SELECT FIGHTER (Lightweight) when hovering Roger Huerta (GitHub #5).
    Fighters ported from the 2009 game with a separate foot mesh now get it drawn with the right skin shader; Huerta keeps
    his knuckle blood. If you set ufc3_knuckle_zone = "off" as a workaround, you can remove that line.

WHAT'S NEW IN 1.1.3
  - Fix: menus drawn as plain white boxes on some PCs (seen on Windows setups whose Direct3D 12 can't create
    texture sizes that aren't a multiple of 4). Those menu textures are now converted on load, so menus look normal.

WHAT'S NEW IN 1.1.2
  - Fix: with the mod pack, L3 on SELECT FIGHTER now cycles attires out of the box (the attire
    picker setting was off by default, so it only worked if you turned it on yourself).

WHAT'S NEW IN 1.1.1
  - Fix: updating from 1.0.7 with the launcher's update button now gets the native renderer's
    pipeline seed (it is built into ufc3.exe), so there are no extra first-use stutters.

WHAT'S NEW IN 1.1.0
  - Native renderer, on by default: the game draws through its own Direct3D 12 renderer instead of
    the emulated GPU path. Optional FSR 1 upscaling, and a pipeline seed for fewer first-use stutters.
  - Blood and Guts (with the mod pack): heavy blood in bare-knuckle fights, about 1.5x the original
    with gloves, cuts, bloody knuckles, blood on the mat.
  - Attire picker (with the mod pack): press L3 on SELECT FIGHTER to cycle more than two attires.
    Old-game looks for disc fighters and recolours for added fighters.
  - New "second version" fighters (mod pack): Classic Tito Ortiz, Classic Chuck Liddell, Prime Matt
    Hughes, Prime Forrest Griffin, Prime Rampage Jackson, early-career Mark Coleman, Rookie Jon Jones.
  - New ring venue (mod pack): a red and white ring. The venue screen shows its own name, logo
    and picture, and the ring venue list scrolls.

FIRST IN 1.0.8 (supporter early access; needs the mod pack from 1.1.0 on)
  - Bare-knuckle fights: on SELECT FIGHTER, click the right stick (R3) to switch both fighters
    between gloves and bare fists. The fight is played the way you leave it. Works in both
    rule sets. Click R3 again to put the gloves back.
  - Heavy blood in bare knuckle: many cuts, blood that builds over the fight and runs down the
    chest, blood on your knuckles. Gloved fights stay close to the original. Set the amounts in
    the launcher: Settings, Gameplay.
  - Replays show the blood, not just the cuts.
  - Career mode: opponents' shorts logos and tattoos are sharp at higher render scales.

WHAT'S NEW IN 1.0.7
  - Added fighters are their real size in the cage (Tim Sylvia towers over Cain, Shaq is huge),
    and the tale of the tape shows their own height, age, weight, reach and flag.
  - 2009-game fighters' skin tone fixed (no more orange), no holes at the shirt armpits, gloves fixed.
  - Ring arena: added fighters no longer look washed out under the lights.
  - Steady skin lighting (on by default, launcher Settings): no dark tan look when a clinch or
    takedown starts. Untick it for the original game's look.
  - Goldberg can call added fighters by name during their walkouts (Jardine, Arlovski, Sylvia...).
  - Fixed a crash at startup when the game folder has non-English letters in its name.

KNOWN ISSUES
  - Select-screen pictures of fighters from the 2009/2010 games are framed closer than the rest.
  - The created-fighter card portrait is a little low-res.
  - 8 added fighters skip the hometown line in their intro.
  - Goldberg names only one fighter in the walkouts, and not every fight.
  - Created-fighter portraits saved by older versions stay garbled; make the portrait again.
  - Bloom off in Settings currently has no visible effect.

CONTROLS
An Xbox controller is recommended. F4 in game: quick settings and Quit.
With the mod pack installed, on SELECT FIGHTER: right stick click (R3) = gloves or bare fists,
left stick click (L3) = next attire.

LICENCE
  GNU GPL v3.0 (LICENSE.txt). Parts come from other projects under their own licences (the native
  renderer from the SmackDown vs. Raw 2010 recomp by nefariousjosiah, re:Blue, plume,
  XenosRecomp, the ReXGlue SDK and its libraries): see CREDITS.md.

NO WARRANTY. Not affiliated with or endorsed by the game's publisher, its developer or any sports league.
All trademarks belong to their owners.
