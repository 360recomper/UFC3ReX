// ufc3 - ReXGlue Recompiled Project

#include "generated/default/ufc3_init.h"

#include "ufc3_app.h"
#include "first_run_save.h"
#include "import_trace.h"
#include "save_guard.h"
#include "bare_knuckle.h"
#include "blood.h"
#include "cuts.h"
#include "perf_probe.h"
#include "cutscene_60.h"
#include "legacy_roster.h"
#include "heap_trace.h"
#include "physical_heap.h"
#include "tex_load_trace.h"
#include "fighter_music.h"
#include "unlock_all.h"
#include "caf_points.h"
#include "career_cheats.h"
#include "ultimate_unlock.h"
#include "pride_range.h"
#include "dialogue_trace.h"
#include "audio_capture.h"
#include "dlc_sound_banks.h"
#include "position_guard.h"
#include "acce_trace.h"
#include "flare_trace.h"
#include "skip_trace.h"
#include "steady_skin_light.h"
#include "venues.h"
#include "ref_path_trace.h"
#include "career_roster.h"
#include "career_slots.h"  // roster careers past a class list's 30th fighter: slot by fighter ID (SLOT30-EXTRA-SLOTS)
#include "career_dlc.h"
#include "career_hot_trace.h"
#include "quick_fight.h"
#include "gameplay_sliders.h"
#include "titles.h"
#include "test_pad.h"
#include "ai_sliders.h"
#include "rules.h"
#include "clock_hide.h"
#include "pride_matchup.h"  // PRIDE venues 56-58: PS2-style matchup lines over the match-up screen (QUEUE PV-MATCHUP-OVERLAY)
#include "pride_crowd.h"  // PRIDE arenas: PS2 crowd bed, start roar, 10-second clapper mixed into the game audio (QUEUE PV-CROWD-SOUND)
#include "stain_clear.h"  // mat blood cleared for every new fight (claude/venue-blood-clear)
#include "cut_look.h"  // cut stamps: trace, rematch clear (claude/blood-cuts-1114)
#include "shorts_blood.h"  // PROOF: blood on the shorts (ufc3_shorts_blood, off)
#include "titles_screen.h"  // Titles screen on the stock leaderboard LDB_BOARD (claude/titles-screen)
#include "yellow_card_telop.h"  // PRIDE yellow card telop over the stall break (PRIDE-YELLOW-CARD-STEP2; after pride_matchup.h + titles_screen.h: text helpers, names)
#include "belt_marks.h"  // select-screen champion marks for WEC / STRIKEFORCE and multi-belt holders (claude/wec-titles)
#include "venue_text.h"  // fighter card record label per venue (claude/venue-record-label; after titles_screen.h: chains its text override)
#include "game_menus.h"  // in-game Gameplay Sliders / rules / titles screens (claude/game-menus)
#include "legend_fights.h"  // LEGEND FIGHTS: career legend rows staged in exhibition (after game_menus.h: chains its hooks)
#include "tour_ow.h"  // open weight in Tournament Mode: TOURNAMENT OPTIONS' WEIGHT CLASS row (QUEUE TOU-OW-ROW)
#include "tour_arena.h"  // Tournament Mode: one arena + referee for the whole bracket (after tour_ow.h: chains its stage pick)
#include "ai_act_rules.h"  // per-fighter CPU strike choice (Player.Act rules from the legend pack file; off without it)
#include "move_trace.h"  // R1: move -> clip -> hit trace + per-fighter clip swap (ufc3_move_trace / ufc3_move_clip_swap, off)
#include "subwheel_trace.h"  // SUBWHEEL-BARS-EXE: callers of 2D quad draws (ufc3_subwheel_trace, off)

REX_DEFINE_APP(ufc3, Ufc3App::Create)
