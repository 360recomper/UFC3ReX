"""GAMEPLAY SETTINGS screen: data side (menu/Structure.mpc) and the C++ row table (src/game_menus_table.h).

  python -I tools/stt_tool.py build tools/menus/game_settings.py --out <mods>/DAT/menu/Structure.mpc
  python -I tools/menus/game_settings.py --header      # rewrite src/game_menus_table.h from TABS below

One table (TABS) drives both sides. The screen lives in the Options script OFFLINE_OPTION and looks like the stock
GAME OPTIONS page (layout OPT_playop: 8 rows of "label  < value >"):
- one container per tab, OPT_GS1.. (clones of OPT_GAME, 8 rows each), with its own label list and one value list
  per row ("25%" .. "400%", "OFF" / "ON", ...);
- OPT_GTAB, a clone of the stock tab bar OPT_TAB: LB / RB switch tabs (the stock tab-change instructions, pointed at
  our containers), A = StoreGameSettings() and back to the main menu, B = SetParam() (rows back to the saved values)
  and back, X = ResetGameSettings() (rows to stock, stays on the screen);
- OPT_TOP: a first enter instruction that jumps to label 150 when IsGameSettingsBoot() (the main menu's GAMEPLAY
  SETTINGS row opened the scene), and label 150 = open the OPT_playop window on tab 1;
- MAIN_MENU: row 8 of MAIN_TOP_LIST (the dead THQube entry) is relabelled GAMEPLAY SETTINGS and its accept event
  becomes ChangeScene_OPTION (the Options scene's flow node).
Code side: src/game_menus.h (row values <-> cvars, the save file, the main-menu route).

Instruction columns (48 bytes, FINDINGS-menus-ui.md): label, trigger, trigger arg, cond, cond arg, cond2 (100 =
script condition), cond2 arg, action, target, target2, ?, arg. Triggers: 7 animation end, 8 enter, 100 A, 101 B,
128 X, 120 / 123 LB / RB moved the tab. Actions: 0 play / 1 reverse an animation, 14 script call, 15 go to label,
21 / 22 activate / deactivate a container, 24 scene event, 37 make a container the tab bar.
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'tools'))

from stt_tool import CONT, INSN, ITEM, CELL, LIST, SUBROW, WIDGET  # noqa: E402

# ---- value scales: name -> (list name, [(label shown, cvar text)]). The stock value is the one whose cvar text is the
# cvar's default (STOCK below); numeric cvars match the nearest value, text cvars the exact text.
def _pct(vals):
    return [('%d%%' % round(v * 100), '%g' % v) for v in vals]


SCALES = {
    'X4': ('LIST_GS_X4', _pct([0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 4.0])),       # 0.25-4 sliders
    'X2': ('LIST_GS_X2', _pct([0.5, 0.6, 0.7, 0.8, 0.9, 1.0, 1.25, 1.5, 1.75, 2.0])),  # 0.5-2 (next fight)
    'HIT': ('LIST_GS_HIT', _pct([0.0, 0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0, 4.0])),       # 0-4
    'AI2': ('LIST_GS_AI2', _pct([0.0, 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0])),     # 0-2
    'REACT': ('LIST_GS_REACT', _pct([0.0, 0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0])),        # delay 0-3
    'SUB': ('LIST_GS_SUB', _pct([0.5, 0.6, 0.7, 0.8, 0.9, 1.0, 1.1, 1.2, 1.35, 1.5])),
    'TDEF': ('LIST_GS_TDEF', _pct([0.0, 0.25, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0])),         # 0-1 share (CPU TAKEDOWN DEFENCE)
    'ONOFF': ('LIST_GS_OFFON', [('OFF', 'false'), ('ON', 'true')]),
    # rules (src/rules.h)
    'PRESET': ('LIST_GS_PRESET', [('MATCH OPTIONS', 'game'), ('UFC', 'ufc'), ('PRIDE', 'pride'), ('VALE TUDO', 'valetudo')]),
    'TRI': ('LIST_GS_TRI', [('RULE SET', '-1'), ('OFF', '0'), ('ON', '1')]),
    'ROUNDS': ('LIST_GS_ROUNDS', [('MATCH OPTIONS', '-1')] + [(str(n), str(n)) for n in range(1, 6)]),
    'MINUTES': ('LIST_GS_MIN', [('MATCH OPTIONS', '-1')] + [('%d MIN' % n, str(n)) for n in (1, 2, 3, 4, 5, 8, 10, 15, 20)]),
    'FIRSTMIN': ('LIST_GS_MIN1', [('AUTO', '-1')] + [('%d MIN' % n, str(n)) for n in (1, 2, 3, 4, 5, 8, 10, 15, 20)]),
    'CLOCK': ('LIST_GS_CLOCK', [('FAST (2X)', '-1'), ('REAL TIME', '1')]),
    'ENERGY': ('LIST_GS_ENERGY', [('MATCH OPTIONS', '-1'), ('DEFAULT', '0'), ('SIMULATION', '1')]),
    # referee stall timer (src/rules.h REF STAND-UPS)
    'REFSTAND': ('LIST_GS_REFSTAND', [('QUICK', 'quick'), ('NORMAL', 'normal'), ('PATIENT', 'patient'), ('NEVER', 'never')]),
    # judging (src/judging.h)
    'JUDGE': ('LIST_GS_JUDGE', [('STOCK', '0'), ('FAIR', '1')]),
    # gloved cuts (src/cuts.h; SLIDERS-SPARE-SLOTS 12-05)
    'CUTS': ('LIST_GS_CUTS', [('OFF', '0'), ('LOW', '1'), ('NORMAL', '2'), ('HIGH', '3')]),
    # doctor checks on a badly cut eye (src/cuts.h; DOCTOR-STOPPAGE-ENDS 12-06): OFF = no check, RARE = stock, OFTEN = 5 %
    'DOCTOR': ('LIST_GS_DOCTOR', [('OFF', 'off'), ('RARE', 'stock'), ('OFTEN', 'on')]),
    # LEGENDARY ENCOUNTERS difficulty (src/legend_fights.h ufc3_legend_hard; LEGEND-HARD-SWITCH 12-12)
    'LEGEND': ('LIST_GS_LEGEND', [('NORMAL', 'false'), ('HARD', 'true')]),
}
# The cvar text X (DEFAULT) puts back, per scale: the cvar default of every row on that scale (header() checks it
# against the REXCVAR_DEFINE lines in src/). ONOFF = FAIR CPU, default ON since 12-05 ('false' here made X turn it off).
STOCK = {'X4': '1', 'X2': '1', 'HIT': '1', 'AI2': '1', 'REACT': '1', 'SUB': '1', 'TDEF': '1', 'ONOFF': 'true',
         'PRESET': 'game', 'TRI': '-1', 'ROUNDS': '-1', 'MINUTES': '-1', 'FIRSTMIN': '-1', 'CLOCK': '-1', 'ENERGY': '-1',
         'REFSTAND': 'quick', 'JUDGE': '1', 'CUTS': '2', 'DOCTOR': 'stock',
         'LEGEND': 'false'}
TEXT_SCALES = {'PRESET', 'ONOFF', 'REFSTAND', 'DOCTOR', 'LEGEND'}   # matched by exact text; the others by the nearest number

# ---- tabs: (tab label, [(row label, cvar, scale)]); 4-8 rows per tab (the OPT_playop layout's rows)
# SLIDERS-MENU-SIMPLIFY (owner 12-05): no RED / BLUE rows; YOUR = every human, CPU = every CPU fighter (CPU vs CPU: both).
# Cut: CPU SKILL (ufc3_ai_skill), both STAMINA POOL rows (ufc3_stamina_max_*), both TAKEDOWN DEFENCE rows
# (ufc3_td_defense_*: folded into the other side's TAKEDOWN SUCCESS, src/game_menus.h Migrate). Cut rows are no longer
# loaded from or saved to the settings file, so they are back at 100%.
TABS = [
    ('STRIKING', [
        ('HEAD DAMAGE', 'ufc3_dmg_head', 'X4'),
        ('BODY DAMAGE', 'ufc3_dmg_body', 'X4'),
        ('LEG DAMAGE', 'ufc3_dmg_legs', 'X4'),
        ('YOUR STRIKE DAMAGE', 'ufc3_dmg_user', 'X4'),
        ('CPU STRIKE DAMAGE', 'ufc3_dmg_cpu', 'X4'),
        ('YOUR TOUGHNESS', 'ufc3_toughness_user', 'X2'),
        ('CPU TOUGHNESS', 'ufc3_toughness_cpu', 'X2'),
        # LEGEND-HARD-SWITCH (owner 12-12): the only free slot (the other tabs are full, a 5th tab does not work)
        ('LEGENDARY ENCOUNTERS', 'ufc3_legend_hard', 'LEGEND'),
    ]),
    # SLIDERS-SPARE-SLOTS (owner 12-05, OPINION.md section 5): ENERGY and CUTS fill 2 of the 3 spare slots; DOCTOR
    # CHECKS (ufc3_doctor_stoppage off / stock / on) fills the last one (DOCTOR-STOPPAGE-ENDS 12-06: the check itself is
    # the feature, whether the stoppage ends the match is in FINDINGS-doctor-stoppage.md).
    ('STAMINA + CUTS', [
        ('YOUR STAMINA USE', 'ufc3_stamina_drain_user', 'X4'),
        ('CPU STAMINA USE', 'ufc3_stamina_drain_cpu', 'X4'),
        ('YOUR STAMINA RECOVERY', 'ufc3_stamina_recovery_user', 'X4'),
        ('CPU STAMINA RECOVERY', 'ufc3_stamina_recovery_cpu', 'X4'),
        ('STAMINA LOST WHEN HIT', 'ufc3_hit_stamina', 'HIT'),
        ('ENERGY', 'ufc3_rule_energy', 'ENERGY'),
        ('CUTS (GLOVES)', 'ufc3_cuts_gloves', 'CUTS'),
        ('DOCTOR CHECKS', 'ufc3_doctor_stoppage', 'DOCTOR'),
    ]),
    ('GRAPPLING + CPU', [
        ('YOUR TAKEDOWN SUCCESS', 'ufc3_td_offense_user', 'X4'),
        ('CPU TAKEDOWN SUCCESS', 'ufc3_td_offense_cpu', 'X4'),
        ('CPU TAKEDOWN DEFENCE', 'ufc3_ai_td_defence', 'TDEF'),
        ('CPU REVERSALS', 'ufc3_ai_reversal', 'AI2'),
        ('CPU SUBMISSION SPEED', 'ufc3_ai_sub_speed', 'SUB'),
        ('CPU AGGRESSION', 'ufc3_ai_aggression', 'AI2'),
        ('FAIR CPU', 'ufc3_ai_fair', 'ONOFF'),
        ('CPU REACTION DELAY', 'ufc3_ai_reaction', 'REACT'),
    ]),
    ('RULES', [   # src/rules.h: each row overrides the rule set picked before the fight; MATCH OPTIONS / RULE SET = stock
        ('RULE SET', 'ufc3_rules', 'PRESET'),
        ('GROUND STRIKES', 'ufc3_rule_ground_strikes', 'TRI'),
        ('ELBOWS', 'ufc3_rule_elbows', 'TRI'),
        ('ROUNDS', 'ufc3_rule_rounds', 'ROUNDS'),
        ('ROUND LENGTH', 'ufc3_rule_round_minutes', 'MINUTES'),
        ('FIGHT CLOCK', 'ufc3_rule_real_time_clock', 'CLOCK'),
        # src/rules.h: the referee's stall timer (clinch breaks + ground stand-ups). The
        # TITLES / TITLE FIGHTS rows left (12-05: belts always on, a title fight = X on MATCH OPTIONS: YES).
        ('REF STAND-UPS', 'ufc3_ref_standups', 'REFSTAND'),
        # src/judging.h: scorecards (read at every fight start); FAIR is the default since 12-05.
        ('JUDGING', 'ufc3_judging', 'JUDGE'),
    ]),
]
# Not on the screen (cvars only): ufc3_rule_first_round_minutes (AUTO follows the preset), ufc3_title_champion_red (default on). A 5th tab on a copy of the 3-row SOUND layout stayed on
# screen and active over every tab (gs-19, gs-tabs7), so the screen keeps 4 tabs of up to 8 rows.
# Per-corner cvars (ufc3_*_red / _blue) have no rows: settings-file only (src/game_menus.h kCornerCvars).
TITLE = 'GAMEPLAY SETTINGS'
TAB_HELP = 'LB / RB: pages. A: save. B: cancel. X: all back to normal. CPU rows: in CPU vs CPU both fighters use them.'
# Help line per row (by cvar); 100% / MATCH OPTIONS / RULE SET = normal (the game as it ships).
_CPU_BOTH = ' In CPU vs CPU both fighters use it.'
HELP = {
    'ufc3_dmg_head': 'Damage of strikes that land on the head. 100% = normal.',
    'ufc3_dmg_body': 'Damage of strikes that land on the body (arms follow it). 100% = normal.',
    'ufc3_dmg_legs': 'Damage of strikes that land on the legs. 100% = normal.',
    'ufc3_dmg_user': 'Damage of the strikes you land (strikes only), times the zone rows. 100% = normal.',
    'ufc3_dmg_cpu': 'Damage of the strikes the CPU lands (strikes only), times the zone rows.' + _CPU_BOTH,
    'ufc3_toughness_user': 'How much damage your fighter can take before being rocked or knocked out. From the next fight.',
    'ufc3_toughness_cpu': 'How much damage the CPU can take before being rocked or knocked out. From the next fight.' + _CPU_BOTH,
    'ufc3_hit_stamina': 'Stamina a fighter loses when he gets hit. 100% = normal.',
    'ufc3_stamina_drain_user': 'Stamina your fighter uses for his own moves. 100% = normal.',
    'ufc3_stamina_drain_cpu': 'Stamina the CPU uses for his own moves.' + _CPU_BOTH,
    'ufc3_stamina_recovery_user': 'How fast your fighter gets his stamina back. 100% = normal.',
    'ufc3_stamina_recovery_cpu': 'How fast the CPU gets his stamina back.' + _CPU_BOTH,
    'ufc3_td_offense_user': "How well your takedowns get through the CPU's defence. 100% = normal.",
    'ufc3_td_offense_cpu': 'How well the CPU takedowns get through your defence.' + _CPU_BOTH,
    'ufc3_ai_td_defence': 'How often the CPU tries to stop takedowns and clinches. Lower = more get through.' + _CPU_BOTH,
    'ufc3_ai_reaction': 'How long the CPU waits before it reacts. Higher = slower CPU. Needs FAIR CPU ON.' + _CPU_BOTH,
    'ufc3_ai_reversal': 'How often the CPU reverses or blocks transitions on the ground.' + _CPU_BOTH,
    'ufc3_ai_aggression': 'Higher = the CPU attacks sooner on the feet.' + _CPU_BOTH,
    'ufc3_ai_sub_speed': 'CPU speed in the submission mini-game.' + _CPU_BOTH,
    'ufc3_ai_fair': 'Fair CPU: no instant reactions, one reversal try per window, capped rates. ON = normal. OFF = original CPU.',
    'ufc3_rules': 'Rule set for every fight. VALE TUDO = everything legal, one 30-minute round, bare knuckle.',
    'ufc3_rule_ground_strikes': 'Stomps, soccer kicks and knees to a downed opponent. RULE SET = follow the rule set.',
    'ufc3_rule_elbows': 'Elbow strikes (PRIDE swaps them for hammer fists). RULE SET = follow the rule set.',
    'ufc3_rule_rounds': 'Number of rounds. Overrides MATCH OPTIONS unless set to MATCH OPTIONS.',
    'ufc3_rule_round_minutes': 'Length of every round on the fight clock. With the FAST clock 5 MIN lasts 2.5 real minutes.',
    'ufc3_rule_first_round_minutes': 'Length of round 1. AUTO = from the rule set (PRIDE: twice as long).',
    'ufc3_rule_real_time_clock': 'FAST (2X): the normal fight clock, twice as fast as real time. REAL TIME: it is not.',
    'ufc3_rule_energy': 'SIMULATION: stamina matters more. MATCH OPTIONS = use the match options setting.',
    'ufc3_cuts_gloves': 'How easily cuts open and bleed in gloved fights. Bare knuckle fights are always bloodier and do '
                        'not use this.',
    'ufc3_doctor_stoppage': 'How often the doctor checks a badly cut eye.',
    'ufc3_ref_standups': 'QUICK is standard. NEVER stops ref breaks and PRIDE cards. A ref break can warn the top or clinch controller.',
    'ufc3_legend_hard': 'How hard the legends fight in LEGENDARY ENCOUNTERS. HARD = faster, more aggressive legends. '
                        'Career is not affected.',
    'ufc3_judging': "FAIR favors damage, ignores misses and allows PRIDE cards. First break warns, next yellow costs 10%. STOCK has no cards.",
}
MAIN_ROW_LABEL = 'GAMEPLAY SETTINGS'
FIRST_CONT = 7          # stock OFFLINE_OPTION has containers 0-6; ours follow in this order: tabs, then OPT_GTAB
ROWS_PER_TAB = 8
EXTRA_LAYOUTS = 5   # tab layouts + the tab bar; must match kExtraLayouts in src/game_menus.h (flow slots 7..11)
# One layout per tab: the tabs share the OPT_playop look, but tabs on ONE layout share its widgets and every tab showed
# the last tab's rows (gs-11). OPT_playo1.. are byte copies of menu/mad/OPT_playop.pac with the inner name changed
# (same length); write them with --layouts. Stock tab-bar slide animations then work per tab like the stock pages.
# per tab: (stock container, stock layout, our layout copy); 8-row tabs copy GAME OPTIONS, 3-row tabs SOUND OPTIONS
KINDS = {8: ('OPT_GAME', 'OPT_playop', 'OPT_playo%d'), 3: ('OPT_SOUND', 'OPT_souop', 'OPT_souo%d')}


def kind(rows):
    """Layout kind of a tab: 3 rows = the SOUND copy; 4-8 rows = the 8-row GAME copy (fewer rows than 8 = the
    container's row records are cut to the tab's count; the layout would still draw the spare slots' empty grey bars
    (the row widget's own 'hide' animation does not remove them: sss-look / sss-look2), so write_layouts moves the
    spare slots off screen)."""
    return 3 if len(rows) == 3 else 8


def tab_layouts():
    out, n = [], {}
    for _, rows in TABS:
        k = kind(rows)
        n[k] = n.get(k, 0) + 1
        out.append(KINDS[k][2] % n[k])
    return out


LAYOUTS = tab_layouts()
TAB_LAYOUT = 'OPT_ta1'   # our tab bar's own copy of OPT_tab (sharing it put our tab names on the stock pages)
# (Tab 1 on the stock OPT_playop put our rows on the stock GAME OPTIONS page, gs-stockopt4: every layout is a copy.)
STOCK_PAGE_LAYOUTS = ['OPT_playop', 'OPT_souop', 'OPT_conset', 'OPT_TS']


def cont_name(t):
    return 'OPT_GS%d' % (t + 1)


# ---------------------------------------------------------------- text keys
# List cells hold literal text (shown as is). The header label and the per-row help lines go through the ytx lookup
# by hash, so they get keys 'GSm<nnnn>' (FNV-1 like ytx keys) and src/game_menus.h serves the text for the hash.
TEXTS = {}


def text_key(text):
    if text not in TEXTS:
        TEXTS[text] = 'GSm%04d' % (len(TEXTS) + 1)
    return TEXTS[text]


def fnv1(s):
    h = 0x811C9DC5
    for c in s.encode('latin-1'):
        h = (h * 0x01000193) & 0xFFFFFFFF
        h ^= c
    return h


def all_texts():
    """Register every label in a fixed order (same keys in the script and the header)."""
    TEXTS.clear()
    text_key(TITLE)
    text_key(TAB_HELP)
    for t, rows in TABS:
        text_key(t)
        for r in rows:
            text_key(r[0])
            if HELP.get(r[1]):
                text_key(HELP[r[1]])
    for lname, vals in SCALES.values():
        for v in vals:
            text_key(v[0])


# ---------------------------------------------------------------- script edit helpers
def add_list(s, name, values, helps=None):
    """Append a list record {name, type 0, n, items}; each item = one STR cell with a text key, laid out like the
    stock items: {u32 index, u32 cells, ptr cells, u32 1, u32 1, u32 help count, ptr help keys} (index and the two 1s
    are needed: items with 0 there never show, gs-8/9). helps = per item help-line text (the row's ticker line)."""
    c, p = s.table(s.TAB_LISTS)
    base, n = s.grow_array(c, p, LIST, 1)
    rec = base + n * LIST
    s.set_str(rec, name)
    s.set_u32(rec + 4, 0)
    s.set_u32(rec + 8, len(values))
    items = s.alloc(len(values) * ITEM)
    s.set_ptr(rec + 12, items)
    stype = s.add_str('STR')
    for i, v in enumerate(values):
        it = items + i * ITEM
        s.set_u32(it + 0, i)
        s.set_u32(it + 4, 1)
        cell = s.alloc(CELL)
        s.set_ptr(it + 8, cell)
        s.set_ptr(cell, stype)
        s.set_str(cell + 4, v)   # literal: an enabled item shows its cell text as is (a key would show raw, gs-10)
        s.set_u32(it + 12, 1)
        s.set_u32(it + 16, 1)
        if helps and helps[i]:
            h = s.alloc(4)
            s.set_str(h, text_key(helps[i]))
            s.set_u32(it + 20, 1)
            s.set_ptr(it + 24, h)
    return rec


def set_insn(s, o, label, trig=-1, targ=None, cond=-1, carg=None, c2=-1, c2arg=None, action=-1, t1=None, t2=None,
             arg=None):
    vals = [label, trig, targ, cond, carg, c2, c2arg, action, t1, t2, 0, arg]
    for k, v in enumerate(vals):
        if isinstance(v, str):
            s.set_str(o + 4 * k, v)
        else:
            s.set_u32(o + 4 * k, 0 if v is None else v)


def insn_fields(s, o):
    """The 12 fields of an instruction: str for pointer fields, signed int otherwise."""
    out = []
    for k in range(12):
        q = s.ptr(o + 4 * k)
        if q is not None:
            out.append(s.cstr(q))
        else:
            v = s.u32(o + 4 * k)
            out.append(v - (1 << 32) if v & 0x80000000 else v)
    return out


def write_insns(s, cont, rows):
    """Replace a container's instruction table with rows (lists of 12 fields)."""
    base = s.alloc(len(rows) * INSN)
    for i, r in enumerate(rows):
        label, trig, targ, cond, carg, c2, c2arg, action, t1, t2, unk, arg = r
        set_insn(s, base + i * INSN, label, trig, targ or None, cond, carg or None, c2, c2arg or None, action,
                 t1 or None, t2 or None, arg or None)
        if unk:
            s.set_u32(base + i * INSN + 40, unk)
    s.set_ptr(cont + 64, base)
    s.set_u32(cont + 60, len(rows))


def read_insns(s, cont):
    n, q = s.u32(cont + 60), s.ptr(cont + 64)
    return [insn_fields(s, q + k * INSN) for k in range(n)]


# ---------------------------------------------------------------- OFFLINE_OPTION
def apply_options(m):
    all_texts()
    s = m.edit('OFFLINE_OPTION')
    conts = s.containers()
    names = list(conts)
    assert names[:7] == ['OPT_TOP', 'OPT_GAME', 'OPT_SOUND', 'OPT_CONTROL', 'OPT_THEME_SELECT', 'OPT_THEME_PREVIEW',
                         'OPT_TAB'], names

    # lists: tab labels, one row-label list per tab, the value scales
    add_list(s, 'LIST_GTAB', [t for t, _ in TABS], [TAB_HELP] * len(TABS))
    for t, (_, rows) in enumerate(TABS):
        assert len(rows) == 3 or 4 <= len(rows) <= 8, (t, len(rows))
        add_list(s, 'LIST_GS%d' % (t + 1), [r[0] for r in rows], [HELP.get(r[1], '') for r in rows])
    for key, (lname, vals) in SCALES.items():
        add_list(s, lname, [v[0] for v in vals])

    # containers: tabs (clones of OPT_GAME) + OPT_GTAB (clone of OPT_TAB)
    c, p = s.table(s.TAB_CONTAINERS)
    base, n = s.grow_array(c, p, CONT, len(TABS) + 1)
    assert n == FIRST_CONT, n
    at = {nm: base + i * CONT for i, nm in enumerate(names)}
    game, tab, top = at['OPT_GAME'], at['OPT_TAB'], at['OPT_TOP']

    # header layouts table: our copies
    lc, lp = s.table(s.TAB_LAYOUTS)
    have = [s.sptr(s.ptr(lp) + 4 * i) for i in range(s.u32(lc))]
    extra = [l for l in LAYOUTS + [TAB_LAYOUT] if l not in have]
    assert len(have) == 7 and len(extra) == EXTRA_LAYOUTS, (have, extra)   # flow slots 7.. (src/game_menus.h)
    lb_, ln_ = s.grow_array(lc, lp, 4, len(extra))
    for i, l in enumerate(extra):
        s.set_str(lb_ + 4 * (ln_ + i), l)
    for t, (_, rows) in enumerate(TABS):
        new = base + (n + t) * CONT
        s.clone_record(new, at[KINDS[kind(rows)][0]], CONT)
        s.set_str(new, cont_name(t))
        lay = s.alloc(4)
        s.set_str(lay, LAYOUTS[t])
        s.set_u32(new + 4, 1)
        s.set_ptr(new + 8, lay)
        lname = 'LIST_GS%d' % (t + 1)
        s.set_str(new + 36, lname)
        nw, qw = s.u32(new + 52), s.ptr(new + 56)
        wb = s.copy_block(qw, nw * WIDGET)
        s.set_ptr(new + 56, wb)
        for k in range(nw):
            s.set_str(wb + k * WIDGET + 12, lname)
        ns, qs = s.u32(new + 68), s.ptr(new + 72)
        assert ns == kind(rows), ns
        rb = s.copy_block(qs, len(rows) * SUBROW)   # a short tab keeps the first len(rows) row records
        s.set_ptr(new + 72, rb)
        s.set_u32(new + 68, len(rows))
        for k, row in enumerate(rows):
            scale = row[2]
            r0 = rb + k * SUBROW
            s.set_str(r0 + 24, SCALES[scale][0])
            # the row's own value widgets ({count +40, ptr +44}; list name at +12) name the value list too
            nv, qv = s.u32(r0 + 40), s.ptr(r0 + 44)
            vb = s.copy_block(qv, nv * WIDGET)
            s.set_ptr(r0 + 44, vb)
            for j in range(nv):
                s.set_str(vb + j * WIDGET + 12, SCALES[scale][0])
        nd, qd = s.u32(new + 76), s.ptr(new + 80)
        if qd is not None and nd:
            lb = s.copy_block(qd, nd * 4)
            s.set_ptr(new + 80, lb)
            s.set_str(lb, text_key(TITLE))

    # ---- OPT_GTAB: the stock tab bar, pointed at our tab containers
    gtab = base + (n + len(TABS)) * CONT
    s.clone_record(gtab, tab, CONT)
    s.set_str(gtab, 'OPT_GTAB')
    tl = s.alloc(4)
    s.set_str(tl, TAB_LAYOUT)
    s.set_u32(gtab + 4, 1)
    s.set_ptr(gtab + 8, tl)
    s.set_str(gtab + 36, 'LIST_GTAB')
    nw, qw = s.u32(gtab + 52), s.ptr(gtab + 56)
    wb = s.copy_block(qw, nw * WIDGET)
    s.set_ptr(gtab + 56, wb)
    for k in range(nw):
        s.set_str(wb + k * WIDGET + 12, 'LIST_GTAB')
    stock = read_insns(s, tab)
    stock_pages = ['OPT_GAME', 'OPT_SOUND', 'OPT_CONTROL', 'OPT_THEME_SELECT']
    nt = len(TABS)
    rows = []
    for r in stock:    # page-dot bars and LB / RB arrow animations (label 0); the stock page rows are rebuilt below
        label, trig, targ, cond, carg, c2, c2arg, action, t1, t2, unk, arg = r
        if label == 0 and trig != 128 and trig != 101 and not (action in (21, 22) and arg in stock_pages):
            rows.append(r)
    # Per tab k (value k+1), the stock pattern: leaving the value (cond 16) slides the window out (labels 10+2k LB /
    # 11+2k RB), arriving (cond 15) slides it in (30+2k / 31+2k); deactivate / activate the containers.
    for k in range(nt):
        v, L = str(k + 1), LAYOUTS[k]
        rows += [[10 + 2 * k, 120, None, 16, v, -1, None, 0, 'root', L, 0, 'wdw_00on'],
                 [10 + 2 * k, -1, None, -1, None, -1, None, 0, 'root', L, 0, 'wdw_00_outright'],
                 [11 + 2 * k, 123, None, 16, v, -1, None, 0, 'root', L, 0, 'wdw_00on'],
                 [11 + 2 * k, -1, None, -1, None, -1, None, 0, 'root', L, 0, 'wdw_00_outleft'],
                 [30 + 2 * k, 120, None, 15, v, -1, None, 0, 'root', L, 0, 'wdw_00on'],
                 [30 + 2 * k, -1, None, -1, None, -1, None, 0, 'root', L, 0, 'wdw_01_outright'],
                 [31 + 2 * k, 123, None, 15, v, -1, None, 0, 'root', L, 0, 'wdw_00on'],
                 [31 + 2 * k, -1, None, -1, None, -1, None, 0, 'root', L, 0, 'wdw_01_outleft']]
    rows += [[0, -1, None, 16, str(k + 1), -1, None, 22, None, None, 0, cont_name(k)] for k in range(nt)]
    rows += [[0, -1, None, 15, str(k + 1), -1, None, 21, None, None, 0, cont_name(k)] for k in range(nt)]
    # A: store, close the window, back to the main menu (one label per tab, like stock 300-302)
    for k in range(nt):
        rows += [[300 + k, 100, None, 13, str(k + 1), -1, None, 1, 'root', LAYOUTS[k], 0, 'start_w'],
                 [300 + k, -1, None, -1, None, -1, None, 1, 'root', TAB_LAYOUT, 0, 'start_w'],
                 [300 + k, -1, None, -1, None, -1, None, 14, None, None, 0, 'StoreGameSettings()'],
                 [300 + k, -1, None, -1, None, -1, None, 28, None, None, 0, 'PLAY_POPUP']]
        rows += [[300 + k, -1, None, -1, None, -1, None, 22, None, None, 0, cont_name(t)] for t in range(nt)]
        rows += [[300 + k, 7, 'start_w', -1, None, -1, None, 24, None, None, 0, 'PREV_SCENE']]
    # B: rows back to the saved values, close, back to the main menu
    for k in range(nt):
        rows += [[310 + k, 101, None, 13, str(k + 1), -1, None, 1, 'root', LAYOUTS[k], 0, 'start_w'],
                 [310 + k, -1, None, -1, None, -1, None, 1, 'root', TAB_LAYOUT, 0, 'start_w'],
                 [310 + k, -1, None, -1, None, -1, None, 14, None, None, 0, 'SetParam()']]
        rows += [[310 + k, -1, None, -1, None, -1, None, 22, None, None, 0, cont_name(t)] for t in range(nt)]
        rows += [[310 + k, 7, 'start_w', -1, None, -1, None, 24, None, None, 0, 'PREV_SCENE']]
    # X: every row back to stock (stays on the screen)
    rows += [[0, 128, None, -1, None, -1, None, 14, None, None, 0, 'ResetGameSettings()']]
    # Every frame (the tab bar idles in label 0): CornerTick() puts the tab bar on the opening tab (the name is from the
    # removed RED / BLUE switch) with the screen in r3. Always false, so the row does nothing else.
    rows += [[0, -1, None, -1, None, 100, 'CornerTick()', -1, None, None, 0, None]]
    # Tab-bar containers get pad triggers even when deactivated (gs-stockopt3: our A handler ran in the stock path):
    # every trigger row of ours needs the boot, every trigger row of the stock tab bar needs no boot.
    pad = (100, 101, 120, 123, 128)
    for r in rows:
        if r[1] in pad and r[5] == -1:
            r[5], r[6] = 100, 'IsGameSettingsBoot()'
    write_insns(s, gtab, rows)
    st = read_insns(s, tab)
    for r in st:
        if r[1] in pad and r[5] == -1:
            r[5], r[6] = 100, 'IsNotGameSettingsBoot()'
    write_insns(s, tab, st)

    # ---- OPT_TOP: boot jump + label 150 (open our window on tab 1)
    ins = read_insns(s, top)
    # Boot jump: the first row of label 1 (the stock top list's intro, reached from stock i0 on enter) goes to label
    # 150 when IsGameSettingsBoot(). (Two competing enter rows, one per condition, ran our block in the stock path
    # too: gs-stockopt5/6.)
    assert ins[0][:2] == [0, 8] and ins[0][7] == 15 and ins[0][11] == '1' and ins[0][5] == -1, ins[0]
    first1 = min(i for i, r in enumerate(ins) if r[0] == 1)
    # One opening label (150). Per-tab opening labels did not work: every label's run-once rows ran, the last tab's won
    # (gs-20/22/23). MATCH RULES / the TITLES row open on the RULES tab through the label's gated tail (below); the old
    # way, a code-pressed LB after a tab-1 opening (still the exe's fallback for an older pack), slid tab 1 across the
    # screen first (PT-CUSTOM-RULES-FLASH).
    boot = []
    # Containers run unless deactivated (stock label 1 deactivates its four pages): label 1 (the stock top list's
    # intro) deactivates ours too, else our tab bar took the stock path's A press (StoreGameSettings + exit,
    # gs-stockopt2), and our label 150 deactivates the stock pages and the stock tab bar.
    at1 = max(i for i, r in enumerate(ins) if r[0] == 1 and r[7] == 22)   # after the stock page deactivations
    ins[at1 + 1:at1 + 1] = [[1, -1, None, -1, None, -1, None, 22, None, None, 0, c]
                            for c in [cont_name(t) for t in range(nt)] + ['OPT_GTAB']]
    # The jump goes AFTER the stock intro row (start_w) and all deactivations, just before the label's closing
    # "start_w ended" row: its false condition in the stock path stops the label there. As label 1's first row it
    # stopped the stock top list's start_w, so the stock OPTIONS list never showed (v1.2.2 player report, opt1204-p1;
    # gs-stockopt11 already had it). In the boot path label 150 plays dec_end on the same frame (the last animation per
    # layout wins) and re-activates OPT_GTAB.
    assert ins[first1][1] == 3 and ins[first1][7] == 0 and ins[first1][11] == 'start_w', ins[first1]
    end1 = max(i for i, r in enumerate(ins) if r[0] == 1)
    assert ins[end1][1] == 7 and ins[end1][2] == 'start_w' and ins[end1][7] == -1, ins[end1]
    ins[end1:end1] = [[1, 3, None, -1, None, 100, 'IsGameSettingsBoot()', 15, None, None, 0, '150']]
    # Label 150 rows use trigger 3 (once, on entering the label; trigger -1 rows run again every frame while the
    # container stays in the label: gs-6/7, gs-b1/b2 re-ran SetParam() each frame). OPT_TOP deactivates itself last.
    lab = [[150, 3, None, -1, None, -1, None, 0, None, None, 0, 'dec_end'],       # top list out (stock A path)
           [150, 3, None, -1, None, -1, None, 0, 'root', TAB_LAYOUT, 0, 'start_w']]
    # every tab's window opens (start_w), the opening tab in place (wdw_00on), the others parked off screen (wdw_01on):
    # stock OPT_TOP's A path does the same for its four pages
    lab += [[150, 3, None, -1, None, -1, None, 0, 'root', LAYOUTS[t], 0, 'start_w'] for t in range(nt)]
    # A row whose condition is false STOPS the rest of the label (crf-walk-gated / crf-walk-main: the 11-29 build gated
    # a tab-1 set and a RULES set, so SetParam() never ran: rows not filled, tab bar on tab 1, LB dead). So tab 1's
    # placement always runs, and the RULES placement (last tab) is the label's tail, after SetParam() and the
    # self-deactivation, gated by IsGameSettingsOpenTab(<last>); the last animation per layout wins (gs-20/22/23).
    lab += [[150, 3, None, -1, None, -1, None, 0, 'root', LAYOUTS[t], 0, 'wdw_00on' if t == 0 else 'wdw_01on']
            for t in range(nt)]
    lab += [[150, 3, None, -1, None, -1, None, 21, None, None, 0, cont_name(0)]]
    lab += [[150, 3, None, -1, None, -1, None, 22, None, None, 0, cont_name(t)] for t in range(1, nt)]
    on = 'IsGameSettingsOpenTab(%d)' % nt
    last = [[150, 3, None, -1, None, 100, on, 0, 'root', LAYOUTS[t], 0, 'wdw_00on' if t == nt - 1 else 'wdw_01on']
            for t in range(nt)]
    last += [[150, 3, None, -1, None, 100, on, 21 if t == nt - 1 else 22, None, None, 0, cont_name(t)]
             for t in range(nt)]
    lab += [[150, 3, None, -1, None, -1, None, 22, None, None, 0, c]
            for c in ['OPT_GAME', 'OPT_SOUND', 'OPT_CONTROL', 'OPT_THEME_SELECT', 'OPT_THEME_PREVIEW', 'OPT_TAB']]
    lab += [[150, 3, None, -1, None, -1, None, 21, None, None, 0, 'OPT_GTAB'],   # label 1 deactivated it
            [150, 3, None, -1, None, -1, None, 37, None, None, 0, 'OPT_GTAB'],
            [150, 3, None, -1, None, -1, None, 14, None, None, 0, 'ChangePauseMenu(1)'],
            [150, 3, None, -1, None, -1, None, 14, None, None, 0, 'SetParam()']]
    lab += [[150, 3, None, -1, None, -1, None, 22, None, None, 0, None]] + last
    # Every row of these labels carries the boot condition too: in the stock path label 1 is re-entered several times
    # and our block still ran once (gs-stockopt7: our page instead of GAME OPTIONS).
    for r in lab:
        if r[5] == -1:   # (the tab rows' IsGameSettingsOpenTab(n) is only true while booted)
            r[5], r[6] = 100, 'IsGameSettingsBoot()'
    write_insns(s, top, boot + ins + lab)


def apply_main_menu(m):
    """MAIN_MENU: row 8 of MAIN_TOP_LIST (THQube, ytx MMm01-A07) -> literal 'GAMEPLAY SETTINGS'."""
    s = m.edit('MAIN_MENU')
    lst = s.lists()['MAIN_TOP_LIST']
    n, items = s.u32(lst + 8), s.ptr(lst + 12)
    assert n == 9, n
    cell = s.ptr(items + 8 * ITEM + 8)
    assert s.sptr(cell + 4) == 'MMm01-A07', s.sptr(cell + 4)
    s.set_str(cell + 4, MAIN_ROW_LABEL)
    # Its accept event: ChangeScene_THQube -> ChangeScene_OPTION. The event picks the scene's flow node; THQube's node
    # (0x31EB227A) is not in the Options scene's flow, so the scene load read null (sub_82977C10, gs-2 / gm-cycle-4).
    hits = 0
    for name, cont in s.containers().items():
        n, q = s.u32(cont + 60), s.ptr(cont + 64)
        for k in range(n):
            o = q + k * INSN + 44
            if s.sptr(o) == 'ChangeScene_THQube':
                s.set_str(o, 'ChangeScene_OPTION')
                hits += 1
    assert hits == 1, hits
    # Row 4 (SHOP, M008; THQ's shop is gone): TITLES. src/game_menus.h opens the title manager (titles on) or
    # this screen on its TITLES tab (titles off).
    cell = s.ptr(items + 4 * ITEM + 8)
    assert s.sptr(cell + 4) == 'M008', s.sptr(cell + 4)
    s.set_str(cell + 4, 'TITLE MANAGEMENT')
    apply_legend_row(s, items)

    # GP1 private paired route. Keep positions, cursor labels and animation roots in place.
    # Both actions go through SaveCursorPos and dispatch after dec_end at label 2502.
    def entry(name, count, index, label, help_key, container, event, action=2502):
        lst = s.lists()[name]
        if s.u32(lst + 8) != count:
            raise ValueError('GP1 list size changed: ' + name)
        item = s.ptr(lst + 12) + ITEM * index
        text = s.ptr(item + 8) + 4
        if (s.u32(item), s.sptr(text), s.u32(item + 20), s.sptr(s.ptr(item + 24))) != (index, label, 1, help_key):
            raise ValueError('GP1 item changed: ' + name)
        c = s.containers()[container]
        rows = [s.ptr(c + 64) + i * INSN for i in range(s.u32(c + 60))]
        rows = [q for q in rows if s.u32(q) == action]
        if (len(rows) != 5 or s.u32(rows[0] + 4) != 100 or s.sptr(rows[0] + 16) != str(index + 1)
                or s.sptr(rows[3] + 44) != 'SaveCursorPos()' or s.u32(rows[4] + 28) != 24
                or s.sptr(rows[4] + 44) != event):
            raise ValueError('GP1 accept route changed: ' + name)
        return text, item + 24, rows[4] + 44

    main = entry('MAIN_TOP_LIST', 9, 5, 'M006', 'THmm007', 'MAIN_TOP', 'ChangeScene_GAME_PROGRESS')
    sub = entry('GAMEMODE_LIST', 6, 3, 'M102', 'THmm104', 'GAMEMODE', 'ChangeScene_TITLE_TOURNAMENT_MODE')
    s.set_ptr(sub[0], s.ptr(main[0]))
    s.set_str(main[0], 'GRAND PRIX MODE')
    for a, b in zip(main[1:], sub[1:]):
        left, right = s.ptr(a), s.ptr(b)
        s.set_ptr(a, right)
        s.set_ptr(b, left)
    for parent, child in [
        (entry('MAIN_TOP_LIST', 9, 7, 'M007', 'THmm009', 'MAIN_TOP', 'ChangeScene_OPTION', 2503),
         entry('GAMEMODE_LIST', 6, 5, 'M105', 'THmm107', 'GAMEMODE', 'ChangeScene_TITLE_EVENT_MODE', 2505)),
    ]:
        for a, b in zip(parent, child):
            left, right = s.ptr(a), s.ptr(b)
            s.set_ptr(a, right)
            s.set_ptr(b, left)
    s.add_str('GP1_DIRECT_GP_EVENT_MANAGER_V3')  # paired executable marker in MAIN_MENU only


LEGEND_ROW_LABEL = 'LEGENDARY ENCOUNTERS'


def apply_legend_row(s, items):
    """Row 2 (Xbox LIVE, M003; cursor value '3'; no online in this build): LEGEND FIGHTS (QUEUE LEGEND-FIGHTS-SCREEN).
    Its submenu (container LIVE) never opens: the hover rows (labels 21 / 31 slide it in, 11 out) and the online accept
    rows (1500 / 2002) get an impossible cursor value. Offline the code runs the row's A through labels 1600 / 1601 (scroll
    / error sound, each starting the other; the accept labels 25xx are started by code too, a new 2505 never ran:
    lf-screen-5): both become SHOP's accept (2501: decide animation, ChangeScene_SHOP), and src/titles_screen.h's
    main-menu hook turns that into LDB_BOARD in legend mode (it tells the two rows apart by the top cursor; the row's
    lock comes off in its sub_829391B0 hook)."""
    cell = s.ptr(items + 2 * ITEM + 8)
    assert s.sptr(cell + 4) == 'M003', s.sptr(cell + 4)
    s.set_str(cell + 4, LEGEND_ROW_LABEL)
    top = s.containers()['MAIN_TOP']
    ins = read_insns(s, top)
    off = 0
    for r in ins:
        # hover: (11, cond 3 '3'), (21, cond 0 '3'), (31, cond 2 '3') slide the LIVE submenu in / out
        if r[4] == '3' and r[0] in (11, 21, 31) and r[3] in (0, 2, 3):
            r[4] = '99'
            off += 1
    assert off == 3, off
    shop = [list(r) for r in ins if r[0] == 2501]
    assert len(shop) == 5 and shop[-1][11] == 'ChangeScene_SHOP', shop
    # Every accept label of the row (first row = A / decide trigger 100 or 107 on cursor '3': online check 500 / 1000 /
    # 1002 / 1500 / 2000 / 2002, lock sound 1600 / 1601) becomes SHOP's accept body; which one the code starts depends on
    # the online state (a new label 2505 never ran, lf-screen-5).
    done = []
    for label in sorted({r[0] for r in ins}):
        rows = [r for r in ins if r[0] == label]
        if not (rows[0][1] in (100, 107) and rows[0][3] == 0 and rows[0][4] == '3'):
            continue
        body = []
        for r in shop[1:]:
            r = list(r)
            r[0] = label
            if r[4] == '5':
                r[4] = '3'
            body.append(r)
        at = ins.index(rows[0])
        ins[at + 1:at + len(rows)] = body
        done.append(label)
    assert set(done) >= {1500, 1600, 1601, 2000, 2002}, done
    write_insns(s, top, ins)


def apply(m):
    apply_options(m)
    apply_main_menu(m)


# ---------------------------------------------------------------- C++ table
def check_defaults():
    """X (DEFAULT) = each row's STOCK value: it must be the cvar's own default (REXCVAR_DEFINE_* in src/), else X sets
    a row the game never starts on (FAIR CPU went OFF, SLIDERS.md 12-05)."""
    import re
    src = os.path.join(ROOT, 'src')
    defs = {}
    for fn in os.listdir(src):
        if fn.endswith('.h') or fn.endswith('.cpp'):
            text = open(os.path.join(src, fn), encoding='utf-8', errors='replace').read()
            for m in re.finditer(r'REXCVAR_DEFINE_\w+\(\s*(\w+)\s*,\s*("[^"]*"|[^,]+),', text):
                defs[m.group(1)] = m.group(2).strip().strip('"')
    bad = []
    for _, rows in TABS:
        for label, cvar, scale in rows:
            want, have = STOCK[scale], defs.get(cvar)
            try:
                same = have is not None and float(want) == float(have)
            except ValueError:
                same = want == have
            if not same:
                bad.append('%s (%s): X gives %r, cvar default %r' % (label, cvar, want, have))
    assert not bad, bad


def header():
    L = ['// Generated by tools/menus/game_settings.py --header from its TABS / SCALES tables - do not edit.',
         '// Container index, row and value index here match the OFFLINE_OPTION edit the same script makes.',
         '#pragma once', '', '#include <cstdint>', '', 'namespace ufc3_menus {', '',
         'struct Scale {', '  const char* list;', '  int n, stock;',
         '  bool text;                // match the cvar by exact text (else the nearest number)',
         '  const char* values[16];   // cvar text per value index', '};']
    keys = list(SCALES)
    L.append('inline const Scale kScales[] = {')
    for k in keys:
        lname, vals = SCALES[k]
        stock = [v for _, v in vals].index(STOCK[k])
        L.append('    {"%s", %d, %d, %s, {%s}},  // %s' % (lname, len(vals), stock, 'true' if k in TEXT_SCALES else 'false',
                                                       ', '.join('"%s"' % v for _, v in vals), ' | '.join(l for l, _ in vals)))
    L.append('};')
    L += ['', 'struct Row {', '  int tab, row;  // container kFirstCont + tab, row 1..8', '  const char* label;',
          '  const char* cvar;', '  int scale;  // kScales index', '};',
          'constexpr int kFirstCont = %d, kNumTabs = %d;' % (FIRST_CONT, len(TABS)),
          'inline const Row kRows[] = {']
    all_texts()
    check_defaults()
    for t, (_, rows) in enumerate(TABS):
        for r, (label, cvar, scale) in enumerate(rows):
            L.append('    {%d, %d, "%s", "%s", %d},' % (t, r + 1, label, cvar, keys.index(scale)))
    L += ['};', 'constexpr int kNumRows = int(sizeof(kRows) / sizeof(kRows[0]));', '']
    L += ['struct Text {', '  uint32_t hash;  // FNV-1 of the key the script uses', '  const char* text;', '};',
          'inline const Text kTexts[] = {']
    for text, k in TEXTS.items():
        L.append('    {0x%08X, "%s"},  // %s' % (fnv1(k), text, k))
    L += ['};', '', '}  // namespace ufc3_menus', '']
    return '\n'.join(L)


# Spare slots of an 8-row tab: OPT_playop.mad places row wrapper i (slot i+1) by one position key (0, 132 - 44 i, -0.0);
# moving a spare slot's key off screen hides its grey bar (SPARE-SLOT-HIDE 12-05). Slots 5-8 have unique keys (slot 4's
# y = 0 matches other keys), so a tab needs >= 4 rows (it has, see TABS).
SLOT_Y0, SLOT_STEP, SLOT_OFF = 132.0, 44.0, -2000.0


def slot_key(y):
    return b'\0\0\0\0' + struct.pack('>f', y) + b'\x80\0\0\0'


def hide_spare_slots(src, rows):
    for i in range(rows, ROWS_PER_TAB):
        old = slot_key(SLOT_Y0 - SLOT_STEP * i)
        assert i >= 4 and src.count(old) == 1, 'slot %d key not unique' % (i + 1)
        src = src.replace(old, slot_key(SLOT_OFF))
    return src


def write_layouts(mad_dir, out_dir):
    """Our layouts = byte copies of the stock ones with the inner name swapped (same length) and an 8-row tab's spare
    slots moved off screen, into out_dir."""
    os.makedirs(out_dir, exist_ok=True)
    for stock, ours, rows in [(KINDS[kind(r)][1], l, len(r)) for (_, r), l in zip(TABS, LAYOUTS)] + [('OPT_tab', TAB_LAYOUT, 0)]:
        src = open(os.path.join(mad_dir, stock + '.pac'), 'rb').read()
        assert len(ours) == len(stock) and src.count(stock.encode()) >= 1
        if stock == KINDS[8][1] and rows < ROWS_PER_TAB:
            src = hide_spare_slots(src, rows)
        with open(os.path.join(out_dir, ours + '.pac'), 'wb') as f:
            f.write(src.replace(stock.encode(), ours.encode()))
        print('wrote', os.path.join(out_dir, ours + '.pac'))


if __name__ == '__main__':
    if '--layouts' in sys.argv:
        i = sys.argv.index('--layouts')
        write_layouts(sys.argv[i + 1], sys.argv[i + 2])
    if '--header' in sys.argv:
        out = os.path.join(ROOT, 'src', 'game_menus_table.h')
        with open(out, 'w', newline='\n') as f:
            f.write(header())
        print('wrote', out)
