/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the pages, their controls and the messages.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ================================================================== the UI */
/* The pages: a ring of 34 that SELECT steps through, forward or back (docs/PLAN-V2.md section 3.1); a page button
 * jumps to its group's first page, and steps through the group when pressed again. K1..K4 always edit the page's
 * four footer values. Controls that later phases build show "--" (C_SOON). Appendix H: SEL has the oscillators'
 * pages (EDIT1 .. EDIT8), EDIT the mix, the tuning and the matrix; ARP KEYS, FX4 DIST, FX5 COMP and GLO3 are new */
enum { PG_HOME, PG_MIX1, PG_MIX2, PG_MACRO,                                                /* (HOME; v3: MACROS) */
       PG_SAVE, PG_ARP, PG_ARP_SET, PG_STRUM, PG_SEQ, PG_SEQ_SET, PG_SONG, PG_SONGS, PG_SEQLIB,   /* (Appendix T: SONG;
                                                                                    v3: ALL SONGS; T.2: LIBRARY) */
       PG_REC,
       PG_FXCH, PG_FX1, PG_FX2, PG_FX3, PG_FX4,   /* (v3: FX CHAIN first; v3.1: FX1-FX4 its places' effects) */
       PG_EDIT1, PG_EDIT2, PG_EDIT3, PG_EDIT4, PG_EDIT5, PG_EDIT6,   /* (SEL: v3's three oscillators) */
       PG_ENV1, PG_ENV2, PG_ENV3, PG_LFO1, PG_LFO1_SET, PG_LFO2, PG_LFO2_SET,
       PG_LFO3, PG_LFO3_SET,             /* (Appendix N: ENV3, LFO3; N.6: ENV4 and LFO4 gone; O: LFO3 a window) */
       PG_MTX,                                                                           /* (EDIT) */
       PG_GLO1, PG_GLO2, PG_GLO3, PG_GLO4, PG_GLO5, PG_GLO6, NPAGE };   /* (Appendix S: GLO6 SCOPE) */
/* a control: >= 0 a registry value; < 0 one of these */
enum { C_NONE = -1, C_SOON = -2,         /* C_SOON: built in a later phase; its name is the page's soon[] */
       C_ZOOM = -3, C_X = -4, C_Y = -5, C_FUNC = -6, C_MORPH = -7, C_DETAIL = -8, C_EDGE = -9, C_MORPH2 = -10,
       C_THEME = -11,                    /* the edited slot's colour (section 8.1) */
       C_SV_SLOT = -12, C_SV_CUR = -13, C_SV_LET = -14, C_SV_SPC = -15,   /* the SAVE page (section 5.4) */
       C_MROW = -16, C_MSRC = -17, C_MDST = -18, C_MDEP = -19,            /* the MATRIX page (section 7.1) */
       C_RSTEP = -20, C_RNOTE = -21,                                      /* the REC page (section 6.10) */
       C_TRACK = -22, C_DVAL = -23,                                       /* DRUMS: the track; a step's value */
       C_OSC = -24, C_OMODE = -25,       /* MIX2 (Appendix G): the oscillator it edits; that one's MODE */
       C_SLEV0 = -26, C_SLEV3 = -29,     /* GLO2 SLOTS (Appendix H): slot 1's .. slot 4's LEVEL (its HOME's) */
       C_GSLOT = -30, C_COL1 = -31, C_COL2 = -32,     /* GLO3 (Appendix K): the slot coloured; its two colours */
       C_DK3 = -33, C_DK4 = -34,         /* DRUMS SEQ DRUM (Appendix K): ZOOM or HITS; X or ROTATE (page_ctl) */
       C_DK5 = -47,                      /* (Appendix V) and a fractal's Y (its ROTATE's value) */
       C_SC0 = -35, C_SC3 = -38,         /* GLO6 SCOPE (Appendix S): sc_set[C_SC0 - c] */
       C_SG_ENT = -39, C_SG_PRE = -40, C_SG_BARS = -41, C_SG_SEQ = -42,   /* SEQ SONG (Appendix T; T.2: SEQ) */
       C_SL = -43, C_SL_DST = -44, C_SL_UNTIL = -45, C_SL_COPY = -46,     /* SEQ LIBRARY (Appendix T.2; T.3: a copy's
                                                                             SOURCE, DESTINATION, UNTIL, COPY) */
       C_FXN = -48, C_FXE = -49, C_FXMIX = -50, C_FXON = -51,   /* (v3) FX CHAIN: the place, its effect, DRY/WET, ON */
       C_MVOL = -52,                     /* (v3) HOME2's K4: the edited slot's LEVEL (a fast turn: SOLO or MUTE) */
       C_SGTOP = -53 };                  /* (v3) SEQ ALL SONGS: the first entry shown */
#define IS_FXC(c) ((c) <= C_FXN && (c) >= C_FXON)
#define IS_SL(c) ((c) <= C_SL && (c) >= C_SL_COPY)
#define IS_SONG(c) ((c) <= C_SG_ENT && (c) >= C_SG_SEQ)
static void song_pre_text(int pre, char *o);
static void song_turn(int c, int32_t d, int mult);
static int song_own(int s, int k);
static int song_has_seq(int pre);
static void sl_label(int q, char *o);
static int sl_armed(uint32_t now);
static void sl_turn(int c, int32_t d);
#define IS_SCO(c) ((c) <= C_SC0 && (c) >= C_SC3)
#define IS_WIN(c) ((c) <= C_ZOOM && (c) >= C_MORPH2)
#define IS_SV(c) ((c) <= C_SV_SLOT && (c) >= C_SV_SPC)
#define IS_MTX(c) ((c) <= C_MROW && (c) >= C_MDEP)
#define IS_REC(c) ((c) == C_RSTEP || (c) == C_RNOTE)
#define IS_DRM(c) ((c) == C_TRACK || (c) == C_DVAL)
#define IS_OSEL(c) ((c) == C_OSC || (c) == C_OMODE)
#define IS_SLEV(c) (((c) <= C_SLEV0 && (c) >= C_SLEV3) || (c) == C_MVOL)
#define SLEV_OF(c) ((c) == C_MVOL ? ed_slot : C_SLEV0 - (c))   /* the slot a C_SLEV control (or C_MVOL) is for */
#define V_CTX (-2)                       /* a page's window: the one the EDIT pages were opened for */
#define WAVE4 {C_ZOOM, C_X, C_Y, C_FUNC}
#define LWAVE4 {C_FUNC, C_ZOOM, C_X, C_Y}       /* (Appendix O) the LFOs and the SEQ: as the oscillators' */
typedef struct {
    const char *title, *sub;             /* the header's second row; sub 0: the window's function */
    uint8_t button;                      /* the button whose group it is in */
    int8_t view;                         /* the window it shows: V_*, V_CTX, or -1 */
    int16_t ctl[4];                      /* K1..K4 */
    const char *soon[4];                 /* the names of its C_SOON controls */
} page_t;
static const page_t PG[NPAGE] = {
    [PG_HOME] = {"HOME1", "MAIN", B_HOME, -1, {P_LEVEL, P_PAN, P_OCT, P_GLIDE}, {0}},
    [PG_MIX1] = {"HOME2", "LEVELS", B_HOME, -1, {P_OLEV1, P_OMIX, P_OLEV3, C_MVOL}, {0}},   /* (Appendix K: were */
    [PG_MIX2] = {"HOME3", "TUNING", B_HOME, -1, {C_OSC, P_OPIT1, P_ODET1, C_OMODE}, {0}},   /* EDIT's MIX1, MIX2) */
    /* (v3) the four macros: the matrix's MOD1-MOD4 sources, played here */
    [PG_MACRO] = {"HOME4", "MACROS", B_HOME, -1, {P_MOD1, P_MOD2, P_MOD3, P_MOD4}, {0}},
    [PG_SAVE] = {"SAVE", "PRESET", B_SAVE, -1, {C_SV_SLOT, C_SV_CUR, C_SV_LET, C_SV_SPC}, {0}},
    [PG_ARP] = {"ARP", 0, B_ARP, V_ARP, WAVE4, {0}},
    [PG_ARP_SET] = {"ARP", "SETTINGS", B_ARP, V_ARP, {P_ADIV, P_AGATE, P_ASTEPS, P_AORDER}, {0}},
    [PG_STRUM] = {"ARP", "STRUM", B_ARP, -1, {P_STRUM, P_STROKE, P_SCHORD, P_SRING}, {0}},
    [PG_SEQ] = {"SEQ", 0, B_SEQ, V_SEQ, LWAVE4, {0}},   /* (the owner, after Appendix O: as the LFOs') */
    [PG_SEQ_SET] = {"SEQ", "SETTINGS", B_SEQ, V_SEQ, {P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS}, {0}},
    /* (Appendix T) the slot's song: the entry, its preset (END, REST, SAME or 1..32), its sequence (T.2), its bars;
     * a long SEQ turns it on and off */
    [PG_SONG] = {"SEQ", "SONG", B_SEQ, -1, {C_SG_ENT, C_SG_PRE, C_SG_SEQ, C_SG_BARS}, {0}},
    /* (v3) the four slots' songs side by side, each with its playhead */
    [PG_SONGS] = {"SEQ", "ALL SONGS", B_SEQ, -1, {C_SGTOP, C_NONE, C_NONE, C_NONE}, {0}},
    /* (Appendix T.2) the sequences: a preset's or the library's (a long SEQ loads it, SAVE stores into S01-S16) */
    [PG_SEQLIB] = {"SEQ", "COPY TO LIBRARY", B_SEQ, V_SEQ, {C_SL, C_SL_DST, C_SL_UNTIL, C_SL_COPY}, {0}},
    [PG_REC] = {"REC", "RECORD", B_REC, V_SEQ, {C_RSTEP, C_RNOTE, P_SGATE, P_SKEYS}, {0}},
    /* (v3) the effects the sound goes through, in order: K1 the place, K2 its effect, K3 its DRY/WET, K4 ON */
    [PG_FXCH] = {"FX", "CHAIN", B_FX, -1, {C_FXN, C_FXE, C_FXMIX, C_FXON}, {0}},
    /* (v3.1) FX1-FX4: the chain's places, each its effect's page (FXPG; an empty place is passed over) */
    [PG_FX1] = {"FX1", "EMPTY", B_FX, -1, {C_NONE, C_NONE, C_NONE, C_NONE}, {0}},
    [PG_FX2] = {"FX2", "EMPTY", B_FX, -1, {C_NONE, C_NONE, C_NONE, C_NONE}, {0}},
    [PG_FX3] = {"FX3", "EMPTY", B_FX, -1, {C_NONE, C_NONE, C_NONE, C_NONE}, {0}},
    [PG_FX4] = {"FX4", "EMPTY", B_FX, -1, {C_NONE, C_NONE, C_NONE, C_NONE}, {0}},
    [PG_MTX] = {"MATRIX", "MODULATION", B_EDIT, -1, {C_MROW, C_MSRC, C_MDST, C_MDEP}, {0}},
    [PG_ENV1] = {"ENV1", "AMP", B_ENV, -1, {P_ATK, P_DEC, P_SUS, P_REL}, {0}},
    [PG_ENV2] = {"ENV2", "MOD", B_ENV, -1, {P_E2A, P_E2D, P_E2S, P_E2R}, {0}},
    [PG_ENV3] = {"ENV3", "MOD", B_ENV, -1, {P_E3A, P_E3D, P_E3S, P_E3R}, {0}},     /* (Appendix N) */
    [PG_LFO1] = {"LFO1", 0, B_LFO, V_LFO, LWAVE4, {0}},
    [PG_LFO1_SET] = {"LFO1", "SETTINGS", B_LFO, V_LFO, {P_LRATE, P_LSYNC, P_LRETRIG, P_LPHASE}, {0}},
    [PG_LFO2] = {"LFO2", 0, B_LFO, V_LFO2, LWAVE4, {0}},
    [PG_LFO2_SET] = {"LFO2", "SETTINGS", B_LFO, V_LFO2, {P_L2RATE, P_L2SYNC, P_L2RETRIG, P_L2PHASE}, {0}},
    [PG_LFO3] = {"LFO3", 0, B_LFO, V_LFO3, LWAVE4, {0}},   /* (Appendix N; O: as LFO1 and LFO2) */
    [PG_LFO3_SET] = {"LFO3", "SETTINGS", B_LFO, V_LFO3, {P_L3RATE, P_L3SYNC, P_L3RETRIG, P_L3PHASE}, {0}},
    /* Appendix G: two pages for each oscillator (EDIT1/EDIT2: another window's when a long SEL opened them; SEL
     * since Appendix H); then the four oscillators' mix and tuning (EDIT) */
    [PG_EDIT1] = {"OSC1", "FUNCTION", B_SEL, V_CTX, {C_FUNC, C_ZOOM, C_X, C_Y}, {0}},
    [PG_EDIT2] = {"OSC1", "SETTINGS", B_SEL, V_CTX, {C_MORPH, C_MORPH2, C_EDGE, C_DETAIL}, {0}},
    [PG_EDIT3] = {"OSC2", "FUNCTION", B_SEL, V_OSC2, {C_FUNC, C_ZOOM, C_X, C_Y}, {0}},
    [PG_EDIT4] = {"OSC2", "SETTINGS", B_SEL, V_OSC2, {C_MORPH, C_MORPH2, C_EDGE, C_DETAIL}, {0}},
    [PG_EDIT5] = {"OSC3", "FUNCTION", B_SEL, V_OSC3, {C_FUNC, C_ZOOM, C_X, C_Y}, {0}},
    [PG_EDIT6] = {"OSC3", "SETTINGS", B_SEL, V_OSC3, {C_MORPH, C_MORPH2, C_EDGE, C_DETAIL}, {0}},
    /* Appendix H: LATCH and KEY LOCK went to ARP KEYS, VOICES is gone (always 8); the four slots' levels; the
     * slot's colour, the speaker and the CPU meter */
    [PG_GLO1] = {"GLO1", "GLOBAL", B_GLO, -1, {P_GSCALE, P_GROOT, P_TEMPO, P_SWING}, {0}},
    [PG_GLO2] = {"GLO2", "SLOTS", B_GLO, -1, {C_SLEV0, C_SLEV0 - 1, C_SLEV0 - 2, C_SLEV3}, {0}},
    [PG_GLO3] = {"GLO3", "COLOURS", B_GLO, -1, {C_GSLOT, C_COL1, C_COL2, P_SPEAKER}, {0}},
    /* Appendix J: the MIDI channel each slot listens on (ARP KEYS is gone: a long HOME latches, a long GLO turns the
     * scale and KEY LOCK on and off) */
    [PG_GLO4] = {"GLO4", "MIDI", B_GLO, -1, {P_MCH1, P_MCH2, P_MCH3, P_MCHD}, {0}},
    /* Appendix M: MIDI clock, CC, Program Change, and the tempo again (SEQ taps it here and on GLO1) */
    [PG_GLO5] = {"GLO5", "SYNC", B_GLO, -1, {P_MCLK, P_MCC, P_MPC, P_TEMPO}, {0}},
    /* Appendix S: the oscilloscope's own settings, over a larger scope */
    [PG_GLO6] = {"GLO6", "SCOPE", B_GLO, -1, {C_SC0, C_SC0 - 1, C_SC0 - 2, C_SC3}, {0}},
};
/* DRUMS' own pages (section 8.6): the kit (each track's values: TRACK picks it, as the last pad played does), the
 * sequencer's grid over the GROOVE window, its settings, and REC (a step of the track) */
static const page_t PG_DRM[7] = {
    {"EDIT1", "KIT", B_SEL, -1, {C_TRACK, P_DTUNE0, P_DDEC0, P_DTONE0}, {0}},
    {"EDIT2", "MIX", B_SEL, -1, {C_TRACK, P_DLEV0, P_DPAN0, P_DDRV0}, {0}},
    {"EDIT3", "SHAPE", B_SEL, -1, {C_TRACK, P_DSWP0, P_DBEND0, P_DSNAP0}, {0}},   /* (Appendix F) */
    {"EDIT4", "COLOR", B_SEL, -1, {C_TRACK, P_DNOIS0, P_DATK0, P_DVEL0}, {0}},
    {"SEQ", "SEQUENCE", B_SEQ, V_SEQ, {P_SSTEPS, P_SDIV, P_SDENS, P_SWING}, {0}},   /* (Appendix K: the whole */
    {"SEQ", "DRUM", B_SEQ, V_SEQ, {P_DFUNC0, C_DK3, C_DK4, C_DK5}, {0}},            /* sequence; a drum's, the
                                                                                       black keys pick it: V) */
    {"REC", "RECORD", B_REC, V_SEQ, {C_TRACK, C_RSTEP, C_DVAL, P_DROT0}, {0}},
};
/* (v3.1) each effect's page, shown on the FX1-FX4 place that holds it (the title the place's) */
static const page_t FXPG[FX_N] = {
    [FX_FILTER] = {"FX", "FILTER", B_FX, -1, {P_CUT, P_RES, P_DRIVE, P_FTYPE}, {0}},
    [FX_DELAY] = {"FX", "DELAY", B_FX, -1, {P_DTIME, P_DFB, P_DMIX, P_DSYNC}, {0}},
    [FX_CHORUS] = {"FX", "CHORUS", B_FX, -1, {P_CTYPE, P_CRATE, P_CDEPTH, P_CMIX}, {0}},
    [FX_DIST] = {"FX", "DIST", B_FX, -1, {P_XTYPE, P_XAMT, P_XTONE, P_XMIX}, {0}},      /* (Appendix H) */
    [FX_COMP] = {"FX", "COMP", B_FX, -1, {P_KAMT, P_KATK, P_KREL, P_KMIX}, {0}},
    [FX_REVERB] = {"FX", "REVERB", B_FX, -1, {P_RVSIZE, P_RVTONE, P_RVSEND, C_NONE}, {0}},
};
static int page_fx(int p)                /* (v3.1) the effect page p shows (FX1-FX4: its place's), else FX_NONE */
{
    return p >= PG_FX1 && p <= PG_FX4 ? pv(ES, P_FX1 + p - PG_FX1) % FX_N : FX_NONE;
}
static const page_t *pgp(int p);         /* page p as the edited slot's engine has it */
/* the button groups, in ring order */
static const struct { uint8_t button, first, n; } GROUP[] = {
    {B_HOME, PG_HOME, 4}, {B_SAVE, PG_SAVE, 1}, {B_ARP, PG_ARP, 3}, {B_SEQ, PG_SEQ, 5}, {B_REC, PG_REC, 1},
    {B_FX, PG_FXCH, 5}, {B_SEL, PG_EDIT1, 6}, {B_ENV, PG_ENV1, 3}, {B_LFO, PG_LFO1, 6}, {B_EDIT, PG_MTX, 1},
    {B_GLO, PG_GLO1, 6},
};
#define NGROUP ((int)(sizeof GROUP / sizeof GROUP[0]))
static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                       "PLAY", "REC", "OCT-", "OCT+"};
static const char *const VIEW_NAME[NVIEW] = {"OSC1", "LFO1", "LFO2", "ARP", "SEQ", "OSC2", "OSC3", "LFO3"};
static const char *view_name(int v) { return VIEW_NAME[v]; }
static const char *const SRC_NAME[NMS] = {"OFF", "ENV1", "ENV2", "LFO1", "LFO2", "ARP", "SEQ1", "SEQ2", "VEL", "KEY",
                                          "PRESS", "RAND", "WHEEL", "LFO3", "MOD1", "ENV3", "MOD2", "MOD3",
                                          "MOD4"};

#define LONG_MS 500u                     /* a button held this long: its long press (fires once, while held) */
#define SHOW_MS 1500u                    /* a turned value, large in the header */
#define LIT_MS 400u                      /* a turned value's footer cell, bright */
#define PRE_LOAD_MS 300u                 /* PRESET: the preset loads this long after the last detent */
#define WARN_MS 2000u                    /* PRESET on an edited slot: a turn within this of the warning goes ahead */
#define UNDO_MS 3000u                    /* RANDOMIZE: a long SEL within this undoes it */
#define REC_LATE 0.6f                    /* a key played this far into a step records on the next one */
#define SCOPE_N 1024u                    /* the scope's tap: the last samples of the mix (23 ms) */
#define SCOPE_Y 48                       /* the scope's top row in the main area, its height */
#define SCOPE_H 112
#define SC_X0 6                          /* the scope's screen, left and right edges (Appendix J) */
#define SC_X1 234
#define SC_BG RGB(4, 14, 8)              /* its colours: a dark green screen, the graticule, the phosphor */
#define SC_BEZEL RGB(40, 44, 48)
#define SC_GRID RGB(24, 64, 36)
#define SC_AXIS RGB(44, 110, 60)
#define SC_GHOST RGB(20, 80, 40)
#define SC_GLOW RGB(26, 110, 52)
#define SC_TRACE RGB(150, 255, 170)
#define SC_TEXT RGB(90, 170, 110)
static uint8_t cv_pass2;                 /* the main area's second half is being drawn (main_halves) */

static struct {
    uint8_t page;
    uint8_t edit_view;                   /* the window the EDIT pages edit: V_OSC, or the window EDIT came from */
    uint8_t redraw;                      /* bits: 1 top, 2 main, 4 footer */
    char msg[2][24];
    uint32_t msg_until;
    uint32_t keys, btn;
    uint8_t key_note[NKEYS];             /* the note each held key sent (its release sends the same) */
#define KEY_MUTED 255                    /* (v3) key_note: the key sent nothing (KEY LOCK, out of the key) */
    uint8_t key_slot[NKEYS];             /* ... to the slot it went to */
    uint32_t down_at[NB];                /* when each button went down */
    uint8_t long_done[NB];               /* its long press has fired (no short press at the release) */
    uint32_t enc_at[NE];                 /* each encoder's last detent (acceleration) */
    uint32_t last_input;                 /* the last input() */
    uint32_t turned_at[4];               /* each footer cell's last turn */
    int8_t shown;                        /* the control the header shows large (-1: none) */
    uint32_t shown_until;
    uint8_t rec_armed;                   /* record armed (a REC press; another disarms; not stored) */
    uint8_t remake;                      /* SAVE held at power-on: asking to remake presets 1..32 */
    uint8_t rndall;                      /* (Appendix N.5) ENV + GLO: asking to randomize every preset (PLAY: yes) */
    uint32_t key_eat;                    /* keys that answered it: nothing until they are let go */
    uint8_t sounding;                    /* bit s: slot s has a note on (the header's dots) */
    uint32_t last_anim;
    int32_t last_arp, last_seq, last_play;
    uint8_t pre_pending;                 /* PRESET turned: pre_target loads PRE_LOAD_MS after pre_at */
    uint8_t pre_target;
    uint32_t pre_at, warn_until;
    uint8_t sv_slot, sv_cur;             /* the SAVE page: the preset written to (1..64), the cursor (0..17) */
    char sv_name[PRE_NAME + 1];          /* ... and the name, padded with spaces */
    uint32_t rnd_at;                     /* RANDOMIZE's time (0: no undo) */
    uint32_t drnd_at;                    /* (Appendix S) the drum sequence's random draw's time (0: no undo) */
    uint8_t mini[64 * 40];               /* a 2-D function's overview, for the minimap */
    int16_t mini_func, mini_morph, mini_morph2;
    uint8_t mrow;                        /* the MATRIX page's row (0..15) */
    uint8_t mtop;                        /* (Appendix N) the first of the 8 rows it shows */
    uint8_t sg_cur, sg_top;              /* (Appendix T) the SONG page's entry (0..31); the first of those shown */
    uint8_t sl_place;                    /* (Appendix T.2) SEQ LIBRARY's SOURCE: 0..31 P01 .. P32, 32..47 S01 .. S16 */
    uint8_t sl_dst, sl_until;            /* (T.3) its DESTINATION (the same places) and UNTIL (<= sl_dst: that one alone) */
    uint32_t sl_arm;                     /* (T.3) K4 COPY's first turn: when (0: not asked); a second within SL_ARM_MS
                                            copies */
    uint8_t press;                       /* the held keys' pressure, as last sent (EV_PRESS) */
    uint32_t last_mod;                   /* the footer's modulation bars: last drawn */
    uint8_t rec_cur;                     /* the REC page's cursor: the step a key or NOTE writes (0..31) */
    uint8_t dtrack;                      /* DRUMS: the track the kit and REC pages edit (the last pad played) */
    uint8_t gslot;                       /* GLO3: the slot whose colours it picks (the edited one as it opens) */
    uint8_t osel;                        /* MIX2: the oscillator it edits, 0..2 */
    uint8_t fxsel;                       /* (v3) FX CHAIN: the place K2-K4 edit, 0..3 */
    uint8_t sgv_top;                     /* (v3) SEQ ALL SONGS: the first entry shown */
    int8_t lev_burst[4];                 /* (v3) a LEVEL knob's fast detents in a row (+ clockwise) */
    int16_t lev_from[4];                 /* ... the level before the movement began (a SOLO or MUTE puts it back) */
    uint32_t lev_at[4], lev_lock[4];     /* its last detent; until when a SOLO or MUTE holds it still */
    uint8_t rec_at[NKEYS];               /* a key recorded in real time: its step + 1 (0: none), for SUSTAIN at its release */
    uint8_t rec_from[NKEYS];             /* ... and the step playing when it was pressed */
    int32_t last_held;                   /* the ARP's pool as last drawn: its size and notes, hashed */
    int16_t scope_y[240];                /* the scope's trace as last drawn: each column's centre row */
    uint8_t scope_trig;                  /* the last trace stood on a note's period (0: free running) */
    uint8_t play_mask;                   /* (Appendix L) the slots whose sequences played before PLAY went down */
    int16_t scope_diff;                  /* how far the trace moved since the frame before (tenths of a row) */
    float scope_pk;                      /* the trace's scale: the recent peak (full scale 1) */
    uint32_t tap_t[5];                   /* (Appendix M) tap tempo: the last taps' times (ms) */
    uint8_t tap_n;
    uint8_t oct_dirty;                   /* the edited mark before it */
    uint8_t dpage;                       /* (Appendix N) DRUMS: the white keys show steps 17-32 (with more than 16) */
    int8_t oct_d;                        /* the last OCT press's octave step (0: none made), undone by OCT- + OCT+ */
    uint32_t oct_at;
    uint32_t active_at;                  /* the last key, button, knob or MIDI message, or sound (the screensaver) */
    int16_t ext_shown;                   /* the followed tempo as the header last showed it */
    float ext_applied;                   /* ... as the slots last took it (FX2's SYNC time) */
} fu;
static int16_t scope_l[SCOPE_N], scope_r[SCOPE_N];   /* the tap: L and R at 16 bits (Appendix S; before: (L + R) /
                                                       2), written by the render */
static volatile uint32_t scope_w;        /* samples written to it so far (the render's only; the screen reads) */
static volatile int8_t midi_ch[NSLOTS] = {0, 1, 2, 9};   /* GLO4 MIDI: each slot's channel, 0-based, -1 off (the main
                                                         * loop's; the render reads) */
/* (Appendix J) a slot's MIDI out channel: its GLO4 channel, so what is recorded plays back on the same slots; off
 * there: 1-3, 10 */
static uint32_t mch_out(int s) { return midi_ch[s] >= 0 ? (uint32_t)midi_ch[s] : eng(s) == ENG_DRUMS ? 9u : (uint32_t)s; }

/* (Appendix M) CCs and Program Changes, render -> main loop (they change values and load presets): slot << 24 |
 * kind << 16 (0 a CC, 1 a Program Change) | number << 8 | value */
#define CC_Q 32u
static volatile uint32_t cc_q[CC_Q];
static volatile uint32_t cc_qw, cc_qr;
static void cc_push(int s, uint32_t kind, uint32_t n, uint32_t v)
{
    uint32_t w = cc_qw;
    if (w - cc_qr >= CC_Q)
        return;
    cc_q[w % CC_Q] = (uint32_t)s << 24 | kind << 16 | n << 8 | v;
    cc_qw = w + 1u;
}

static void cc_out_param(int id, int x);
static void cc_out_win(int v, int c, const fr_view_t *w);
static void saver_start(uint32_t now);
static int saver_is_on(void);
static volatile uint8_t sv_mute;         /* (M.7) the output silenced (the render ramps to it; the scope still sees) */
static float sv_gain = 1.0f;             /* (the render's) the output's gain now */
static volatile uint8_t midi_seen;       /* bit s: a message came for slot s (the render sets, the main loop clears) */
static uint32_t midi_lit[NSLOTS];        /* plat_ms() until which slot s's light on GLO4 stays on */
static int8_t lfo_hist[SYN_NLFO][240];          /* (Appendix J) each LFO's value, a frame each (x127): a CHAOS LFO's trace */
static uint8_t lfo_hist_w;               /* the next place in it */

#define RD_TOP 1u
#define RD_MAIN 2u
#define RD_FOOT 4u
#define RD_ALL 7u

/* the slots' colours (section 8.1): slot 1's is THEME (a global value); the others' theme_x[] (the settings store
 * both). No two slots share one. */
static int slot_theme(int s) { return s == 0 ? glob[P_THEME] : theme_x[s]; }

static int theme_used(int t, int but)    /* another slot than but has colour t */
{
    int s;
    for (s = 0; s < NSLOTS; s++)
        if (s != but && slot_theme(s) == t)
            return 1;
    return 0;
}

static void themes_init(void)            /* slots 2.. without a colour of their own: the first not taken */
{
    int s, t;
    for (s = 1; s < NSLOTS; s++) {
        if (theme_x[s] < NTHEME && !theme_used(theme_x[s], s))
            continue;
        theme_x[s] = 0xFF;
        for (t = 0; t < NTHEME; t++)
            if (!theme_used(t, s)) {
                theme_x[s] = (uint8_t)t;
                break;
            }
    }
}

/* (Appendix K) each slot's two colours, of 32: COLOUR1 its values and curves (the palette's brightest), COLOUR2 its
 * secondary text; the three greys are every slot's. The first ten are the five themes' two (a slot's colours before
 * Appendix K: its theme's) */
#define NCOL 32
static const struct { const char *name; uint16_t rgb; } COL32[NCOL] = {
    {"FERN", RGB(80, 220, 120)}, {"MINT", RGB(150, 255, 175)}, {"AMBER", RGB(232, 136, 30)},
    {"GOLD", RGB(255, 184, 70)}, {"CYAN", RGB(60, 180, 235)}, {"SKY", RGB(150, 225, 255)},
    {"RED", RGB(232, 76, 60)}, {"CORAL", RGB(255, 132, 112)}, {"SILVER", RGB(196, 196, 202)},
    {"WHITE", RGB(236, 236, 240)}, {"YELLOW", RGB(250, 230, 60)}, {"LEMON", RGB(255, 250, 150)},
    {"LIME", RGB(170, 240, 60)}, {"OLIVE", RGB(170, 180, 70)}, {"FOREST", RGB(40, 170, 80)},
    {"TEAL", RGB(40, 200, 180)}, {"AQUA", RGB(110, 240, 220)}, {"ICE", RGB(200, 240, 255)},
    {"BLUE", RGB(80, 120, 245)}, {"INDIGO", RGB(120, 110, 255)}, {"VIOLET", RGB(170, 110, 255)},
    {"LILAC", RGB(210, 170, 255)}, {"PURPLE", RGB(200, 90, 230)}, {"MAGENTA", RGB(240, 70, 200)},
    {"PINK", RGB(255, 130, 190)}, {"ROSE", RGB(255, 175, 205)}, {"SCARLET", RGB(255, 45, 45)},
    {"ORANGE", RGB(255, 120, 30)}, {"PEACH", RGB(255, 190, 140)}, {"SAND", RGB(230, 210, 160)},
    {"TAN", RGB(210, 165, 115)}, {"BROWN", RGB(175, 115, 65)},
};

static void cols_init(void)              /* a slot without colours (older settings): its theme's */
{
    int s;
    for (s = 0; s < NSLOTS; s++)
        if (slot_col[s][0] >= NCOL || slot_col[s][1] >= NCOL) {
            int t = slot_theme(s) % NTHEME;
            slot_col[s][0] = (uint8_t)(2 * t + 1);
            slot_col[s][1] = (uint8_t)(2 * t);
        }
}

static uint16_t slot_c1(int s) { return COL32[slot_col[s][0] % NCOL].rgb; }

static void slot_palette(int s)          /* the screen in slot s's colours */
{
    palette_set((uint32_t)slot_theme(s));
    pal[3] = COL32[slot_col[s][1] % NCOL].rgb;
    pal[4] = slot_c1(s);
}

/* ------------------------------------------------------------- controls */
/* knob i's control on the page now: DRUMS' SEQ DRUM's K2-K4 follow the track's FUNCTION (Appendix K; V: K1 the
 * FUNCTION): a fractal's ZOOM, X and Y, EUCLID's HITS and ROTATE, RECORD's ROTATE alone */
static int page_ctl(int i)
{
    int c = pgp(fu.page)->ctl[i];
    if (c == C_DK3 || c == C_DK4 || c == C_DK5) {
        int f = pv(ES, P_DFUNC0 + fu.dtrack);
        if (c == C_DK3)
            return f == DF_RECORD ? C_NONE : P_DDENS0;
        if (c == C_DK4)
            return f >= DF_FRAC0 ? P_DX0 + fu.dtrack : P_DROT0;
        return f >= DF_FRAC0 ? P_DROT0 : C_NONE;
    }
    return c;
}

/* (Appendix V) a drum track's value v for id, kept to what its FUNCTION reads: EUCLID's HITS and a 2-D fractal's ZOOM
 * from 0 (a 1-D function's from -48: 8 cycles), RECORD's and EUCLID's ROTATE from 0 (a fractal's Y from -32) */
static int drum_lim(const slot_t *sl, int id, int v)
{
    int tr, f;
    if (id >= P_DDENS0 && id < P_DDENS0 + SYN_TRACKS) {
        tr = id - P_DDENS0;
        f = pv(sl, P_DFUNC0 + tr);
        if (f < DF_FRAC0 || fr_is2d(f - DF_FRAC0))
            return v < 0 ? 0 : v;
    } else if (id >= P_DROT0 && id < P_DROT0 + SYN_TRACKS) {
        tr = id - P_DROT0;
        if (pv(sl, P_DFUNC0 + tr) < DF_FRAC0)
            return v < 0 ? 0 : v;
    }
    return v;
}

static int page_view(int p)              /* the window page p shows (-1: none) */
{
    int v = pgp(p)->view;
    return v == V_CTX ? fu.edit_view : v;
}

static int ctl_param(int c)              /* the parameter a control edits now (RATE and TIME follow SYNC; a DRUMS kind:
                                            the track's) */
{
    if (P_IS_DRUM(c) && P_DTRACK(c) == 0)
        return c + fu.dtrack;
    if (c == P_OPIT1)                    /* MIX2: the chosen oscillator's */
        return P_OPIT[fu.osel & 3];
    if (c == P_ODET1)
        return P_ODET[fu.osel & 3];
    if (c == P_LRATE && pv(ES, P_LSYNC))
        return P_LDIV;
    if (c == P_L2RATE && pv(ES, P_L2SYNC))
        return P_L2DIV;
    if (c == P_L3RATE && pv(ES, P_L3SYNC))   /* (Appendix N) */
        return P_L3DIV;
    if (c == P_DTIME && pv(ES, P_DSYNC))
        return P_DDIV;
    return c;
}

/* the matrix's destinations (section 7.3): every registry value it may move, grouped in page order; a synced
 * division is moved through its RATE or TIME */
static uint16_t dst_list[NPARAM];
static int n_dst;

/* a registry value belongs to engine e (section 8.2; Appendix F): the oscillators, the layers, the string and the
 * attractor are FRACTAL's (slots 1-3); the tracks' values DRUMS', which has no ARP, melodic SEQ, REC or ENV values;
 * everything else every engine shares */
static int par_in_eng(int id, int e)
{
    const char *g = REG[id].page;
    if (P_IS_DRUM(id))
        return e == ENG_DRUMS;
    if (par_layer_page(g) || id == P_WARP)
        return e == ENG_FRACTAL;
    if (t_eq(g, "ARP") || t_eq(g, "SEQ") || t_eq(g, "REC") || t_eq(g, "ENV1") || t_eq(g, "ENV2"))
        return e != ENG_DRUMS;
    return 1;
}

static void dst_init(int e)              /* the destinations of engine e's slot */
{
    static const char *const ORDER[] = {"VOICE", "OSC1", "OSC2", "OSC3", "OSC4", "KICK", "SNARE", "CLAP", "C-HAT", "O-HAT", "TOM", "PERC", "FRACTAL",
                                        "LFO1", "LFO2", "LFO3", "ARP", "SEQ", "REC", "FILTER", "DELAY", "CHORUS", "REVERB", "ENV1", "ENV2",
                                        "HOME", "GLO1", "MATRIX"};
    int k, i;
    n_dst = 0;
    for (k = 0; k < (int)(sizeof ORDER / sizeof ORDER[0]); k++)
        for (i = 0; i < NPARAM; i++)
            if (REG[i].cls != MOD_NONE && t_eq(REG[i].page, ORDER[k]) && i != P_LDIV && i != P_L2DIV && i != P_L3DIV &&
                i != P_DDIV &&
                par_in_eng(i, e))
                dst_list[n_dst++] = (uint16_t)i;
}

static int dst_index(int id)             /* its place in dst_list (0 if it isn't one) */
{
    int k;
    for (k = 0; k < n_dst; k++)
        if (dst_list[k] == id)
            return k;
    return 0;
}

static const char *page_label(int id) { return REG[id].page; }   /* a value's page (the matrix's DEST) */

static void dst_label(int id, char *o)   /* "FX1:CUTOFF", "M3:DEPTH" */
{
    char t[8];
    o[0] = 0;
    if (id >= P_MD0 && id <= P_MDLAST) {
        t_cat(o, "M");
        t_int(t, id - P_MD0 + 1);
        t_cat(o, t);
        t_cat(o, ":DEPTH");
        return;
    }
    t_cat(o, page_label(id));
    t_cat(o, ":");
    t_cat(o, REG[id].name);
}

static int ctl_id(int c, int v)          /* the registry value a control shows (its matrix destination), or -1 */
{
    static const int8_t WF[] = {WF_ZOOM, WF_X, WF_Y, WF_FUNC, WF_MORPH, WF_DETAIL, WF_EDGE, WF_MORPH2};
    if (c >= 0)
        return ctl_param(c);
    if (c == C_OMODE)
        return P_OMOD[fu.osel & 3];
    if (IS_WIN(c) && v >= 0)
        return P_WIN(V_PW[v], WF[C_ZOOM - c]);
    return -1;
}

static const char *ctl_name(int i)
{
    int c = page_ctl(i), v = page_view(fu.page), f = v >= 0 ? ES->view[v].func : 0;
    const char *n;
    if (v >= 0 && (c == C_ZOOM || c == C_X || c == C_Y || c == C_DETAIL) &&
        (n = fr_ctl_name(f, c == C_ZOOM ? 0 : c == C_X ? 1 : c == C_Y ? 2 : 3)) != 0)
        return n;                        /* STRING's, CHAOS's and ETCHSKETCH's own names */
    if (v >= 0 && c == C_EDGE && f == FR_SKETCH)
        return "-";
    switch (c) {
    case C_ZOOM: return "ZOOM";
    case C_X: return "X";
    case C_Y: return "Y";
    case C_FUNC: return "FUNCTION";
    case C_MORPH:                        /* a basic shape's own names: WIDTH, SYNC, FOLD ... */
    case C_MORPH2:
        n = v >= 0 ? fr_morph_name(f, c == C_MORPH2) : 0;
        return n ? n : c == C_MORPH ? "MORPH" : "MORPH2";
    case C_DETAIL: return "DETAIL";
    case C_EDGE: return "EDGE";
    case C_OSC: return "OSC";
    case C_OMODE: return "MODE";
    case C_GSLOT: return "SLOT";
    case C_COL1: return "COLOUR1";
    case C_COL2: return "COLOUR2";
    case C_SC0: return "CHANNELS";
    case C_SC0 - 1: return "LISSAJOUS";
    case C_SC0 - 2: return "TIME";
    case C_SC3: return "GAIN";
    case C_FXN: return "PLACE";      /* (v3) FX CHAIN */
    case C_FXE: return "EFFECT";
    case C_FXMIX: return "DRY/WET";
    case C_FXON: return "ON";
    case C_MVOL: return "VOLUME";    /* (v3) HOME2's K4: the slot's */
    case C_SGTOP: return "SCROLL";   /* (v3) SEQ ALL SONGS */
    case C_SG_ENT: return "ENTRY";
    case C_SG_PRE: return "PRESET";
    case C_SG_BARS: return "BARS";
    case C_SG_SEQ: return "SEQ";
    case C_SL: return "SOURCE";
    case C_SL_DST: return "DEST";
    case C_SL_UNTIL: return "UNTIL";
    case C_SL_COPY: return "COPY";
    case C_SLEV0: return "SLOT 1";
    case C_SLEV0 - 1: return "SLOT 2";
    case C_SLEV0 - 2: return "SLOT 3";
    case C_SLEV3: return "SLOT 4";
    case C_SV_SLOT: return "SLOT";
    case C_SV_CUR: return "CURSOR";
    case C_SV_LET: return "LETTER";
    case C_SV_SPC: return "SPC/DEL";
    case C_MROW: return "ROW";
    case C_MSRC: return "SOURCE";
    case C_MDST: {                       /* "TO FX1": the page here, the value's name in the cell */
        static char t[16];
        int id = row_id(&ES->mtx[fu.mrow]);
        t[0] = 0;
        t_cat(t, "TO ");
        if (id >= P_MD0 && id <= P_MDLAST) {
            char u[4] = {'M', (char)('1' + id - P_MD0), 0, 0};
            t_cat(t, u);
        } else if (id < NPARAM) {
            t_cat(t, page_label(id));
        }
        return t;
    }
    case C_MDEP: return "DEPTH";
    case C_RSTEP: return "STEP";
    case C_RNOTE: return "NOTE";
    case C_TRACK: return "TRACK";
    case C_DVAL: return "VALUE";
    case C_SOON: return pgp(fu.page)->soon[i] ? pgp(fu.page)->soon[i] : "";
    case C_NONE: return "";
    }
    {
        int id = ctl_param(c);
        if (id >= P_DDENS0 && id < P_DDENS0 + SYN_TRACKS && pv(ES, P_DFUNC0 + id - P_DDENS0) == DF_EUCLID)
            return "HITS";               /* (Appendix K: a drum's K3 is EUCLID's HITS, a fractal's ZOOM) */
        if (id >= P_DROT0 && id < P_DROT0 + SYN_TRACKS && pv(ES, P_DFUNC0 + id - P_DROT0) >= DF_FRAC0)
            return "Y";                  /* (Appendix V: a fractal's ROTATE is its Y) */
        if (fu.page == PG_MIX1)          /* HOME2 LEVELS: the four oscillators' (Appendix K: no picture names them) */
            return i == 0 ? "OSC1" : i == 1 ? "OSC2" : "OSC3";
        return REG[id].name;
    }
}

static void note_text(int note, char *o)
{
    char t[6];
    o[0] = 0;
    t_cat(o, NOTE_NAME[((note % 12) + 12) % 12]);
    t_int(t, note / 12 - 1);
    t_cat(o, t);
}

static void ctl_value(int i, char *o)
{
    int c = page_ctl(i), v = page_view(fu.page);
    const fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    const pre_row_t *mr = &ES->mtx[fu.mrow];
    int is2d = w ? fr_is2d(w->func) : 0;
    o[0] = 0;
    if (IS_WIN(c) && !w)                 /* a window's control, and no window */
        return;
    if (IS_WIN(c) && c != C_FUNC && w->func == FR_SKETCH) {   /* ETCHSKETCH: the pen, never the bytes as numbers */
        if (c == C_ZOOM)
            t_int(o, w->detail % FR_SK_N + 1);
        else if (c == C_X)
            t_int(o, fr_sk_get(w, w->detail % FR_SK_N) - FR_SK_LV / 2);
        else if (c == C_Y)
            t_cat(o, w->rsv == 0 ? "STEPS" : w->rsv == 1 ? "LINES" : "CURVES");
        else if (c == C_DETAIL || c == C_MORPH || c == C_MORPH2)
            t_cat(o, "TURN");
        else
            t_cat(o, "--");
        return;
    }
    if (IS_WIN(c) && fr_is_live(w->func)) {   /* STRING, CHAOS: the values as the voice takes them */
        switch (c) {
        case C_ZOOM: t_cat(o, "--"); return;
        case C_X:
            t_fix(o, w->func == FR_STRING ? fr_str_pos(w) : fr_seed(w), 3, 0);
            return;
        case C_Y:
            t_cat(o, "X");
            t_fix(o + 1, fr_drive(w), 2, 0);
            return;
        case C_MORPH:
            if (w->func == FR_STRING) {
                t_fix(o, fr_str_decay(w), 1, 0);
                t_cat(o, "S");
                return;
            }
            break;
        case C_DETAIL:
            t_int(o, w->detail);
            t_cat(o, "%");
            return;
        }
    }
    switch (c) {
    case C_ZOOM:                         /* the magnification as a power of 2: 2^3.25 */
        t_cat(o, "2^");
        t_fix(o + 2, (float)w->zoom / (float)FR_ZOOM_PER_OCT, 2, 0);
        break;
    case C_X:
        if (is2d)                        /* the window's centre on the real axis */
            t_fix(o, fr_re_centre(w), 4, 0);
        else                             /* the centre's place in the period */
            t_fix(o, (float)(w->x >> 8) * (1.0f / 16777216.0f), 4, 0);
        break;
    case C_Y:
        if (is2d) {
            t_fix(o, w->y, 4, 0);
            t_cat(o, "I");
        } else {                         /* window heights, as a percentage */
            t_fix(o, w->y * 100.0f, 1, 1);
            t_cat(o, "%");
        }
        break;
    case C_FUNC:                         /* (the SEQ's: RECORD too, after the functions) */
        t_cat(o, v == V_SEQ && pv(ES, P_SSRC) ? "RECORD" : FR_SHORT[w->func]);
        break;
    case C_MORPH:
    case C_MORPH2:
        if (c == C_MORPH && w->func == FR_STAIRS) {   /* the shapes' counts as counts: steps, values, cycles */
            t_int(o, 2 + ((int)w->morph * 14 + 500) / 1000);
        } else if (c == C_MORPH && w->func == FR_NOISE) {
            t_int(o, (int32_t)fr_noise_segs(w));
        } else if (c == C_MORPH && w->func == FR_SAW) {
            t_cat(o, "X");
            t_fix(o + 1, 1.0f + 7.0f * (float)w->morph * 0.001f, 2, 0);
        } else {
            t_fix(o, (float)(c == C_MORPH ? w->morph : w->morph2) * 0.1f, 1, 0);
            t_cat(o, "%");
        }
        break;
    case C_DETAIL:                       /* octaves (1-D); the same tenths for 2-D; a basic shape has none */
        if (fr_is_basic(w->func))
            t_cat(o, "--");
        else
            t_fix(o, (float)w->detail * 0.1f, 1, 0);
        break;
    case C_EDGE:
        t_cat(o, is2d ? "--" : FR_EDGE_NAME[w->edge]);
        break;
    case C_GSLOT:
        t_int(o, fu.gslot + 1);
        break;
    case C_COL1:
    case C_COL2:
        t_cat(o, COL32[slot_col[fu.gslot][c == C_COL2] % NCOL].name);
        break;
    case C_SC0:
    case C_SC0 - 1:
    case C_SC0 - 2:
    case C_SC3:
        t_cat(o, SC_LIST[C_SC0 - c][sc_set[C_SC0 - c] % SC_N[C_SC0 - c]]);
        break;
    case C_SG_ENT:
        t_int(o, fu.sg_cur + 1);
        break;
    case C_SG_PRE:
        song_pre_text(song[ed_slot][fu.sg_cur % SONG_N].pre, o);
        break;
    case C_SG_BARS:
        if (song[ed_slot][fu.sg_cur % SONG_N].pre == SONG_END)
            t_cat(o, "--");
        else
            t_int(o, song[ed_slot][fu.sg_cur % SONG_N].bars);
        break;
    case C_SG_SEQ: {
        int k = fu.sg_cur % SONG_N;
        if (song_has_seq(song[ed_slot][k].pre))
            sq_text(sq_canon(song_seq[ed_slot][k], song_own(ed_slot, k)), o);
        else
            t_cat(o, "--");
        break;
    }
    case C_SL:                           /* (the slot's own preset's: OWN) */
        sq_text(sq_canon(SQ_P0 + fu.sl_place % (NPRESETS + SQ_N), ES->preset), o);
        break;
    case C_SL_DST:
        sl_label(fu.sl_dst % (NPRESETS + SQ_N), o);
        break;
    case C_SL_UNTIL:                     /* (the destination alone: --) */
        if (fu.sl_until > fu.sl_dst)
            sl_label(fu.sl_until % (NPRESETS + SQ_N), o);
        else
            t_cat(o, "--");
        break;
    case C_SL_COPY:
        t_cat(o, sl_armed(plat_ms()) ? "SURE?" : "COPY");
        break;
    case C_SLEV0:
    case C_SLEV0 - 1:
    case C_SLEV0 - 2:
    case C_SLEV3:
    case C_MVOL: {                       /* (v3) MUTE and SOLO shown instead of the level */
        int g = SLEV_OF(c);
        if (mute_mask >> g & 1u)
            t_cat(o, "MUTED");
        else if (solo_mask >> g & 1u)
            t_cat(o, "SOLO");
        else if (solo_mask)
            t_cat(o, "(SOLO)");
        else
            par_fmt(P_LEVEL, pv(&slot[g], P_LEVEL), o);
        break;
    }
    case C_FXN:                          /* (v3) FX CHAIN: the place; its effect, DRY/WET and ON */
        t_int(o, fu.fxsel + 1);
        break;
    case C_FXE:
    case C_FXMIX:
    case C_FXON: {
        int e = pv(ES, P_FX1 + fu.fxsel);
        if (c == C_FXE)
            t_cat(o, FX_NAME[e % FX_N]);
        else if (e == FX_NONE || (c == C_FXMIX && FX_MIX_ID[e] < 0))
            t_cat(o, "--");
        else if (c == C_FXMIX)
            par_fmt(FX_MIX_ID[e], pv(ES, FX_MIX_ID[e]), o);
        else
            t_cat(o, pv(ES, FX_ON_ID[e]) ? "ON" : "OFF");
        break;
    }
    case C_SGTOP:
        t_int(o, fu.sgv_top + 1);
        break;
    case C_SV_SLOT:                      /* (Appendix P: past 32, SYSEX) */
        if (fu.sv_slot > NPRESETS) {
            static const char *const SX[3] = {"SX SND", "SX SLOT", "SX ALL"};
            t_cat(o, SX[(fu.sv_slot - NPRESETS - 1) % 3]);
            break;
        }
        o[0] = (char)('0' + fu.sv_slot / 10);
        o[1] = (char)('0' + fu.sv_slot % 10);
        o[2] = 0;
        break;
    case C_SV_CUR:
        t_int(o, fu.sv_cur + 1);
        break;
    case C_SV_LET:
        o[0] = fu.sv_name[fu.sv_cur] == ' ' ? '_' : fu.sv_name[fu.sv_cur];
        o[1] = 0;
        break;
    case C_SV_SPC:
        t_cat(o, "+SPC -DEL");
        break;
    case C_MROW:
        t_int(o, fu.mrow + 1);
        break;
    case C_MSRC:
        t_cat(o, SRC_NAME[mr->src < NMS ? mr->src : 0]);
        break;
    case C_MDST: {
        int id = row_id(mr) < NPARAM ? row_id(mr) : P_PITCH;
        t_cat(o, id >= P_MD0 && id <= P_MDLAST ? "DEPTH" : REG[id].name);
        break;
    }
    case C_MDEP:
        par_fmt(P_MD0, mr->depth, o);
        break;
    case C_RSTEP:
        t_int(o, fu.rec_cur + 1);
        break;
    case C_RNOTE: {
        int r = rec_eff(ES, fu.rec_cur);
        if (r >= REC_NOTE0)
            note_text(r, o);
        else
            t_cat(o, rec_kind(r));
        break;
    }
    case C_TRACK:
        t_cat(o, SYN_TRACK_NAME[fu.dtrack]);
        break;
    case C_DVAL: {
        static const char *const DV[3] = {"OFF", "HIT", "ACCENT"};
        t_cat(o, DV[syn_drum[fu.dtrack][fu.rec_cur % SYN_MAX_STEPS] % 3u]);
        break;
    }
    case C_OSC:
        t_cat(o, VIEW_NAME[V_OSCN[fu.osel & 3]]);
        break;
    case C_OMODE:
        t_cat(o, fu.osel & 3 ? SYN_OM_NAME[pv(ES, P_OMOD[fu.osel & 3]) % OM_N] : "--");
        break;
    case C_SOON:
        t_cat(o, "--");
        break;
    case C_NONE:
        break;
    default: {
        int id = ctl_param(c);
        if (id >= P_DDENS0 && id < P_DDENS0 + SYN_TRACKS && pv(ES, P_DFUNC0 + id - P_DDENS0) == DF_EUCLID) {
            char u[8];                   /* (Appendix K: EUCLID's HITS as hits of the steps) */
            t_int(o, drum_hits(ES, id - P_DDENS0));
            t_cat(o, "/");
            t_int(u, drum_steps(ES));
            t_cat(o, u);
            break;
        }
        par_fmt(id, pv(ES, id), o);
        if (id == P_DDIV) {              /* longer than the delay holds: halved, and marked */
            int h;
            sync_time(ed_slot, pv(ES, id), tempo_now(), &h);
            if (h)
                t_cat(o, h == 1 ? " HALF" : h == 2 ? " QTR" : " /8");
        }
    }
    }
}

/* -------------------------------------------------------------- messages */
void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        fu.msg[0][i] = a[i];
    fu.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        fu.msg[1][i] = b[i];
    fu.msg[1][i] = 0;
    fu.msg_until = plat_ms() + 1300u;
    fu.shown = -1;
    fu.redraw |= RD_TOP;
    if (ann_on()) {
        t[0] = 0;
        t_cat(t, fu.msg[0]);
        if (fu.msg[1][0]) {
            t_cat(t, " ");
            t_cat(t, fu.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}
