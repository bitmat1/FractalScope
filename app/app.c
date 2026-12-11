/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the app. A window onto a fractal function is the oscillator's waveform; the LFO, the arpeggiator and the
 * sequencer each have a window of their own; a scale keeps what they generate in key.
 *
 * K1 ZOOM, K2 X (left / right), K3 Y (up / down), K4 FUNCTION on every fractal page; SELECT MORPH, ALGO DETAIL,
 * PRESET EDGE. Part of fm1-base's unity build (device/unity.c, host/plat_host.c): the platform (gfx.c, announce.c,
 * lib/touch.c) is in scope. The DSP (the dsp directory) is compiled apart at -O2 (fm1.toml o2).
 *
 * Everything a sound is lives in a slot (slot_t here, syn_par[]/syn_pat[] in the engine): NSLOTS running instruments,
 * one of them edited (ed_slot). v1 has one (NSLOTS 1); docs/PLAN-V2.md phase 7 makes it 4. */
#include "dsp/fmath.h"
#include "dsp/fractal.h"
#include "dsp/music.h"
#include "dsp/synth.h"
#include "params.h"
#include "params.c"                      /* (the unity build: fm1-base compiles app.c alone) */
#include "presets.h"
#include "presets.c"

/* =================================================================== slots */
/* the windows (V_LFO .. V_SEQ and V_LFO3: the small ones; Appendix O appends LFO3's) */
enum { V_OSC, V_LFO, V_LFO2, V_ARP, V_SEQ, V_OSC2, V_OSC3, V_OSC4, V_LFO3, NVIEW };
static const uint8_t V_PW[NVIEW] = {PW_OSC, PW_LFO1, PW_LFO2, PW_ARP, PW_SEQ, PW_OSC2, PW_OSC3, PW_OSC4,
                                    PW_LFO3};   /* each one's place in a preset */
static const uint8_t V_OSCN[SYN_OSC] = {V_OSC, V_OSC2, V_OSC3, V_OSC4};   /* OSC1 .. OSC4's windows */
static int is_osc(int v) { return v == V_OSC || (v >= V_OSC2 && v <= V_OSC4); }
static int is_lfo(int v) { return v == V_LFO || v == V_LFO2 || v == V_LFO3; }
static int lfo_of(int v) { return v == V_LFO3 ? 2 : v - V_LFO; }   /* an LFO window's LFO: 0 .. 2 */
static int small_of(int v) { return v == V_LFO3 ? 4 : v - V_LFO; }   /* a small window's place (wr[], fz_sunf) */
static int osc_of(int v) { return v == V_OSC ? 0 : v - V_OSC2 + 1; }   /* the render's oscillator: 0 .. 3 */

/* A window as built (docs/PLAN-V2.md section 6.11): the view its cached unfolded values hold, and the placement in use.
 * Three ways to follow a change: re-finish (only Y or EDGE of a 1-D function: no evaluation), slide (X by whole sample
 * spacings: only the new points), or a full build. While a slide moves it the placement is held (no level pumping);
 * a full build 500 ms after the movement measures again. */
typedef struct {
    fr_view_t have;                      /* the view the cache (and what was published) holds */
    fr_norm_t nm;                        /* the placement in use */
    uint8_t valid;                       /* the cache holds have */
    uint8_t held;                        /* nm is from an earlier full build: a slide moved the window since */
    uint32_t fast_at;                    /* plat_ms() of the last slide, or of a change too small to show (0: none) */
} win_t;

typedef struct {                         /* a window as built and shown */
    win_t win;
    fr_ctx_t ctx;                        /* as last prepared (win.have) */
    fr_cols_t cols;                      /* what it shows */
} wrt_t;
#define NSMALL 5                         /* the small windows: V_LFO .. V_SEQ, V_LFO3 */
#define NHYB 3                           /* slots 1-3 run FRACTAL (Appendix F): each its OSC1 .. OSC4 windows */

/* the main loop's own matrix destinations that are not windows: lists and steps (section 7.4, class S) */
static const uint16_t DISC[] = {P_FTYPE, P_ADIV, P_ASTEPS, P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS, P_SCALE, P_ROOT,
                               P_LDIV, P_L2DIV, P_DDIV, P_L3DIV};
#define NDISC ((int)(sizeof DISC / sizeof DISC[0]))

typedef struct {
    int16_t val[NPARAM];                 /* the preset's values by registry ID (SC_GLOBAL ones: glob[] instead) */
    fr_view_t view[NVIEW];               /* its fractal windows, as edited */
    pre_row_t mtx[PRE_ROWS];             /* the matrix rows */
    pre_step_t rec[PRE_STEPS];           /* the recorded steps (phase 5) */
    uint8_t dirty;                       /* changed since the last save: SAVE is lit, the header shows "*" */
    uint8_t preset;                      /* 1..64: the preset it holds */
    char name[PRE_NAME + 1];
    /* the windows as evaluated */
    fr_view_t want[NVIEW];               /* each window with the matrix's offsets this frame (= view without them) */
    wrt_t wr[NSMALL];                    /* LFO1, LFO2, ARP, SEQ, LFO3 as built (the oscillators': osc_rt) */
    uint8_t vdirty[NVIEW];               /* build the window again in full (a preset loaded, its steps changed) */
    float arp_v[SYN_MAX_STEPS];          /* the arpeggiator's step values, for the screen */
    int16_t disc[NDISC];                 /* DISC's values with the matrix's offsets (= the values without them) */
    uint8_t xmod[NVIEW];                 /* a row moves the window's X (its slides snap to whole samples) */
} slot_t;
static slot_t slot[NSLOTS] PLAT_POOL;   /* (the pool: 4 x ~10 KB, docs/PLAN-V2.md section 10) */
static wrt_t osc_rt[NHYB][SYN_OSC] PLAT_POOL;   /* slots 1-3's oscillators as built (Appendix G: the pool) */
static int slot_of(const slot_t *s);
static int hyb(int si) { return si < NHYB && SYN_ENGINE[si] == ENG_FRACTAL; }   /* a FRACTAL slot (1-3) */
/* an oscillator window (mip-mapped, 512 points: synth.h SYN_TABLE) */
static int big(const slot_t *s, int v) { return is_osc(v) && hyb(slot_of(s)); }
static wrt_t *wrt(slot_t *s, int v)
{
    return is_osc(v) ? &osc_rt[hyb(slot_of(s)) ? slot_of(s) : 0][osc_of(v)] : &s->wr[small_of(v)];
}
static win_t *wwin(slot_t *s, int v) { return &wrt(s, v)->win; }
static fr_ctx_t *wctx(slot_t *s, int v) { return &wrt(s, v)->ctx; }
static fr_cols_t *wcols(slot_t *s, int v) { return &wrt(s, v)->cols; }
static int eng(int si) { return SYN_ENGINE[si]; }
static int has_view(int si, int v) { return !is_osc(v) || hyb(si); }   /* (the oscillators: slots 1-3's) */
static int16_t glob[NPARAM];             /* the global values (scope SC_GLOBAL) by registry ID */
static uint8_t ed_slot;                  /* the slot the keys, knobs and screen are on */
#define ES (&slot[ed_slot])

static int pv(const slot_t *s, int id)
{
    if (REG[id].scope == SC_GLOBAL)
        return glob[id];
    if ((id == P_SCALE || id == P_ROOT) && s->val[P_ENGINE] != ENG_DRUMS)   /* (Appendix K: GLO1's, slots 1-3) */
        return glob[id == P_SCALE ? P_GSCALE : P_GROOT];
    return s->val[id];
}

static void pset(slot_t *s, int id, int v)
{
    if (REG[id].scope == SC_GLOBAL)
        glob[id] = (int16_t)v;
    else
        s->val[id] = (int16_t)v;
}

static int slot_of(const slot_t *s) { return (int)(s - slot); }   /* (declared above) */

/* (Appendix M) the tempo everything timed by it follows: GLO1's, or with CLOCK on FOLLOW the one measured from the
 * other device's ticks (once there is one) */
static float tempo_now(void)
{
    return glob[P_MCLK] == CLK_FOLLOW && syn_ext.bpm > 0.0f ? syn_ext.bpm : (float)glob[P_TEMPO];
}

static void tempo_text(char *o)          /* the tempo as the header and GLO1 show it: "120", "EXT 124", "EXT ---" */
{
    o[0] = 0;
    if (glob[P_MCLK] == CLK_FOLLOW) {
        t_cat(o, "EXT ");
        if (syn_ext.alive && syn_ext.bpm > 0.0f)
            t_int(o + 4, (int)(syn_ext.bpm + 0.5f));
        else
            t_cat(o, "---");
    } else {
        t_int(o, glob[P_TEMPO]);
    }
}

static int pd(const slot_t *s, int id)   /* a DISC value as the matrix moves it (its stored value elsewhere) */
{
    int k;
    for (k = 0; k < NDISC; k++)
        if (DISC[k] == id)
            return s->disc[k];
    return pv(s, id);
}

static void disc_init(slot_t *s)         /* DISC as stored (until mod_frame moves them) */
{
    int k;
    for (k = 0; k < NDISC; k++)
        s->disc[k] = (int16_t)pv(s, DISC[k]);
}

static int scale_eff(const slot_t *s)    /* the scale in use: with the scale off (GLO long press), CHROMATIC */
{
    return pv(s, P_SCALE_ON) ? pd(s, P_SCALE) : 0;
}

/* Each slot its 32 presets (Appendix F): 8 bank objects each (bank_obj). A preset says which engine it is for
 * (P_ENGINE); a slot loads only its own engine's. */
#define NALLPRE (NSLOTS * NPRESETS)

static void name_set(slot_t *s, const char *n)
{
    int i;
    for (i = 0; i < PRE_NAME && n[i]; i++)
        s->name[i] = n[i];
    s->name[i] = 0;
}

/* The CPU meter (docs/PLAN-V2.md section 11): app_render's time as a share of the block's own length (256 frames =
 * 5.8 ms), from plat_ticks24 (24 ticks a microsecond). Written by the render, read by the screen: single words. */
static volatile float cpu_avg;           /* 0..1+, smoothed over about 0.2 s */
static volatile float cpu_peak;          /* the most of the last whole second */
static float cpu_win;                    /* (the render's: the most so far this second, and its frames) */
static uint32_t cpu_win_n;
static int32_t pct(float f) { return (int32_t)(f * 100.0f + 0.5f); }   /* a load in whole % */
static uint32_t over_run;                /* (Appendix W) blocks running over 90 % (app_overload; app_render clears it) */
static uint32_t shed_gap = 8u;           /* blocks since the last shed */

/* (Appendix W) The worst block: what the render did in it (synth.h syn_blk_t) and what the main loop was doing when
 * the audio interrupt came (ml_at, set by app_frame as it goes). A block that the main loop's work makes slower (the
 * flash cache's misses: the render's code pushed out of the cache) shows up as hot blocks under one stage more than
 * the others. Kept over windows of 10 s (GLO3 shows the last whole one, or the one under way if it is worse) and
 * since the start (the debug stats' bytes). Written by the render, read by the screen: a torn read is a wrong
 * number for a moment, nothing worse. */
enum { ML_IDLE, ML_INPUT, ML_MATRIX, ML_TABLES, ML_DRAW, ML_STORE, ML_SYSEX, ML_OTHER, ML_SAVER, ML_N };
static const char *const ML_NAME[ML_N] = {"IDLE", "INPUT", "MATRIX", "TABLES", "DRAW", "STORE", "SYSEX", "OTHER",
                                          "SAVER"};
static volatile uint8_t ml_at;           /* ML_*: what the main loop is doing now (IDLE: outside app_frame) */
#define HOT_LOAD 0.8f                    /* a hot block: over 80 % of its time */
#define WORST_WIN 441000u                /* a window: 10 s of frames */
typedef struct {
    float load;                          /* the worst block's time, of its own length (1: 5.8 ms) */
    syn_blk_t b;                         /* what the render did in it */
    uint8_t ml, page;                    /* the main loop's stage then (ML_*), the page open */
    uint16_t hot[ML_N];                  /* the hot blocks in the window, by the main loop's stage */
} worst_t;
static worst_t worst_cur, worst_last;    /* the window under way, the last whole one */
static worst_t worst_ever;               /* since the start (its hot[]: every hot block, saturating) */
static worst_t worst_sec, worst_sec_last;   /* the second under way, the last whole one (SysEx PERF: a line a second) */
static volatile uint32_t worst_sec_n;    /* whole seconds so far: a new worst_sec_last each time it moves on */
/* (Appendix W) the profile: each part's time (synth.h SYN_PR_*, then the app's own: MIDI in, the scope's tap, the
 * mute) as a share of the block, its average and most over a second; and each main-loop stage's blocks and their
 * average load, so a stage that slows the render shows as a higher average than the others' */
#define PR_APP SYN_PR_N                  /* app_render's own part: the rest of the block's time */
#define PR_N (SYN_PR_N + 1)
static const char *const PR_NAME[PR_N] = {"START", "CONTROL", "VOICES", "DRUMS", "FX1", "FX2", "FX3", "FX4", "REVERB",
                                          "OUTPUT", "APP"};
typedef struct {
    float avg[PR_N], max[PR_N];          /* each part's average and most, of a block's length (1: 5.8 ms) */
    uint16_t st_n[ML_N];                 /* each main-loop stage's blocks */
    float st_avg[ML_N];                  /* ... and their average load */
} prof_t;
static prof_t prof_last;                 /* the last whole second's (the render writes it once a second) */
static float pr_sum[PR_N], pr_max[PR_N], st_sum[ML_N];   /* (the render's: the second under way) */
static uint16_t st_cnt[ML_N];
static uint32_t pr_blocks;
static uint32_t worst_n;                 /* the frames in the window under way */

static void worst_note(worst_t *w, float load, uint8_t ml, uint8_t page)   /* (the render) a block into a record */
{
    if (load > HOT_LOAD && w->hot[ml] < 0xFFFFu)
        w->hot[ml]++;
    if (load > w->load) {
        w->load = load;
        w->b = syn_blk;
        w->ml = ml;
        w->page = page;
    }
}

/* ================================================================ settings */
/* "FRC2" (object 0, v1's number): what the instrument keeps apart from its presets: the global values, each slot's
 * preset and colour, the edited slot, and whether the factory banks were made. v1 (and v2's phases 0-1) stored the
 * sound itself here as "FRC1": that object loads into slot 1 (settings_load) and stays until that sound is saved or
 * another preset replaces it in slot 1, so a power cut before then loses nothing. */
#define SET_MAGIC 0x32435246u            /* "FRC2" */
/* ETCHSKETCH kept (Appendix J): a window's drawing as it was when its FUNCTION turned to another, brought back when it
 * turns to ETCHSKETCH again; per slot and window, in the settings (so it outlasts a power cut, not a preset) */
typedef struct {
    uint8_t has, pen, smooth, rsv;       /* has: a drawing kept; the pen's column; SMOOTH (fr_view_t detail, rsv) */
    uint8_t pts[16];                     /* the drawing: fr_view_t's first 16 bytes */
} sk_keep_t;
static sk_keep_t sk_keep[NSLOTS][NVIEW];
#define SET_NSK 8                        /* the windows whose drawings the settings keep (not LFO3's: Appendix O) */
/* (Appendix T) SONG: each slot's chain of presets, each played for a number of bars (4 beats each), kept in the
 * settings. An entry's pre: SONG_END (the song ends there and plays again from entry 1), SONG_REST (its bars
 * silent: the preset stays, its sequence steps silently) or SONG_PRE + the preset - 1 */
#define SONG_N 32                        /* entries a song */
#define SONG_BARS 64                     /* an entry's most bars */
enum { SONG_END, SONG_REST, SONG_PRE };
typedef struct { uint8_t pre, bars; } song_ent_t;
static song_ent_t song[NSLOTS][SONG_N];
static uint8_t song_on[NSLOTS];          /* the slot's sequence follows its song (a long SEQ on SEQ SONG) */
#define SONG_SAME (SONG_PRE + NPRESETS)  /* (Appendix T.2) an entry's pre: the sound already loaded, kept */
/* (Appendix T.2) a sequence apart from its sound: the recorded steps, the SEQ window and the sequence's values
 * (sq_ids: the engine's). A song entry's sequence (song_seq) and the slot's own now (sq_cur): SQ_OWN (its preset's),
 * SQ_P0 + n - 1 (preset n's) or SQ_S0 + n - 1 (the library's place n, kept in OBJ_SEQ0/OBJ_SEQ0 + 1) */
#define SQ_N 16                          /* the library's places a slot */
enum { SQ_OWN = 0, SQ_P0 = 1, SQ_S0 = SQ_P0 + NPRESETS, SQ_END = SQ_S0 + SQ_N };
#define SQ_NV 35                         /* values a sequence keeps (DRUMS': 35; FRACTAL's: 7) */
typedef struct {                         /* a sequence as kept: 119 bytes (an empty library place: v[0], STEPS, 0) */
    pre_step_t rec[PRE_STEPS];
    uint8_t view[PRE_VIEW_B];            /* the SEQ window (fr_view_t) */
    uint8_t v[SQ_NV];                    /* sq_ids' values (each 0..127) */
} sq_rec_t;
_Static_assert(sizeof(sq_rec_t) == 119, "a sequence: 119 bytes");
typedef struct {                         /* a library object: two slots' 16 places (3,816 of 3,840 bytes) */
    uint32_t magic;
    uint16_t size, count;                /* bytes stored; places (2 x SQ_N) */
    sq_rec_t r[2][SQ_N];
} sq_bank_t;
#define SQ_MAGIC 0x31515246u             /* "FRQ1" */
static uint8_t song_seq[NSLOTS][SONG_N]; /* each entry's sequence (SQ_*) */
static uint8_t sq_cur[NSLOTS];           /* the sequence each slot's working copy has (SQ_*: SQ_OWN after a preset
                                            loads; edits don't change it) */
static struct {                          /* a song as it plays (main loop) */
    int32_t next;                        /* the bar, from the sequence's start, at which the next entry begins */
    uint32_t gen;                        /* the render's song_gen as last seen */
    uint8_t ent;                         /* the entry playing (or about to: its preset loaded, EV_SEQ_AT sent) */
    uint8_t run;                         /* following the sequence (0: find the entry from where it is) */
    uint8_t rest;                        /* a REST entry: the sequence silent (slot_apply's seq_on) */
} sg[NSLOTS];
typedef struct {
    uint32_t magic;
    uint16_t size, nparam;               /* bytes stored; values in g[] */
    uint8_t preset[4];                   /* each slot's preset, 1..64 */
    uint8_t theme[4];                    /* slots 2..4's colours (slot 1's is THEME, a global value) */
    uint8_t ed_slot, banks_made;
    uint8_t gen, rsv;                    /* gen: SET_GEN when written (older: 0) */
    int16_t g[SET_NG];                   /* the global values by registry ID (the others 0; Appendix N's IDs are
                                            all a preset's: SET_NG, the IDs before them) */
    sk_keep_t sk[NSLOTS][SET_NSK];       /* (Appendix J) each slot's last drawing on each window (an older object
                                          * ends before it: none kept) */
    uint8_t col[NSLOTS][2];              /* (Appendix K) each slot's COLOUR1 and COLOUR2 (older: its theme's) */
    uint8_t scope[4];                    /* (Appendix S) GLO6 SCOPE: CHANNELS, LISSAJOUS, TIME, GAIN (older: none,
                                            all 0) */
    uint8_t song_on[4];                  /* (Appendix T) each slot's SONG on; its song (older: none, all END) */
    song_ent_t song[NSLOTS][SONG_N];
    uint8_t song_seq[NSLOTS][SONG_N];    /* (Appendix T.2) each entry's sequence (older: none, all OWN) */
} fz_settings_t;
#define SET_HEAD ((uint32_t)__builtin_offsetof(fz_settings_t, g))
#define SET_SK ((uint32_t)__builtin_offsetof(fz_settings_t, sk))
#define SET_COL ((uint32_t)__builtin_offsetof(fz_settings_t, col))
#define SET_SCO ((uint32_t)__builtin_offsetof(fz_settings_t, scope))   /* (Appendix K's objects end here) */
#define SET_SONG ((uint32_t)__builtin_offsetof(fz_settings_t, song_on))   /* (Appendix S's objects end here) */
#define SET_SQ ((uint32_t)__builtin_offsetof(fz_settings_t, song_seq))    /* (Appendix T's end here) */
#define SET_SIZE ((uint32_t)(SET_SQ + NSLOTS * SONG_N))   /* (the bytes written: none of the padding after) */
#define SET_GEN 4u                       /* 4 (Appendix M.5): FX6's SIZE and TONE at IDs 231 and 232 (reset).
                                            3 (Appendix M): GLO5 SYNC's IDs hold CLOCK, CC and PROGRAM (before:
                                            Appendix F's layer levels, reset to their defaults as an older object loads).
                                            2 (Appendix K): GLO1's SCALE and ROOT are globals (before: slot 1's preset's,
                                            copied as an older object loads), the slots' colours (col).
                                            1 (Appendix J): GLO4 MIDI's IDs hold channels (before: Appendix I's OUT TEST
                                            and Appendix F's FEED, reset to their defaults as an older object loads) */
#define SET_WAIT_MS 2000u                /* a global or a slot's preset changed: written this long after */

#define V1_MAGIC 0x31435246u             /* "FRC1": v1's and phases 0-1's: the sound and the globals */
typedef struct {
    uint32_t magic;
    uint16_t size, nparam;               /* bytes stored; values stored (v1: 35; phase 1: 46) */
    uint8_t view[4][16];                 /* OSC, LFO1, ARP, SEQ: v1's 16-byte fr_view_t (pre_view_v1 converts) */
    int16_t p[NPARAM];                   /* by registry ID: the first nparam */
} fz_v1set_t;
#define V1_HEAD ((uint32_t)__builtin_offsetof(fz_v1set_t, p))

static uint8_t theme_x[NSLOTS];          /* slots 2..'s colours (section 8.1) */
static uint8_t slot_col[NSLOTS][2];      /* (Appendix K) COL32 indexes: COLOUR1, COLOUR2 (the settings store them) */
/* (Appendix S) GLO6 SCOPE's settings (the settings store them): CHANNELS L+R or L/R (each its own half and colour),
 * LISSAJOUS (L across, R a quarter of the note's period later up), TIME (AUTO: 2 cycles of a held note, else 1 ms a
 * division; cycles; ms a division) and GAIN (AUTO: the recent peak fills it; or fixed) */
enum { SC_CHAN, SC_XY, SC_TIME, SC_GAIN };
static uint8_t sc_set[4];
static const uint8_t SC_N[4] = {2, 2, 6, 5};
static const char *const SC_LIST[4][6] = {{"L+R", "L/R"}, {"OFF", "ON"},
                                          {"AUTO", "1 CYCLE", "4 CYCLES", "0.5 MS", "1 MS", "2 MS"},
                                          {"AUTO", "0 DB", "+6 DB", "+12 DB", "+24 DB"}};
static uint8_t banks_made;               /* the first run wrote the 16 banks */
static uint8_t migrated;                 /* slot 1 holds the FRC1 sound, not saved as a preset yet */
static uint8_t first_run;                /* no banks: app_ui_init makes them */
static uint8_t gscale_from;              /* settings older than SET_GEN 2: GLO1's scale from slot 1's preset */
static uint8_t bu_held;                  /* a backup streams: no saving (app_backup_hold) */
static uint32_t set_due;                 /* plat_ms() when the settings are to be written; 0: nothing to write */

static int view_bad(const fr_view_t *w)
{
    if (w->func == FR_SKETCH)            /* (its first 16 bytes are the drawing: any value is a drawing) */
        return w->edge >= FR_NEDGE || w->detail >= FR_SK_N || w->rsv > 2;
    return w->func >= FR_NFUNC || w->edge >= FR_NEDGE || w->detail > FR_DETAIL_MAX || w->morph > FR_MORPH_MAX ||
           w->morph2 > FR_MORPH_MAX || w->zoom < FR_ZOOM_LO ||
           w->zoom > fr_zoom_max(w->func) || !(w->y == w->y) || w->y > 8.0f || w->y < -8.0f;
}

static void view_default(slot_t *s, int v) { pre_view_default(&s->view[v], V_PW[v]); }
/* (Appendix N.5) the least ZOOM of window v: an LFO's, ARP's or SEQ's basic shape out to 8 cycles; an oscillator's 0
 * (more cycles in a table would only be octaves up) */
static int zoom_lo(int v, int func) { return is_osc(v) ? 0 : fr_zoom_min(func); }

static void slot_defaults(slot_t *s)
{
    int i;
    for (i = 0; i < NVIEW; i++)
        view_default(s, i);
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope != SC_GLOBAL)
            s->val[i] = REG[i].def;
    __builtin_memset(s->mtx, 0, sizeof s->mtx);
    __builtin_memset(s->rec, 0, sizeof s->rec);
}

static void glob_defaults(void)
{
    int i;
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_GLOBAL)
            glob[i] = REG[i].def;
}

static void slot_sanitise(slot_t *s)
{
    int i;
    for (i = 0; i < NVIEW; i++)          /* (a live function: an oscillator's only) */
        if (view_bad(&s->view[i]) || (!is_osc(i) && s->view[i].func >= FR_NWIN &&
                                      !(is_lfo(i) && s->view[i].func == FR_CHAOS)))   /* (an LFO's CHAOS: yes) */
            view_default(s, i);
    for (i = 0; i < NPARAM; i++)
        if (pv(s, i) < REG[i].lo || pv(s, i) > REG[i].hi)
            pset(s, i, REG[i].def);
    s->val[P_ENGINE] = (int16_t)eng(slot_of(s));   /* (what it is saved as) */
    for (i = 0; i < PRE_ROWS; i++)
        if (s->mtx[i].src >= NMS || s->mtx[i].depth < -100 || s->mtx[i].depth > 100 ||
            (s->mtx[i].dst_lo | s->mtx[i].dst_hi << 8) >= NPARAM)
            s->mtx[i].src = MS_OFF;
}

/* (Appendix T) the settings are read and written through fz_io (the bank buffer, never kept across frames): no
 * buffer of their own */
typedef union { fz_settings_t s; fz_v1set_t v; } fz_setio_t;
_Static_assert(sizeof(fz_setio_t) <= PLAT_STORE_MAX, "the settings fit an object");
#define SETIO (*(fz_setio_t *)(void *)fz_io)
extern uint8_t fz_io[PLAT_STORE_MAX];

static void settings_load(void)
{
#define u SETIO
    int i, s, n;
    glob_defaults();
    for (s = 0; s < NSLOTS; s++) {
        slot_defaults(&slot[s]);
        slot[s].preset = 1;              /* (each its engine's first) */
        slot[s].dirty = 0;
        name_set(&slot[s], "INIT");
        theme_x[s] = 0xFF;               /* (themes_init gives them colours) */
        slot_col[s][0] = slot_col[s][1] = 0xFF;   /* (cols_init: their theme's) */
    }
    ed_slot = 0;
    banks_made = migrated = 0;
    for (s = 0; s < NSLOTS; s++) {       /* (Appendix T) no song: every entry END, 4 bars */
        song_on[s] = 0;
        sg[s].run = sg[s].rest = 0;
        for (i = 0; i < SONG_N; i++) {
            song[s][i].pre = SONG_END;
            song[s][i].bars = 4;
            song_seq[s][i] = SQ_OWN;
        }
    }
    n = plat_store_load(OBJ_SETTINGS, &u, sizeof u);
    if (n > (int)SET_HEAD && u.s.magic == SET_MAGIC && n == (int)u.s.size && u.s.nparam >= 1 &&
        u.s.nparam <= SET_NG && u.s.size >= SET_HEAD + 2u * u.s.nparam) {
        for (i = 0; i < u.s.nparam; i++)
            if (REG[i].scope == SC_GLOBAL)
                glob[i] = u.s.g[i];
        for (s = 0; s < NSLOTS; s++) {
            if (u.s.preset[s] >= 1 && u.s.preset[s] <= NPRESETS)
                slot[s].preset = u.s.preset[s];
            if (s)
                theme_x[s] = u.s.theme[s];
        }
        ed_slot = (uint8_t)(u.s.ed_slot < NSLOTS ? u.s.ed_slot : 0);
        banks_made = u.s.banks_made;
        if (u.s.gen < 1u) {              /* (older: these IDs held something else) */
            glob[P_MCH1] = REG[P_MCH1].def;
            glob[P_MCH2] = REG[P_MCH2].def;
            glob[P_MCH3] = REG[P_MCH3].def;
            glob[P_MCHD] = REG[P_MCHD].def;
        }
        if (u.s.gen < 3u) {              /* (Appendix M: older, these IDs held something else) */
            glob[P_MCLK] = REG[P_MCLK].def;
            glob[P_MCC] = REG[P_MCC].def;
            glob[P_MPC] = REG[P_MPC].def;
        }
        if (u.s.gen < 4u) {              /* (Appendix M.5) */
            glob[P_RVSIZE] = REG[P_RVSIZE].def;
            glob[P_RVTONE] = REG[P_RVTONE].def;
        }
        if (u.s.size >= SET_SK + sizeof u.s.sk && u.s.nparam == SET_NG)
            for (i = 0; i < NSLOTS; i++)
                __builtin_memcpy(sk_keep[i], u.s.sk[i], sizeof u.s.sk[i]);
        if (u.s.gen < 2u)                /* (GLO1's SCALE and ROOT: slot 1's, once its preset is loaded) */
            gscale_from = 1;
        else if (u.s.size >= SET_SCO && u.s.nparam == SET_NG)
            __builtin_memcpy(slot_col, u.s.col, sizeof slot_col);
        if (u.s.size >= SET_SONG && u.s.nparam == SET_NG)   /* (Appendix S) */
            for (i = 0; i < 4; i++)
                sc_set[i] = (uint8_t)(u.s.scope[i] < SC_N[i] ? u.s.scope[i] : 0);
        if (u.s.size >= SET_SQ && u.s.nparam == SET_NG)   /* (Appendix T) */
            for (s = 0; s < NSLOTS; s++) {
                song_on[s] = (uint8_t)(u.s.song_on[s] != 0);
                for (i = 0; i < SONG_N; i++) {
                    song_ent_t e = u.s.song[s][i];
                    if (e.pre <= SONG_SAME && e.bars >= 1 && e.bars <= SONG_BARS)
                        song[s][i] = e;
                    if (u.s.size >= SET_SIZE && u.s.song_seq[s][i] < SQ_END)   /* (Appendix T.2) */
                        song_seq[s][i] = u.s.song_seq[s][i];
                }
            }
    } else if (n > (int)V1_HEAD && u.v.magic == V1_MAGIC && n == (int)u.v.size && u.v.nparam >= 1 &&
               u.v.nparam <= NPARAM && u.v.size >= V1_HEAD + 2u * u.v.nparam) {
        static const uint8_t V1V[4] = {V_OSC, V_LFO, V_ARP, V_SEQ};
        slot_t *sl = &slot[0];           /* v1's sound (or phase 1's) into slot 1, to be saved as a preset */
        for (i = 0; i < 4; i++)
            pre_view_v1(u.v.view[i], &sl->view[V1V[i]]);
        for (i = 0; i < u.v.nparam; i++)
            pset(sl, i, i == P_LRATE || i == P_L2RATE ? lrate_from_old(u.v.p[i]) : u.v.p[i]);   /* (Appendix N) */
        name_set(sl, "SAVED SOUND");
        if (u.v.nparam <= V1_NPARAM) {   /* v1's sound: its ARP mode, and the sequencer and delay it always had */
            pset(sl, P_ARP_ON, u.v.p[P_AMODE] != ARP_OFF);
            pset(sl, P_LATCH, u.v.p[P_AMODE] == ARP_LATCH);
            pset(sl, P_SEQ_ON, 1);
            pset(sl, P_DLY_ON, 1);
            name_set(sl, "V1 SOUND");
        }
        pre_v1_rows(sl->mtx, sl->val, 0);   /* its LFO depth and FLT ENV as matrix rows (section 7.5) */
        sl->preset = PRE_FACTORY + 1;    /* 17, the first INIT: a quick save keeps the factory presets */
        sl->dirty = 1;
        migrated = 1;
    }
    for (s = 0; s < NSLOTS; s++)
        slot_sanitise(&slot[s]);
#undef u
}

static int settings_save(void)
{
#define st SETIO.s
    int i, s;
    set_due = 0;
    if (migrated)                        /* (FRC1 stays until slot 1's old sound is saved or replaced) */
        return 0;
    __builtin_memset(&st, 0, SET_SIZE);  /* (fz_io: what it held before) */
    st.magic = SET_MAGIC;
    st.size = (uint16_t)SET_SIZE;
    st.nparam = SET_NG;
    for (s = 0; s < 4; s++) {
        st.preset[s] = (uint8_t)(s < NSLOTS ? slot[s].preset : s + 1);
        st.theme[s] = (uint8_t)(s < NSLOTS && s ? theme_x[s] : 0);
    }
    st.ed_slot = ed_slot;
    st.banks_made = banks_made;
    st.gen = SET_GEN;
    st.rsv = 0;
    for (i = 0; i < NSLOTS; i++)
        __builtin_memcpy(st.sk[i], sk_keep[i], sizeof st.sk[i]);
    __builtin_memcpy(st.col, slot_col, sizeof slot_col);
    __builtin_memcpy(st.scope, sc_set, sizeof st.scope);
    for (s = 0; s < NSLOTS; s++)
        st.song_on[s] = song_on[s];
    __builtin_memcpy(st.song, song, sizeof song);
    __builtin_memcpy(st.song_seq, song_seq, sizeof song_seq);
    for (i = 0; i < SET_NG; i++)
        st.g[i] = (int16_t)(REG[i].scope == SC_GLOBAL ? glob[i] : 0);
    return plat_store_save(OBJ_SETTINGS, &st, st.size);
#undef st
}

static void settings_touch(void)         /* write the settings soon (not at every detent: the flash wears) */
{
    set_due = plat_ms() + SET_WAIT_MS;
    if (!set_due)
        set_due = 1;
}

/* ================================================================= presets */
/* A bank as it is read or written: 4 presets. Lent to a restore (APP_BACKUP_BUF), so never kept across frames. */
uint8_t fz_io[PLAT_STORE_MAX] __attribute__((aligned(4)));
#define BK ((bank_t *)(void *)fz_io)
/* slot g's bank b (Appendix F): slot 1 objects 2..9, slot 2 10..17, slot 3 18..25, slot 4 26..29 and 30..33 */
static uint32_t bank_obj(int g, int b)
{
    static const uint8_t OBJ0[NSLOTS] = {OBJ_BANK0, OBJ_BANK0 + 8, OBJ_EBANK0, OBJ_EBANK0 + 8};
    return (uint32_t)(g == NSLOTS - 1 && b >= 4 ? OBJ_XBANK0 + b - 4 : OBJ0[g & 3] + b);
}
static char pre_names[NALLPRE][PRE_NAME];   /* every preset's name: PRESET and SAVE read no flash */
static preset_t pre_tmp;                 /* a slot's working copy on its way to a bank (Appendix P: or a preset coming
                                            in over SysEx, its two parts) */
static void frx_rx_drop(void);            /* (Appendix P) pre_tmp taken for something else: a dump half in is lost */
static preset_t pre_undo;                /* the edited slot before RANDOMIZE (section 6.12) */
static uint8_t undo_dirty, undo_slot;
static uint32_t rng_state;               /* xorshift32: the first run's draw, then RANDOMIZE's */

static int pre_engine(const preset_t *p) { return p->nvals > P_ENGINE ? p->val[P_ENGINE] : ENG_FRACTAL; }

static void pre_init_eng(preset_t *p, int e)   /* INIT for engine e */
{
    pre_init(p);
    p->val[P_ENGINE] = (int16_t)e;
    if (e == ENG_DRUMS) {                /* the sequencer on (PLAY starts it); the bus open and clean */
        p->val[P_SEQ_ON] = 1;
        p->val[P_CUT] = 127;
        p->val[P_RES] = 0;
        p->val[P_DRIVE] = 0;
    }
    pre_seal(p);
}

/* The factory set: slots 1-3 (Appendix R) 96 named sounds, each made by its recipe (factory.c); DRUMS (Appendix H):
 * the 16 kits' patterns (twice), each with its sounds drawn, from a seed (each remake a new one). ENV + GLO, then
 * PLAY (Appendix N.5) draws slots 1-3 at random instead: the FRACTAL engine's draw, OSC1 a STRING in most of slot 2's
 * and a CHAOS in most of slot 3's, under the names they had */
#define FAC_GEN 4                        /* banks_made: the factory set's generation (2: Appendix H's; 3: R's named;
                                          * 4: T.3's, each named sound with its own drawn sequence) */
static uint32_t fac_seed = 0x2F6B1D35u;  /* the set's draws (a new one each power-on and remake; the harness: this) */

/* DRUMS' factory kits (presets 1..16; 17..32 INIT). Each track: its steps ('.' off, 'x' a hit, 'X' an accent), or
 * "G<density>" (GROOVE) or "E<density>[+rotate]" (EUCLID); then the steps, the GROOVE window's function, each track's
 * TUNE, DECAY and TONE, and the delay's mix (0: off). Kits 9..16 (Appendix F) also shape their drums: DRM_SHAPE */
static const struct {
    const char *name;
    const char *tr[SYN_TRACKS];
    uint8_t steps, func;
    int8_t tune[SYN_TRACKS];
    uint8_t dec[SYN_TRACKS], tone[SYN_TRACKS], dly;
} DRM_FACTORY[PRE_FACTORY] = {
    {"BASIC BEAT",
     {"X...x...X...x...", "....X.......X...", "", "x.x.x.x.x.x.x.x.", "..x...x...x...x.", "", "", ""}, 16, FR_WEIER,
     {0, 0, 0, 0, 0, 0, 0, 0}, {50, 40, 40, 25, 40, 50, 40, 40}, {40, 50, 50, 60, 60, 30, 30, 60}, 0},
    {"BROKEN TAKAGI",
     {"X.....x...x.....", "....X..x.x..X...", "", "G60", "..............x.", "", "G25", ""}, 16, FR_TAKAGI,
     {0, 2, 0, 0, 0, 0, 5, 0}, {45, 35, 40, 20, 45, 50, 30, 40}, {45, 60, 50, 70, 60, 30, 50, 60}, 0},
    {"EUCLID TRIBE", {"E25", "E19+4", "", "E63", "", "E31+2", "E44+1", "E19+6"}, 16, FR_WEIER,
     {-2, 0, 0, 0, 0, -3, 4, 0}, {55, 35, 40, 20, 40, 60, 30, 45}, {35, 40, 50, 55, 60, 40, 40, 50}, 15},
    {"GROOVE ENGINE", {"G35", "....X.......X...", "", "G70", "", "G15", "G20", "G25"}, 16, FR_RIEMANN,
     {0, 0, 0, 0, 0, 0, 0, 0}, {50, 40, 40, 25, 40, 50, 40, 40}, {40, 50, 50, 60, 60, 30, 30, 60}, 0},
    {"LOW KOCH",
     {"X.........X.....", "........X.......", "", "..x...x...x...x.", "", "", "......x.......x.", "x..x..x..x..x..."},
     16, FR_WEIER, {-5, -2, 0, 0, 0, -4, 0, -12}, {80, 50, 40, 20, 40, 60, 40, 30}, {25, 35, 50, 50, 60, 30, 40, 40},
     35},
    {"SPARSE CANTOR", {"X.......x.......", "", "....x.......x...", "E38", "", "", "G15", "E19+3"}, 16, FR_CANTOR,
     {0, 0, 0, 3, 0, 0, 7, 5}, {60, 40, 50, 15, 40, 50, 25, 35}, {30, 50, 45, 70, 60, 30, 60, 70}, 20},
    {"BOOM BAP",
     {"X......x..X.....", "....X.......X...", "", "x.x.x.x.x.x.x.xx", "", "", "...........x....", ""}, 16, FR_WEIER,
     {-2, -3, 0, 0, 0, 0, 0, 0}, {60, 55, 40, 20, 40, 50, 40, 40}, {30, 35, 50, 45, 60, 30, 30, 60}, 0},
    {"JULIA SHUFFLE", {"X.....X.x...", "...X.....X..", "", "x.xx.xx.xx.x", "", "......x.....", "G30", ""}, 12, FR_JULIA,
     {0, 0, 0, 0, 0, -2, 3, 0}, {50, 40, 40, 20, 40, 45, 30, 40}, {40, 55, 50, 65, 60, 30, 45, 60}, 0},
    {"TRAP FRACTAL",
     {"X......X..X.....", "........X.......", "........X.......", "E75", "", "", "...x.......x....", ""}, 16, FR_WEIER,
     {-3, 0, 0, 2, 0, 0, 5, 0}, {85, 40, 45, 15, 40, 50, 30, 40}, {30, 55, 50, 65, 60, 30, 50, 60}, 0},
    {"TECHNO RIEMANN", {"X...X...X...X...", "", "....X.......X...", "x...x...x...x...", "..X...X...X...X.", "", "G20",
     ""}, 16, FR_RIEMANN, {0, 0, 0, 0, 0, 0, 0, 0}, {55, 40, 35, 20, 30, 50, 30, 40}, {35, 50, 55, 60, 65, 30, 40, 60},
     10},
    {"SNAPPY BREAKS", {"X.........X.....", "....X..x.X..X..x", "", "x.xxx.x.x.xxx.x.", "", "", "", ""}, 16, FR_TAKAGI,
     {0, 2, 0, 0, 0, 0, 0, 0}, {50, 35, 40, 15, 40, 50, 40, 40}, {45, 65, 50, 70, 60, 30, 30, 60}, 0},
    {"DUB CHAOS", {"X.......X.......", "....x.......x...", "", "", "..x.......x.....", "E19+5", "......x.......x.", ""},
     16, FR_FBM, {-4, -2, 0, 0, -2, -5, 0, 0}, {70, 45, 40, 20, 55, 70, 40, 40}, {25, 30, 50, 45, 50, 25, 35, 50}, 45},
    {"SOFT BRUSH", {"X.......X...x...", "x.xxx.xxx.xxx.xx", "", "x.x.x.x.x.x.x.x.", "", "", "", ""}, 16, FR_CANTOR,
     {0, 0, 0, 0, 0, 0, 0, 0}, {45, 30, 40, 15, 40, 50, 40, 40}, {30, 70, 50, 40, 60, 30, 30, 60}, 15},
    {"HOUSE CANTOR", {"X...X...X...X...", "", "....X.......X...", "x...x...x...x...", "..X...X...X...X.", "", "G30",
     "G20"}, 16, FR_CANTOR, {0, 0, 0, 0, 0, 0, 2, 7}, {50, 40, 40, 20, 35, 50, 30, 30},
     {40, 50, 50, 60, 60, 30, 45, 55}, 15},
    {"ZAP KIT", {"X..x..X...x..X..", "....X.......X...", "", "x.x.x.x.x.x.x.x.", "", "..x.....x.x.....", "E25", ""},
     16, FR_SHIP, {0, 0, 0, 0, 0, 3, 0, 0}, {45, 35, 40, 20, 40, 45, 30, 40}, {40, 55, 50, 60, 60, 35, 50, 60}, 0},
    {"GLITCH EUCLID", {"E31", "E19+4", "E13+9", "E69", "E19+2", "E25+3", "E38+1", "E44+5"}, 16, FR_JULIA,
     {0, 0, 0, 0, 0, 0, 0, 7}, {45, 35, 30, 15, 35, 45, 25, 35}, {40, 50, 60, 70, 60, 30, 55, 60}, 10},
};
/* kits 9..16's SHAPE and COLOR, each track (the others: 0, VELO 100): SWEEP, BEND, SNAP, NOISE, ATTACK, VELO */
static const struct { int8_t swp[SYN_TRACKS], bend[SYN_TRACKS], snap[SYN_TRACKS], nois[SYN_TRACKS], atk[SYN_TRACKS],
                      vel[SYN_TRACKS]; } DRM_SHAPE[PRE_FACTORY - 8] = {
    {{30, 0, 0, 0, 0, 0, 10, 0}, {20, 0, 0, 0, 0, 0, 0, 0}, {10, 20, 0, 0, 0, 0, 30, 0}, {0, 0, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 60, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {20, 0, 10, 0, 0, 0, 0, 0}, {0, 0, 0, 10, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {40, 50, 0, 20, 0, 0, 0, 0}, {0, 15, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
    {{10, 0, 0, 0, 0, 25, 0, 0}, {0, 0, 0, 0, 0, 10, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 10, 0, 0, -10, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 20, 0, -15, 0, 0, 0, 0},
     {10, 40, 0, 15, 0, 0, 0, 0}, {70, 60, 100, 50, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {15, 0, 0, 0, 0, 0, 20, 0}, {0, 0, 10, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 80, 100, 100, 100, 100}},
    {{45, 40, 0, 0, 0, 40, 35, 0}, {-20, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
    {{0, 0, 0, 0, 0, 0, -20, 20}, {0, 0, 0, 0, 0, 0, 0, -15}, {0, 0, 0, 0, 0, 0, 60, 0}, {0, 0, 0, 0, 0, 0, 0, 0},
     {0, 0, 0, 0, 0, 0, 0, 0}, {100, 100, 100, 100, 100, 100, 100, 100}},
};

static void pre_drum_put(preset_t *p, int tr, int i, int v)   /* (as drum_put, on a stored preset) */
{
    int b = tr * SYN_MAX_STEPS + i;
    uint8_t *r = &((uint8_t *)p->rec)[b >> 2];
    *r = (uint8_t)((*r & ~(3u << ((b & 3) * 2))) | (uint32_t)(v & 3) << ((b & 3) * 2));
}

static void drm_factory(preset_t *p, int n)   /* DRUMS' preset n (0..31) as its first run makes it */
{
    int tr, i;
    pre_init_eng(p, ENG_DRUMS);
    if (n < PRE_FACTORY) {
        fr_view_t w;
        pre_view_default(&w, PW_SEQ);
        fr_defaults(&w, DRM_FACTORY[n].func);
        pre_view_put(p, PW_SEQ, &w);
        p->val[P_SSTEPS] = DRM_FACTORY[n].steps;
        for (tr = 0; tr < SYN_TRACKS; tr++) {
            const char *t = DRM_FACTORY[n].tr[tr];
            p->val[P_DTUNE0 + tr] = DRM_FACTORY[n].tune[tr];
            p->val[P_DDEC0 + tr] = DRM_FACTORY[n].dec[tr];
            p->val[P_DTONE0 + tr] = DRM_FACTORY[n].tone[tr];
            if (n >= 8) {
                p->val[P_DSWP0 + tr] = DRM_SHAPE[n - 8].swp[tr];
                p->val[P_DBEND0 + tr] = DRM_SHAPE[n - 8].bend[tr];
                p->val[P_DSNAP0 + tr] = DRM_SHAPE[n - 8].snap[tr];
                p->val[P_DNOIS0 + tr] = DRM_SHAPE[n - 8].nois[tr];
                p->val[P_DATK0 + tr] = DRM_SHAPE[n - 8].atk[tr];
                p->val[P_DVEL0 + tr] = DRM_SHAPE[n - 8].vel[tr];
            }
            if (t[0] == 'G' || t[0] == 'E') {   /* a generated track: its density, and its rotation */
                int d = 0, r = 0;
                for (i = 1; t[i] >= '0' && t[i] <= '9'; i++)
                    d = d * 10 + t[i] - '0';
                if (t[i] == '+')
                    for (i++; t[i] >= '0' && t[i] <= '9'; i++)
                        r = r * 10 + t[i] - '0';
                p->val[P_DFUNC0 + tr] = t[0] == 'G' ? DF_OLD_GROOVE : DF_OLD_EUCLID;   /* (pre_drums_k) */
                p->val[P_DDENS0 + tr] = (int16_t)d;
                p->val[P_DROT0 + tr] = (int16_t)r;
            } else {
                for (i = 0; t[i] && i < SYN_MAX_STEPS; i++)
                    pre_drum_put(p, tr, i, t[i] == 'X' ? 2 : t[i] == 'x' ? 1 : 0);
            }
        }
        p->val[P_DLY_ON] = DRM_FACTORY[n].dly > 0;
        p->val[P_DMIX] = DRM_FACTORY[n].dly;
        pre_name(p, DRM_FACTORY[n].name);
        pre_drums_k(p);
    }
    pre_seal(p);
}

static void fac_named(preset_t *p, int g, int n);   /* (factory.c) slot g's preset n as its recipe makes it */

/* slot g's preset n (0..31) in the factory set: slots 1-3 (Appendix R) the named sounds (factory.c), or (drawn: ENV +
 * GLO, then PLAY) a random draw */
static void slot_factory(preset_t *p, int g, int n, int drawn)
{
    uint32_t rng = f_hash(fac_seed ^ ((uint32_t)g * 0x9E3779B9u) ^ ((uint32_t)(n + 1) * 0x85EBCA6Bu));
    if (!rng)
        rng = 1u;
    if (eng(g) == ENG_DRUMS) {
        drm_factory(p, n % PRE_FACTORY);   /* a kit's patterns; its sounds drawn */
#ifdef PLAT_HOST
        if (n == 0) {                    /* the harness: preset 1 the first kit as it is (18_drums, drum_check) */
            pre_seal(p);
            return;
        }
#endif
        pre_randomize(p, &rng, 1, n % NPRESETS * 100 / (NPRESETS - 1));   /* (Appendix N.7: stranger as n grows) */
        pre_random_name(p, &rng, 1);
    } else {
        pre_init_eng(p, ENG_FRACTAL);
#ifdef PLAT_HOST
        if (n == 16) {                   /* the harness: preset 17 stays INIT, the tests' known starting sound */
            pre_seal(p);
            return;
        }
#endif
        if (!drawn) {                    /* (Appendix R) the named sound */
            fac_named(p, g, n);
            return;
        }
        pre_randomize(p, &rng, 0, n % NPRESETS * 100 / (NPRESETS - 1));   /* (Appendix N.7: 1-8 plain .. 25-32 wild) */
        if (g == 1 && rng_range(&rng, 0, 99) < 60)
            pre_random_func(p, PW_OSC, FR_STRING, &rng);
        else if (g == 2 && rng_range(&rng, 0, 99) < 60)
            pre_random_func(p, PW_OSC, FR_CHAOS, &rng);
        pre_random_name(p, &rng, 0);
    }
    pre_seal(p);
}

/* slot g's bank b into fz_io (a preset that won't read, or another engine's: INIT); 1: it was there */
/* (Appendix O) the main loop's scratch, in RAM (the pool is full): a window being finished (win_publish), or an older
 * preset being converted (bank_read: FRB2's 820 bytes, FRB3's 912); never both at once */
#define SX_MAXF 642u                     /* (Appendix P) a SysEx frame, F0 .. F7: fm1-base takes 640 between them */
static union {
    float raw[SYN_TABLE];
    uint8_t v4[PRE3_SIZE];
    uint8_t sx[SX_MAXF];                 /* (Appendix P) a SysEx frame being sent (app.c frx_end) */
} fz_scr;
#define fz_raw fz_scr.raw
#define fz_v4 fz_scr.v4
static int bank_read(int g, int b)
{
    int n = plat_store_load(bank_obj(g, b), fz_io, sizeof fz_io), i;
    int ok = n == (int)sizeof(bank_t) && BK->magic == BANK_MAGIC && BK->size == sizeof(bank_t) &&
             BK->count == PRE_PER_BANK;
    if (!ok && n == (int)BANK4_SIZE && BK->magic == BANK4_MAGIC && BK->size == BANK4_SIZE &&
        BK->count == PRE_PER_BANK) {     /* Appendix F's bank: each preset converted, the last first (each new one
                                            is longer, so it covers only the old ones done already, and its own) */
        for (i = PRE_PER_BANK - 1; i >= 0; i--) {
            __builtin_memcpy(fz_v4, fz_io + 8 + PRE4_SIZE * (uint32_t)i, PRE4_SIZE);
            if (!pre_from_v4(fz_v4, &BK->p[i]))
                pre_init_eng(&BK->p[i], eng(g));
        }
        ok = 1;
    }
    if (!ok && n == (int)BANK3_SIZE && BK->magic == BANK3_MAGIC && BK->size == BANK3_SIZE &&
        BK->count == PRE_PER_BANK) {     /* (Appendix N) an FRB3 bank: the same, each preset longer by 44 bytes; its
                                            versions' own steps (pre_v5 .. pre_v8) in pre_from_frb3 */
        for (i = PRE_PER_BANK - 1; i >= 0; i--) {
            __builtin_memcpy(fz_v4, fz_io + 8 + PRE3_SIZE * (uint32_t)i, PRE3_SIZE);
            if (!pre_from_frb3(fz_v4, &BK->p[i]))
                pre_init_eng(&BK->p[i], eng(g));
        }
        ok = 1;
    }
    for (i = 0; i < PRE_PER_BANK; i++) {
        if (ok)
            (void)(pre_v10(&BK->p[i]) || pre_v11(&BK->p[i]));   /* (Appendix O: LFO3 a window; S: the LFOs' SYNC RATEs;
                                                           neither: nothing) */
        if (!ok || !pre_ok(&BK->p[i]) || pre_engine(&BK->p[i]) != eng(g))
            pre_init_eng(&BK->p[i], eng(g));
    }
    return ok;
}

static int bank_write(int g, int b)
{
    BK->magic = BANK_MAGIC;
    BK->size = (uint16_t)sizeof(bank_t);
    BK->count = PRE_PER_BANK;
    return plat_store_save(bank_obj(g, b), fz_io, sizeof(bank_t));
}

static void names_from_bank(int g, int b)
{
    int i;
    for (i = 0; i < PRE_PER_BANK; i++) {
        char *n = pre_names[g * NPRESETS + b * PRE_PER_BANK + i];
        __builtin_memcpy(n, BK->p[i].name, PRE_NAME);
        pre_name_fix(n);                 /* (an old long factory name: its short one) */
    }
}

static uint8_t bank_found[NSLOTS];       /* each slot's banks found in the store (bit b: bank b; names_load) */

static int names_load(void)              /* the name table from every slot's banks; the banks found in all */
{
    int g, b, n = 0;
    for (g = 0; g < NSLOTS; g++) {
        bank_found[g] = 0;
        for (b = 0; b < NBANKS; b++) {
            int ok = bank_read(g, b);
            bank_found[g] = (uint8_t)(bank_found[g] | ok << b);
            n += ok;
            names_from_bank(g, b);
        }
    }
    return n;
}

/* slot g's banks in mask (bit b: bank b), as its first run makes them */
#ifdef PLAT_HOST
static int rnd_changed, rnd_named;       /* (the harness) randomize_all: presets whose values changed; names kept */
#endif
static void slot_banks_make(int g, uint32_t mask, int keep_names)
{
    int b, i;
    for (b = 0; b < NBANKS; b++)
        if (mask >> b & 1u) {
#ifdef PLAT_HOST
            static int16_t was[PRE_PER_BANK][PRE_MAXVALS];
            if (keep_names) {
                bank_read(g, b);
                for (i = 0; i < PRE_PER_BANK; i++)
                    __builtin_memcpy(was[i], BK->p[i].val, sizeof was[i]);
            }
#endif
            for (i = 0; i < PRE_PER_BANK; i++) {
                int n = b * PRE_PER_BANK + i;
                slot_factory(&BK->p[i], g, n, keep_names);
                if (keep_names) {        /* (Appendix N.5) new sounds under the names they had */
                    char nm[PRE_NAME + 1];
                    __builtin_memcpy(nm, pre_names[g * NPRESETS + n], PRE_NAME);
                    nm[PRE_NAME] = 0;
                    pre_name(&BK->p[i], nm);
                    pre_seal(&BK->p[i]);
#ifdef PLAT_HOST
                    rnd_changed += __builtin_memcmp(was[i], BK->p[i].val, sizeof was[i]) != 0;
                    rnd_named += __builtin_memcmp(nm, BK->p[i].name, PRE_NAME) == 0;
#endif
                }
            }
            bank_write(g, b);
            names_from_bank(g, b);
            bank_found[g] = (uint8_t)(bank_found[g] | 1u << b);
        }
}

static void name_of(int g, int n, char *o)   /* slot g's preset n's name, terminated */
{
    int i;
    const char *m = pre_names[g * NPRESETS + (n - 1) % NPRESETS];
    for (i = 0; i < PRE_NAME && m[i]; i++)
        o[i] = m[i];
    o[i] = 0;
}

static void slot_to_pre(const slot_t *s, preset_t *p)
{
    int i;
    pre_init(p);
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_PRESET)
            p->val[i] = s->val[i];
    for (i = 0; i < NVIEW; i++)
        pre_view_put(p, V_PW[i], &s->view[i]);
    for (i = 0; i < PRE_ROWS; i++)
        pre_row_put(p, i, &s->mtx[i]);
    __builtin_memcpy(p->rec, s->rec, sizeof p->rec);
    pre_name(p, s->name);
    pre_seal(p);
}

static void pre_to_slot(const preset_t *p, slot_t *s)   /* (values a preset doesn't have: their defaults) */
{
    int i;
    if (s >= slot && s < slot + NSLOTS)  /* (Appendix T.2) its preset's own sequence */
        sq_cur[s - slot] = SQ_OWN;
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_PRESET)
            s->val[i] = i < p->nvals ? p->val[i] : REG[i].def;
    for (i = 0; i < NVIEW; i++)
        pre_view_get(p, V_PW[i], &s->view[i]);
    for (i = 0; i < PRE_ROWS; i++) {
        pre_row_get(p, i, &s->mtx[i]);
        if (s->mtx[i].src == MS_LFO4 || s->mtx[i].src == MS_ENV4)   /* (Appendix N.6: gone) the row off */
            s->mtx[i].src = MS_OFF;
    }
    __builtin_memcpy(s->rec, p->rec, sizeof s->rec);
    if (p->nvals <= P_SSRC) {            /* stored before RECORD: its recorded steps played over the fractal's */
        for (i = 0; i < PRE_STEPS; i++) {
            if (s->rec[i].note == REC_TIE)   /* (then the lowest note, D-1: one up) */
                s->rec[i].note = REC_NOTE0;
            if (s->rec[i].note != REC_GEN)
                s->val[P_SSRC] = 1;
        }
    }
    for (i = 0; i < PRE_NAME && p->name[i]; i++)
        s->name[i] = p->name[i];
    s->name[i] = 0;
    pre_name_fix(s->name);
    slot_sanitise(s);
    disc_init(s);
    for (i = 0; i < NVIEW; i++) {
        s->vdirty[i] = 1;
        s->want[i] = s->view[i];
    }
}

static void pre_keep_seq(const preset_t *p)   /* p into the edited slot, which keeps saying whose sequence it has */
{
    uint8_t c = sq_cur[ed_slot];
    pre_to_slot(p, ES);
    sq_cur[ed_slot] = c;
}

static void slot_from_preset(int si, int n)   /* slot si's preset n into its working copy, clean */
{
    bank_read(si, (n - 1) / PRE_PER_BANK);
    pre_to_slot(&BK->p[(n - 1) % PRE_PER_BANK], &slot[si]);
    slot[si].preset = (uint8_t)n;
    slot[si].dirty = 0;
}

/* ============================================================ sequences (Appendix T.2) */
static int clampi(int v, int lo, int hi);
static const int16_t *sq_ids(int e, int *n)   /* the values a sequence of engine e keeps, in v[]'s order */
{
    static const int16_t FR[] = {P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS, P_SGATE, P_SKEYS, P_SSRC};
    static int16_t DR[SQ_NV];
    int i;
    if (e != ENG_DRUMS) {
        *n = (int)(sizeof FR / sizeof FR[0]);
        return FR;
    }
    if (!DR[0]) {                        /* STEPS, RATE, DENSITY, then each track's FUNCTION, ZOOM, X, ROTATE */
        DR[0] = P_SSTEPS;
        DR[1] = P_SDIV;
        DR[2] = P_SDENS;
        for (i = 0; i < SYN_TRACKS; i++) {
            DR[3 + i] = (int16_t)(P_DFUNC0 + i);
            DR[3 + SYN_TRACKS + i] = (int16_t)(P_DDENS0 + i);
            DR[3 + 2 * SYN_TRACKS + i] = (int16_t)(P_DX0 + i);
            DR[3 + 3 * SYN_TRACKS + i] = (int16_t)(P_DROT0 + i);
        }
    }
    *n = SQ_NV;
    return DR;
}

static void sq_from_pre(const preset_t *p, int e, sq_rec_t *r)   /* a stored preset's sequence */
{
    fr_view_t w;
    int i, n;
    const int16_t *id = sq_ids(e, &n);
    __builtin_memset(r, 0, sizeof *r);
    __builtin_memcpy(r->rec, p->rec, sizeof r->rec);
    pre_view_get(p, PW_SEQ, &w);
    __builtin_memcpy(r->view, &w, sizeof r->view);
    for (i = 0; i < n; i++)
        r->v[i] = (uint8_t)clampi(id[i] < p->nvals ? p->val[id[i]] : REG[id[i]].def, 0, 255);
}

static void sq_from_slot(const slot_t *sl, sq_rec_t *r)   /* a working copy's sequence */
{
    int i, n;
    const int16_t *id = sq_ids(eng(slot_of(sl)), &n);
    __builtin_memset(r, 0, sizeof *r);
    __builtin_memcpy(r->rec, sl->rec, sizeof r->rec);
    __builtin_memcpy(r->view, &sl->view[V_SEQ], sizeof r->view);
    for (i = 0; i < n; i++)
        r->v[i] = (uint8_t)clampi(pv(sl, id[i]), 0, 255);
}

static void sq_to_slot(slot_t *sl, const sq_rec_t *r)   /* a sequence into a working copy (its sound kept) */
{
    fr_view_t w;
    int i, n;
    const int16_t *id = sq_ids(eng(slot_of(sl)), &n);
    __builtin_memcpy(sl->rec, r->rec, sizeof sl->rec);
    __builtin_memcpy(&w, r->view, sizeof w);
    if (view_bad(&w) || w.func >= FR_NWIN)
        view_default(sl, V_SEQ);
    else
        sl->view[V_SEQ] = w;
    for (i = 0; i < n; i++)
        pset(sl, id[i], clampi(r->v[i], REG[id[i]].lo, REG[id[i]].hi));
    sl->vdirty[V_SEQ] = 1;
    sl->want[V_SEQ] = sl->view[V_SEQ];
}

#define SQB ((sq_bank_t *)(void *)fz_io)
static void sq_bank_read(int s)          /* slot s's library object into fz_io (none, or one that won't read: empty) */
{
    int n = plat_store_load((uint32_t)(OBJ_SEQ0 + s / 2), fz_io, sizeof(sq_bank_t));
    if (n != (int)sizeof(sq_bank_t) || SQB->magic != SQ_MAGIC || SQB->size != sizeof(sq_bank_t) ||
        SQB->count != 2 * SQ_N) {
        __builtin_memset(fz_io, 0, sizeof(sq_bank_t));
        SQB->magic = SQ_MAGIC;
        SQB->size = (uint16_t)sizeof(sq_bank_t);
        SQB->count = 2 * SQ_N;
    }
}

/* slot s's sequence at place q (0..31 preset q + 1's, 32..47 the library's): into r; 0: an empty library place */
static int sq_read(int s, int q, sq_rec_t *r)
{
    if (q < NPRESETS) {
        bank_read(s, q / PRE_PER_BANK);
        sq_from_pre(&BK->p[q % PRE_PER_BANK], eng(s), r);
        return 1;
    }
    sq_bank_read(s);
    *r = SQB->r[s & 1][(q - NPRESETS) % SQ_N];
    return r->v[0] != 0;
}

static int sq_write(int s, int k, const sq_rec_t *r)   /* r into slot s's library place k (0..15); 0: written */
{
    sq_bank_read(s);
    SQB->r[s & 1][k % SQ_N] = *r;
    return plat_store_save((uint32_t)(OBJ_SEQ0 + s / 2), fz_io, sizeof(sq_bank_t));
}

static int sq_canon(int v, int preset) { return v == SQ_P0 + preset - 1 ? SQ_OWN : v; }   /* preset's own: OWN */

static void sq_text(int v, char *o)      /* a sequence's name: OWN, P01 .. P32, S01 .. S16 */
{
    int n = v >= SQ_S0 ? v - SQ_S0 + 1 : v - SQ_P0 + 1;
    if (v == SQ_OWN) {
        o[0] = 0;
        t_cat(o, "OWN");
        return;
    }
    o[0] = (char)(v >= SQ_S0 ? 'S' : 'P');
    o[1] = (char)('0' + n / 10);
    o[2] = (char)('0' + n % 10);
    o[3] = 0;
}

/* The matrix (docs/PLAN-V2.md section 7): a row's destination, as the render works it out (MD_*), and the
 * destination's change at depth 100 % in the engine's units. A destination the render doesn't work out (a list, a
 * step count, a window's value) is the main loop's (MD_NONE): it reads the sources and depths from syn_st. */
static int row_dst(int id, float *unit)
{
    static const struct { uint16_t id; uint8_t md; float unit; } MAP[] = {
        {P_PITCH, MD_PITCH, 24.0f}, {P_AMP, MD_AMP, 1.0f}, {P_WARP, MD_WARP, 1.0f},   /* semitones; gain; WARP */
        {P_OLEV1, MD_OLEV0, 1.0f}, {P_OMIX, MD_OLEV0 + 1, 1.0f}, {P_OLEV3, MD_OLEV0 + 2, 1.0f},   /* LEVELs */
        {P_OLEV4, MD_OLEV0 + 3, 1.0f}, {P_OPIT1, MD_OPIT0, 24.0f}, {P_O2SEMI, MD_OPIT0 + 1, 24.0f},  /* semitones */
        {P_OPIT3, MD_OPIT0 + 2, 24.0f}, {P_OPIT4, MD_OPIT0 + 3, 24.0f},
        {P_CUT, MD_CUT, 127.0f / 12.7f}, {P_RES, MD_RES, 1.0f},                      /* octaves (the knob's span) */
        {P_ATK, MD_ATK, 127.0f / 10.5f}, {P_DEC, MD_DEC, 127.0f / 10.5f}, {P_SUS, MD_SUS, 1.0f},
        {P_REL, MD_REL, 127.0f / 10.5f}, {P_E2A, MD_E2A, 127.0f / 10.5f}, {P_E2D, MD_E2D, 127.0f / 10.5f},
        {P_E2S, MD_E2S, 1.0f}, {P_E2R, MD_E2R, 127.0f / 10.5f}, {P_GLIDE, MD_GLIDE, 127.0f / 10.5f},
        {P_LEVEL, MD_LEVEL, 1.25f}, {P_PAN, MD_PAN, 1.0f}, {P_DRIVE, MD_DRIVE, 1.0f},
        {P_DTIME, MD_DTIME, SYN_DLY_MAX - 0.01f}, {P_DFB, MD_DFB, 0.95f}, {P_DMIX, MD_DMIX, 1.0f},
        {P_CRATE, MD_CRATE, 107.0f / 14.6f}, {P_CDEPTH, MD_CDEPTH, 1.0f}, {P_CMIX, MD_CMIX, 1.0f},
        {P_LRATE, MD_L1RATE, 127.0f / 14.6f}, {P_L2RATE, MD_L2RATE, 127.0f / 14.6f},
        {P_LPHASE, MD_L1PH, 1.0f}, {P_L2PHASE, MD_L2PH, 1.0f}, {P_L3RATE, MD_L3RATE, 127.0f / 14.6f},
        {P_L3PHASE, MD_L3PH, 1.0f}, {P_AGATE, MD_AGATE, 0.95f}, {P_SGATE, MD_SGATE, 0.95f},
        {P_RVSEND, MD_RVSEND, 1.0f},
    };
    int k;
    *unit = 1.0f;
    if (id >= P_MD0 && id <= P_MDLAST)
        return MD_DEPTH0 + (id - P_MD0);
    for (k = 0; k < (int)(sizeof MAP / sizeof MAP[0]); k++)
        if (MAP[k].id == id) {
            *unit = MAP[k].unit;
            return MAP[k].md;
        }
    return MD_NONE;
}

static int row_id(const pre_row_t *r) { return r->dst_lo | r->dst_hi << 8; }

/* a division in seconds, halved until slot si's delay holds it */
static float sync_time(int si, int div, float bpm, int *halved)
{
    float t = SYN_DIV_BEATS[div % SYN_NDIV] * 60.0f / (bpm < 30.0f ? 30.0f : bpm);
    int h = 0;
    while (t > syn_dly_max(si) && h < 8) {
        t *= 0.5f;
        h++;
    }
    if (halved)
        *halved = h;
    return t;
}

/* the steps that play: the recorded ones while the SEQ's FUNCTION is RECORD, else every step GEN (the recorded ones
 * are kept for RECORD) */
static int rec_eff(const slot_t *sl, int i) { return sl->val[P_SSRC] ? sl->rec[i].note : REC_GEN; }

static const char *rec_kind(int r)       /* a step that is not a note, named */
{
    return r == REC_REST ? "REST" : r == REC_TIE ? "SUSTAIN" : "GEN";
}

static void rec_publish(const slot_t *sl)   /* the steps into the sequencer (single bytes: no tearing) */
{
    syn_pattern_t *pt = &syn_pat[sl - slot];
    int i;
    for (i = 0; i < PRE_STEPS && i < SYN_MAX_STEPS; i++) {
        pt->rec_vel[i] = sl->rec[i].vel;
        pt->rec_note[i] = (uint8_t)rec_eff(sl, i);
    }
}

static int iround(float x) { return (int)(x + (x < 0.0f ? -0.5f : 0.5f)); }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
#include "factory.c"                     /* (Appendix R) the named factory presets: needs clampi */

/* DRUMS' pattern (section 8.6): 8 tracks x 32 steps of 2 bits (0 off, 1 hit, 2 accent), the 64 bytes of rec[] */
static int drum_get(const slot_t *sl, int tr, int i)
{
    int b = tr * SYN_MAX_STEPS + i;
    return ((const uint8_t *)sl->rec)[b >> 2] >> ((b & 3) * 2) & 3;
}

static void drum_put(slot_t *sl, int tr, int i, int v)
{
    int b = tr * SYN_MAX_STEPS + i;
    uint8_t *r = &((uint8_t *)sl->rec)[b >> 2];
    *r = (uint8_t)((*r & ~(3u << ((b & 3) * 2))) | (uint32_t)(v & 3) << ((b & 3) * 2));
}

static int drum_steps(const slot_t *sl) { return clampi(pd(sl, P_SSTEPS), 1, SYN_MAX_STEPS); }
static int drum_at(const slot_t *sl, int tr, int i)   /* the stored step that plays at step i (ROTATE: later; a
                                                         fractal's is its Y: Appendix V) */
{
    int n = drum_steps(sl);
    if (pv(sl, P_DFUNC0 + tr) >= DF_FRAC0)
        return i % n;
    return ((i - pv(sl, P_DROT0 + tr)) % n + n) % n;
}

/* (Appendix K) each track's fractal (FUNCTION DF_FRAC0 + f) at its steps, x127 in window units: the function's own
 * window (fr_defaults) at the track's ZOOM (P_DDENS0: 16 a doubling; Appendix V: a 1-D function's down to -48, 8
 * cycles), moved by its X (P_DX0: 128 a window's width) and its Y (P_DROT0: 32 the window's height, up moves the curve
 * down). Worked out again only when one of those or the steps change (dr_key). One DRUMS slot: one set */
static int8_t dr_fv[SYN_TRACKS][SYN_MAX_STEPS];
static uint32_t dr_key[SYN_TRACKS];      /* 1 + what dr_fv[tr] was worked out from (0: nothing yet) */
static fr_ctx_t dr_ctx PLAT_POOL;

static void drum_frac(const slot_t *sl, int tr, int n)
{
    int f = pv(sl, P_DFUNC0 + tr) - DF_FRAC0, z = pv(sl, P_DDENS0 + tr), x = pv(sl, P_DX0 + tr), j;
    int y = pv(sl, P_DROT0 + tr);
    uint32_t key = 1u + ((uint32_t)f | (uint32_t)(z + 48) << 4 | (uint32_t)x << 12 | (uint32_t)n << 19
                         | (uint32_t)(y + 32) << 25);
    float raw[SYN_MAX_STEPS], wd;
    fr_view_t v;
    fr_norm_t nm;
    if (dr_key[tr] == key)
        return;
    dr_key[tr] = key;
    pre_view_default(&v, PW_SEQ);
    fr_defaults(&v, f);
    if (z > fr_zoom_max(f))
        z = fr_zoom_max(f);
    if (z < (fr_is2d(f) ? 0 : FR_ZOOM_LO))
        z = fr_is2d(f) ? 0 : FR_ZOOM_LO;
    v.zoom = (int16_t)z;
    wd = f_exp2(-(float)z / (float)FR_ZOOM_PER_OCT);   /* the window's width, periods (1-D) or of 4.0 (2-D) */
    v.x += (uint32_t)((float)x * (1.0f / 128.0f) * (wd < 1.0f ? wd : 1.0f) * 4294967040.0f);   /* (X: one period at
                                                                                                    most) */
    v.y += (float)y * (1.0f / 32.0f) * (fr_is2d(f) ? 2.0f * wd : 1.0f);   /* (2-D: the line through the plane moved
                                                                             up to half the window's width) */
    fr_prep(&dr_ctx, &v);
    if (z < 0)                           /* (a fractal stops at one period: its window spans several, as a shape's) */
        dr_ctx.width = wd;
    for (j = 0; j < n; j++)
        raw[j] = fr_raw(&dr_ctx, ((float)j + 0.5f) / (float)n - 0.5f);
    nm = fr_measure(&dr_ctx, raw, (uint32_t)n);
    for (j = 0; j < n; j++)
        dr_fv[tr][j] = (int8_t)(int32_t)(f_clamp(fr_window(&dr_ctx, raw[j], &nm), -1.0f, 1.0f) * 127.0f);
}

static int drum_hits(const slot_t *sl, int tr)   /* EUCLID: its hits, its HITS share moved by the sequence's DENSITY */
{
    int n = drum_steps(sl), h = clampi(pv(sl, P_DDENS0 + tr) + pv(sl, P_SDENS) - 50, 0, 100);
    return (h * n + 50) / 100;
}

/* each track's steps as they play, into the engine: its own (RECORD), DENSITY's share of the steps spread evenly
 * (EUCLID: the first an accent), or its fractal above the sequence's DENSITY (well above: an accent). ROTATE moves
 * them later */
static void drum_publish(const slot_t *sl)
{
    int n = drum_steps(sl), tr, i, dens = pv(sl, P_SDENS);
    float thr = 1.0f - 2.0f * (float)dens * 0.01f;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int f = pv(sl, P_DFUNC0 + tr), k = drum_hits(sl, tr);
        if (f >= DF_FRAC0)
            drum_frac(sl, tr, n);
        for (i = 0; i < SYN_MAX_STEPS; i++) {
            int j = drum_at(sl, tr, i), v = 0;
            if (i < n) {
                if (f >= DF_FRAC0) {
                    float g = (float)dr_fv[tr][j] * (1.0f / 127.0f);
                    v = g > thr ? (g > thr + 0.5f * (1.0f - thr) && dens < 100 ? 2 : 1) : 0;
                } else if (f == DF_EUCLID) {
                    v = k > 0 && (j * k) % n < k ? (j == 0 ? 2 : 1) : 0;
                } else {
                    v = drum_get(sl, tr, j);
                }
            }
            syn_drum[tr][i] = (uint8_t)v;
        }
    }
}

/* each oscillator's window as the voices take it (Appendix G), every frame (the matrix moves the windows): what it
 * plays, and a live function's values */
static void osc_live(const slot_t *sl)
{
    syn_params_t *s = &syn_par[slot_of(sl)];
    int k;
    for (k = 0; k < SYN_OSC; k++) {
        const fr_view_t *w = &sl->want[V_OSCN[k]];
        syn_osc_t *q = &s->osc[k];
        float pr[4];
        int j;
        if (w->func == FR_STRING) {
            pr[0] = fr_str_decay(w);
            pr[1] = (float)w->morph2 * 0.001f;
            pr[2] = fr_str_pos(w);
            pr[3] = (float)w->detail * 0.01f;
        } else if (w->func == FR_CHAOS) {
            pr[0] = (float)w->morph * 0.001f;
            pr[1] = (float)w->morph2 * 0.001f;
            pr[2] = fr_seed(w);
            pr[3] = (float)w->detail * 0.01f;
        } else {
            q->kind = OK_TABLE;
            continue;
        }
        for (j = 0; j < 4; j++)          /* (single words: the render reads them once a chunk) */
            q->p[j] = pr[j];
        q->drive = fr_drive(w);
        q->edge = w->edge;
        q->kind = w->func == FR_STRING ? OK_STRING : OK_CHAOS;
    }
}

static int row_uses(const slot_t *sl, int src)   /* (Appendix N.5) a matrix row reads source src */
{
    int k;
    for (k = 0; k < PRE_ROWS; k++)
        if (sl->mtx[k].src == src)
            return 1;
    return 0;
}

static void slot_apply(const slot_t *sl)  /* a slot's values into the engine */
{
    syn_params_t *s = &syn_par[slot_of(sl)];
    int i;
#define P(id) pv(sl, id)
    s->atk = time_of(P(P_ATK));
    s->dec = time_of(P(P_DEC));
    s->sus = (float)P(P_SUS) * 0.01f;
    s->rel = time_of(P(P_REL));
    s->e2atk = time_of(P(P_E2A));
    s->e2dec = time_of(P(P_E2D));
    s->e2sus = (float)P(P_E2S) * 0.01f;
    s->e2rel = time_of(P(P_E2R));
    s->cutoff = cut_of(P(P_CUT));
    s->reso = (float)P(P_RES) * 0.01f;
    s->keytrack = 0.5f;
    s->ftype = pd(sl, P_FTYPE);
    s->drive = (float)P(P_DRIVE) * 0.01f;
    s->dist_type = P(P_XTYPE);           /* DIST and COMP (Appendix H) */
    s->dist_amt = (float)P(P_XAMT) * 0.01f;
    s->dist_tone = (float)P(P_XTONE) * 0.01f;
    s->dist_mix = (float)P(P_XMIX) * 0.01f;
    s->comp_amt = (float)P(P_KAMT) * 0.01f;
    s->comp_atk = catk_of(P(P_KATK));
    s->comp_rel = crel_of(P(P_KREL));
    s->comp_mix = (float)P(P_KMIX) * 0.01f;
    s->dly_time = P(P_DSYNC) ? sync_time(slot_of(sl), pd(sl, P_DDIV), tempo_now(), 0)
                             : dms_of(P(P_DTIME)) * 0.001f;
    s->dly_fb = (float)P(P_DFB) * 0.01f;
    s->dly_mix = (float)P(P_DMIX) * 0.01f;
    s->rv_send = (float)P(P_RVSEND) * 0.01f;   /* (Appendix M.5) */
    s->cho_type = P(P_CTYPE);
    s->cho_rate = lfohz_of(P(P_CRATE));
    s->cho_depth = (float)P(P_CDEPTH) * 0.01f;
    s->cho_mix = (float)P(P_CMIX) * 0.01f;
    {                                    /* LFO1 .. LFO3 (Appendix O: LFO3 as the others) */
        static const uint16_t RATE[SYN_NLFO] = {P_LRATE, P_L2RATE, P_L3RATE}, PH[SYN_NLFO] = {P_LPHASE, P_L2PHASE,
                                                                                             P_L3PHASE};
        static const uint16_t SYNC[SYN_NLFO] = {P_LSYNC, P_L2SYNC, P_L3SYNC}, DIV[SYN_NLFO] = {P_LDIV, P_L2DIV, P_L3DIV};
        static const uint16_t RET[SYN_NLFO] = {P_LRETRIG, P_L2RETRIG, P_L3RETRIG};
        static const uint8_t SRC[SYN_NLFO] = {MS_LFO1, MS_LFO2, MS_LFO3};
        int k;
        for (k = 0; k < SYN_NLFO; k++) {
            s->lfo_hz[k] = lrate_hz(P(RATE[k]));   /* (Appendix N: 0.001 .. 100 Hz) */
            s->lfo_phase[k] = (float)P(PH[k]) * (5.0f / 360.0f);
            s->lfo_sync[k] = P(SYNC[k]);
            s->lfo_div[k] = pd(sl, DIV[k]);
            s->lfo_retrig[k] = P(RET[k]);
            s->lfo_on[k] = row_uses(sl, SRC[k]);   /* (Appendix N.7) on while a matrix row reads it, else off */
        }
    }
    /* (Appendix N) ENV3 (N.6: ENV4 gone, the CPU) */
    s->ex_atk[0] = time_of(P(P_E3A));
    s->ex_dec[0] = time_of(P(P_E3D));
    s->ex_sus[0] = (float)P(P_E3S) * 0.01f;
    s->ex_rel[0] = time_of(P(P_E3R));
    s->ex_on[0] = row_uses(sl, MS_ENV3);   /* (worked out only when a row reads it) */
    s->arp_mode = !P(P_ARP_ON) ? ARP_OFF : P(P_LATCH) ? ARP_LATCH : ARP_ON;
    s->arp_div = pd(sl, P_ADIV);
    s->arp_order = P(P_AORDER);
    s->arp_steps = pd(sl, P_ASTEPS);
    s->arp_gate = (float)P(P_AGATE) * 0.01f;
    s->seq_steps = pd(sl, P_SSTEPS);
    s->seq_div = pd(sl, P_SDIV);
    s->seq_keys = P(P_SKEYS);
    s->seq_gate = (float)P(P_SGATE) * 0.01f;
    s->seq_on = !sg[slot_of(sl)].rest;   /* (Appendix H: PLAY alone starts and stops the sequence; Appendix T: a
                                            song's REST steps it silently) */
    s->flt_on = P(P_FLT_ON);
    s->dly_on = P(P_DLY_ON);
    s->cho_on = P(P_CHO_ON);
    s->env2_on = row_uses(sl, MS_ENV2);   /* (Appendix N.5: always on, worked out only when a row reads it) */
    s->latch = P(P_LATCH);
    s->scale = scale_eff(sl);
    s->root = pd(sl, P_ROOT);
    s->voices = SYN_VOICES;              /* (Appendix H: always the whole pool) */
    s->bend_range = 2.0f;
    s->level = (float)P(P_LEVEL) * (1.0f / 80.0f);   /* 80: unity, v1's level */
    s->pan = (float)P(P_PAN) * 0.02f;
    s->glide = P(P_GLIDE) ? time_of(P(P_GLIDE)) : 0.0f;
    for (i = 0; i < SYN_OSC; i++) {    /* the oscillators' LEVEL, PITCH + DETUNE, MODE (their windows: osc_live) */
        s->osc[i].level = (float)P(P_OLEV[i]) * 0.01f;
        s->osc[i].semi = (float)P(P_OPIT[i]) + (float)P(P_ODET[i]) * 0.01f;
        s->osc[i].mode = i ? P(P_OMOD[i]) : OM_MIX;
    }
    s->str_strum = strum_of(P(P_STRUM));
    s->str_stroke = P(P_STROKE);
    s->str_chord = P(P_SCHORD);
    s->str_ring = P(P_SRING);
    for (i = 0; i < SYN_TRACKS; i++) {
        s->dr_tune[i] = (float)P(P_DTUNE0 + i);
        s->dr_dec[i] = (float)P(P_DDEC0 + i) * 0.01f;
        s->dr_tone[i] = (float)P(P_DTONE0 + i) * 0.01f;
        s->dr_lev[i] = (float)P(P_DLEV0 + i) * 0.01f;
        s->dr_pan[i] = (float)P(P_DPAN0 + i) * 0.02f;
        s->dr_drive[i] = (float)P(P_DDRV0 + i) * 0.01f;
        s->dr_swp[i] = (int8_t)P(P_DSWP0 + i);
        s->dr_bend[i] = (int8_t)P(P_DBEND0 + i);
        s->dr_snap[i] = (int8_t)P(P_DSNAP0 + i);
        s->dr_nois[i] = (int8_t)P(P_DNOIS0 + i);
        s->dr_atk[i] = (int8_t)P(P_DATK0 + i);
        s->dr_vel[i] = (int8_t)P(P_DVEL0 + i);
    }
    if (eng(slot_of(sl)) == ENG_DRUMS) { /* the drums' own sequencer: no ARP; their pattern */
        s->arp_mode = ARP_OFF;
        drum_publish(sl);
    } else {
        rec_publish(sl);
    }
    for (i = 0; i < SYN_ROWS; i++) {     /* the rows, compiled */
        syn_row_t *r = &s->row[i];
        const pre_row_t *m = &sl->mtx[i];
        float unit;
        int md = row_dst(row_id(m), &unit);
        r->dst = md;
        r->unit = unit;
        r->depth = (float)m->depth * 0.01f;
        r->src = m->src < NMS ? m->src : SM_OFF;
    }
    s->mtx_on = P(P_MTX_ON);
#undef P
    syn_clk.bpm = tempo_now();           /* (the clock: global; Appendix M: the followed one's) */
    syn_clk.mode = glob[P_MCLK];
    syn_clk.swing = (float)glob[P_SWING] * 0.005f;
}

/* ============================================================ fractal jobs */
/* Each window keeps its unfolded values (the cache: before the window's placement and EDGE). A change follows the
 * cheapest path that gives the same result (docs/PLAN-V2.md section 6.11): re-finish the cache (Y, EDGE), slide it
 * (X by whole samples: only the new points), or build it in full. An oscillator's full build (512 points) is
 * sliced over frames, one at a time for every slot, the edited slot first; the others' (256 points) are whole.
 * A live function's window (STRING, CHAOS) is only a picture: the voices play it, so no table is published.
 * Finished tables are published by a pointer swap; the render crossfades the oscillator's over about the time
 * between swaps, gliding across a slide's shift (synth.h syn_set_osc, the tag), so an oscillator table is only ever
 * written into a buffer the render no longer reads (syn_osc_uses). */
#define SMALL_N 256u
#define SETTLE_MS 500u                   /* after a slide: a full build this long after the movement stops */
static float fz_unf[NHYB][SYN_OSC][SYN_TABLE] PLAT_POOL;     /* slots 1-3's oscillator windows, unfolded */
static float fz_sunf[NSLOTS][NSMALL][SMALL_N] PLAT_POOL;      /* its LFO1, LFO2, ARP, SEQ, LFO3 windows, unfolded */
#define NMIP 2                           /* each oscillator's tables: playing and fading out (a new one waits for the
                                            fade) */
static syn_tab_t fz_mip[NHYB][SYN_OSC][NMIP][SYN_MIP_ALLOC] PLAT_POOL;   /* (int16: Appendix G) */
static syn_tab_t fz_mipx[SYN_OSC][SYN_MIP_ALLOC] PLAT_POOL;  /* a third for each oscillator, any slot's that is free:
                                                                 a window that glides (an LFO on X) then always has
                                                                 one waiting as a fade ends */
static float osc_tag[NHYB][SYN_OSC];     /* the next table's phase tag (synth.h syn_set_osc): a slide adds its shift */
/* each LFO's table (x SYN_LQ; Appendix O: int16, one buffer, rewritten in place: the render reads one value a chunk,
 * so a table rewritten under it gives at most one chunk's value between the old curve and the new) */
static int16_t fz_lfo[NSLOTS][SYN_NLFO][SYN_LFO_N] PLAT_POOL;
static float fz_grv[SYN_EXC_N] PLAT_POOL;    /* DRUMS' GROOVE window as a tone (one buffer, for the pool: a hit while
                                               * it is rewritten may read old and new, a table blended) */
static struct {
    fr_ctx_t c;
    uint32_t pos;
    uint8_t busy, slot, view, done;      /* view: an oscillator's; done: evaluated, waiting for a free table */
} job;

static uint32_t n_slide, n_refin, n_full;   /* the paths taken by the edited slot's windows, counted (the harness's
                                               checks; Appendix O: another slot's own modulation not counted) */

static float *win_cache(slot_t *s, int v)
{
    int si = slot_of(s);
    return big(s, v) ? fz_unf[si][osc_of(v)] : fz_sunf[si][small_of(v)];
}
static uint32_t win_n(const slot_t *s, int v) { return big(s, v) ? SYN_TABLE : SMALL_N; }

static int view_same(const fr_view_t *a, const fr_view_t *b)
{
    if (a->func == FR_SKETCH || b->func == FR_SKETCH)   /* (a drawing's bytes: compared as bytes) */
        return !__builtin_memcmp(a, b, sizeof *a);
    return a->x == b->x && a->y == b->y && a->zoom == b->zoom && a->morph == b->morph && a->morph2 == b->morph2 &&
           a->func == b->func && a->edge == b->edge && a->detail == b->detail;
}

static uint32_t x_step(const fr_view_t *w, uint32_t n)   /* one of n samples across the window, in Q32 */
{
    return (uint32_t)(f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT) * (F_Q32 / (float)n) + 0.5f);
}

static syn_tab_t *free_mip(int si, int o)   /* oscillator o's table buffer the render doesn't read (0: none yet) */
{
    int b;
    for (b = 0; b < NMIP; b++)
        if (!syn_osc_uses(si, o, fz_mip[si][o][b]))
            return fz_mip[si][o][b];
    for (b = 0; b < NHYB; b++)           /* the shared third: no slot's oscillator o reads it */
        if (syn_osc_uses(b, o, fz_mipx[o]))
            return 0;
    return fz_mipx[o];
}

static void copy_f(float *d, const float *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
}

static int win_publish(slot_t *s, int v)  /* the cache, finished, into the engine (0: no free table yet) */
{
    int si = slot_of(s), j, steps;
    uint32_t n = win_n(s, v);
    fr_ctx_t *c = wctx(s, v);
    const fr_norm_t *nm = &wwin(s, v)->nm;
    syn_pattern_t *pat = &syn_pat[si];
    float mean;
    if (big(s, v)) {
        int o = osc_of(v);
        syn_tab_t *dst;
        if (c->live) {                   /* STRING, CHAOS: the picture alone (the voices play the function) */
            copy_f(fz_raw, win_cache(s, v), n);
            fr_finish(c, fz_raw, n, nm, wcols(s, v));
            return 1;
        }
        if (!(dst = free_mip(si, o)))
            return 0;
        copy_f(fz_raw, win_cache(s, v), n);
        mean = fr_finish(c, fz_raw, n, nm, wcols(s, v));   /* (the DC: taken off in the table) */
        syn_build_mip(dst, fz_raw, mean);
        syn_mip_tag_set(dst, osc_tag[si][o]);
        syn_par[si].osc[o].noise = fr_noise_segs(&c->v);   /* NOISE: played as fresh noise (a word: no tearing) */
        syn_set_osc(si, o, dst);         /* published: the next block plays it */
        return 1;
    }
    copy_f(fz_raw, win_cache(s, v), n);
    mean = fr_finish(c, fz_raw, n, nm, wcols(s, v));
    if (is_lfo(v)) {
        int k = lfo_of(v);
        int16_t *t = fz_lfo[si][k];
        for (j = 0; j < SYN_LFO_N; j++)
            t[j] = (int16_t)f_clamp(fz_raw[j] * SYN_LQ, -SYN_LQ, SYN_LQ);
        /* (Appendix J) CHAOS: the synth runs a Lorenz attractor in place of the table (the table is its picture) */
        syn_par[si].lfo_rho[k] = 25.0f + 0.03f * (float)(c->v.morph > FR_MORPH_MAX ? FR_MORPH_MAX : c->v.morph);
        syn_par[si].lfo_shape[k] = (float)(c->v.morph2 > FR_MORPH_MAX ? FR_MORPH_MAX : c->v.morph2) * 0.001f;
        syn_par[si].lfo_seed[k] = fr_seed(&c->v);
        syn_par[si].lfo_drive[k] = fr_drive(&c->v);
        syn_par[si].lfo_cha[k] = c->v.func == FR_CHAOS;
        syn_set_lfo(si, k, t);
    } else if (v == V_ARP) {
        steps = pd(s, P_ASTEPS);
        for (j = 0; j < steps; j++)
            pat->arp_v[j] = s->arp_v[j] = fr_value(c, ((float)j + 0.5f) / (float)steps - 0.5f, nm);
    } else {
        float rough[SYN_MAX_STEPS];
        steps = pd(s, P_SSTEPS);
        for (j = 0; j < steps; j++)
            pat->seq_v[j] = fr_value(c, ((float)j + 0.5f) / (float)steps - 0.5f, nm);
        mus_roughness(fz_raw, (int)SMALL_N, steps, rough);
        mus_seq_build(pat->seq_v, rough, steps, pd(s, P_SRANGE), scale_eff(s), pd(s, P_SDENS), pat->seq_deg,
                      pat->seq_gate, pat->seq_vel);
        if (eng(si) == ENG_DRUMS) {      /* DRUMS: the SEQ window is the FRACTAL track's tone (Appendix K: the tracks
                                            have their own fractals, drum_publish) */
            float *t = fz_grv;
            for (j = 0; j < (int)SYN_EXC_N; j++)
                t[j] = fz_raw[j] - mean;
            syn_set_exc(si, t);
            drum_publish(s);
        }
    }
    return 1;
}

static void win_built(slot_t *s, int v, const fr_ctx_t *c)   /* a full build is in the cache: measure it */
{
    win_t *w = wwin(s, v);
    if (c != wctx(s, v))
        (*wctx(s, v)) = *c;
    w->nm = fr_measure(wctx(s, v), win_cache(s, v), win_n(s, v));
    w->have = (*wctx(s, v)).v;
    w->valid = 1;
    w->held = 0;
    w->fast_at = 0;
    s->vdirty[v] = 0;
    n_full += slot_of(s) == ed_slot;
}

/* The window's next step: 0 nothing to do (or not yet), 1 done by a fast path (published), 2 it needs a full build.
 * moved: want changed since the last frame (the settle time starts again). */
static int win_fast(slot_t *s, int v, int moved, uint32_t now)
{
    win_t *w = wwin(s, v);
    const fr_view_t *t = &s->want[v];
    fr_view_t g;
    float *u;
    uint32_t n = win_n(s, v), i, step;
    int32_t k = 0;
    int is2d = fr_is2d(t->func);
    if (!w->valid || s->vdirty[v])
        return 2;
    if (moved && w->fast_at)
        w->fast_at = now;
    if (!moved && w->fast_at && now - w->fast_at >= SETTLE_MS) {   /* still: measure again, at the exact view */
        if (w->held || !view_same(t, &w->have))
            return 2;
        w->fast_at = 0;
    }
    if (view_same(t, &w->have))
        return 0;
    g = *t;
    if (g.func == FR_SKETCH || (fr_is_live(g.func) && g.x != w->have.x))   /* (a drawing; a live X: no slides) */
        return 2;
    if (g.func != w->have.func || g.zoom != w->have.zoom || g.detail != w->have.detail ||
        g.morph != w->have.morph || g.morph2 != w->have.morph2 || (is2d && g.y != w->have.y))
        return 2;
    if (g.x != w->have.x) {              /* a slide: whole samples (a modulated X: snapped to them) */
        int32_t dx = (int32_t)(g.x - w->have.x);
        float kf;
        if (is2d && (*wctx(s, v)).ts != 0.0f)   /* (a tilted scanline moves in Y too) */
            return 2;
        step = x_step(&g, n);
        kf = (float)dx / (float)step;
        k = (int32_t)(kf + (kf < 0.0f ? -0.5f : 0.5f));
        if (k <= -(int32_t)n || k >= (int32_t)n)
            return 2;
        {
            int32_t r = (int32_t)(g.x - (w->have.x + (uint32_t)k * step));
            if ((r < 0 ? -r : r) > 2) {  /* not whole (2 Q32 units: the step's rounding) */
                if (!s->xmod[v])
                    return 2;
                if (!w->fast_at)
                    w->fast_at = now;
                g.x = w->have.x + (uint32_t)k * step;
            }
        }
        if (view_same(&g, &w->have))     /* less than a sample: shown at the settle */
            return 0;
    }
    if (big(s, v) && !fr_is_live(g.func) && !free_mip(slot_of(s), osc_of(v)))
        return 0;
    u = win_cache(s, v);
    if (k) {
        if (k > 0) {                     /* new[i] = old[i + k]; the last k points are new */
            for (i = 0; i + (uint32_t)k < n; i++)
                u[i] = u[i + (uint32_t)k];
            fr_prep(wctx(s, v), &g);
            fr_raw_block(wctx(s, v), u, n - (uint32_t)k, n, n);
        } else {                         /* new[i] = old[i + k]; the first -k points are new */
            for (i = n; i-- > (uint32_t)-k;)
                u[i] = u[i - (uint32_t)-k];
            fr_prep(wctx(s, v), &g);
            fr_raw_block(wctx(s, v), u, 0, (uint32_t)-k, n);
        }
        w->held = 1;                     /* (the placement stays the last full build's until the settle) */
        w->fast_at = now;
        n_slide += slot_of(s) == ed_slot;
        if (big(s, v)) {                 /* new(p) = old(p + k/n): the render glides across it (synth.h) */
            float *tg = &osc_tag[slot_of(s)][osc_of(v)];
            *tg += (float)k / (float)n;
            *tg -= f_floor(*tg);
        }
    } else {                             /* a re-finish: Y and EDGE only act in fr_finish */
        (*wctx(s, v)).v.y = g.y;
        (*wctx(s, v)).v.edge = g.edge;
        n_refin += slot_of(s) == ed_slot;
    }
    w->have = g;
    win_publish(s, v);
    return 1;
}

static void small_full(slot_t *s, int v)  /* a 256-point window, whole */
{
    fr_prep(wctx(s, v), &s->want[v]);
    fr_raw_block(wctx(s, v), win_cache(s, v), 0, SMALL_N, SMALL_N);
    win_built(s, v, wctx(s, v));
    win_publish(s, v);
}

static void job_start(int si, int v)
{
    slot_t *s = &slot[si];
    fr_prep(&job.c, &s->want[v]);
    wwin(s, v)->valid = 0;                 /* (the cache is written as it goes) */
    s->vdirty[v] = 0;
    job.slot = (uint8_t)si;
    job.view = (uint8_t)v;
    job.pos = 0;
    job.busy = 1;
    job.done = 0;
}

/* the matrix's offset on value id in slot s now: each row's source times its depth, as the render last had them */
static float mod_sum(const slot_t *s, int id)
{
    int i, si = slot_of(s);
    float t = 0.0f;
    if (!pv(s, P_MTX_ON))
        return 0.0f;
    for (i = 0; i < PRE_ROWS; i++)
        if (s->mtx[i].src != MS_OFF && s->mtx[i].src < NMS && row_id(&s->mtx[i]) == id)
            t += syn_st[si].src[s->mtx[i].src] * syn_st[si].depth[i];
    return t;
}

static int mod_routed(const slot_t *s, int id)   /* a row goes to value id (the matrix on) */
{
    int i;
    if (!pv(s, P_MTX_ON))
        return 0;
    for (i = 0; i < PRE_ROWS; i++)
        if (s->mtx[i].src != MS_OFF && row_id(&s->mtx[i]) == id)
            return 1;
    return 0;
}

/* a window's view with the matrix's offsets (section 7.4, class T), at the editing resolution of section 6.11 */
static void want_view(slot_t *s, int v)
{
    fr_view_t *w = &s->want[v];
    int f;
    float o[NWF], width;
    int nf = is_osc(v) ? FR_NFUNC : FR_NWIN;   /* (the live functions: an oscillator's only) */
    *w = s->view[v];
    s->xmod[v] = 0;
    if (!pv(s, P_MTX_ON) || w->func == FR_SKETCH)   /* (a drawing's bytes are not numbers to move) */
        return;
    for (f = 0; f < NWF; f++)
        o[f] = mod_routed(s, P_WIN(V_PW[v], f)) ? mod_sum(s, P_WIN(V_PW[v], f)) : 0.0f;
    s->xmod[v] = (uint8_t)mod_routed(s, P_WIN(V_PW[v], WF_X));
    if (o[WF_FUNC] != 0.0f) {            /* (never onto ETCHSKETCH: these bytes are no drawing) */
        w->func = (uint8_t)clampi(w->func + iround(o[WF_FUNC] * (float)(nf - 1)), 0, nf - 1);
        if (w->func == FR_SKETCH)
            w->func = s->view[v].func;
    }
    if (o[WF_EDGE] != 0.0f)
        w->edge = (uint8_t)clampi(w->edge + iround(o[WF_EDGE] * (float)(FR_NEDGE - 1)), 0, FR_NEDGE - 1);
    w->zoom = (int16_t)clampi(w->zoom + iround(o[WF_ZOOM] * 384.0f), zoom_lo(v, w->func), fr_zoom_max(w->func));
    w->detail = (uint8_t)clampi(w->detail + iround(o[WF_DETAIL] * (float)FR_DETAIL_MAX), 0, FR_DETAIL_MAX);
    w->morph = (uint16_t)clampi(w->morph + iround(o[WF_MORPH] * (float)FR_MORPH_MAX), 0, FR_MORPH_MAX);
    w->morph2 = (uint16_t)clampi(w->morph2 + iround(o[WF_MORPH2] * (float)FR_MORPH_MAX), 0, FR_MORPH_MAX);
    width = f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT);
    if (o[WF_X] != 0.0f) {               /* 100 %: one window */
        float q = o[WF_X] * width;
        q -= f_floor(q + 0.5f);
        w->x += (uint32_t)(int32_t)(f_clamp(q, -0.5f, 0.49999f) * F_Q32);
    }
    if (o[WF_Y] != 0.0f) {
        if (fr_is2d(w->func))            /* 100 %: the window's width; in 1/1024 of it */
            w->y = f_clamp(w->y + (float)iround(o[WF_Y] * 1024.0f) * (4.0f / 1024.0f) * width, -2.0f, 2.0f);
        else                             /* 100 %: two window heights; in 1/256 of one */
            w->y = f_clamp(w->y + (float)iround(o[WF_Y] * 512.0f) * (1.0f / 256.0f), -8.0f, 8.0f);
    }
}

static void mod_frame(void)              /* the main loop's matrix destinations, every frame */
{
    int si, k, v;
    for (si = 0; si < NSLOTS; si++) {
        slot_t *s = &slot[si];
        int changed = 0;
        for (k = 0; k < NDISC; k++) {    /* the lists and steps */
            int id = DISC[k], e = pv(s, id);
            if (mod_routed(s, id))
                e = par_clamp(id, e + iround(mod_sum(s, id) * (float)(REG[id].hi - REG[id].lo)));
            if (e != s->disc[k]) {
                s->disc[k] = (int16_t)e;
                changed = 1;
                if (id == P_ASTEPS)
                    s->vdirty[V_ARP] = 1;
                if (id == P_SSTEPS || id == P_SRANGE || id == P_SDENS || id == P_SCALE)
                    s->vdirty[V_SEQ] = 1;
            }
        }
        if (changed)
            slot_apply(s);
        for (v = 0; v < NVIEW; v++)
            if (has_view(si, v))
                want_view(s, v);
        if (hyb(si))
            osc_live(s);
    }
}

/* returns 1 when something on the screen changed */
static int jobs_run(uint32_t budget_ms)
{
    static fr_view_t last[NSLOTS][NVIEW];   /* last frame's want: has it moved? */
    uint32_t t0 = plat_ms();
    int i, v, r, changed = 0, small_done = 0;
    int moved[NSLOTS][NVIEW];
    for (i = 0; i < NSLOTS; i++)
        for (v = 0; v < NVIEW; v++) {
            moved[i][v] = !view_same(&slot[i].want[v], &last[i][v]);
            last[i][v] = slot[i].want[v];
        }
    if (job.busy && !job.done) {         /* a newer view: start over if less than half is done (section 6.11) */
        slot_t *s = &slot[job.slot];
        if (s->vdirty[job.view] || (!view_same(&s->want[job.view], &job.c.v) && job.pos < win_n(s, job.view) / 2u))
            job.busy = 0;
    }
    for (i = 0; i < SYN_OSC * NHYB; i++) {   /* the oscillators (the edited slot's first): fast paths now; a full
                                                build, one at a time */
        int si = hyb(ed_slot) ? (ed_slot + i / SYN_OSC) % NHYB : i / SYN_OSC, ov = V_OSCN[i % SYN_OSC];
        if (job.busy && job.slot == si && job.view == ov)
            continue;
        r = win_fast(&slot[si], ov, moved[si][ov], t0);
        changed |= r == 1;
        if (r == 2 && !job.busy)
            job_start(si, ov);
    }
    while (job.busy && !job.done) {
        uint32_t end = job.pos + 32u, n = win_n(&slot[job.slot], job.view);
        fr_raw_block(&job.c, win_cache(&slot[job.slot], job.view), job.pos, end, n);
        job.pos = end;
        if (job.pos >= n) {
            win_built(&slot[job.slot], job.view, &job.c);
            job.done = 1;
            break;
        }
        if (budget_ms && plat_ms() - t0 >= budget_ms)
            break;
    }
    if (job.busy && job.done && win_publish(&slot[job.slot], job.view)) {
        job.busy = 0;
        changed = 1;
    }
    for (i = 0; i < NSLOTS; i++) {       /* the small windows: fast paths, and full builds while there is time */
        int si = (ed_slot + i) % NSLOTS;
        for (v = 0; v < NVIEW; v++) {    /* (LFO1 .. SEQ) */
            if (big(&slot[si], v) || !has_view(si, v))
                continue;
            r = win_fast(&slot[si], v, moved[si][v], t0);
            if (r == 2 && (!small_done || !budget_ms || plat_ms() - t0 < budget_ms)) {
                small_full(&slot[si], v);
                small_done = 1;
                r = 1;
            }
            changed |= r == 1;
        }
    }
    return changed;
}

static int jobs_pending(void)
{
    int si, v;
    if (job.busy)
        return 1;
    for (si = 0; si < NSLOTS; si++)
        for (v = 0; v < NVIEW; v++)
            if (has_view(si, v) && (slot[si].vdirty[v] || !wwin(&slot[si], v)->valid))
                return 1;
    return 0;
}

/* ================================================================== the UI */
/* The pages: a ring of 34 that SELECT steps through, forward or back (docs/PLAN-V2.md section 3.1); a page button
 * jumps to its group's first page, and steps through the group when pressed again. K1..K4 always edit the page's
 * four footer values. Controls that later phases build show "--" (C_SOON). Appendix H: SEL has the oscillators'
 * pages (EDIT1 .. EDIT8), EDIT the mix, the tuning and the matrix; ARP KEYS, FX4 DIST, FX5 COMP and GLO3 are new */
enum { PG_HOME, PG_MIX1, PG_MIX2,                                                          /* (HOME) */
       PG_SAVE, PG_ARP, PG_ARP_SET, PG_STRUM, PG_SEQ, PG_SEQ_SET, PG_SONG, PG_SEQLIB, PG_REC,   /* (Appendix T: SONG;
                                                                                                  T.2: LIBRARY) */
       PG_FX1, PG_FX2, PG_FX3, PG_FX4, PG_FX5, PG_FX6,
       PG_EDIT1, PG_EDIT2, PG_EDIT3, PG_EDIT4, PG_EDIT5, PG_EDIT6, PG_EDIT7, PG_EDIT8,   /* (SEL) */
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
       C_SL = -43, C_SL_DST = -44, C_SL_UNTIL = -45, C_SL_COPY = -46 };   /* SEQ LIBRARY (Appendix T.2; T.3: a copy's
                                                                             SOURCE, DESTINATION, UNTIL, COPY) */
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
#define IS_SLEV(c) ((c) <= C_SLEV0 && (c) >= C_SLEV3)
#define SLEV_OF(c) (C_SLEV0 - (c))       /* the slot a C_SLEV control is for */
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
    [PG_MIX1] = {"HOME2", "LEVELS", B_HOME, -1, {P_OLEV1, P_OMIX, P_OLEV3, P_OLEV4}, {0}},   /* (Appendix K: were */
    [PG_MIX2] = {"HOME3", "TUNING", B_HOME, -1, {C_OSC, P_OPIT1, P_ODET1, C_OMODE}, {0}},   /* EDIT's MIX1, MIX2) */
    [PG_SAVE] = {"SAVE", "PRESET", B_SAVE, -1, {C_SV_SLOT, C_SV_CUR, C_SV_LET, C_SV_SPC}, {0}},
    [PG_ARP] = {"ARP", 0, B_ARP, V_ARP, WAVE4, {0}},
    [PG_ARP_SET] = {"ARP", "SETTINGS", B_ARP, V_ARP, {P_ADIV, P_AGATE, P_ASTEPS, P_AORDER}, {0}},
    [PG_STRUM] = {"ARP", "STRUM", B_ARP, -1, {P_STRUM, P_STROKE, P_SCHORD, P_SRING}, {0}},
    [PG_SEQ] = {"SEQ", 0, B_SEQ, V_SEQ, LWAVE4, {0}},   /* (the owner, after Appendix O: as the LFOs') */
    [PG_SEQ_SET] = {"SEQ", "SETTINGS", B_SEQ, V_SEQ, {P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS}, {0}},
    /* (Appendix T) the slot's song: the entry, its preset (END, REST, SAME or 1..32), its sequence (T.2), its bars;
     * a long SEQ turns it on and off */
    [PG_SONG] = {"SEQ", "SONG", B_SEQ, -1, {C_SG_ENT, C_SG_PRE, C_SG_SEQ, C_SG_BARS}, {0}},
    /* (Appendix T.2) the sequences: a preset's or the library's (a long SEQ loads it, SAVE stores into S01-S16) */
    [PG_SEQLIB] = {"SEQ", "COPY TO LIBRARY", B_SEQ, V_SEQ, {C_SL, C_SL_DST, C_SL_UNTIL, C_SL_COPY}, {0}},
    [PG_REC] = {"REC", "RECORD", B_REC, V_SEQ, {C_RSTEP, C_RNOTE, P_SGATE, P_SKEYS}, {0}},
    [PG_FX1] = {"FX1", "FILTER", B_FX, -1, {P_CUT, P_RES, P_DRIVE, P_FTYPE}, {0}},
    [PG_FX2] = {"FX2", "DELAY", B_FX, -1, {P_DTIME, P_DFB, P_DMIX, P_DSYNC}, {0}},
    [PG_FX3] = {"FX3", "CHORUS", B_FX, -1, {P_CTYPE, P_CRATE, P_CDEPTH, P_CMIX}, {0}},
    [PG_FX4] = {"FX4", "DIST", B_FX, -1, {P_XTYPE, P_XAMT, P_XTONE, P_XMIX}, {0}},      /* (Appendix H) */
    [PG_FX5] = {"FX5", "COMP", B_FX, -1, {P_KAMT, P_KATK, P_KREL, P_KMIX}, {0}},
    [PG_FX6] = {"FX6", "REVERB", B_FX, -1, {P_RVSEND, P_RVSIZE, P_RVTONE, C_NONE}, {0}},   /* (Appendix M.5) */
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
    [PG_EDIT7] = {"OSC4", "FUNCTION", B_SEL, V_OSC4, {C_FUNC, C_ZOOM, C_X, C_Y}, {0}},
    [PG_EDIT8] = {"OSC4", "SETTINGS", B_SEL, V_OSC4, {C_MORPH, C_MORPH2, C_EDGE, C_DETAIL}, {0}},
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
static const page_t *pgp(int p);         /* page p as the edited slot's engine has it */
/* the button groups, in ring order */
static const struct { uint8_t button, first, n; } GROUP[] = {
    {B_HOME, PG_HOME, 3}, {B_SAVE, PG_SAVE, 1}, {B_ARP, PG_ARP, 3}, {B_SEQ, PG_SEQ, 4}, {B_REC, PG_REC, 1},
    {B_FX, PG_FX1, 6}, {B_SEL, PG_EDIT1, 8}, {B_ENV, PG_ENV1, 3}, {B_LFO, PG_LFO1, 6}, {B_EDIT, PG_MTX, 1},
    {B_GLO, PG_GLO1, 6},
};
#define NGROUP ((int)(sizeof GROUP / sizeof GROUP[0]))
static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                       "PLAY", "REC", "OCT-", "OCT+"};
static const char *const VIEW_NAME[NVIEW] = {"OSC1", "LFO1", "LFO2", "ARP", "SEQ", "OSC2", "OSC3", "OSC4", "LFO3"};
static const char *view_name(int v) { return VIEW_NAME[v]; }
static const char *const SRC_NAME[NMS] = {"OFF", "ENV1", "ENV2", "LFO1", "LFO2", "ARP", "SEQ1", "SEQ2", "VEL", "KEY",
                                          "PRESS", "RAND", "WHEEL", "LFO3", "LFO4", "ENV3", "ENV4"};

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
    uint8_t osel;                        /* MIX2: the oscillator it edits, 0..3 */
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
                                        "LFO1", "LFO2", "LFO3", "ARP", "SEQ", "REC", "FX1", "FX2", "FX3", "ENV1", "ENV2",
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
            return i == 0 ? "OSC1" : i == 1 ? "OSC2" : i == 2 ? "OSC3" : "OSC4";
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
        par_fmt(P_LEVEL, pv(&slot[SLEV_OF(c)], P_LEVEL), o);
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

/* ================================================================== input */
static void sk_leave(int v, const fr_view_t *w)   /* (Appendix J) a window leaving ETCHSKETCH: its drawing kept */
{
    sk_keep_t *k = &sk_keep[ed_slot][v];
    if (w->func != FR_SKETCH)
        return;
    k->has = 1;
    k->pen = w->detail;
    k->smooth = w->rsv;
    __builtin_memcpy(k->pts, w, sizeof k->pts);
    settings_touch();
}

static void sk_enter(int v, fr_view_t *w)   /* ... and coming back to it: the drawing it had */
{
    const sk_keep_t *k = &sk_keep[ed_slot][v];
    if (w->func != FR_SKETCH || !k->has)
        return;
    __builtin_memcpy(w, k->pts, sizeof k->pts);
    w->detail = (uint8_t)(k->pen % FR_SK_N);
    w->rsv = (uint8_t)(k->smooth > 2 ? 2 : k->smooth);
}

static void view_changed(int v)          /* (the jobs see the new view next and take the cheapest path to it) */
{
    (void)v;
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

static void param_changed_s(int si, int id)   /* slot si's value id changed (Appendix P: any slot's) */
{
    slot_t *sl = &slot[si];
    int s;
    if (REG[id].scope == SC_GLOBAL) {    /* the clock, the screen: the settings, not the preset; every slot */
        for (s = 0; s < NSLOTS; s++)
            slot_apply(&slot[s]);
        settings_touch();
    } else {
        slot_apply(sl);
        sl->dirty = 1;
    }
    fu.redraw |= RD_ALL;
    if (id == P_ASTEPS)
        sl->vdirty[V_ARP] = 1;
    if (id == P_SSTEPS || id == P_SRANGE || id == P_SDENS || id == P_SCALE || id == P_SCALE_ON)
        sl->vdirty[V_SEQ] = 1;
    if ((id == P_ARP_ON || id == P_LATCH) && !pv(sl, id))   /* the arpeggiator's held (or latched) notes go */
        synth_event(si, EV_ARP_CLEAR, 0, 0);
    if (id == P_LATCH && !pv(sl, id))    /* LATCH off: every note of the slot stops (Appendix H) */
        synth_event(si, EV_ALL_OFF, 0, 0);
}
static void param_changed(int id) { param_changed_s(ed_slot, id); }

/* the SAVE page's name editor (section 5.4); its K1 (Appendix P): the 32 presets, then SYSEX: the sound, the slot's
 * presets, every slot's */
#define SV_NPOS (NPRESETS + 3)
static const char SV_CHARS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-!?.'&+";
#define NSV_CHARS ((int)sizeof SV_CHARS - 1)

static void sv_init(void)                /* the page opened: the edited slot's preset number and name */
{
    int i, end = 0;
    fu.sv_slot = ES->preset;
    for (i = 0; i < PRE_NAME; i++) {
        char c = i < PRE_NAME_MAX ? ES->name[i] : 0;
        int k, ok = 0;
        if (!c) {
            for (; i < PRE_NAME; i++)
                fu.sv_name[i] = ' ';
            break;
        }
        for (k = 0; k < NSV_CHARS; k++)
            ok |= SV_CHARS[k] == c;
        fu.sv_name[i] = ok ? c : ' ';
    }
    fu.sv_name[PRE_NAME] = 0;
    for (i = 0; i < PRE_NAME_MAX; i++)
        if (fu.sv_name[i] != ' ')
            end = i + 1;
    fu.sv_cur = (uint8_t)(end < PRE_NAME_MAX ? end : PRE_NAME_MAX - 1);   /* after the name: ready to add to it */
}

static void save_turn(int c, int32_t d)
{
    int i, n = d < 0 ? -d : d;
    char *nm = fu.sv_name;
    switch (c) {
    case C_SV_SLOT: {
        fu.sv_slot = (uint8_t)((fu.sv_slot - 1 + d % SV_NPOS + SV_NPOS) % SV_NPOS + 1);
        break;
    }
    case C_SV_CUR: {
        int k = fu.sv_cur + d;
        fu.sv_cur = (uint8_t)(k < 0 ? 0 : k > PRE_NAME_MAX - 1 ? PRE_NAME_MAX - 1 : k);
        break;
    }
    case C_SV_LET: {                     /* through " ", A-Z, 0-9, - ! ? . ' & + */
        int k = 0;
        for (i = 0; i < NSV_CHARS; i++)
            if (SV_CHARS[i] == nm[fu.sv_cur])
                k = i;
        nm[fu.sv_cur] = SV_CHARS[(k + d % NSV_CHARS + NSV_CHARS) % NSV_CHARS];
        break;
    }
    case C_SV_SPC:                       /* right: a space in at the cursor; left: the cursor's letter out */
        while (n--) {
            if (d > 0) {
                for (i = PRE_NAME_MAX - 1; i > fu.sv_cur; i--)
                    nm[i] = nm[i - 1];
                nm[fu.sv_cur] = ' ';
            } else {
                for (i = fu.sv_cur; i < PRE_NAME_MAX - 1; i++)
                    nm[i] = nm[i + 1];
                nm[PRE_NAME_MAX - 1] = ' ';
            }
        }
        break;
    }
    fu.redraw |= RD_MAIN;
}

static void matrix_turn(int c, int32_t d, int mult)   /* the MATRIX page: the row, and its source, dest and depth */
{
    pre_row_t *r = &ES->mtx[fu.mrow];
    switch (c) {
    case C_MROW:
        fu.mrow = (uint8_t)clampi(fu.mrow + d, 0, PRE_ROWS - 1);
        fu.redraw |= RD_ALL;
        return;
    case C_MSRC: {                       /* (the owner's order, Appendix N.5: not the stored numbers' order) */
        static const uint8_t ORD[] = {MS_OFF, MS_VEL, MS_KEY, MS_PRESS, MS_ENV1, MS_ENV2, MS_ENV3,
                                      MS_LFO1, MS_LFO2, MS_LFO3, MS_WHEEL, MS_RAND,   /* (N.6: no LFO4, ENV4) */
                                      MS_ARP, MS_SEQ1, MS_SEQ2};
        const int no = (int)sizeof ORD;
        int k, at = 0;
        for (k = 0; k < no; k++)
            if (ORD[k] == r->src)
                at = k;
        r->src = ORD[(at + (int)(d % no) + no) % no];
        break;
    }
    case C_MDST: {
        int id = dst_list[clampi(dst_index(row_id(r)) + d * (mult < 4 ? mult : 4), 0, n_dst - 1)];
        r->dst_lo = (uint8_t)(id & 0xFF);
        r->dst_hi = (uint8_t)(id >> 8);
        break;
    }
    case C_MDEP:
        r->depth = (int8_t)par_step(P_MD0, r->depth, d, mult);
        break;
    }
    slot_apply(ES);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

/* ------------------------------------------------------- recording (section 6.10) */
static int rec_steps(void) { return clampi(syn_par[ed_slot].seq_steps, 1, PRE_STEPS); }

static void rec_set(int i, int note, int vel)   /* a step of the edited slot: REC_GEN, REC_REST, REC_TIE or a note */
{
    ES->rec[i].note = (uint8_t)note;
    ES->rec[i].vel = (uint8_t)(note >= REC_NOTE0 ? vel : 0);
    rec_publish(ES);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

/* a step recorded or edited while the SEQ's FUNCTION is a window's: the sequence as it plays (every step GEN) becomes
 * the recorded one, and FUNCTION becomes RECORD, so the edit is heard over what was playing */
static void rec_take(void)
{
    if (pv(ES, P_SSRC))
        return;
    __builtin_memset(ES->rec, 0, sizeof ES->rec);
    pset(ES, P_SSRC, 1);
    param_changed(P_SSRC);
}

static int rec_gen_note(int i)           /* the note the fractal plays at step i (a rest: the root) */
{
    const syn_params_t *p = &syn_par[ed_slot];
    int n = 60 + p->root + (syn_pat[ed_slot].seq_gate[i] ? scale_note(p->scale, syn_pat[ed_slot].seq_deg[i]) : 0);
    return clampi(n, REC_NOTE0, 127);
}

static void rec_turn(int c, int32_t d, int mult)
{
    if (c == C_RSTEP) {                  /* the cursor, wrapping at STEPS */
        int n = rec_steps();
        fu.rec_cur = (uint8_t)(((fu.rec_cur + d) % n + n) % n);
        fu.redraw |= RD_MAIN;
    } else {                             /* NOTE: GEN, REST, SUSTAIN, then the notes up to G9 */
        int r = rec_eff(ES, fu.rec_cur), vel = ES->rec[fu.rec_cur].vel ? ES->rec[fu.rec_cur].vel : 100;
        if (r >= REC_NOTE0) {
            r += d * (mult > 1 ? 12 : 1);    /* a fast spin: octaves */
            r = r < REC_NOTE0 ? REC_TIE : r > 127 ? 127 : r;
        } else {                         /* past SUSTAIN: the fractal's note there */
            r += d;
            r = r > REC_TIE ? rec_gen_note(fu.rec_cur) : r < REC_GEN ? REC_GEN : r;
        }
        rec_take();
        rec_set(fu.rec_cur, r, vel);
    }
}

static void rec_key(int k, int note, int vel)   /* key k played while armed */
{
    int n = rec_steps(), i;
    if (note < REC_NOTE0)
        return;
    rec_take();
    fu.rec_at[k] = 0;
    if (syn_st[ed_slot].seq_playing) {   /* real time: this step, or the next one late in it */
        int cur = syn_st[ed_slot].seq_step;
        i = cur < 0 ? 0 : syn_st[ed_slot].seq_pos < REC_LATE ? cur : (cur + 1) % n;
        if (cur >= 0 && i != cur)        /* it sounds now: the next step doesn't play it again */
            synth_event(ed_slot, EV_REC_SKIP, i, 0);
        fu.rec_at[k] = (uint8_t)(i + 1);
        fu.rec_from[k] = (uint8_t)(cur < 0 ? 0 : cur);
    } else {                             /* step: at the cursor, which moves on */
        i = fu.rec_cur % n;
        fu.rec_cur = (uint8_t)((i + 1) % n);
    }
    rec_set(i, note, vel);
}

/* key k let go while recording in real time: the steps it was held through become SUSTAIN (the step it is let go in
 * too, from half way through it) */
static void rec_release(int k)
{
    int n = rec_steps(), i = fu.rec_at[k] - 1, cur = syn_st[ed_slot].seq_step, adv, off, ties, j;
    fu.rec_at[k] = 0;
    if (i < 0 || i >= n || cur < 0 || !syn_st[ed_slot].seq_playing || ES->rec[i].note < REC_NOTE0)
        return;
    adv = (cur - fu.rec_from[k] + n) % n;   /* steps the sequencer moved on while the key was down */
    off = (i - fu.rec_from[k] + n) % n;     /* 1: it was recorded on the next step (played late) */
    ties = adv - off - (syn_st[ed_slot].seq_pos < 0.5f);
    if (ties > n - 1)
        ties = n - 1;
    for (j = 1; j <= ties; j++)
        rec_set((i + j) % n, REC_TIE, 0);
}

static void rec_clear(void)              /* REC held: every step a rest, FUNCTION RECORD: a clean sheet to record on */
{
    int i;
    if (eng(ed_slot) == ENG_DRUMS) {     /* DRUMS: every track's steps off, every track RECORD */
        __builtin_memset(ES->rec, 0, sizeof ES->rec);
        for (i = 0; i < SYN_TRACKS; i++)
            pset(ES, P_DFUNC0 + i, DF_RECORD);
        param_changed(P_DFUNC0);
        fu.rec_cur = 0;
        app_say("PATTERN CLEARED", "ALL TRACKS OFF");
        return;
    }
    for (i = 0; i < PRE_STEPS; i++)
        ES->rec[i].note = REC_REST, ES->rec[i].vel = 0;
    pset(ES, P_SSRC, 1);
    param_changed(P_SSRC);
    fu.rec_cur = 0;
    app_say("STEPS CLEARED", "ALL RESTS");
}

static void go_page(int p);

static void rec_arm(void)                /* REC pressed: armed (and the REC page), or off */
{
    fu.rec_armed ^= 1u;
    if (fu.rec_armed && fu.page != PG_REC)
        go_page(PG_REC);
    app_say(fu.rec_armed ? "RECORD ARMED" : "RECORD OFF",
            !fu.rec_armed                                  ? ""
            : eng(ed_slot) == ENG_DRUMS && !syn_st[ed_slot].seq_playing ? "WHITE KEYS: STEPS"
            : syn_st[ed_slot].seq_playing                  ? "PLAY OVER THE SEQ"
                                                           : "KEYS FILL THE STEPS");
    fu.redraw |= RD_ALL;
}

/* ----------------------------------------------------- DRUMS' steps (section 8.6) */
static void drum_changed(void)           /* the edited slot's pattern edited */
{
    drum_publish(ES);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

/* a step of a generated track edited: the track takes the steps it plays (FUNCTION RECORD), so the edit is heard over
 * them */
static void drum_take(int tr)
{
    int n = drum_steps(ES), i;
    if (pv(ES, P_DFUNC0 + tr) == DF_RECORD)
        return;
    for (i = 0; i < n; i++)
        drum_put(ES, tr, drum_at(ES, tr, i), syn_drum[tr][i]);
    if (pv(ES, P_DFUNC0 + tr) >= DF_FRAC0)   /* (Appendix V: its Y is no rotation) */
        pset(ES, P_DROT0 + tr, 0);
    pset(ES, P_DFUNC0 + tr, DF_RECORD);
    param_changed(P_DFUNC0 + tr);
}

static void drum_step_set(int tr, int i, int v)   /* step i (as it plays) of track tr */
{
    drum_take(tr);
    drum_put(ES, tr, drum_at(ES, tr, i), v);
    drum_changed();
}

static void drum_turn(int c, int32_t d)
{
    if (c == C_TRACK) {
        fu.dtrack = (uint8_t)(((fu.dtrack + d) % SYN_TRACKS + SYN_TRACKS) % SYN_TRACKS);
        fu.redraw |= RD_ALL;
    } else {                             /* VALUE: OFF, HIT, ACCENT */
        int i = fu.rec_cur % rec_steps();
        drum_step_set(fu.dtrack, i, clampi(syn_drum[fu.dtrack][i] + d, 0, 2));
    }
}

/* key k on the DRUMS slot (Appendix K): the black keys play the drums (and pick the one the pages and the white keys
 * edit), KICK on F#3 .. FRACTAL on A#4; the white keys are that drum's steps 1-16, each press on (a hit) or off.
 * With more than 16 steps (Appendix N): the top F# shows steps 17-32 on the white keys, the top C# or D# steps 1-16
 * again (OCT+ and OCT- do as well). Armed with the transport running, the drums record in real time */
static int key_black(int k) { int m = k % 12; return m == 1 || m == 3 || m == 5 || m == 8 || m == 10; }   /* (0: F) */
static int key_ord(int k)                /* k's place among the keys of its colour, from 0 */
{
    int i, n = 0;
    for (i = 0; i < k; i++)
        n += key_black(i) == key_black(k);
    return n;
}

#define DK_PAGE1 8                       /* the black keys after the drums: C#5 and D#5 show steps 1-16, F#5 17-32 */
#define DK_PAGE2 10
static int drum_page(void) { return fu.dpage && rec_steps() > 16 ? 16 : 0; }   /* the white keys' first step */

static void drum_key(int k, int vel)
{
    int playing = syn_st[ed_slot].seq_playing, n = rec_steps(), tr = key_ord(k);
    if (!key_black(k)) {                 /* a step of the edited drum */
        int i = tr + drum_page();
        if (i < n) {
            fu.rec_cur = (uint8_t)i;
            drum_step_set(fu.dtrack, i, syn_drum[fu.dtrack][i] ? 0 : 1);
        }
        return;
    }
    if (tr >= SYN_TRACKS) {              /* (Appendix N) the step pages */
        if (n <= 16) {
            app_say("STEPS 1-16", "ALL ON THE WHITE KEYS");
            return;
        }
        fu.dpage = tr >= DK_PAGE2;
        fu.redraw |= RD_ALL;
        app_say(fu.dpage ? "STEPS 17-32" : "STEPS 1-16", "ON THE WHITE KEYS");
        return;
    }
    fu.dtrack = (uint8_t)tr;
    fu.redraw |= RD_ALL;
    synth_event(ed_slot, EV_NOTE_ON, SYN_TRACK_GM[tr], vel);
    if (fu.rec_armed && playing) {       /* real time: this step, or the next one late in it */
        int cur = syn_st[ed_slot].seq_step, i = cur < 0 ? 0 : syn_st[ed_slot].seq_pos < REC_LATE ? cur : (cur + 1) % n;
        if (cur >= 0 && i != cur)        /* it sounds now: the next step doesn't play it again */
            synth_event(ed_slot, EV_REC_SKIP, i + SYN_MAX_STEPS * (tr + 1), 0);
        drum_step_set(tr, i, vel > 100 ? 2 : 1);
    }
}

static void turn(int i, int32_t d, int mult)   /* K1..K4: d detents at speed mult (1, 4 or 16) */
{
    int c = page_ctl(i), v = page_view(fu.page);
    int m16 = mult;
    fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    if (c == C_NONE)
        return;
    if (c == C_SOON) {
        app_say(ctl_name(i), "COMING IN V2");
        return;
    }
    if (IS_SLEV(c)) {                    /* GLO2 SLOTS: a slot's HOME LEVEL, from any slot (Appendix H) */
        int g = SLEV_OF(c), x = par_step(P_LEVEL, pv(&slot[g], P_LEVEL), d, mult);
        if (x != pv(&slot[g], P_LEVEL)) {
            pset(&slot[g], P_LEVEL, x);
            slot_apply(&slot[g]);
            slot[g].dirty = 1;
            fu.redraw |= RD_ALL;
        }
        return;
    }
    if (c == C_GSLOT) {                  /* GLO3 (Appendix K): the slot whose colours K2 and K3 pick */
        fu.gslot = (uint8_t)(((fu.gslot + d) % NSLOTS + NSLOTS) % NSLOTS);
        fu.redraw |= RD_ALL;
        return;
    }
    if (IS_SONG(c)) {                    /* (Appendix T) SEQ SONG */
        song_turn(c, d, mult);
        return;
    }
    if (IS_SL(c)) {                      /* (Appendix T.2) SEQ LIBRARY */
        sl_turn(c, d);
        return;
    }
    if (IS_SCO(c)) {                     /* GLO6 SCOPE (Appendix S): a list each, not wrapping */
        int k = C_SC0 - c, x = clampi(sc_set[k] + d, 0, SC_N[k] - 1);
        if (x != sc_set[k]) {
            sc_set[k] = (uint8_t)x;
            settings_touch();
            fu.redraw |= RD_ALL;
        }
        return;
    }
    if (c == C_COL1 || c == C_COL2) {
        uint8_t *k = &slot_col[fu.gslot][c == C_COL2];
        *k = (uint8_t)(((*k + d) % NCOL + NCOL) % NCOL);
        slot_palette(ed_slot);
        settings_touch();
        fu.redraw |= RD_ALL;
        return;
    }
    if (IS_SV(c)) {                      /* the SAVE page */
        save_turn(c, d);
        return;
    }
    if (IS_MTX(c)) {
        matrix_turn(c, d, mult);
        return;
    }
    if (IS_REC(c)) {
        rec_turn(c, d, mult);
        return;
    }
    if (IS_DRM(c)) {
        drum_turn(c, d);
        return;
    }
    if (c == C_OSC) {
        fu.osel = (uint8_t)(((fu.osel + d) % SYN_OSC + SYN_OSC) % SYN_OSC);
        fu.redraw |= RD_ALL;
        return;
    }
    if (c == C_OMODE) {                  /* (OSC1 has none: it is the mix) */
        if (fu.osel & 3)
            c = P_OMOD[fu.osel & 3];
        else
            return;
    }
    if (c >= 0) {                        /* a parameter */
        int id = ctl_param(c), x = drum_lim(ES, id, par_step(id, pv(ES, id), d, mult));
        if (x != pv(ES, id)) {
            if (id >= P_DFUNC0 && id < P_DFUNC0 + SYN_TRACKS
                && (x >= DF_FRAC0) != (pv(ES, id) >= DF_FRAC0)) {   /* (Appendix V: ROTATE and a fractal's Y share
                                                                       a value: from 0 again) */
                pset(ES, P_DROT0 + id - P_DFUNC0, 0);
            }
            pset(ES, id, x);
            if (id >= P_DFUNC0 && id < P_DFUNC0 + SYN_TRACKS)   /* (and ZOOM or HITS as the new FUNCTION reads it) */
                pset(ES, P_DDENS0 + id - P_DFUNC0, drum_lim(ES, P_DDENS0 + id - P_DFUNC0,
                                                           pv(ES, P_DDENS0 + id - P_DFUNC0)));
            param_changed(id);
            cc_out_param(id, x);
        }
        return;
    }
    if (!w)
        return;
    if (w->func == FR_SKETCH && c != C_FUNC) {   /* ETCHSKETCH: K1 moves the pen across, K2 up and down (drawing), K3
                                                    SMOOTH, K4 shakes the drawing away */
        if (c == C_ZOOM)
            fr_sk_pen(w, d, 0);
        else if (c == C_X)
            fr_sk_pen(w, 0, d);
        else if (c == C_Y)
            fr_sk_smooth(w, d);
        else if (c == C_DETAIL)
            fr_sk_shake(w);
        else if (c == C_MORPH) {         /* (Appendix J) RANDOM: a new drawing each detent; RESET: the sine again */
            if (!rng_state)
                rng_state = 0x2545F491u;
#ifndef PLAT_HOST
            rng_state ^= plat_ticks24();
#endif
            fr_sk_random(w, &rng_state);
        } else if (c == C_MORPH2)
            fr_sk_draw(w, 0);
        else
            return;
        view_changed(v);
        return;
    }
    /* a window (section 6.11): a slow detent is the finest step, a fast spin 16 of them */
    switch (c) {
    case C_ZOOM:                         /* 1/16 octave */
        w->zoom = (int16_t)clampi(w->zoom + d * m16, zoom_lo(v, w->func), fr_zoom_max(w->func));
        break;
    case C_X:                            /* one table sample: 1/1024 of the window */
        w->x += (uint32_t)(int32_t)(d * m16) * x_step(w, is_osc(v) ? win_n(ES, v) : SYN_TABLE);
        break;
    case C_Y:
        if (fr_is2d(w->func))            /* the scanline: 1/1024 of the window's width */
            w->y = f_clamp(w->y + (float)(d * m16) * (4.0f / 1024.0f) *
                                      f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT), -2.0f, 2.0f);
        else                             /* 1/256 of the window's height */
            w->y = f_clamp(w->y + (float)(d * m16) * (1.0f / 256.0f), -8.0f, 8.0f);
        break;
    case C_FUNC:
        if (v == V_SEQ && eng(ed_slot) != ENG_DRUMS) {   /* the functions, then RECORD: the recorded steps (kept
                                                            while it is not) */
            int n = FR_NWIN + 1, f = pv(ES, P_SSRC) ? FR_NWIN : (int)w->func;
            f = (int)((f + d % n + n) % n);
            pset(ES, P_SSRC, f == FR_NWIN);
            param_changed(P_SSRC);
            if (f == FR_NWIN || f == (int)w->func)
                break;
            sk_leave(v, w);
            fr_defaults(w, f);
            sk_enter(v, w);
        } else {                         /* (an oscillator's: all; an LFO's: not STRING (Appendix J: CHAOS yes, the
                                            synth runs an attractor); ARP's: not the live ones) */
            int lfo = is_lfo(v), n = is_osc(v) ? FR_NFUNC : FR_NWIN + lfo;
            int f = lfo && w->func == FR_CHAOS ? FR_NWIN : (int)w->func;
            f = (int)((f + d % n + n) % n);
            if (lfo && f == FR_NWIN)
                f = FR_CHAOS;
            sk_leave(v, w);
            fr_defaults(w, f);
            sk_enter(v, w);
        }
        break;
    case C_MORPH:                        /* 0.1 % */
        w->morph = (uint16_t)clampi(w->morph + d * m16, 0, FR_MORPH_MAX);
        break;
    case C_MORPH2:
        w->morph2 = (uint16_t)clampi(w->morph2 + d * m16, 0, FR_MORPH_MAX);
        break;
    case C_DETAIL:                       /* a tenth of an octave */
        w->detail = (uint8_t)clampi(w->detail + d * m16, 0, FR_DETAIL_MAX);
        break;
    case C_EDGE:
        w->edge = (uint8_t)((w->edge + (uint32_t)(d % FR_NEDGE + FR_NEDGE)) % FR_NEDGE);
        break;
    }
    view_changed(v);
    cc_out_win(v, c, w);
}

static int is_opage(int p) { return p >= PG_EDIT1 && p <= PG_EDIT8; }   /* the oscillators' pages (SEL) */
static int is_edit(int p) { return p == PG_MIX1 || p == PG_MIX2 || p == PG_MTX; }   /* (long SEL: RANDOMIZE) */
static int win_page(int p)               /* an LFO, ARP or SEQ page: a long SEL edits its window */
{
    return (pgp(p)->view >= V_LFO && pgp(p)->view <= V_SEQ) || pgp(p)->view == V_LFO3;
}

static const page_t *pgp(int p)
{
    int e = eng(ed_slot), own = fu.edit_view == V_OSC;   /* (EDIT1/EDIT2 on another window: as FRACTAL's) */
    if (e == ENG_DRUMS) {
        if (p >= PG_EDIT1 && p <= PG_EDIT4 && (p > PG_EDIT2 || own))
            return &PG_DRM[p - PG_EDIT1];
        if (p == PG_SEQ || p == PG_SEQ_SET)
            return &PG_DRM[4 + p - PG_SEQ];
        if (p == PG_REC)
            return &PG_DRM[6];
    }
    return &PG[p];
}

/* the edited slot's engine has page p (section 8.1). FRACTAL (slots 1-3): all. DRUMS: EDIT1 .. EDIT4 (its own; EDIT1
 * and EDIT2 a window's when a long SEL opened them), no MIX, ARP or ENV pages (its SEQ, SEQ SET and REC are its own) */
static int pg_ok(int p)
{
    int e = eng(ed_slot);
    if (e == ENG_FRACTAL)
        return 1;
    if (is_opage(p))
        return p <= PG_EDIT4 && (p <= PG_EDIT2 || fu.edit_view == V_OSC);
    if (p == PG_MIX1 || p == PG_MIX2)
        return 0;
    if (e == ENG_DRUMS && (p == PG_ARP || p == PG_ARP_SET || p == PG_STRUM || p == PG_ENV1 ||
                           p == PG_ENV2 || p == PG_ENV3))
        return 0;
    return 1;
}

static int ring_step(int p, int32_t d)   /* SELECT: d pages on in the ring, past the ones the engine hasn't */
{
    int dir = d < 0 ? -1 : 1, k;
    int32_t n = d < 0 ? -d : d;
    while (n-- > 0)
        for (k = 0; k < NPAGE; k++) {
            p = (p + dir + NPAGE) % NPAGE;
            if (pg_ok(p))
                break;
        }
    return p;
}

static void go_page(int p)
{
    if (is_opage(p) && (!is_opage(fu.page) || p > PG_EDIT2))   /* reached any way but a long SEL: OSC1 */
        fu.edit_view = V_OSC;
    if (p == PG_GLO3 && fu.page != PG_GLO3)
        fu.gslot = ed_slot;
    if (p == PG_SAVE && fu.page != PG_SAVE)
        sv_init();
    if (p == PG_SEQLIB && fu.page != PG_SEQLIB) {   /* (T.3) opened: SOURCE the slot's own preset's (OWN) */
        fu.sl_place = (uint8_t)((ES->preset - 1) % NPRESETS);
        fu.sl_arm = 0;
    }
    fu.page = (uint8_t)p;
    fu.shown = -1;
    fu.redraw |= RD_ALL;
}

static void group_button(int b)          /* the group's first page; pressed again in the group, its next */
{
    int g, k;
    for (g = 0; g < NGROUP; g++)
        if (GROUP[g].button == b) {
            int p = fu.page, in = p >= GROUP[g].first && p < GROUP[g].first + GROUP[g].n;
            int i = in ? p - GROUP[g].first + 1 : 0;
            for (k = 0; k < GROUP[g].n; k++, i++)   /* (the engine's pages only) */
                if (pg_ok(GROUP[g].first + i % GROUP[g].n)) {
                    go_page(GROUP[g].first + i % GROUP[g].n);
                    return;
                }
            app_say(BTN_NAME[b], "NOT IN THIS ENGINE");
            return;
        }
}

/* SEL (Appendix H): the oscillators' pages, EDIT1 .. EDIT8 in turn (DRUMS: EDIT1 .. EDIT4). A long SEL on an LFO,
 * ARP or SEQ page opens EDIT1/EDIT2 for that page's window instead (SEL then turns between those two) */
static void sel_button(void)
{
    if (fu.edit_view != V_OSC && (fu.page == PG_EDIT1 || fu.page == PG_EDIT2)) {
        fu.page = fu.page == PG_EDIT1 ? PG_EDIT2 : PG_EDIT1;   /* (go_page would go back to OSC1) */
        fu.shown = -1;
        fu.redraw |= RD_ALL;
        return;
    }
    group_button(B_SEL);
}

static void edit_window(void)            /* a long SEL on a window page: EDIT1 for its window */
{
    fu.edit_view = (uint8_t)pgp(fu.page)->view;
    fu.page = PG_EDIT1;
    fu.shown = -1;
    fu.redraw |= RD_ALL;
    app_say("EDIT", view_name(fu.edit_view));
}

static void octave_step(int d)
{
    int o = pv(ES, P_OCT) + d;
    char t[8];
    fu.oct_d = 0;
    fu.oct_at = plat_ms();
    if (o < -3 || o > 3)
        return;
    fu.oct_d = (int8_t)d;                /* (OCT- + OCT+ undoes it: the screensaver) */
    fu.oct_dirty = ES->dirty;            /* (... and its edited mark) */
    pset(ES, P_OCT, o);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
    if (eng(ed_slot) == ENG_DRUMS)       /* (the drums: OCT+ steps 17-32 on the white keys, OCT- 1-16) */
        fu.dpage = o > 0;
    t_int(t, o);
    if (o > 0) {
        char u[8] = "+";
        t_cat(u, t);
        app_say("OCTAVE", u);
    } else {
        app_say("OCTAVE", t);
    }
}

static void slot_took(int si)            /* a slot's working copy replaced (a song's entry: the ARP keeps its notes) */
{
    if (si == 0 && migrated) {           /* slot 1's old sound is gone: the settings may replace FRC1 now */
        migrated = 0;
        settings_touch();
    }
    slot_apply(&slot[si]);
    fu.rnd_at = fu.drnd_at = 0;
    fu.redraw |= RD_ALL;
}

static void slot_loaded(int si)          /* a slot's working copy replaced: into the engine, the windows again */
{
    slot_took(si);
    synth_event(si, EV_ARP_CLEAR, 0, 0);
    fu.rnd_at = fu.drnd_at = 0;
    fu.redraw |= RD_ALL;
}

static int preset_write(int si, int n)   /* slot si's working copy into its preset n: one bank rewritten */
{
    int b = (n - 1) / PRE_PER_BANK;
    if (bu_held)
        return -1;
    frx_rx_drop();
    slot_to_pre(&slot[si], &pre_tmp);
    bank_read(si, b);
    BK->p[(n - 1) % PRE_PER_BANK] = pre_tmp;
    if (bank_write(si, b) != 0)
        return -1;
    names_from_bank(si, b);
    slot[si].preset = (uint8_t)n;
    slot[si].dirty = 0;
    sq_cur[si] = SQ_OWN;                 /* (Appendix T.2) its sequence is its preset's now */
    if (si == 0 && migrated)
        migrated = 0;
    settings_save();                     /* (now: a power cut after SAVE keeps the slot on its preset) */
    return 0;
}

static void save_to(int n, const char *name)   /* the edited slot, named name (0: as it is), into preset n */
{
    char t[24] = "SAVED TO ", u[4] = {(char)('0' + n / 10), (char)('0' + n % 10), 0, 0};
    if (name) {                          /* the SAVE page's name, its trailing spaces cut */
        int i, end = 0;
        for (i = 0; i < PRE_NAME && name[i]; i++)
            if (name[i] != ' ')
                end = i + 1;
        for (i = 0; i < end; i++)
            ES->name[i] = name[i];
        ES->name[end] = 0;
        if (!end)
            name_set(ES, "INIT");
    }
    if (preset_write(ed_slot, n) == 0) {
        t_cat(t, u);
        app_say(t, ES->name);
        go_page(PG_HOME);                /* (Appendix O) saved: back to HOME */
    } else {
        app_say("SAVE", bu_held ? "BUSY: BACKUP" : "FAILED");
    }
    fu.redraw |= RD_ALL;
}

static void save(void) { save_to(ES->preset, 0); }   /* quick save (long SAVE): over the slot's own preset */

static void randomize(void)              /* long SEL on the SEL and EDIT pages (section 6.12): the sound; within 3 s: undo */
{
    uint32_t now = plat_ms();
    if (fu.rnd_at && now - fu.rnd_at < UNDO_MS && undo_slot == ed_slot) {
        pre_keep_seq(&pre_undo);
        ES->dirty = undo_dirty;
        slot_loaded(ed_slot);
        app_say("RANDOMIZE", "UNDONE");
        return;
    }
    slot_to_pre(ES, &pre_undo);
    undo_dirty = ES->dirty;
    undo_slot = ed_slot;
    frx_rx_drop();
    pre_tmp = pre_undo;
#ifndef PLAT_HOST
    rng_state ^= plat_ticks24();         /* every press a new sound (the harness: the same draws every run) */
#endif
    if (!rng_state)
        rng_state = 0x2545F491u;
    pre_randomize(&pre_tmp, &rng_state, 1,   /* the sound alone: the ARP, SEQ and REC stay; as strange as the factory's */
                  (clampi(ES->preset, 1, NPRESETS) - 1) * 100 / (NPRESETS - 1));   /* preset there (Appendix N.7) */
    pre_keep_seq(&pre_tmp);
    ES->dirty = 1;
    slot_loaded(ed_slot);
    fu.rnd_at = now ? now : 1;
    app_say("RANDOMIZED", "HOLD SEL: UNDO");
    fu.msg_until = now + UNDO_MS;
}

/* (Appendix S) EUCLID's HITS (P_DDENS0) for h of n steps, as drum_hits shares them out with the sequence's DENSITY;
 * -1: that DENSITY can't give h */
static int drum_euclid_for(const slot_t *sl, int h, int n)
{
    int x = (h * 100 + n / 2) / n - (pv(sl, P_SDENS) - 50), k = clampi(x + pv(sl, P_SDENS) - 50, 0, 100);
    return x >= 0 && x <= 100 && (k * n + 50) / 100 == h ? x : -1;
}

/* (Appendix S) a long SEQ on DRUMS' SEQ pages: a new drum sequence, the same STEPS, RATE, DENSITY and SWING. KICK and
 * SNARE always play steadily, as EUCLID or RECORD: the kick on every beat (4 steps) or on 1 and 3 with a push, the
 * snare on the backbeat (with a ghost note now and then). Each other track is blank (RECORD, no steps) or EUCLID or a
 * fractal with random settings; the hats are seldom blank. Another long SEQ within 3 s: undone */
static void drum_seq_random(void)
{
    static const uint8_t BLANK[SYN_TRACKS] = {0, 0, 50, 15, 55, 60, 50, 50};   /* % blank, by track */
    uint32_t now = plat_ms(), *r = &rng_state;
    int n = drum_steps(ES), tr, i, v;
    if (fu.drnd_at && now - fu.drnd_at < UNDO_MS && undo_slot == ed_slot) {
        pre_keep_seq(&pre_undo);
        ES->dirty = undo_dirty;
        slot_loaded(ed_slot);
        app_say("DRUM SEQUENCE", "UNDONE");
        return;
    }
    slot_to_pre(ES, &pre_undo);
    undo_dirty = ES->dirty;
    undo_slot = ed_slot;
    fu.rnd_at = 0;
#ifndef PLAT_HOST
    rng_state ^= plat_ticks24();
#endif
    if (!rng_state)
        rng_state = 0x2545F491u;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        for (i = 0; i < SYN_MAX_STEPS; i++)
            drum_put(ES, tr, i, 0);
        pset(ES, P_DROT0 + tr, 0);
        pset(ES, P_DFUNC0 + tr, DF_RECORD);
    }
    /* KICK: EUCLID on the beats (if DENSITY lets it), or RECORD: the beats, 1 and 3 with a push, or the beats and
     * the last 16th */
    v = rng_range(r, 0, 3);
    if (v == 0 && n >= 4 && (i = drum_euclid_for(ES, n / 4, n)) >= 0) {
        pset(ES, P_DFUNC0, DF_EUCLID);
        pset(ES, P_DDENS0, i);
    } else {
        for (i = 0; i < n; i++) {
            int b = i % 16;
            if (b % 4 == 0 && (v != 2 || b % 8 == 0))
                drum_put(ES, 0, i, i == 0 ? 2 : 1);
            else if ((v == 2 && b == 10) || (v == 3 && b == 14))
                drum_put(ES, 0, i, 1);
        }
        if (n < 4)
            drum_put(ES, 0, 0, 2);
    }
    /* SNARE: EUCLID an eighth of the steps, 4 on (the backbeat), or RECORD: the backbeat, a ghost now and then */
    v = rng_range(r, 0, 2);
    if (v == 0 && n >= 8 && (i = drum_euclid_for(ES, n / 8, n)) >= 0) {
        pset(ES, P_DFUNC0 + 1, DF_EUCLID);
        pset(ES, P_DDENS0 + 1, i);
        pset(ES, P_DROT0 + 1, 4);
    } else {
        for (i = 0; i < n; i++) {
            int b = i % 16;
            if (b == 4 || b == 12)
                drum_put(ES, 1, i, 2);
            else if (v == 2 && (b == 7 || b == 15) && rng_range(r, 0, 1))
                drum_put(ES, 1, i, 1);
        }
        if (n < 8)
            drum_put(ES, 1, n / 2, 2);
    }
    for (tr = 2; tr < SYN_TRACKS; tr++) {   /* the others */
        int k = rng_range(r, 0, 99);
        if (k < BLANK[tr])
            continue;                    /* (RECORD, no steps) */
        if (rng_range(r, 0, 1)) {        /* EUCLID: 1 in 8 .. 3 in 4 of the steps, anywhere */
            int h = clampi(n * rng_range(r, 12, 75) / 100, 1, n), x = drum_euclid_for(ES, h, n);
            pset(ES, P_DFUNC0 + tr, DF_EUCLID);
            pset(ES, P_DDENS0 + tr, x >= 0 ? x : clampi(h * 100 / n, 0, 100));
            pset(ES, P_DROT0 + tr, rng_range(r, 0, n - 1));
        } else {                         /* a fractal, a random window */
            pset(ES, P_DFUNC0 + tr, DF_FRAC0 + rng_range(r, 0, DF_N - DF_FRAC0 - 1));
            pset(ES, P_DDENS0 + tr, rng_range(r, 0, 100));
            pset(ES, P_DX0 + tr, rng_range(r, 0, 127));
        }
    }
    drum_publish(ES);
    for (v = 0, tr = 2; tr < SYN_TRACKS; tr++)   /* (none of them heard: the closed hat on the offbeats) */
        for (i = 0; i < n; i++)
            v |= syn_drum[tr][i];
    if (!v && n >= 4) {
        for (i = 2; i < n; i += 4)
            drum_put(ES, 3, i, 1);
        pset(ES, P_DFUNC0 + 3, DF_RECORD);
    }
    for (tr = 0; tr < SYN_TRACKS; tr++)
        param_changed(P_DFUNC0 + tr);
    drum_changed();
    fu.drnd_at = now ? now : 1;
    app_say("DRUM SEQUENCE", "HOLD SEQ: UNDO");
    fu.msg_until = now + UNDO_MS;
}

static void preset_turn(int32_t d, uint32_t now)   /* PRESET: the edited slot's next preset, loaded on a pause */
{
    int t;
    if (ES->dirty && !fu.pre_pending && (!fu.warn_until || now >= fu.warn_until)) {
        fu.warn_until = now + WARN_MS;   /* edits would go: say so first, and a turn within WARN_MS goes ahead */
        app_say("UNSAVED", "TURN AGAIN");
        fu.msg_until = fu.warn_until;
        return;
    }
    t = fu.pre_pending ? fu.pre_target : ES->preset;
    fu.pre_target = (uint8_t)((t - 1 + d % NPRESETS + NPRESETS) % NPRESETS + 1);
    fu.pre_pending = 1;
    fu.pre_at = now;
    fu.warn_until = 0;
    fu.msg_until = 0;
    fu.shown = -1;
    fu.redraw |= RD_TOP;
}

/* ============================================================ SONG (Appendix T) */
static void pc_out(int s);
static int song_len(int s)               /* the entries before the first END */
{
    int n = 0;
    while (n < SONG_N && song[s][n].pre != SONG_END)
        n++;
    return n;
}

static int song_live(int s) { return song_on[s] && song_len(s) > 0; }

static int song_bars(int s)              /* (T.3) the song's length: its entries' bars */
{
    int k, n = song_len(s), bars = 0;
    for (k = 0; k < n; k++)
        bars += song[s][k].bars;
    return bars;
}   /* the slot's sequence follows its song */

static void song_rest(int s, int rest)   /* a REST entry: the sequence steps silently (or no longer) */
{
    if (sg[s].rest == rest)
        return;
    sg[s].rest = (uint8_t)rest;
    syn_par[s].seq_on = !rest;
}

/* (Appendix T.2) slot s's sequence w (SQ_*: OWN, its preset's) into its working copy over its sound; 0: an empty
 * library place (the sequence it has stays) */
static int sq_take(int s, int w)
{
    sq_rec_t r;
    if (!sq_read(s, w == SQ_OWN ? slot[s].preset - 1 : w - 1, &r))
        return 0;
    sq_to_slot(&slot[s], &r);
    sq_cur[s] = (uint8_t)w;
    if (w != SQ_OWN)                     /* (another's sequence: the working copy is not its preset now) */
        slot[s].dirty = 1;
    return 1;
}

/* entry k: its preset into the slot (unless it is there, or SAME), then its sequence (unless the slot has it), or a
 * REST */
static void song_enter(int s, int k)
{
    const song_ent_t *e = &song[s][k];
    int took = 0, w;
    sg[s].ent = (uint8_t)k;
    if (e->pre == SONG_REST) {
        song_rest(s, 1);
        return;
    }
    sg[s].rest = 0;                      /* (slot_apply: the sequence sounds) */
    if (e->pre != SONG_SAME && slot[s].preset != e->pre - SONG_PRE + 1) {   /* (the same preset again: kept as it
                                                                               is, edits and all) */
        slot_from_preset(s, e->pre - SONG_PRE + 1);
        took = 2;
    }
    w = sq_canon(song_seq[s][k], slot[s].preset);
    if (w != sq_cur[s] && sq_take(s, w)) /* (the sequence it has already: kept, edits and all) */
        took |= 1;
    if (took) {
        slot_took(s);                    /* (the settings aren't written: a song changes presets every few bars) */
        if (took & 2)
            pc_out(s);
    } else {
        syn_par[s].seq_on = 1;
    }
}

static void song_start(int s)            /* a song from entry 1 (before its sequence starts) */
{
    if (!song_live(s))
        return;
    song_enter(s, 0);
    sg[s].run = 0;                       /* (song_frame finds entry 1 again from the render's new start) */
}

/* each frame: each song follows its sequence. A sequence (re)started (song_gen) finds its entry from where it is;
 * then, a step (at least 60 ms, at most a beat) before an entry ends, the next one's preset is loaded and the
 * render told to play step 1 at its first bar (EV_SEQ_AT: the steps between are silent) */
static void song_frame(void)
{
    int s, k, n;
    for (s = 0; s < NSLOTS; s++) {
        volatile syn_status_t *st = &syn_st[s];
        uint32_t gen = st->song_gen;     /* (before song_tk: the render writes song_tk first) */
        int32_t tk = st->song_tk, lead;
        if (!song_live(s) || !st->seq_playing) {
            sg[s].run = 0;
            song_rest(s, 0);
            continue;
        }
        n = song_len(s);
        if (!sg[s].run || gen != sg[s].gen) {
            int32_t total = 0, bar = tk > 0 ? tk / 96 : 0, b;
            for (k = 0; k < n; k++)
                total += song[s][k].bars;
            b = bar % total;
            for (k = 0; k < n - 1 && b >= song[s][k].bars; k++)
                b -= song[s][k].bars;
            sg[s].run = 1;
            sg[s].gen = gen;
            sg[s].next = bar - b + song[s][k].bars;
            song_enter(s, k);
            continue;
        }
        lead = (int32_t)(SYN_DIV_BEATS[syn_par[s].seq_div % SYN_NDIV] * 24.0f);
        if (lead > 24)
            lead = 24;
        if (lead < (int32_t)(tempo_now() * 0.024f) + 1)   /* (60 ms of ticks: tempo / 60 x 24 x 0.06) */
            lead = (int32_t)(tempo_now() * 0.024f) + 1;
        if (tk >= sg[s].next * 96 - lead) {
            k = sg[s].ent + 1 < n ? sg[s].ent + 1 : 0;
            song_enter(s, k);
            synth_event(s, EV_SEQ_AT, sg[s].next > 0xFFFF ? 0xFFFF : sg[s].next, 0);
            sg[s].next += song[s][k].bars;
        }
    }
}

static void song_pre_text(int pre, char *o)   /* an entry's preset as the page shows it: END, REST, SAME, 01 .. 32 */
{
    if (pre == SONG_END || pre == SONG_REST || pre == SONG_SAME) {
        o[0] = 0;
        t_cat(o, pre == SONG_END ? "END" : pre == SONG_REST ? "REST" : "SAME");
        return;
    }
    pre -= SONG_PRE - 1;
    o[0] = (char)('0' + pre / 10);
    o[1] = (char)('0' + pre % 10);
    o[2] = 0;
}

static void song_edited(void)            /* the edited slot's song changed: kept; a playing song finds its entry */
{
    sg[ed_slot].run = 0;
    settings_touch();
    fu.redraw |= RD_ALL;
}

/* (Appendix T.2) the preset whose sound entry k of slot s plays: its own, or for SAME the nearest entry's before it
 * that names one (none: the slot's preset now) */
static int song_own(int s, int k)
{
    for (; k >= 0; k--)
        if (song[s][k].pre >= SONG_PRE && song[s][k].pre < SONG_SAME)
            return song[s][k].pre - SONG_PRE + 1;
    return slot[s].preset;
}

static int song_has_seq(int pre) { return pre != SONG_END && pre != SONG_REST; }   /* (an entry that plays) */

/* K2's list: END, REST, SAME, 01 .. 32 (the codes: SONG_END, SONG_REST, SONG_SAME, SONG_PRE ..) */
static int song_pre_ord(int pre) { return pre == SONG_SAME ? 2 : pre >= SONG_PRE ? 3 + pre - SONG_PRE : pre; }
static int song_ord_pre(int o) { return o == 2 ? SONG_SAME : o >= 3 ? SONG_PRE + o - 3 : o; }

static void song_turn(int c, int32_t d, int mult)   /* the SONG page's knobs */
{
    int k = fu.sg_cur % SONG_N, x, n = song_len(ed_slot);
    song_ent_t *e = &song[ed_slot][k];
    switch (c) {
    case C_SG_ENT:                       /* (up to the END after the last: K2 there makes the song longer) */
        x = clampi(fu.sg_cur + d, 0, n < SONG_N ? n : SONG_N - 1);
        if (x == fu.sg_cur)
            return;
        fu.sg_cur = (uint8_t)x;
        fu.redraw |= RD_ALL;
        return;
    case C_SG_PRE:                       /* END, REST, SAME, 1 .. 32 (an END entry starts as the slot's preset) */
        if (e->pre == SONG_END && d > 0) {
            x = SONG_PRE + slot[ed_slot].preset - 1;
            song_seq[ed_slot][k] = SQ_OWN;
        } else {
            x = song_ord_pre(clampi(song_pre_ord(e->pre) + d, 0, 2 + NPRESETS));
        }
        if (x == e->pre)
            return;
        e->pre = (uint8_t)x;
        break;
    case C_SG_SEQ: {                     /* (Appendix T.2) P01 .. P32, S01 .. S16; its own preset's shown as OWN */
        int own = song_own(ed_slot, k), v = song_seq[ed_slot][k];
        if (!song_has_seq(e->pre))
            return;
        x = clampi((v == SQ_OWN ? SQ_P0 + own - 1 : v) + d, SQ_P0, SQ_END - 1);
        x = sq_canon(x, own);
        if (x == v)
            return;
        song_seq[ed_slot][k] = (uint8_t)x;
        break;
    }
    case C_SG_BARS:
        x = clampi(e->bars + d * (mult > 1 ? 4 : 1), 1, SONG_BARS);
        if (x == e->bars)
            return;
        e->bars = (uint8_t)x;
        break;
    }
    song_edited();
}

static void song_toggle(void)            /* (Appendix T.2) a long SEQ on SEQ SONG: the slot's song on or off */
{
    song_on[ed_slot] = (uint8_t)!song_on[ed_slot];
    app_say("SONG", song_on[ed_slot] ? (song_len(ed_slot) ? "ON" : "ON: NO ENTRIES") : "OFF");
    song_edited();
}

static void song_ins(void)               /* a long SEL on SEQ SONG: the entry copied in after itself */
{
    song_ent_t *e = song[ed_slot];
    uint8_t *q = song_seq[ed_slot];
    int k = fu.sg_cur % SONG_N, i;
    if (song_len(ed_slot) >= SONG_N || e[k].pre == SONG_END) {
        app_say("SONG", song_len(ed_slot) >= SONG_N ? "32 ENTRIES: FULL" : "NOTHING TO COPY");
        return;
    }
    for (i = SONG_N - 1; i > k; i--) {
        e[i] = e[i - 1];
        q[i] = q[i - 1];
    }
    fu.sg_cur = (uint8_t)(k + 1);
    app_say("ENTRY COPIED", "");
    song_edited();
}

static void song_del(void)               /* a long REC on SEQ SONG: the entry goes, the rest move up */
{
    song_ent_t *e = song[ed_slot];
    uint8_t *q = song_seq[ed_slot];
    int k = fu.sg_cur % SONG_N, i;
    if (e[k].pre == SONG_END) {
        app_say("SONG", "NOTHING TO DELETE");
        return;
    }
    for (i = k; i < SONG_N - 1; i++) {
        e[i] = e[i + 1];
        q[i] = q[i + 1];
    }
    e[SONG_N - 1].pre = SONG_END;
    e[SONG_N - 1].bars = 4;
    q[SONG_N - 1] = SQ_OWN;
    app_say("ENTRY DELETED", "");
    song_edited();
}

/* ============================================================ SEQ LIBRARY (Appendix T.2) */

static void sl_label(int q, char *o) { sq_text(SQ_P0 + q, o); }   /* place q (0..47): P01 .. P32, S01 .. S16 */


#define SL_ARM_MS 5000u                  /* (T.3) K4 COPY: its second turn within this */
#define SL_NQ (NPRESETS + SQ_N)          /* the places: P01 .. P32, S01 .. S16 */

static int sl_armed(uint32_t now) { return fu.sl_arm && now - fu.sl_arm < SL_ARM_MS; }

static void sq_to_pre(preset_t *p, int e, const sq_rec_t *r)   /* a sequence into a stored preset (its sound kept) */
{
    fr_view_t w;
    int i, n;
    const int16_t *id = sq_ids(e, &n);
    __builtin_memcpy(p->rec, r->rec, sizeof r->rec);
    __builtin_memcpy(&w, r->view, sizeof w);
    if (!view_bad(&w) && w.func < FR_NWIN)
        pre_view_put(p, PW_SEQ, &w);
    for (i = 0; i < n; i++)
        if (id[i] < p->nvals)
            p->val[id[i]] = (int16_t)clampi(r->v[i], REG[id[i]].lo, REG[id[i]].hi);
    pre_seal(p);                         /* (its CRC again: a bank's preset that fails it reads as INIT) */
}

/* (T.3) K4 COPY's second turn: the SOURCE's sequence into DESTINATION .. UNTIL (the source itself skipped), each
 * preset bank and the library object rewritten once; a place the slot plays (IN USE) is put into it too */
static void sl_copy(void)
{
    int src = fu.sl_place % SL_NQ, a = fu.sl_dst % SL_NQ, z = fu.sl_until > fu.sl_dst ? fu.sl_until % SL_NQ : a;
    int q, b, n = 0, bad = 0, use = 0;
    sq_rec_t r;
    char t[8], u[24];
    sq_text(sq_canon(SQ_P0 + src, ES->preset), t);   /* (the slot's own preset's: OWN) */
    if (bu_held) {
        app_say("NOT COPIED", "BUSY");
        return;
    }
    frx_rx_drop();
    if (!sq_read(ed_slot, src, &r)) {
        app_say(t, "EMPTY: NOTHING TO COPY");
        return;
    }
    for (b = a / PRE_PER_BANK; b * PRE_PER_BANK <= z && b < NBANKS; b++) {   /* the presets' own, a bank at a time */
        int any = 0;
        bank_read(ed_slot, b);
        for (q = b * PRE_PER_BANK; q < (b + 1) * PRE_PER_BANK; q++)
            if (q >= a && q <= z && q != src) {
                sq_to_pre(&BK->p[q % PRE_PER_BANK], eng(ed_slot), &r);
                any = 1;
                n++;
            }
        if (any && bank_write(ed_slot, b) != 0)
            bad = 1;
    }
    if (z >= NPRESETS) {                 /* the library's */
        sq_bank_read(ed_slot);
        for (q = a > NPRESETS ? a : NPRESETS; q <= z; q++)
            if (q != src) {
                SQB->r[ed_slot & 1][(q - NPRESETS) % SQ_N] = r;
                n++;
            }
        if (plat_store_save((uint32_t)(OBJ_SEQ0 + ed_slot / 2), fz_io, sizeof(sq_bank_t)) != 0)
            bad = 1;
    }
    for (q = a; q <= z; q++)             /* the one the slot plays: the copy plays (no edit to save over it) */
        if (q != src && sq_canon(SQ_P0 + q, ES->preset) == sq_cur[ed_slot])
            use = 1;
    if (use) {
        sq_to_slot(ES, &r);
        slot_took(ed_slot);
    }
    fu.redraw |= RD_ALL;
    if (bad) {
        app_say("COPY", "NOT ALL WRITTEN");
        return;
    }
    u[0] = 0;
    t_cat(u, "COPIED TO ");
    t_int(u + 10, n);
    t_cat(u, n == 1 ? " PLACE" : " PLACES");
    app_say(t, u);
}

static void sl_turn(int c, int32_t d)    /* SEQ LIBRARY's knobs */
{
    uint32_t now = plat_ms();
    int x;
    if (c == C_SL_COPY) {                /* clockwise: asked, then copied; anticlockwise: not */
        if (d < 0) {
            if (sl_armed(now))
                app_say("COPY", "CANCELLED");
            fu.sl_arm = 0;
        } else if (sl_armed(now)) {
            fu.sl_arm = 0;
            sl_copy();
        } else {
            char t[8], u[8], m[28];
            fu.sl_arm = now ? now : 1;
            sq_text(sq_canon(SQ_P0 + fu.sl_place % SL_NQ, ES->preset), t);
            sl_label(fu.sl_dst % SL_NQ, u);
            m[0] = 0;
            t_cat(m, t);
            t_cat(m, " TO ");
            t_cat(m, u);
            if (fu.sl_until > fu.sl_dst) {
                sl_label(fu.sl_until % SL_NQ, u);
                t_cat(m, "-");
                t_cat(m, u);
            }
            app_say("SURE? TURN AGAIN", m);
            fu.msg_until = fu.sl_arm + SL_ARM_MS;
        }
        fu.redraw |= RD_ALL;
        return;
    }
    fu.sl_arm = 0;                       /* (another knob: the question goes) */
    if (c == C_SL) {
        x = clampi(fu.sl_place + d, 0, SL_NQ - 1);
        if (x == fu.sl_place)
            return;
        fu.sl_place = (uint8_t)x;
    } else if (c == C_SL_DST) {          /* (UNTIL follows: never before it) */
        x = clampi(fu.sl_dst + d, 0, SL_NQ - 1);
        if (x == fu.sl_dst)
            return;
        fu.sl_dst = (uint8_t)x;
        if (fu.sl_until < x)
            fu.sl_until = (uint8_t)x;
    } else {                             /* UNTIL: DESTINATION (-- : it alone) .. S16 */
        x = clampi(fu.sl_until + d, fu.sl_dst, SL_NQ - 1);
        if (x == fu.sl_until)
            return;
        fu.sl_until = (uint8_t)x;
    }
    fu.redraw |= RD_ALL;
}

static void sl_store(void)               /* SAVE on SEQ LIBRARY: the slot's sequence into DESTINATION (S01 .. S16) */
{
    int q = fu.sl_dst % SL_NQ;
    sq_rec_t r;
    char t[8];
    sl_label(q, t);
    if (q < NPRESETS) {                  /* (a preset's own: saved with the preset, SAVE's page) */
        app_say(t, "SAVE IT AS ITS PRESET");
        return;
    }
    sq_from_slot(ES, &r);
    if (sq_write(ed_slot, q - NPRESETS, &r) != 0) {
        app_say(t, "NOT STORED");
        return;
    }
    sq_cur[ed_slot] = (uint8_t)(SQ_P0 + q);
    fu.redraw |= RD_ALL;
    app_say("SEQUENCE STORED", t);
}

static void transport(void)              /* PLAY (Appendix H): the edited slot's sequence starts (in step with any
                                            other slot playing) or stops. (Appendix T) a song starts from entry 1, its
                                            step 1 on the next bar line if another slot is on the clock */
{
    int run = !syn_st[ed_slot].seq_playing;
    if (run)
        song_start(ed_slot);
    synth_event(ed_slot, run ? EV_SEQ_PLAY : EV_SEQ_STOP, 0, run && song_live(ed_slot));
    if (run && glob[P_MCLK] == CLK_FOLLOW && !syn_ext.running)   /* (Appendix M: it steps on the master's clock) */
        app_say("PLAY", "WAITING FOR CLOCK");
    else
        app_say(run ? "PLAY" : "STOP", "");
}

static void seq_all(int run)             /* (Appendix Q) every slot's sequence: from step 1 together, or stopped */
{
    int s;
    if (!run) {
        for (s = 0; s < NSLOTS; s++)
            synth_event(s, EV_SEQ_STOP, 0, 0);
        app_say("STOP", "ALL SLOTS");
    } else if (glob[P_MCLK] == CLK_FOLLOW) {   /* (the master's clock: each starts on it, as PLAY does) */
        for (s = 0; s < NSLOTS; s++)
            if (!syn_st[s].seq_playing) {
                song_start(s);
                synth_event(s, EV_SEQ_PLAY, 0, 0);
            }
        app_say("PLAY ALL SLOTS", syn_ext.running ? "" : "WAITING FOR CLOCK");
    } else {
        for (s = 0; s < NSLOTS; s++)     /* (Appendix T) every song from entry 1 */
            song_start(s);
        synth_event(ed_slot, EV_SEQ_ALL, (1 << NSLOTS) - 1, 0);
        app_say("PLAY ALL SLOTS", "FROM STEP 1");
    }
}

static void glo_play(void)               /* (Appendix Q) GLO held, PLAY: all four from step 1; all four playing: stop */
{
    int s, n = 0;
    for (s = 0; s < NSLOTS; s++)
        n += syn_st[s].seq_playing != 0;
    seq_all(n < NSLOTS);
}

static void toggle(int id)               /* a long press: an on/off value */
{
    int on = !pv(ES, id);
    pset(ES, id, on);
    param_changed(id);
    app_say(REG[id].name, on ? "ON" : id == P_FLT_ON ? "BYPASS" : "OFF");
}

static void play_all(void)               /* (Appendix L) a long PLAY: the sequences that played when it went down,
                                            and the edited slot's, start again from step 1 together, with every
                                            running ARP */
{
    static const char *const N[] = {"", "1 SLOT", "2 SLOTS", "3 SLOTS", "4 SLOTS"};
    int m = fu.play_mask | 1 << ed_slot, o, n = 0;
    if (glob[P_MCLK] == CLK_FOLLOW) {    /* (Appendix M: a restart here would leave the master's bar) */
        app_say("FROM STEP 1", "CLOCK FOLLOWED");
        return;
    }
    for (o = 0; o < NSLOTS; o++)         /* (Appendix T) their songs from entry 1 */
        if (m >> o & 1)
            song_start(o);
    synth_event(ed_slot, EV_SEQ_ALL, m, 0);
    for (o = 0; o < NSLOTS; o++)
        n += m >> o & 1;
    app_say("FROM STEP 1", N[n]);
}

/* ============================================================ MIDI CC (Appendix M) */
/* the fixed map: a CC sets its value as if the knob were turned to that place in its range */
static const struct { uint8_t cc; int16_t id; } CC_MAP[] = {
    {5, P_GLIDE}, {7, P_LEVEL}, {10, P_PAN}, {71, P_RES}, {72, P_REL}, {73, P_ATK}, {74, P_CUT}, {75, P_DEC},
    {76, P_LRATE}, {77, P_L2RATE}, {78, P_L3RATE}, {91, P_RVSEND}, {92, P_DMIX}, {93, P_CMIX}, {94, P_XAMT}};
#define NCC_MAP ((int)(sizeof CC_MAP / sizeof CC_MAP[0]))
#define CC_K0 20                         /* CC 20..23: K1..K4 of the page shown (the edited slot's) */
#define CC_WIN0 102                      /* CC 102..117: OSC1..OSC4's ZOOM, X, Y, MORPH (slots 1-3) */
static const uint8_t OSCV[4] = {V_OSC, V_OSC2, V_OSC3, V_OSC4};

static int cc_id(const slot_t *sl, int id)   /* a synced LFO's RATE: its division, as the knob turns it */
{
    if (id == P_LRATE && pv(sl, P_LSYNC))
        return P_LDIV;
    if (id == P_L2RATE && pv(sl, P_L2SYNC))
        return P_L2DIV;
    if (id == P_L3RATE && pv(sl, P_L3SYNC))   /* (Appendix O) */
        return P_L3DIV;
    return id;
}
static int cc_to(int id, int v) { return REG[id].lo + (v * (REG[id].hi - REG[id].lo) + 63) / 127; }
static int cc_from(int id, int x)
{
    int r = REG[id].hi - REG[id].lo;
    return r > 0 ? clampi(((x - REG[id].lo) * 127 + r / 2) / r, 0, 127) : 0;
}

static int win_what(int c)               /* a window control as the CCs number it: 0 ZOOM, 1 X, 2 Y, 3 MORPH (-1) */
{
    return c == C_ZOOM ? 0 : c == C_X ? 1 : c == C_Y ? 2 : c == C_MORPH ? 3 : -1;
}

static void cc_win_set(fr_view_t *w, int what, int v)   /* v 0..127 across the value's range */
{
    switch (what) {
    case 0: w->zoom = (int16_t)(v * fr_zoom_max(w->func) / 127); break;
    case 1: w->x = (uint32_t)v << 25; break;   /* (the whole period; the 2-D pan range) */
    case 2: w->y = (float)(v - 64) * (fr_is2d(w->func) ? 1.5f : 2.0f) * (1.0f / 64.0f); break;
    default: w->morph = (uint16_t)(v * FR_MORPH_MAX / 127); break;
    }
}

static int cc_win_get(const fr_view_t *w, int what)
{
    int zm = fr_zoom_max(w->func);
    switch (what) {
    case 0: return zm > 0 ? clampi(w->zoom * 127 / zm, 0, 127) : 0;
    case 1: return (int)(w->x >> 25);
    case 2: return clampi(64 + (int)(w->y * 64.0f / (fr_is2d(w->func) ? 1.5f : 2.0f)), 0, 127);
    default: return clampi(w->morph * 127 / FR_MORPH_MAX, 0, 127);
    }
}

static void cc_send(int s, uint32_t cc, int v)   /* CC OUT (CC on IN + OUT): on the slot's channel, over USB */
{
    if (glob[P_MCC] == CC_INOUT)
        plat_midi_send(0x0Bu | (0xB0u | mch_out(s)) << 8 | cc << 16 | (uint32_t)(v & 127) << 24, TO_USB);
}

static void cc_out_param(int id, int x)  /* a knob turned a value of the fixed map */
{
    int i;
    for (i = 0; i < NCC_MAP; i++)
        if (cc_id(ES, CC_MAP[i].id) == id)
            cc_send(ed_slot, CC_MAP[i].cc, cc_from(id, x));
}

static void cc_out_win(int v, int c, const fr_view_t *w)   /* ... or an oscillator's ZOOM, X, Y or MORPH */
{
    int o, what = win_what(c);
    if (what < 0 || !hyb(ed_slot) || w->func == FR_SKETCH)
        return;
    for (o = 0; o < 4; o++)
        if (OSCV[o] == v)
            cc_send(ed_slot, (uint32_t)(CC_WIN0 + 4 * o + what), cc_win_get(w, what));
}

static void cc_apply(int s, int cc, int v)   /* a CC for slot s (main loop) */
{
    slot_t *sl = &slot[s];
    uint8_t keep = ed_slot;
    int i, id = -1, wv = -1, what = -1;
    for (i = 0; i < NCC_MAP; i++)
        if (CC_MAP[i].cc == cc)
            id = cc_id(sl, CC_MAP[i].id);
    if (cc >= CC_K0 && cc < CC_K0 + 4 && s == ed_slot) {   /* the knobs on screen: a value, or a window's */
        int c = page_ctl(cc - CC_K0);
        if (c >= 0)
            id = ctl_param(c);
        else if (win_what(c) >= 0 && page_view(fu.page) >= 0) {
            wv = page_view(fu.page);
            what = win_what(c);
        }
    }
    if (cc >= CC_WIN0 && cc < CC_WIN0 + 16 && hyb(s)) {
        wv = OSCV[(cc - CC_WIN0) / 4];
        what = (cc - CC_WIN0) % 4;
    }
    ed_slot = (uint8_t)s;                /* (param_changed and view_changed act on the edited slot) */
    if (wv >= 0 && sl->view[wv].func != FR_SKETCH) {
        cc_win_set(&sl->view[wv], what, v);
        view_changed(wv);
    }
    if (id >= 0 && par_in_eng(id, eng(s))) {
        int x = cc_to(id, v);
        if (x != pv(sl, id)) {
            pset(sl, id, x);
            param_changed(id);
        }
    }
    ed_slot = keep;
}

static void pc_out(int s)                /* (PROGRAM on, Appendix Q) the preset slot s just loaded, as a Program
                                            Change on its channel: 128, s * 32 + preset - 1; SLOT, preset - 1 */
{
    uint32_t n = (uint32_t)(slot[s].preset - 1) & 31u;
    if (glob[P_MPC] == PC_OFF)
        return;
    if (glob[P_MPC] == PC_128)
        n += (uint32_t)s * NPRESETS;
    plat_midi_send(0x0Cu | (0xC0u | mch_out(s)) << 8 | (n & 127u) << 16, TO_USB);
}

static void slot_edit(int s)             /* the edited slot: its engine, colour, pages and destinations (ALGO) */
{
    char t[24] = "SLOT ", u[8];
    int k;
    for (k = 0; k < SYN_NLFO; k++)       /* (the slot left: its LFOs only while a row reads them, not for a page) */
        syn_par[ed_slot].lfo_on[k] = row_uses(ES, k == 0 ? MS_LFO1 : k == 1 ? MS_LFO2 : MS_LFO3);
    ed_slot = (uint8_t)s;
    slot_palette(ed_slot);
    dst_init(eng(ed_slot));
    if (!pg_ok(fu.page))
        go_page(PG_HOME);
    if (fu.page == PG_SEQLIB) {          /* (T.3) SEQ COPY TO LIBRARY: SOURCE the new slot's own preset's */
        fu.sl_place = (uint8_t)((ES->preset - 1) % NPRESETS);
        fu.sl_arm = 0;
    }
    fu.mrow = fu.mtop = 0;
    t_int(u, ed_slot + 1);
    t_cat(t, u);
    app_say(t, SYN_ENGINE_NAME[eng(ed_slot)]);
    fu.pre_pending = 0;
    settings_touch();
    fu.redraw |= RD_ALL;
}

static void cc_frame(void)               /* the CCs and Program Changes that came in */
{
    while (cc_qr != cc_qw) {
        uint32_t e = cc_q[cc_qr % CC_Q];
        int s = (int)(e >> 24) % NSLOTS, n = (int)(e >> 8 & 0x7Fu);
        cc_qr++;
        if (e >> 16 & 1u) {              /* Program Change n: preset n + 1 (of 32), at once; on 128, slot n / 32's
                                            (Appendix Q), which becomes the edited slot. Not sent back */
            char t[16] = "PROGRAM ", u[8];
            if (glob[P_MPC] == PC_128) {
                s = n / NPRESETS % NSLOTS;
                if (s != ed_slot)
                    slot_edit(s);
            }
            slot_from_preset(s, n % NPRESETS + 1);
            slot_loaded(s);
            settings_touch();
            if (s == ed_slot) {
                fu.pre_pending = 0;
                t_int(u, n % NPRESETS + 1);
                t_cat(t, u);
                app_say(t, ES->name);
            }
        } else {
            cc_apply(s, n, (int)(e & 0x7Fu));
        }
    }
}

/* ============================================================ SysEx: presets to and from a computer (Appendix P) */
/* Over USB: F0 7D 46 52 cmd body sum F7 (7D: non-commercial; "FR"). sum: the body's bytes added, & 7F. Every number
 * in 7-bit bytes, the lowest first; a preset's bytes packed 7 to 8 (the first byte of each group: their top bits).
 * The computer asks (HELLO, GET, BULK, GLOBALS_GET, NAMES_GET), sets (SET, VIEW, FUNC, ROW, NAME, STEPS: a slot's working
 * copy, as a knob would; LOAD, STORE) or sends a preset (DUMP: preset n of slot s, n 0 the working copy, unsaved);
 * the FM-1 answers (INFO, DUMP, GLOBALS, NAMES, ACK, END) and sends dumps from the SAVE page. docs/PLAN-V2.md
 * Appendix P has the whole of it; web/editor/fractal.js speaks it. */
#define SX_H0 0x7Du
#define SX_H1 0x46u                      /* 'F' */
#define SX_H2 0x52u                      /* 'R' */
#define SX_PROTO 1u
enum { SXC_HELLO = 0x01, SXC_INFO = 0x02, SXC_GET = 0x10, SXC_BULK = 0x11, SXC_GLOBALS_GET = 0x12,
       SXC_NAMES_GET = 0x13, SXC_PERF_GET = 0x14, SXC_DUMP = 0x20, SXC_GLOBALS = 0x22, SXC_NAMES = 0x23, SXC_PERF = 0x24, SXC_SET = 0x30, SXC_VIEW = 0x31,
       SXC_ROW = 0x32, SXC_NAME = 0x33, SXC_STEPS = 0x34, SXC_FUNC = 0x35, SXC_TRANSPORT = 0x36,
       SXC_NOTE = 0x37, SXC_RANDOMIZE = 0x38, SXC_LOAD = 0x40, SXC_STORE = 0x41, SXC_ACK = 0x50,
       SXC_END = 0x51 };
enum { SXE_OK, SXE_FRAME, SXE_ENGINE, SXE_VERSION, SXE_BUSY, SXE_FLASH, SXE_RANGE };
#define SX_ALL 0x7F                      /* BULK's slot: every slot; SET's: a global value */
#define SX_PART ((uint32_t)sizeof(preset_t) / 2u)   /* a dump's two parts: 478 bytes each */
#define SX_PACKED(n) ((n) + ((n) + 6u) / 7u)
#define SX_DUMP_N (9u + SX_PACKED(SX_PART) + 2u)    /* a dump frame: 558 bytes (fm1-base takes 640 between F0 and F7) */
_Static_assert(sizeof(preset_t) % 2u == 0u && SX_DUMP_N <= SX_MAXF, "a dump part fits a frame");
#define sxb fz_scr.sx                    /* a frame being sent (built and sent in one call: the scratch is free) */
static uint32_t frx_n;
static struct {                          /* a preset coming in (two DUMP parts into pre_tmp) */
    uint8_t s, n, got;
    uint32_t at;
} frx_rx;
static struct {                          /* a bulk going out (BULK, the SAVE page's SLOT and ALL): slot s's preset n,
                                            part k, up to slot s1 */
    uint8_t on, s, s1, n, k;
    uint16_t count, total;               /* presets sent; to send */
    uint32_t sess, at;
} frx_tx;
#ifdef PLAT_HOST
static int frx_taken, frx_err = -1;        /* (the harness) dumps taken; the last ACK's status */
#endif
static void saver_stop(uint32_t btn, uint32_t keys);

static void frx_rx_drop(void) { frx_rx.got = 0; }   /* pre_tmp is used for something else */

static uint32_t frx_pack(uint8_t *o, const uint8_t *b, uint32_t n)
{
    uint32_t i, j, k = 0;
    for (i = 0; i < n; i += 7u) {
        uint32_t m = n - i < 7u ? n - i : 7u, hi = 0;
        for (j = 0; j < m; j++)
            hi |= (uint32_t)(b[i + j] >> 7) << j;
        o[k++] = (uint8_t)hi;
        for (j = 0; j < m; j++)
            o[k++] = (uint8_t)(b[i + j] & 0x7Fu);
    }
    return k;
}

static int frx_unpack(uint8_t *o, uint32_t n, const uint8_t *p, uint32_t np)   /* 0: not n bytes packed */
{
    uint32_t i, j, k = 0;
    if (np != SX_PACKED(n))
        return 0;
    for (i = 0; i < n; i += 7u) {
        uint32_t m = n - i < 7u ? n - i : 7u, hi = p[k++];
        for (j = 0; j < m; j++)
            o[i + j] = (uint8_t)(p[k++] | (hi >> j & 1u) << 7);
    }
    return 1;
}

static void frx_start(uint32_t cmd)
{
    sxb[0] = 0xF0u, sxb[1] = SX_H0, sxb[2] = SX_H1, sxb[3] = SX_H2, sxb[4] = (uint8_t)cmd;
    frx_n = 5;
}
static void frx_b(uint32_t v) { sxb[frx_n++] = (uint8_t)(v & 0x7Fu); }
static void frx_14(uint32_t v) { frx_b(v), frx_b(v >> 7); }
static int frx_end(void)                  /* the sum and F7, then out: 0 sent */
{
    uint32_t i, sum = 0;
    for (i = 5; i < frx_n; i++)
        sum += sxb[i];
    sxb[frx_n++] = (uint8_t)(sum & 0x7Fu);
    sxb[frx_n++] = 0xF7u;
    return plat_sysex_send(sxb, frx_n);
}

static void frx_ack(uint32_t cmd, int st, int s, int n)
{
#ifdef PLAT_HOST
    frx_err = st;
#endif
    frx_start(SXC_ACK);
    frx_b(cmd), frx_b((uint32_t)st), frx_b((uint32_t)s), frx_b((uint32_t)n);
    frx_end();
}

static int frx_part(int s, int n, const preset_t *p, int k)   /* part k of preset n of slot s (n 0: a working copy) */
{
    frx_start(SXC_DUMP);
    frx_b((uint32_t)s), frx_b((uint32_t)n), frx_b((uint32_t)k), frx_b(2);
    frx_n += frx_pack(sxb + frx_n, (const uint8_t *)p + SX_PART * (uint32_t)k, SX_PART);
    return frx_end();
}

static int frx_dump_work(int s, const char *name)   /* slot s's working copy (named name: 0 its own), both parts */
{
    preset_t *p = &BK->p[0];             /* (the bank buffer: free between frames) */
    slot_to_pre(&slot[s], p);
    if (name) {
        pre_name(p, name);
        pre_seal(p);
    }
    return frx_part(s, 0, p, 0) || frx_part(s, 0, p, 1) ? -1 : 0;
}

static void frx_bulk(int s0, int s1)      /* every preset of slots s0..s1, as the ring takes them (frx_frame) */
{
    if (frx_tx.on)
        return;
    frx_tx.on = 1;
    frx_tx.s = (uint8_t)s0, frx_tx.s1 = (uint8_t)s1, frx_tx.n = 1, frx_tx.k = 0, frx_tx.count = 0;
    frx_tx.total = (uint16_t)((s1 - s0 + 1) * NPRESETS);
    frx_tx.sess = plat_usb_session();
    frx_tx.at = plat_ms();
    fu.redraw |= RD_MAIN;
}

/* (Appendix W) PERF: the audio load and the worst blocks, for the web editor's log. Body: version 2, ML_N, the
 * uptime (s, 3 bytes), the average and peak load (%), XRUNS and SHED (2 bytes each, 14 bits, saturating), then two
 * records: the last whole second's worst block, and the worst since the start. A record: its load (%, 2 bytes), the
 * main loop's stage (ML_*), the page, voices, note-ons, then chunks (2 bytes each) of table oscillators, fading ones,
 * slow ones, STRING, CHAOS, drum tracks, slot_out and the reverb (a block has 8 chunks), then each stage's hot blocks
 * (over 80 %; 2 bytes each). Version 2 adds the last second's profile: PR_N, then each part's (PR_NAME) average and
 * most in 0.1 % of the block (2 bytes each), then each stage's blocks and their average load (0.1 %; 2 bytes each).
 * Sent from the main loop (ML_SYSEX), never during a bulk */
static struct {
    uint8_t on;                          /* one a second */
    uint32_t sess, seen;                 /* its USB session; worst_sec_n when the last went */
} frx_perf;

static void frx_sat14(uint32_t v) { frx_14(v < 16383u ? v : 16383u); }

static void frx_rec(const worst_t *w)
{
    worst_t c = *w;                      /* (a copy: the render may change it meanwhile) */
    int i;
    frx_sat14((uint32_t)pct(c.load));
    frx_b(c.ml), frx_b(c.page), frx_b(c.b.voices), frx_b(c.b.notes < 127u ? c.b.notes : 127u);
    frx_sat14(c.b.tab), frx_sat14(c.b.fade), frx_sat14(c.b.slow), frx_sat14(c.b.str);
    frx_sat14(c.b.cha), frx_sat14(c.b.drum), frx_sat14(c.b.slots), frx_sat14(c.b.rev);
    for (i = 0; i < ML_N; i++)
        frx_sat14(c.hot[i]);
}

static int frx_perf_send(void)
{
    uint32_t up = plat_ms() / 1000u;
    prof_t pr = prof_last;               /* (a copy: the render may change it meanwhile) */
    int k;
    frx_start(SXC_PERF);
    frx_b(2), frx_b(ML_N);
    frx_b(up), frx_b(up >> 7), frx_b(up >> 14);
    frx_sat14((uint32_t)pct(cpu_avg)), frx_sat14((uint32_t)pct(cpu_peak));
    frx_sat14(plat_xruns()), frx_sat14(syn_info.overloads);
    frx_rec(&worst_sec_last);
    frx_rec(&worst_ever);
    frx_b(PR_N);                         /* (version 2) the profile: each part's average and most, in 0.1 % */
    for (k = 0; k < PR_N; k++) {
        frx_sat14((uint32_t)(pr.avg[k] * 1000.0f + 0.5f));
        frx_sat14((uint32_t)(pr.max[k] * 1000.0f + 0.5f));
    }
    for (k = 0; k < ML_N; k++) {         /* each stage's blocks and their average load (0.1 %) */
        frx_sat14(pr.st_n[k]);
        frx_sat14((uint32_t)(pr.st_avg[k] * 1000.0f + 0.5f));
    }
    return frx_end();
}

static void frx_perf_frame(void)         /* app_frame: a report each new second, while asked for */
{
    if (!frx_perf.on)
        return;
    if (plat_usb_session() != frx_perf.sess || !frx_perf.sess) {   /* (the cable out, or the editor gone) */
        frx_perf.on = 0;
        return;
    }
    if (worst_sec_n == frx_perf.seen || frx_tx.on || plat_sysex_queued() != 0u || plat_sysex_room() == 0u)
        return;
    frx_perf.seen = worst_sec_n;
    if (frx_perf_send())
        frx_perf.on = 0;                 /* (not read: the editor stopped listening) */
}

static void frx_frame(uint32_t now)       /* app_frame: the bulk's next frames, while the ring has room */
{
    int sent = 0;
    if (!frx_tx.on)
        return;
    if (plat_usb_session() != frx_tx.sess || !frx_tx.sess) {
        frx_tx.on = 0;
        app_say("SYSEX", frx_tx.sess ? "STOPPED: CABLE" : "NO COMPUTER");
        return;
    }
    /* one frame a screen frame, once the ring is empty: fm1-base's ring holds 384 bytes, less than a frame (558), so
     * the send waits a few ms for the computer to take the rest (it gives up, -1, after 200 ms of nothing read) */
    while (frx_tx.on && sent < 1 && plat_sysex_queued() == 0u && plat_sysex_room() > 0u) {
        int b = (frx_tx.n - 1) / PRE_PER_BANK;
        bank_read(frx_tx.s, b);
        if (frx_part(frx_tx.s, frx_tx.n, &BK->p[(frx_tx.n - 1) % PRE_PER_BANK], frx_tx.k)) {
            frx_tx.on = 0;
            app_say("SYSEX", "STOPPED: NOT READ");
            return;
        }
        sent++;
        frx_tx.at = now;
        if (++frx_tx.k < 2)
            continue;
        frx_tx.k = 0;
        frx_tx.count++;
        if (++frx_tx.n <= NPRESETS)
            continue;
        frx_tx.n = 1;
        if (++frx_tx.s <= frx_tx.s1)
            continue;
        frx_tx.on = 0;                    /* all out: END, and the count */
        frx_start(SXC_END);
        frx_14(frx_tx.count);
        frx_end();
        {
            char t[16];
            t_int(t, frx_tx.count);
            t_cat(t, " PRESETS");
            app_say("SYSEX SENT", t);
        }
    }
    if (frx_tx.on && now - frx_tx.at > 3000u) {   /* the computer stopped reading */
        frx_tx.on = 0;
        app_say("SYSEX", "STOPPED: NOT READ");
    }
    if (sent)
        fu.redraw |= RD_MAIN;
}

static void frx_save_page(int what)       /* the SAVE page's SYSEX entries: 0 the sound (named as on the page), 1 the
                                            slot's presets, 2 every slot's */
{
    if (!plat_usb_session()) {
        app_say("SYSEX", "NO COMPUTER");
        return;
    }
    if (frx_tx.on) {
        app_say("SYSEX", "BUSY: SENDING");
        return;
    }
    if (what == 0) {
        char nm[PRE_NAME + 1];
        int i, end = 0;
        for (i = 0; i < PRE_NAME_MAX && fu.sv_name[i]; i++)
            if ((nm[i] = fu.sv_name[i]) != ' ')
                end = i + 1;
        nm[end] = 0;
        if (frx_dump_work(ed_slot, end ? nm : "INIT"))
            app_say("SYSEX", "NOT SENT");
        else
            app_say("SYSEX SENT", end ? nm : "INIT");
        return;
    }
    frx_bulk(what == 1 ? ed_slot : 0, what == 1 ? ed_slot : NSLOTS - 1);
}

static int frx_take(int s, int n)         /* the preset in pre_tmp, for slot s: its working copy (n 0) or preset n */
{
    preset_t *p = &pre_tmp;
    int b;
    if (bu_held)
        return SXE_BUSY;
    if (p->magic != PRE_MAGIC)
        return SXE_FRAME;
    if (p->version > PRE_VERSION)
        return SXE_VERSION;
    (void)(pre_v10(p) || pre_v11(p));    /* (a version-10 preset: LFO3 made a window; 11: S's SYNC RATEs) */
    if (!pre_ok(p))
        return p->version == PRE_VERSION ? SXE_FRAME : SXE_VERSION;
    if (pre_engine(p) != eng(s))
        return SXE_ENGINE;
    if (!n) {
        pre_to_slot(p, &slot[s]);
        slot[s].dirty = 1;
        slot_loaded(s);
        if (s == ed_slot)
            fu.pre_pending = 0;
        return SXE_OK;
    }
    b = (n - 1) / PRE_PER_BANK;
    bank_read(s, b);
    BK->p[(n - 1) % PRE_PER_BANK] = *p;
    if (bank_write(s, b) != 0)
        return SXE_FLASH;
    names_from_bank(s, b);
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static int frx_set(int s, int id, int v)  /* a value, as a knob would set it */
{
    if (id < 0 || id >= NPARAM || t_eq(REG[id].page, "OLD") || id == P_ENGINE)
        return SXE_RANGE;
    v = par_clamp(id, v);
    if (REG[id].scope == SC_GLOBAL) {
        if (glob[id] != v) {
            glob[id] = (int16_t)v;
            param_changed_s(ed_slot, id);
        }
        return SXE_OK;
    }
    if (REG[id].scope != SC_PRESET || s >= NSLOTS)   /* (another engine's value: kept, not heard) */
        return SXE_RANGE;
    if (slot[s].val[id] != v) {
        slot[s].val[id] = (int16_t)v;
        param_changed_s(s, id);
    }
    return SXE_OK;
}

static int frx_view(int s, int pw, const fr_view_t *w0)   /* a window, whole (as stored: fr_view_t's 20 bytes) */
{
    fr_view_t w = *w0;
    int v;
    for (v = 0; v < NVIEW && V_PW[v] != pw; v++)
        ;
    if (v == NVIEW || !has_view(s, v) || view_bad(&w) ||
        (!is_osc(v) && w.func >= FR_NWIN && !(is_lfo(v) && w.func == FR_CHAOS)))
        return SXE_RANGE;
    if (w.func != FR_SKETCH && w.zoom < zoom_lo(v, w.func))
        w.zoom = (int16_t)zoom_lo(v, w.func);
    slot[s].view[v] = w;
    slot[s].dirty = 1;
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static int frx_func(int s, int pw, int f)   /* a window's function, with its own defaults (as K1 on its page) */
{
    int v;
    fr_view_t *w;
    for (v = 0; v < NVIEW && V_PW[v] != pw; v++)
        ;
    if (v == NVIEW || !has_view(s, v) || f >= FR_NFUNC || (!is_osc(v) && f >= FR_NWIN && !(is_lfo(v) && f == FR_CHAOS)))
        return SXE_RANGE;
    w = &slot[s].view[v];
    if (s == ed_slot)                    /* (the kept drawings are the edited slot's: Appendix J) */
        sk_leave(v, w);
    fr_defaults(w, f);
    if (s == ed_slot)
        sk_enter(v, w);
    if (v == V_SEQ && pv(&slot[s], P_SSRC)) {   /* (the SEQ: a function, not RECORD) */
        slot[s].val[P_SSRC] = 0;
        param_changed_s(s, P_SSRC);
    }
    slot[s].dirty = 1;
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static int frx_row(int s, int i, int src, int dst, int depth)
{
    pre_row_t *r = &slot[s].mtx[i];
    if (i >= PRE_ROWS || src >= NMS || src == MS_LFO4 || src == MS_ENV4 || dst >= NPARAM || depth < -100 ||
        depth > 100)
        return SXE_RANGE;
    r->src = (uint8_t)src;
    r->dst_lo = (uint8_t)(dst & 0xFF);
    r->dst_hi = (uint8_t)(dst >> 8);
    r->depth = (int8_t)depth;
    slot_apply(&slot[s]);
    slot[s].dirty = 1;
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static void frx_name(int s, const uint8_t *c)   /* 16 letters (others: spaces), trailing spaces cut; none: INIT */
{
    char nm[PRE_NAME + 1];
    int i, k, end = 0;
    for (i = 0; i < PRE_NAME_MAX; i++) {
        nm[i] = ' ';
        for (k = 0; k < NSV_CHARS; k++)
            if (SV_CHARS[k] == (char)c[i])
                nm[i] = (char)c[i];
        if (nm[i] != ' ')
            end = i + 1;
    }
    nm[end] = 0;
    name_set(&slot[s], end ? nm : "INIT");
    slot[s].dirty = 1;
    fu.redraw |= RD_ALL;
}

static void frx_info(void)
{
    int s;
    frx_start(SXC_INFO);
    frx_b(SX_PROTO);
    frx_14(PRE_VERSION), frx_14(NPARAM), frx_14((uint32_t)sizeof(preset_t));
    frx_b(NSLOTS), frx_b(NPRESETS), frx_b(ed_slot);
    for (s = 0; s < NSLOTS; s++)
        frx_b((uint32_t)eng(s)), frx_b(slot[s].preset), frx_b(slot[s].dirty);
    {                                    /* (Appendix Q, after: an older reader stops before it) the sequences
                                            playing, a bit a slot */
        uint32_t m = 0;
        for (s = 0; s < NSLOTS; s++)
            m |= (uint32_t)(syn_st[s].seq_playing != 0) << s;
        frx_b(m);
    }
    frx_end();
}

static int frx_transport(int s, int op)   /* (Appendix Q) 0 stop, 1 play slot s's sequence (as PLAY on it); 2 every
                                            slot's from step 1 together, 3 every slot's stopped (GLO + PLAY) */
{
    if (op >= 2 && op <= 3) {
        seq_all(op == 2);
        return SXE_OK;
    }
    if (s >= NSLOTS || op > 1)
        return SXE_RANGE;
    if (op != (syn_st[s].seq_playing != 0))
        synth_event(s, op ? EV_SEQ_PLAY : EV_SEQ_STOP, 0, 0);
    return SXE_OK;
}

static int frx_randomize(int s, int undo)   /* (Appendix Q) RANDOMIZE on slot s, as a long SEL there (the slot becomes
                                              the edited one); undo: the last draw undone, within 3 s */
{
    uint32_t now = plat_ms();
    int can_undo = fu.rnd_at && now - fu.rnd_at < UNDO_MS && undo_slot == s;
    if (s >= NSLOTS || (undo && !can_undo))
        return SXE_RANGE;
    if (s != ed_slot)
        slot_edit(s);
    if (!undo)
        fu.rnd_at = 0;                   /* (a draw, never the undo a second long SEL would be) */
    randomize();
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static uint8_t frx_qn[128], frx_qs[128];  /* (Appendix Q) each note the computer holds: as played (KEY LOCK), its slot */
static int frx_note(int s, int note, int vel)   /* a note from the computer's keyboard, as a key on slot s plays it
                                                  (KEY LOCK snaps it; a DRUMS slot takes the drums' MIDI notes);
                                                  velocity 0: its note off */
{
    if (note > 127)
        return SXE_RANGE;
    if (!vel) {
        synth_event(frx_qs[note], EV_NOTE_OFF, frx_qn[note], 0);
        return SXE_OK;
    }
    if (s >= NSLOTS)
        return SXE_RANGE;
    frx_qs[note] = (uint8_t)s;
    frx_qn[note] = (uint8_t)note;
    if (eng(s) != ENG_DRUMS && pv(&slot[s], P_KLOCK))
        frx_qn[note] = (uint8_t)clampi(scale_quantize(scale_eff(&slot[s]), pv(&slot[s], P_ROOT), note), 0, 127);
    synth_event(s, EV_NOTE_ON, frx_qn[note], vel);
    fu.active_at = plat_ms();
    return SXE_OK;
}

static void frx_globals(void)             /* every global value: ID and value */
{
    int i, n = 0;
    for (i = 0; i < NPARAM; i++)
        n += REG[i].scope == SC_GLOBAL;
    frx_start(SXC_GLOBALS);
    frx_b((uint32_t)n);
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_GLOBAL) {
            uint32_t v = (uint32_t)(uint16_t)glob[i];
            frx_14((uint32_t)i), frx_b(v), frx_b(v >> 7), frx_b(v >> 14);
        }
    frx_end();
}

static void frx_names(int s)              /* slot s's 32 names, 16 letters each (spaces after) */
{
    int n, i;
    frx_start(SXC_NAMES);
    frx_b((uint32_t)s);
    for (n = 0; n < NPRESETS; n++) {
        const char *m = pre_names[s * NPRESETS + n];
        int end = 0;
        for (i = 0; i < PRE_NAME_MAX; i++) {
            end |= !m[i];
            frx_b(end ? ' ' : (uint32_t)m[i]);
        }
    }
    frx_end();
}

int app_sysex(const uint8_t *p, uint32_t n)   /* a frame from the computer (main loop): the bytes between F0 and F7 */
{
    const uint8_t *d = p + 4;
    uint32_t len = n - 4u, i, sum = 0, cmd;
    int s, k;
    if (n < 5u || p[0] != SX_H0 || p[1] != SX_H1 || p[2] != SX_H2)
        return 0;
    cmd = p[3];
    for (i = 0; i + 1u < len; i++)
        sum += d[i];
    if ((sum & 0x7Fu) != d[len - 1u]) {
        frx_ack(cmd, SXE_FRAME, 0, 0);
        return 1;
    }
    len--;                               /* (the body, its sum off) */
    if (saver_is_on())                   /* (the computer is someone at the FM-1) */
        saver_stop(0, 0);
    fu.active_at = plat_ms();
    s = len ? d[0] : 0;
    switch (cmd) {
    case SXC_HELLO:
        frx_info();
        break;
    case SXC_GLOBALS_GET:
        frx_globals();
        break;
    case SXC_NAMES_GET:
        if (len == 1u && s < NSLOTS)
            frx_names(s);
        break;
    case SXC_PERF_GET:                   /* (Appendix W) 0: stop, 1: one report now, 2: one a second */
        if (len != 1u || s > 2) {
            frx_ack(cmd, SXE_RANGE, s, 0);
            break;
        }
        frx_perf.on = (uint8_t)(s == 2);
        frx_perf.sess = plat_usb_session();
        frx_perf.seen = worst_sec_n;
        if (s == 1)
            frx_perf_send();
        else
            frx_ack(cmd, SXE_OK, s, 0);
        break;
    case SXC_GET:
        if (len != 2u || s >= NSLOTS || d[1] > NPRESETS) {
            frx_ack(cmd, SXE_RANGE, s, 0);
        } else if (!d[1]) {
            frx_dump_work(s, 0);
        } else {
            bank_read(s, (d[1] - 1) / PRE_PER_BANK);
            frx_part(s, d[1], &BK->p[(d[1] - 1) % PRE_PER_BANK], 0);
            frx_part(s, d[1], &BK->p[(d[1] - 1) % PRE_PER_BANK], 1);
        }
        break;
    case SXC_BULK:
        if (len != 1u || (s >= NSLOTS && s != SX_ALL))
            frx_ack(cmd, SXE_RANGE, s, 0);
        else if (frx_tx.on || !plat_usb_session())
            frx_ack(cmd, SXE_BUSY, s, 0);
        else
            frx_bulk(s == SX_ALL ? 0 : s, s == SX_ALL ? NSLOTS - 1 : s);
        break;
    case SXC_DUMP: {
        uint32_t now = plat_ms();
        int m = len > 1u ? d[1] : 0;
        k = len > 2u ? d[2] : 0;
        if (len < 4u || s >= NSLOTS || m > NPRESETS || k > 1 || d[3] != 2u ||
            !frx_unpack((uint8_t *)&pre_tmp + SX_PART * (uint32_t)k, SX_PART, d + 4, len - 4u)) {
            frx_rx.got = 0;
            frx_ack(cmd, SXE_FRAME, s, m);
            break;
        }
        if (k == 0 || frx_rx.s != s || frx_rx.n != m || now - frx_rx.at > 2000u)
            frx_rx.got = 0;
        frx_rx.s = (uint8_t)s, frx_rx.n = (uint8_t)m, frx_rx.at = now;
        frx_rx.got |= (uint8_t)(1u << k);
        if (frx_rx.got == 3u) {
            int st;
            frx_rx.got = 0;
            st = frx_take(s, m);
#ifdef PLAT_HOST
            frx_taken += st == SXE_OK;
#endif
            frx_ack(cmd, st, s, m);
        }
        break;
    }
    case SXC_SET: {
        uint32_t v = len == 6u ? (uint32_t)d[3] | (uint32_t)d[4] << 7 | (uint32_t)d[5] << 14 : 0;
        k = len == 6u ? frx_set(s, d[1] | d[2] << 7, (int16_t)(uint16_t)v) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, 0);
        break;
    }
    case SXC_VIEW: {
        fr_view_t w;
        k = len == 2u + SX_PACKED(sizeof w) && s < NSLOTS && frx_unpack((uint8_t *)&w, sizeof w, d + 2, len - 2u)
                ? frx_view(s, d[1], &w) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, d[1]);
        break;
    }
    case SXC_ROW:                        /* s, row, source, destination (14 bits), depth + 100 (14 bits) */
        k = len == 7u && s < NSLOTS ? frx_row(s, d[1], d[2], d[3] | d[4] << 7, (d[5] | d[6] << 7) - 100) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, 0);
        break;
    case SXC_FUNC:
        k = len == 3u && s < NSLOTS ? frx_func(s, d[1], d[2]) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, d[1]);
        break;
    case SXC_TRANSPORT:                  /* (Appendix Q) slot, op */
        k = len == 2u ? frx_transport(s, d[1]) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, d[1]);
        break;
    case SXC_RANDOMIZE:                  /* (Appendix Q) slot, 0 draw or 1 undo; ACK either way */
        k = len == 2u ? frx_randomize(s, d[1]) : SXE_FRAME;
        frx_ack(cmd, k, s, d[1]);
        break;
    case SXC_NOTE:                       /* (Appendix Q) slot, note, velocity (0: off) */
        k = len == 3u ? frx_note(s, d[1], d[2]) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, d[1]);
        break;
    case SXC_NAME:
        if (len == 1u + PRE_NAME_MAX && s < NSLOTS)
            frx_name(s, d + 1);
        else
            frx_ack(cmd, SXE_FRAME, s, 0);
        break;
    case SXC_STEPS:
        if (len == 1u + SX_PACKED(sizeof slot[0].rec) && s < NSLOTS &&
            frx_unpack((uint8_t *)slot[s].rec, sizeof slot[0].rec, d + 1, len - 1u)) {
            if (eng(s) == ENG_DRUMS)
                drum_publish(&slot[s]);
            else
                rec_publish(&slot[s]);
            slot[s].vdirty[V_SEQ] = 1;
            slot[s].dirty = 1;
            fu.redraw |= RD_ALL;
        } else {
            frx_ack(cmd, SXE_FRAME, s, 0);
        }
        break;
    case SXC_LOAD:
        if (len != 2u || s >= NSLOTS || d[1] < 1u || d[1] > NPRESETS) {
            frx_ack(cmd, SXE_RANGE, s, 0);
            break;
        }
        slot_from_preset(s, d[1]);
        slot_loaded(s);
        settings_touch();
        if (s == ed_slot)
            fu.pre_pending = 0;
        frx_ack(cmd, SXE_OK, s, d[1]);
        break;
    case SXC_STORE:
        if (len != 2u || s >= NSLOTS || d[1] < 1u || d[1] > NPRESETS)
            frx_ack(cmd, SXE_RANGE, s, 0);
        else
            frx_ack(cmd, preset_write(s, d[1]) ? (bu_held ? SXE_BUSY : SXE_FLASH) : SXE_OK, s, d[1]);
        fu.redraw |= RD_ALL;
        break;
    default:
        frx_ack(cmd, SXE_RANGE, s, 0);
        break;
    }
    return 1;
}

/* (Appendix M) tap tempo: SEQ on GLO1 and GLO5. The tempo from up to four intervals; a gap over 2 s starts again */
static void tap(uint32_t t)
{
    char u[16];
    int i, bpm;
    uint32_t avg;
    if (glob[P_MCLK] == CLK_FOLLOW) {
        app_say("TAP", "CLOCK FOLLOWED");
        return;
    }
    if (fu.tap_n && t - fu.tap_t[fu.tap_n - 1] > 2000u)
        fu.tap_n = 0;
    if (fu.tap_n == 5) {
        for (i = 0; i < 4; i++)
            fu.tap_t[i] = fu.tap_t[i + 1];
        fu.tap_n = 4;
    }
    fu.tap_t[fu.tap_n++] = t;
    if (fu.tap_n < 2) {
        app_say("TAP", "AGAIN");
        return;
    }
    avg = (fu.tap_t[fu.tap_n - 1] - fu.tap_t[0]) / (uint32_t)(fu.tap_n - 1);
    bpm = avg ? (int)((60000u + avg / 2u) / avg) : glob[P_TEMPO];
    glob[P_TEMPO] = (int16_t)clampi(bpm, REG[P_TEMPO].lo, REG[P_TEMPO].hi);
    param_changed(P_TEMPO);
    t_int(u, glob[P_TEMPO]);
    t_cat(u, " BPM");
    app_say("TAP TEMPO", u);
}

static void long_press(int b)
{
    int s, p = fu.page;
    switch (b) {
    case B_PLAY:
        play_all();
        break;
    case B_HOME:                         /* (Appendix I) keys held: the edited slot's LATCH on, so they stay; none
                                            held: every slot's LATCH off, its notes off, the transport stopped */
        if (fu.keys) {
            if (eng(ed_slot) == ENG_DRUMS) {
                app_say("LATCH", "NOT ON DRUMS");
            } else {
                if (!pv(ES, P_LATCH)) {
                    pset(ES, P_LATCH, 1);
                    param_changed(P_LATCH);
                }
                app_say("LATCH", "ON");
            }
            break;
        }
        for (s = 0; s < NSLOTS; s++) {
            if (eng(s) != ENG_DRUMS && pv(&slot[s], P_LATCH)) {
                pset(&slot[s], P_LATCH, 0);
                slot_apply(&slot[s]);
                slot[s].dirty = 1;
            }
            synth_event(s, EV_ALL_OFF, 0, 0);
            synth_event(s, EV_SEQ_STOP, 0, 0);
        }
        fu.redraw |= RD_ALL;
        app_say("LATCH OFF", "ALL NOTES OFF");
        break;
    case B_SAVE: save(); break;          /* quick save */
    case B_ARP: toggle(P_ARP_ON); break;
    case B_REC:                          /* (Appendix T: on SEQ SONG, the entry goes) */
        if (p == PG_SONG)
            song_del();
        else
            rec_clear();
        break;
    case B_FX:                           /* the current FX page's effect; elsewhere all three */
        if (p == PG_FX1)
            toggle(P_FLT_ON);
        else if (p == PG_FX2)
            toggle(P_DLY_ON);
        else if (p == PG_FX3)
            toggle(P_CHO_ON);
        else {
            int on = !(pv(ES, P_FLT_ON) || pv(ES, P_DLY_ON) || pv(ES, P_CHO_ON));
            pset(ES, P_FLT_ON, on);
            pset(ES, P_DLY_ON, on);
            pset(ES, P_CHO_ON, on);
            param_changed(P_FLT_ON);
            app_say("ALL FX", on ? "ON" : "OFF");
        }
        break;
    case B_EDIT: toggle(P_MTX_ON); break;   /* (Appendix H: the matrix is EDIT's) */
    case B_GLO:                          /* (Appendix J) the edited slot's SCALE and KEY LOCK, both on or both off */
        if (eng(ed_slot) == ENG_DRUMS) {
            app_say("SCALE", "NOT ON DRUMS");
        } else {
            int on = !(pv(ES, P_SCALE_ON) && pv(ES, P_KLOCK));
            pset(ES, P_SCALE_ON, on);
            pset(ES, P_KLOCK, on);
            param_changed(P_SCALE_ON);
            param_changed(P_KLOCK);
            app_say("SCALE + KEY LOCK", on ? "ON" : "OFF");
        }
        break;
    case B_SEQ:                          /* (Appendix S: only on DRUMS' SEQ pages, has_long; T.2: SEQ SONG and SEQ
                                            LIBRARY) */
        if (p == PG_SONG || p == PG_SEQLIB)   /* (T.3: SEQ LIBRARY's too) */
            song_toggle();
        else
            drum_seq_random();
        break;
    case B_SEL:                          /* (only on the SEL, EDIT and window pages, and SEQ SONG: has_long) */
        if (p == PG_SONG)                /* (Appendix T.2) the entry copied */
            song_ins();
        else if (win_page(p))
            edit_window();
        else
            randomize();
        break;
    }
}

static void short_press(int b)           /* at the release (PLAY and OCT: at the press, below) */
{
    switch (b) {
    case B_SAVE:                         /* on the SAVE page: write, to its SLOT with its name */
        if (fu.page == PG_SAVE && fu.sv_slot > NPRESETS)   /* (Appendix P) SYSEX out */
            frx_save_page(fu.sv_slot - NPRESETS - 1);
        else if (fu.page == PG_SEQLIB)   /* (Appendix T.2) the sequence into the library */
            sl_store();
        else if (fu.page == PG_SAVE)
            save_to(fu.sv_slot, fu.sv_name);
        else
            go_page(PG_SAVE);
        break;
    case B_REC: rec_arm(); break;
    case B_SEL: sel_button(); break;
    case B_SEQ:                          /* (Appendix M) on the pages that show TEMPO: a tap */
        if (fu.page == PG_GLO1 || fu.page == PG_GLO5)
            tap(fu.down_at[B_SEQ]);
        else
            group_button(b);
        break;
    default: group_button(b); break;
    }
}

static int acts_on_press(int b) { return b == B_PLAY || b == B_OCTDN || b == B_OCTUP; }
static int has_long(int b)
{
    if (b == B_PLAY)                     /* (Appendix L) acts at the press, and held: every sequence from step 1 */
        return 1;
    if (b == B_SEQ)                      /* (Appendix S) on DRUMS' SEQ pages: a new drum sequence; (Appendix T) on
                                            SEQ SONG: an entry more */
        return fu.page == PG_SONG || fu.page == PG_SEQLIB ||
               (eng(ed_slot) == ENG_DRUMS && (fu.page == PG_SEQ || fu.page == PG_SEQ_SET));
    return !acts_on_press(b) && b != B_ENV && b != B_LFO &&   /* (Appendix H: SEQ had no long press; N.5: nor ENV
                                                                 and LFO, always on) */
           (b != B_SEL || is_opage(fu.page) || is_edit(fu.page) || win_page(fu.page) || fu.page == PG_SONG);
}

static void press_now(int b)
{
    if (b == B_PLAY) {
        int o;
        fu.play_mask = 0;
        for (o = 0; o < NSLOTS; o++)
            if (syn_st[o].seq_playing)
                fu.play_mask |= (uint8_t)(1u << o);
        transport();
    } else
        octave_step(b == B_OCTUP ? 1 : -1);
}

static int enc_speed(int k, int32_t d, uint32_t now)   /* 16 for detents < 30 ms apart, 4 for < 70 ms, else 1 */
{
    uint32_t n = (uint32_t)(d < 0 ? -d : d), since = now - fu.enc_at[k], frame = now - fu.last_input, iv;
    /* one detent: the time since the last one. Several in one read: they came since the last read */
    iv = (n > 1u && frame < since ? frame : since) / n;
    fu.enc_at[k] = now;
    return iv < 30u ? 16 : iv < 70u ? 4 : 1;
}

static void factory_remake(void);
static void randomize_all(void);

static void input(void)
{
    uint32_t btn = plat_buttons(), keys, k, now = plat_ms();
    touch_poll();
    keys = touch_keys();
    if (keys != fu.keys || btn != fu.btn)   /* (the screensaver's timer) */
        fu.active_at = now;
    if (fu.rndall && (keys & ~fu.keys)) {   /* (Appendix N.5) a key: no (that key plays nothing, to its release) */
        fu.rndall = 0;
        fu.key_eat |= keys & ~fu.keys;
        fu.redraw |= RD_ALL;
        app_say("PRESETS KEPT", "");
    }
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if (fu.key_eat & bit) {          /* (the answer's key) */
            if (!(keys & bit))
                fu.key_eat &= ~bit;
            continue;
        }
        if ((keys & bit) && !(fu.keys & bit) && eng(ed_slot) == ENG_DRUMS) {
            fu.key_note[k] = SYN_TRACK_GM[0];
            fu.key_slot[k] = ed_slot;
            drum_key((int)k, touch_vel(k));
        } else if ((keys & bit) && !(fu.keys & bit)) {
            int note = 53 + (int)k + 12 * pv(ES, P_OCT);
            if (pv(ES, P_KLOCK))
                note = scale_quantize(scale_eff(ES), pv(ES, P_ROOT), note);
            note = note < 0 ? 0 : note > 127 ? 127 : note;
            fu.key_note[k] = (uint8_t)note;
            fu.key_slot[k] = ed_slot;
            synth_event(ed_slot, EV_NOTE_ON, note, touch_vel(k));
            if (fu.rec_armed)
                rec_key((int)k, note, touch_vel(k));
        } else if (!(keys & bit) && (fu.keys & bit)) {
            synth_event(fu.key_slot[k], EV_NOTE_OFF, fu.key_note[k], 0);
            if (fu.rec_armed && eng(fu.key_slot[k]) != ENG_DRUMS)
                rec_release((int)k);
        }
    }
    {                                    /* the pressure: the hardest-pressed held key (the matrix's PRESS) */
        uint32_t pr = 0, p;
        for (k = 0; k < NKEYS; k++)
            if (keys >> k & 1u && (p = touch_pressure(k)) > pr)
                pr = p;
        if (pr != fu.press && synth_event(ed_slot, EV_PRESS, (int32_t)pr, 0))
            fu.press = (uint8_t)pr;
    }
    for (k = 0; k < NB; k++) {
        uint32_t on = btn >> k & 1u, was = fu.btn >> k & 1u;
        if (fu.rndall && on && !was) {   /* (Appendix N.5) the question: PLAY randomizes, any other button leaves */
            fu.rndall = 0;
            fu.long_done[k] = 1;         /* (nothing at its release) */
            if (k == B_PLAY)
                randomize_all();
            else
                app_say("PRESETS KEPT", "");
            fu.redraw |= RD_ALL;
            continue;
        }
        if (fu.remake && on && !was) {   /* the question: SAVE remakes, any other button leaves */
            fu.remake = 0;
            fu.long_done[k] = 1;         /* (nothing at its release) */
            if (k == B_SAVE)
                factory_remake();
            else
                app_say("PRESETS KEPT", "");
            fu.redraw |= RD_ALL;
            continue;
        }
        if (on && !was) {
            fu.down_at[k] = now;
            fu.long_done[k] = 0;
            if ((k == B_ENV || k == B_GLO) && (btn >> (k == B_ENV ? B_GLO : B_ENV) & 1u)) {
                fu.long_done[B_ENV] = fu.long_done[B_GLO] = 1;   /* (Appendix N.5) ENV + GLO: the question */
                fu.rndall = 1;
                fu.redraw |= RD_ALL;
                app_say("RANDOMIZE ALL PRESETS?", "PLAY: YES");
            } else if (k == B_PLAY && (btn >> B_GLO & 1u)) {
                fu.long_done[B_GLO] = fu.long_done[B_PLAY] = 1;   /* (Appendix Q) GLO + PLAY: every slot */
                glo_play();
            } else if ((k == B_OCTDN || k == B_OCTUP) && (btn >> (k == B_OCTDN ? B_OCTUP : B_OCTDN) & 1u)) {
                if (!saver_is_on()) {    /* (Appendix M) OCT- and OCT+ together: the screensaver, the octave kept */
                    if (fu.oct_d && now - fu.oct_at < 2000u) {
                        pset(ES, P_OCT, pv(ES, P_OCT) - fu.oct_d);
                        ES->dirty = fu.oct_dirty;
                        slot_apply(ES);
                        fu.redraw |= RD_ALL;
                    }
                    fu.oct_d = 0;
                    saver_start(now);
                }
            } else if (acts_on_press((int)k))
                press_now((int)k);
        } else if (on && was) {
            if (has_long((int)k) && !fu.long_done[k] && now - fu.down_at[k] >= LONG_MS) {
                fu.long_done[k] = 1;
                long_press((int)k);
            }
        } else if (!on && was && !acts_on_press((int)k) && !fu.long_done[k]) {
            short_press((int)k);
        }
    }
    for (k = 0; k < NE; k++) {
        int32_t d = plat_enc((int)k);
        int mult;
        if (!d)
            continue;
        fu.active_at = now;
        mult = enc_speed((int)k, d, now);
        if (k == EN_SELECT) {            /* the ring, one page a detent */
            go_page(ring_step(fu.page, d));
        } else if (k == EN_ALGO) {       /* the edited slot: its engine, colour, pages and destinations */
            slot_edit((ed_slot + (d % NSLOTS) + NSLOTS) % NSLOTS);
        } else if (k == EN_PRESET) {
            preset_turn(d, now);
        } else {
            int i = (int)(k - EN_K1);
            uint32_t said = fu.msg_until;
            turn(i, d, mult);
            fu.turned_at[i] = now;
            if (page_ctl(i) != C_SOON && fu.msg_until == said) {   /* (a message the turn gave stays) */
                fu.shown = (int8_t)i;
                fu.shown_until = now + SHOW_MS;
                fu.msg_until = 0;
            }
            fu.redraw |= RD_TOP | RD_FOOT;
        }
    }
    fu.keys = keys;
    fu.btn = btn;
    fu.last_input = now;
}

void app_input_only(void) { input(); }

static void lights(void)
{
    uint32_t b = pgp(fu.page)->button == B_REC ? 0 : 1u << pgp(fu.page)->button, dim = 0, keys = fu.keys, mid = 0, k;
    int s;
    if (fu.rec_armed)                    /* REC: lit while record is armed, and only then (not for its page) */
        b |= 1u << B_REC;
    if (syn_st[ed_slot].seq_playing)     /* PLAY: green while the transport runs */
        b |= LED_PLAY_GREEN;
    if (ES->dirty)
        b |= 1u << B_SAVE;
    /* dim: the buttons whose function is on in the edited slot */
    if (pv(ES, P_ARP_ON))
        dim |= 1u << B_ARP;
    if (syn_st[ed_slot].seq_playing)     /* (Appendix H: the sequence is PLAY's) */
        dim |= 1u << B_SEQ;
    if (pv(ES, P_FLT_ON) || pv(ES, P_DLY_ON) || pv(ES, P_CHO_ON) || pv(ES, P_XAMT) || pv(ES, P_KAMT))
        dim |= 1u << B_FX;
    if (pv(ES, P_MTX_ON))
        dim |= 1u << B_EDIT;
    if (row_uses(ES, MS_LFO1) || row_uses(ES, MS_LFO2) || row_uses(ES, MS_LFO3))
        dim |= 1u << B_LFO;              /* (Appendix N.5: an LFO a row reads) */
    if (pv(ES, P_SCALE_ON) && eng(ed_slot) != ENG_DRUMS)
        dim |= 1u << B_GLO;
    if (row_uses(ES, MS_ENV2) || row_uses(ES, MS_ENV3))
        dim |= 1u << B_ENV;              /* (an envelope a row reads) */
    if (eng(ed_slot) == ENG_DRUMS) {     /* DRUMS (Appendix K): the white keys the edited drum's steps (lit an accent,
                                            half a hit, the playhead lit); the black keys the drums, lit as they
                                            sound, the edited one half */
        int n = rec_steps(), page = drum_page(), cur = syn_st[ed_slot].seq_step;
        keys = 0;
        for (k = 0; k < NKEYS; k++) {
            int i = key_ord((int)k);
            if (!key_black((int)k)) {
                i += page;
                if (i >= n)
                    continue;
                if (syn_drum[fu.dtrack][i] == 2 || (syn_st[ed_slot].seq_playing && cur == i))
                    keys |= 1u << k;
                else if (syn_drum[fu.dtrack][i] == 1)
                    mid |= 1u << k;
            } else if (i < SYN_TRACKS) {
                if (syn_dst.lvl[i] > 0.05f || (fu.keys >> k & 1u))
                    keys |= 1u << k;
                else if (i == fu.dtrack)
                    mid |= 1u << k;
            } else if (n > 16 && i <= DK_PAGE2) {   /* (Appendix N) the step pages' keys: the one shown lit, half */
                if ((i >= DK_PAGE2) == (page == 16))
                    mid |= 1u << k;
            }
        }
        plat_lights(b, keys, dim, 0, 1);
        plat_lights_mid(0, mid);
        return;
    }
    for (k = 0; k < NKEYS; k++) {        /* the keys: lit with the edited slot's notes, half with the others' */
        int note = 53 + (int)k + 12 * pv(ES, P_OCT);
        if (note < 0 || note > 127)
            continue;
        for (s = 0; s < NSLOTS; s++)
            if (syn_st[s].notes[note >> 5] >> (note & 31) & 1u) {
                if (s == ed_slot)
                    keys |= 1u << k;
                else
                    mid |= 1u << k;
            }
    }
    plat_lights(b, keys, dim, 0, 1);
    plat_lights_mid(0, mid);
}

/* ================================================================== drawing */
#define TOP_H 38
#define MAIN_Y 38
#define MAIN_H 164
#define FOOT_Y 202
#define FOOT_H 38

static void hline_dotted(int32_t y, int32_t step, uint16_t c)
{
    int32_t x;
    for (x = 0; x < 240; x += step)
        cv_pset(x, y, c);
}

static void vline_dotted(int32_t x, int32_t y0, int32_t y1, int32_t step, uint16_t c)
{
    int32_t y;
    for (y = y0; y < y1; y += step)
        cv_pset(x, y, c);
}

static int32_t wy(int32_t q, int32_t mid, int32_t amp) { return mid - (q * amp) / 127; }   /* a column value's row */

static void draw_cols(const fr_cols_t *cl, int ghost, uint16_t col, int32_t mid, int32_t amp)
{
    int32_t c, plo = 0, phi = 0;
    if (ghost)                           /* the function before folding, clipped to the window */
        for (c = 0; c < FR_COLS; c++) {
            int32_t y0 = wy(cl->ghi[c], mid, amp), y1 = wy(cl->glo[c], mid, amp);
            cv_rect(c, y0, 1, y1 - y0 + 1, C_LINE);
        }
    for (c = 0; c < FR_COLS; c++) {      /* the waveform: each column's span, joined to the last */
        int32_t lo = cl->lo[c], hi = cl->hi[c], y0, y1;
        if (c) {
            if (lo > phi)
                lo = phi;
            if (hi < plo)
                hi = plo;
        }
        plo = cl->lo[c];
        phi = cl->hi[c];
        y0 = wy(hi, mid, amp);
        y1 = wy(lo, mid, amp);
        cv_rect(c, y0, 1, y1 - y0 + 1, col);
    }
}

static uint16_t mini_rgb(uint32_t b)     /* the minimap's ramp: dark blue to white */
{
    return RGB(b * 3u / 5u, b * 4u / 5u, b);
}

static void draw_minimap(int v)
{
    const fr_view_t *w = wwin(ES, v)->valid ? &wwin(ES, v)->have : &ES->view[v];   /* (what plays) */
    const int32_t mw = 64, mh = 40, x0 = 240 - 64 - 3, y0 = 3;
    float re0, re1, it, ib, wr0, wr1, wim;
    int32_t x, y, sx0, sx1, sy;
    if (fu.mini_func != w->func || fu.mini_morph != w->morph || fu.mini_morph2 != w->morph2) {
        fr_overview(w, fu.mini, mw, mh);
        fu.mini_func = w->func;
        fu.mini_morph = (int16_t)w->morph;
        fu.mini_morph2 = (int16_t)w->morph2;
    }
    cv_rect(x0 - 1, y0 - 1, mw + 2, mh + 2, C_LINE);
    for (y = 0; y < mh; y++)
        for (x = 0; x < mw; x++)
            cv_pset(x0 + x, y0 + y, mini_rgb(fu.mini[y * mw + x]));
    fr_overview_box(w->func, &re0, &re1, &it, &ib);
    fr_view_span(w, &wr0, &wr1, &wim);
    sx0 = x0 + (int32_t)((wr0 - re0) / (re1 - re0) * (float)mw);
    sx1 = x0 + (int32_t)((wr1 - re0) / (re1 - re0) * (float)mw);
    sy = y0 + (int32_t)((wim - it) / (ib - it) * (float)mh);
    if (sx1 <= sx0)
        sx1 = sx0 + 1;
    if (sy >= y0 && sy < y0 + mh) {      /* the scanline, and the window on it */
        for (x = x0; x < x0 + mw; x += 2)
            cv_pset(x, sy, C_GRAY);
        for (x = sx0 < x0 ? x0 : sx0; x <= sx1 && x < x0 + mw; x++)
            cv_pset(x, sy, C_WHITE);
        cv_rect(sx0, sy - 2, 1, 5, C_WHITE);
        cv_rect(sx1, sy - 2, 1, 5, C_WHITE);
    }
}

/* the ARP's pool as lines, note i of n at height -1 + (2i + 1)/n, named at the left; each step's nearest line, the
 * playhead, and the note playing lit (section 6.9) */
static void draw_steps_arp(int32_t mid, int32_t amp, int dim)
{
    volatile syn_status_t *st = &syn_st[ed_slot];
    int steps = pv(ES, P_ASTEPS), n = st->arp_held, cur = st->arp_step, playing = st->arp_note, j;
    uint8_t held[SYN_HELD];
    if (n > SYN_HELD)
        n = SYN_HELD;
    for (j = 0; j < n; j++)
        held[j] = st->held[j];
    for (j = 0; j < n; j++) {            /* the lines */
        int32_t y = mid + amp - (2 * amp * (2 * j + 1)) / (2 * n);
        if (held[j] == playing && cur >= 0)
            cv_rect(0, y, 240, 1, C_WHITE);
        else
            hline_dotted(y, 3, C_GRAY);
    }
    if (pv(ES, P_AORDER) >= AM_UP) {     /* an order mode: the notes in turn, a period of them; the one playing lit */
        int order = pv(ES, P_AORDER) - AM_UP, per, k0 = 0;
        per = order == 2 ? 2 * n - 2 : order == 5 ? 8 : n;
        per = per < 2 ? 2 : per > 16 ? 16 : per;
        if (cur >= 0 && st->arp_pos)
            k0 = (int)((st->arp_pos - 1u) / (uint32_t)per) * per;
        for (j = 0; n && j < per; j++) {
            int32_t xa = j * 240 / per, xb = (j + 1) * 240 / per;
            int idx = mus_arp_order(order, (uint32_t)(k0 + j), n), now = cur >= 0 && st->arp_pos == (uint32_t)(k0 + j + 1);
            int32_t y = mid + amp - (2 * amp * (2 * idx + 1)) / (2 * n);
            if (j)
                vline_dotted(xa, mid - amp, mid + amp, 4, C_LINE);
            cv_rect(xa + 2, y - 2, xb - xa - 3, 5, now ? C_WHITE : dim ? C_GRAY : C_AMB);
            if (now)
                cv_rect((xa + xb) / 2, mid - amp, 1, 2 * amp + 1, C_WHITE);
        }
        steps = 0;                       /* (no fractal steps) */
        cur = -1;
    }
    for (j = 0; j < steps; j++) {        /* each step: its value, and the line nearest it */
        int32_t xa = j * 240 / steps, xb = (j + 1) * 240 / steps;
        uint16_t c = j == cur ? C_WHITE : dim ? C_GRAY : C_AMB;
        if (j)
            vline_dotted(xa, mid - amp, mid + amp, 4, C_LINE);
        if (n) {
            int idx = mus_arp_index(ES->arp_v[j], n);
            int32_t y = mid + amp - (2 * amp * (2 * idx + 1)) / (2 * n);
            cv_rect(xa + 2, y - 1, xb - xa - 3, 3, c);
        }
        cv_rect((xa + xb) / 2 - 1, wy((int32_t)(ES->arp_v[j] * 127.0f), mid, amp) - 1, 3, 3, c);
    }
    if (cur >= 0 && cur < steps) {       /* the playhead */
        int32_t x = (2 * cur + 1) * 120 / steps;
        cv_rect(x, mid - amp, 1, 2 * amp + 1, C_WHITE);
    }
    for (j = 0; j < n; j++) {            /* the names, over the steps */
        char t[8];
        int32_t y = mid + amp - (2 * amp * (2 * j + 1)) / (2 * n), w;
        note_text(held[j], t);
        w = text_w(&FONT_XS, t);
        cv_rect(0, y - 5, w + 4, 10, C_BLACK);
        cv_text(2, y - 5, &FONT_XS, t, held[j] == playing && st->arp_step >= 0 ? C_WHITE : C_HI);
    }
    if (!n)
        cv_text(4, 2, &FONT_S, "HOLD NOTES TO PLAY THEM", C_WHITE);
}

static int rec_deg(int note)             /* a recorded note as a degree from the root, for the bars */
{
    int sc = scale_eff(ES), root = pd(ES, P_ROOT);
    return scale_degree(sc, root, 60 + root, note);
}

/* step j as a bar: its row and height (the velocity); 0 for a rest (recorded or generated), 1 a note */
static int seq_bar(int j, int half, int32_t mid, int32_t amp, int32_t *y, int32_t *vh)
{
    int r = rec_eff(ES, j), deg, vel, gate;
    if (r >= REC_NOTE0) {
        deg = rec_deg(r), vel = ES->rec[j].vel, gate = 1;
    } else {
        deg = syn_pat[ed_slot].seq_deg[j], vel = syn_pat[ed_slot].seq_vel[j];
        gate = r == REC_GEN && syn_pat[ed_slot].seq_gate[j];
    }
    deg = clampi(deg, -half, half);
    *y = mid - (deg * amp) / half;
    *vh = 2 + vel / 32;
    return gate;
}

/* the sequence: a bar a step at its degree, its height the velocity; SUSTAIN carries the bar before it on. rec: the
 * REC page (generated steps dim, recorded ones bright, a box at the cursor) */
static void draw_steps_seq(int32_t mid, int32_t amp, int dim, int rec)
{
    int steps = pv(ES, P_SSTEPS), half = pv(ES, P_SRANGE) * scale_len(scale_eff(ES)) / 2, j, k;
    int cur = syn_st[ed_slot].seq_step, held = 0, held_lit = 0;
    int32_t held_y = 0, held_h = 0;
    uint16_t held_c = C_GRAY;
    if (half < 1)
        half = 1;
    if (steps > PRE_STEPS)
        steps = PRE_STEPS;
    for (k = steps - 1; k > 0 && rec_eff(ES, k) == REC_TIE; k--)   /* SUSTAIN at step 1 holds the last note */
        ;
    if (rec_eff(ES, 0) == REC_TIE && k > 0 && seq_bar(k, half, mid, amp, &held_y, &held_h)) {
        held = 1;
        held_c = rec_eff(ES, k) >= REC_NOTE0 ? C_HI : dim || rec ? C_GRAY : C_AMB;
        held_lit = 0;
        for (j = k; j < steps; j++)      /* (it plays now if the sequencer is anywhere from it on) */
            held_lit |= j == cur;
    }
    for (j = 0; j < steps; j++) {
        int32_t xa = j * 240 / steps, xb = (j + 1) * 240 / steps, y, vh;
        int r = rec_eff(ES, j);
        if (j)
            vline_dotted(xa, mid - amp, mid + amp, 4, C_LINE);
        if (r == REC_TIE) {              /* SUSTAIN: the note before, on through this step */
            if (held) {
                held_lit |= j == cur;
                cv_rect(xa - 2, held_y - held_h / 2, xb - xa + 1, held_h, held_lit ? C_WHITE : held_c);
            } else {                     /* nothing sounding to hold: a dotted line */
                int32_t x;
                for (x = xa + 2; x < xb - 1; x += 3)
                    cv_pset(x, mid, C_DIM);
            }
        } else if (seq_bar(j, half, mid, amp, &y, &vh)) {   /* a note: a bar */
            uint16_t c = r >= REC_NOTE0 ? C_HI : dim || rec ? C_GRAY : C_AMB;
            cv_rect(xa + 2, y - vh / 2, xb - xa - 3, vh, j == cur ? C_WHITE : c);
            held = 1, held_y = y, held_h = vh, held_c = c, held_lit = j == cur;
        } else {                         /* a generated rest: an outline; a recorded rest: a gap */
            held = 0;
            if (r != REC_REST)
                cv_rect(xa + 2, y, xb - xa - 3, 1, j == cur ? C_WHITE : C_DIM);
        }
        if (rec && j == fu.rec_cur) {    /* the cursor */
            cv_rect(xa + 1, mid - amp, xb - xa - 1, 1, C_WHITE);
            cv_rect(xa + 1, mid + amp, xb - xa - 1, 1, C_WHITE);
            cv_rect(xa + 1, mid - amp, 1, 2 * amp + 1, C_WHITE);
            cv_rect(xb - 1, mid - amp, 1, 2 * amp + 1, C_WHITE);
        }
    }
}

static void draw_rec(void)               /* the sequence with its recorded steps, the cursor's step named */
{
    const int32_t top = 22, h = MAIN_H - top - 4, mid = top + h / 2, amp = h / 2 - 2;
    char t[28], u[10];
    int r = rec_eff(ES, fu.rec_cur);
    hline_dotted(mid, 3, C_DIM);
    cv_rect(0, mid - amp - 1, 240, 1, C_LINE);
    cv_rect(0, mid + amp + 1, 240, 1, C_LINE);
    draw_steps_seq(mid, amp, 0, 1);
    t[0] = 0;
    t_cat(t, "STEP ");
    t_int(u, fu.rec_cur + 1);
    t_cat(t, u);
    t_cat(t, ": ");
    if (r >= REC_NOTE0)
        note_text(r, u);
    else
        u[0] = 0, t_cat(u, rec_kind(r));
    t_cat(t, u);
    cv_text(4, 2, &FONT_S, t, C_WHITE);
    if (fu.rec_armed) {                  /* armed: a red dot, and what a key does now */
        const char *m = syn_st[ed_slot].seq_playing ? "REC" : "STEP REC";
        int32_t w = text_w(&FONT_S, m);
        cv_rect(236 - w - 14, 6, 9, 9, RGB(240, 60, 50));
        cv_text(236 - w, 2, &FONT_S, m, C_WHITE);
    } else if (!pv(ES, P_SSRC)) {        /* the SEQ plays its window's function: every step GEN */
        const char *m = "ALL GEN";
        cv_text(236 - text_w(&FONT_S, m), 2, &FONT_S, m, C_GRAY);
    }
}

static void draw_view_area(int v, int dim)
{
    const int32_t h = MAIN_H, mid = h / 2, amp = h / 2 - 6;
    const fr_view_t *w = wwin(ES, v)->valid ? &wwin(ES, v)->have : &ES->view[v];
    int is2d = fr_is2d(w->func), steps = v == V_ARP || v == V_SEQ;
    /* the window: its edges, the centre line, quarters */
    hline_dotted(mid, 3, C_DIM);
    hline_dotted(mid - amp / 2, 6, C_LINE);
    hline_dotted(mid + amp / 2, 6, C_LINE);
    cv_rect(0, mid - amp - 1, 240, 1, C_LINE);
    cv_rect(0, mid + amp + 1, 240, 1, C_LINE);
    if (!steps) {
        vline_dotted(60, mid - amp, mid + amp, 6, C_LINE);
        vline_dotted(120, mid - amp, mid + amp, 3, C_DIM);
        vline_dotted(180, mid - amp, mid + amp, 6, C_LINE);
    }
    if (is_lfo(v) && w->func == FR_CHAOS) {   /* (Appendix J) CHAOS: its value, the last 4 s */
        int k = lfo_of(v);
        int32_t x, py = -1;
        for (x = 0; x < 240; x++) {
            int32_t y = wy(lfo_hist[k][(lfo_hist_w + x) % 240u], mid, amp);
            if (py < 0)
                py = y;
            cv_rect(x, y < py ? y : py, 1, (y < py ? py - y : y - py) + 1, dim ? C_GRAY : C_HI);
            py = y;
        }
        cv_rect(236, py - 2, 5, 5, C_WHITE);
        cv_text(4, 2, &FONT_XS, "LORENZ: NEVER REPEATS", C_GRAY);
        return;
    }
    draw_cols(wcols(ES, v), !is2d && !dim,
              v == V_SEQ && pv(ES, P_SSRC)            ? C_DIM   /* RECORD: only GEN steps follow it */
              : v == V_ARP && pv(ES, P_AORDER) >= AM_UP ? C_LINE
              : dim || steps                            ? C_GRAY
                                                        : C_HI,
              mid, amp);
    if (v == V_ARP)
        draw_steps_arp(mid, amp, dim);
    if (v == V_SEQ) {
        int k = syn_st[ed_slot].seq_step, r = k >= 0 ? rec_eff(ES, k) : REC_REST;
        draw_steps_seq(mid, amp, dim, 0);
        if (k >= 0 && (r >= REC_NOTE0 || r == REC_TIE || (r == REC_GEN && syn_pat[ed_slot].seq_gate[k]))) {
            char t[8];
            note_text(syn_st[ed_slot].last_note, t);
            cv_text(4, 2, &FONT_B, t, C_WHITE);
        }
        if (pv(ES, P_SSRC) && !dim)      /* FUNCTION RECORD: the recorded steps play */
            cv_text(236 - text_w(&FONT_S, "RECORD"), 4, &FONT_S, "RECORD", C_WHITE);
    }
    if (is_lfo(v)) {                     /* the LFO's position on its curve */
        int k = lfo_of(v);
        int32_t x = (int32_t)(syn_st[ed_slot].lfo_phase[k] * 240.0f);
        int32_t y = wy((int32_t)(syn_st[ed_slot].lfo_val[k] * 127.0f), mid, amp);
        vline_dotted(x, mid - amp, mid + amp, 2, C_GRAY);
        cv_rect(x - 2, y - 2, 5, 5, C_WHITE);
    }
    if (w->func == FR_SKETCH && !dim && !steps) {   /* ETCHSKETCH: the pen, where K1 and K2 draw */
        int col = w->detail % FR_SK_N;
        int32_t x = col * 240 / FR_SK_N, lv = fr_sk_get(w, col);
        int32_t y = mid - (int32_t)((float)(2 * lv - (FR_SK_LV - 1)) * (float)amp / (float)(FR_SK_LV - 1));
        vline_dotted(x, mid - amp, mid + amp, 2, C_GRAY);
        cv_rect(x - 3, y - 3, 7, 7, C_WHITE);
        cv_rect(x - 1, y - 1, 3, 3, C_BLACK);
    }
    if (is2d)
        draw_minimap(v);
    if (is_osc(v) && job.busy && job.slot == ed_slot && job.view == v)   /* evaluating: how far */
        cv_rect(0, h - 2, (int32_t)(job.pos * 240u / win_n(ES, v)), 2, C_AMB);
}


static void draw_env(int ia, int id, int is, int ir)   /* an ADSR: ENV1's or ENV2's values */
{
    const int32_t top = 14, bot = MAIN_H - 14, h = bot - top;
    float a = time_of(pv(ES, ia)), d = time_of(pv(ES, id)), r = time_of(pv(ES, ir));
    float s = (float)pv(ES, is) * 0.01f;
    int32_t xa = 10 + (int32_t)(f_sqrt(a) * 48.0f), xd = xa + 4 + (int32_t)(f_sqrt(d) * 48.0f);
    int32_t xs = xd + 40, xr = xs + 4 + (int32_t)(f_sqrt(r) * 48.0f), ys = bot - (int32_t)(s * (float)h);
    cv_rect(0, bot + 1, 240, 1, C_LINE);
    hline_dotted(top, 4, C_LINE);
    cv_line(10, bot, xa, top, C_HI);
    cv_line(xa, top, xd, ys, C_HI);
    cv_line(xd, ys, xs, ys, C_HI);
    cv_line(xs, ys, xr, bot, C_HI);
    cv_text(xa - 3, bot + 3, &FONT_T, "A", C_GRAY);
    cv_text(xd - 3, bot + 3, &FONT_T, "D", C_GRAY);
    cv_text((xd + xs) / 2 - 3, ys - 13, &FONT_T, "S", C_GRAY);
    cv_text(xr - 3, bot + 3, &FONT_T, "R", C_GRAY);
}

static void text_centre(int32_t y, const felucca_font_t *f, const char *s, uint16_t c);
/* (Appendix N) a source no matrix row reads: says so at the foot of its page */
static void draw_unused(int src, int32_t y)
{
    int k, n = 0;
    for (k = 0; k < PRE_ROWS; k++)
        n += ES->mtx[k].src == src;
    if (!n)
        text_centre(y, &FONT_XS, "NO ROW USES IT: SET ONE ON EDIT", C_AMB);
}



static void cpu_text(char *t)            /* "CPU 23% (31)": the render's load now, and the most in the last second */
{
    char u[12];
    t[0] = 0;
    t_cat(t, "CPU ");
    t_int(u, pct(cpu_avg));
    t_cat(t, u);
    t_cat(t, "% (");
    t_int(u, pct(cpu_peak));
    t_cat(t, u);
    t_cat(t, ")");
}

static void text_centre(int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text((240 - text_w(f, s)) / 2, y, f, s, c);
}

static int page_switch(int p)            /* the on/off value a page's button turns (-1: none) */
{
    switch (p) {
    case PG_ARP: case PG_ARP_SET: return P_ARP_ON;
    case PG_FX1: return P_FLT_ON;
    case PG_FX2: return P_DLY_ON;
    case PG_FX3: return P_CHO_ON;
    case PG_MTX: return P_MTX_ON;
    case PG_GLO1: return P_SCALE_ON;
    }
    return -1;
}

static void draw_off_tag(void)           /* "ARP OFF: HOLD ARP", where the page's function is off */
{
    int id = page_switch(fu.page);
    char t[40];
    if (id < 0 || pv(ES, id))
        return;
    t[0] = 0;
    t_cat(t, REG[id].name);
    t_cat(t, id == P_FLT_ON ? " BYPASSED: HOLD " : " OFF: HOLD ");
    t_cat(t, BTN_NAME[pgp(fu.page)->button]);
    cv_rect(0, MAIN_H - 19, text_w(&FONT_S, t) + 10, 19, C_BLACK);
    cv_text(5, MAIN_H - 17, &FONT_S, t, C_WHITE);
}

/* The scope (section 6.8): the tap's last SCOPE_N samples, copied at 8 bits scaled to their peak (the second half
 * draws the first's copy). TIME (Appendix S, GLO6) AUTO: with a note sounding in the edited slot, 2 of its periods
 * from a rising zero crossing (the steepest in the last period that leaves room for them), so a held note stands
 * still; otherwise 8 ms (1 ms a division), free running. 1 or 4 CYCLES as AUTO's 2; 0.5, 1 or 2 ms a division,
 * still triggered by a note. A min/max line per column, scaled to the recent peak (GAIN AUTO) or fixed. CHANNELS
 * L+R: one trace of (L + R) / 2; L/R: L above in green, R below in amber. LISSAJOUS: L across, R up a quarter of the
 * note's period later (90 degrees: a sine draws a circle, mono a diagonal no longer) */
#define SC_TRACE2 RGB(255, 196, 96)      /* (Appendix S) R's trace and halo */
#define SC_GLOW2 RGB(110, 76, 26)
static void draw_scope(int32_t top, int32_t h)
{
    static int8_t b[2][SCOPE_N];         /* L and R, oldest first, 127 the copy's peak */
    static float bfs, span;              /* the copy's peak (full scale 1); the samples drawn */
    static uint32_t start;
    static int32_t dly, cyc;             /* LISSAJOUS: R's samples later than L's; the periods drawn (0: none) */
    static const float SC_MS[6] = {0.0f, 0.0f, 0.0f, 0.5f, 1.0f, 2.0f};   /* TIME's ms a division */
    static const float SC_G[5] = {1.0f, 1.0f, 2.0f, 4.0f, 16.0f};         /* GAIN's */
    volatile syn_status_t *st = &syn_st[ed_slot];
    const int xy = sc_set[SC_XY], two = sc_set[SC_CHAN] == 1 && !xy, tm = sc_set[SC_TIME] % 6;
    const int32_t x0 = SC_X0, x1 = SC_X1, wd = x1 - x0, bot = top + h - 1, mid = top + h / 2;
    uint32_t w = scope_w, i, sounding = st->notes[0] | st->notes[1] | st->notes[2] | st->notes[3];
    int note = st->last_note, x, moved = 0, t;
    float pk = 0.0f, disp;
    if (!cv_pass2) {
        int32_t m = 64;                  /* (the copy's peak: at least 1/512 of full scale) */
        float q, per = note >= 0 ? SYN_SR / (440.0f * f_exp2((float)(note - 69) * (1.0f / 12.0f))) : 0.0f, sp;
        for (i = 0; i < SCOPE_N; i++) {
            int32_t a = scope_l[i], c = scope_r[i];
            a = a < 0 ? -a : a;
            c = c < 0 ? -c : c;
            m = a > m ? a : m;
            m = c > m ? c : m;
        }
        q = 127.0f / (float)m;
        for (i = 0; i < SCOPE_N; i++) {  /* (oldest first; the render may write on meanwhile: clamped) */
            uint32_t j = (w + i) & (SCOPE_N - 1u);
            b[0][i] = (int8_t)clampi(iround((float)scope_l[j] * q), -127, 127);
            b[1][i] = (int8_t)clampi(iround((float)scope_r[j] * q), -127, 127);
        }
        bfs = (float)m * (1.0f / 32768.0f);
        cyc = 0;
        if (tm >= 3) {
            sp = SYN_SR * SC_MS[tm] * 0.008f;
        } else if (sounding && per >= 8.0f) {
            cyc = tm == 1 ? 1 : tm == 2 ? 4 : 2;
            while (cyc > 1 && per * (float)cyc > (float)(SCOPE_N - 8u))
                cyc--;
            sp = per * (float)cyc;
        } else {
            sp = 352.8f;                 /* (8 ms: 1 ms a division) */
        }
        if (sp > (float)(SCOPE_N - 8u))
            sp = (float)(SCOPE_N - 8u);
        start = SCOPE_N - 1u - (uint32_t)sp;
        span = sp;
        fu.scope_trig = 0;
        if (sounding && note >= 0 && per >= 8.0f) {
            int32_t last = (int32_t)(SCOPE_N - 4u) - (int32_t)sp, first = last - (int32_t)per, k, best = -1, slope = 0;
            for (k = last; k >= first && k >= 1; k--) {
                int32_t a = b[0][k - 1] + (two || xy ? b[0][k - 1] : b[1][k - 1]);
                int32_t c = b[0][k] + (two || xy ? b[0][k] : b[1][k]);
                int32_t e = b[0][k + 3] + (two || xy ? b[0][k + 3] : b[1][k + 3]);
                if (a < 0 && c >= 0 && e - a > slope) {
                    slope = e - a;
                    best = k;
                }
            }
            if (best >= 0) {
                start = (uint32_t)best;
                fu.scope_trig = 1;
            }
        }
        if (!fu.scope_trig)
            cyc = 0;
        dly = xy ? (int32_t)((per >= 8.0f ? per : SYN_SR / 440.0f) * 0.25f + 0.5f) : 0;
        if ((int32_t)start < dly)
            start = (uint32_t)dly;
    }
    for (i = start; i < start + (uint32_t)span && i < SCOPE_N; i++) {
        int32_t a = two || xy ? (b[0][i] < 0 ? -b[0][i] : b[0][i]) : (b[0][i] + b[1][i]) / 2;
        int32_t c = two || xy ? (b[1][i] < 0 ? -b[1][i] : b[1][i]) : 0;
        a = a < 0 ? -a : a;
        a = c > a ? c : a;
        pk = (float)a > pk ? (float)a : pk;
    }
    pk *= bfs * (1.0f / 127.0f);
    if (!cv_pass2)
        fu.scope_pk = pk > fu.scope_pk ? pk : fu.scope_pk * 0.95f + pk * 0.05f;
    disp = sc_set[SC_GAIN] ? 1.0f / SC_G[sc_set[SC_GAIN] % 5] : (fu.scope_pk > 1.0f / 64.0f ? fu.scope_pk : 1.0f / 64.0f);
    /* (Appendix J) drawn as an oscilloscope: a dark green screen with a graticule (8 x 4 divisions, the centre axes
     * ticked in fifths), the last trace as a faint afterglow, a phosphor trace with a halo, and its readouts */
    {
        static int16_t ghost[240];       /* (the trace before: pass 2 draws pass 1's copy) */
        int16_t ya[240], yb[240];
        int32_t d;
        if (!cv_pass2)
            for (x = 0; x < 240; x++)
                ghost[x] = fu.scope_y[x];
        cv_rect(x0 - 2, top - 2, wd + 4, h + 4, SC_BEZEL);
        cv_rect(x0, top, wd, h, SC_BG);
        for (d = 1; d < 8; d++)          /* the graticule */
            vline_dotted(x0 + d * wd / 8, top + 1, bot, 4, SC_GRID);
        for (d = 1; d < 4; d++)
            for (x = x0 + 2; x < x1; x += 4)
                cv_pset(x, top + d * h / 4, SC_GRID);
        for (x = x0; x < x1; x += 2)     /* the centre axes, brighter, with ticks */
            cv_pset(x, mid, SC_AXIS);
        for (d = top; d < bot; d += 2)
            cv_pset(x0 + wd / 2, d, SC_AXIS);
        for (d = 0; d <= 40; d++)
            cv_rect(x0 + d * wd / 40, mid - (d % 5 ? 1 : 2), 1, d % 5 ? 3 : 5, SC_AXIS);
        for (d = 0; d <= 20; d++)
            cv_rect(x0 + wd / 2 - (d % 5 ? 1 : 2), top + d * (h - 1) / 20, d % 5 ? 3 : 5, 1, SC_AXIS);
        if (xy) {                        /* (Appendix S) LISSAJOUS: a line from sample to sample, its halo first */
            const int32_t amp = h / 2 - 4, cx = x0 + wd / 2;
            const float g = (float)amp * bfs / (127.0f * disp);
            int pass;
            for (pass = 0; pass < 2; pass++) {
                int32_t px = 0, py = 0;
                for (i = start; i < start + (uint32_t)span && i < SCOPE_N; i++) {
                    int32_t lx = clampi(cx + (int32_t)((float)b[0][i] * g), x0 + 1, x1 - 2);
                    int32_t ly = clampi(mid - (int32_t)((float)b[1][i - (uint32_t)dly] * g), top + 1, bot - 1);
                    if (i > start) {
                        if (pass)
                            cv_line(px, py, lx, ly, SC_TRACE);
                        else {
                            cv_line(px - 1, py, lx - 1, ly, SC_GLOW);
                            cv_line(px + 1, py, lx + 1, ly, SC_GLOW);
                            cv_line(px, py - 1, lx, ly - 1, SC_GLOW);
                            cv_line(px, py + 1, lx, ly + 1, SC_GLOW);
                        }
                    }
                    px = lx;
                    py = ly;
                }
            }
            if (!cv_pass2)
                fu.scope_diff = 0;
        }
        for (t = 0; !xy && t < 1 + two; t++) {
            const int32_t tmid = two ? top + h / 4 + t * (h / 2) : mid, tamp = two ? h / 4 - 2 : h / 2 - 2;
            const int32_t ttop = two ? top + t * (h / 2) : top, tbot = two ? ttop + h / 2 - 1 : bot;
            const float g = (float)tamp * bfs / (127.0f * disp);
            if (two && t)                /* the halves' line */
                for (x = x0; x < x1; x += 3)
                    cv_pset(x, ttop, SC_AXIS);
            if (!t)
                for (x = x0; x < x1; x++) {   /* the afterglow: the last trace, faint */
                    int32_t gy = ghost[x];
                    if (gy > ttop && gy < tbot)
                        cv_rect(x, gy, 1, 2, SC_GHOST);
                }
            for (x = x0; x < x1; x++) {
                uint32_t a = start + (uint32_t)((float)(x - x0) * span / (float)wd);
                uint32_t e = start + (uint32_t)((float)(x - x0 + 1) * span / (float)wd);
                int32_t lo = 32767, hi = -32768, y0, y1;
                if (e >= SCOPE_N)
                    e = SCOPE_N - 1u;
                for (i = a; i <= e; i++) {   /* (to the next column's first sample: the line joins) */
                    int32_t v = two ? b[t][i] : (b[0][i] + b[1][i]) / 2;
                    lo = v < lo ? v : lo;
                    hi = v > hi ? v : hi;
                }
                y0 = clampi(tmid - (int32_t)((float)hi * g), ttop + 1, tbot - 1);
                y1 = clampi(tmid - (int32_t)((float)lo * g), ttop + 1, tbot - 1);
                ya[x] = (int16_t)y0;
                yb[x] = (int16_t)y1;
                cv_rect(x - 1, y0 - 1, 3, y1 - y0 + 3, t ? SC_GLOW2 : SC_GLOW);   /* the halo */
            }
            for (x = x0; x < x1; x++) {  /* the trace */
                int32_t y0 = ya[x], y1 = yb[x];
                cv_rect(x, y0, 1, y1 - y0 + 1, t ? SC_TRACE2 : SC_TRACE);
                if (!cv_pass2 && !t) {
                    moved += (y0 + y1) / 2 - fu.scope_y[x] < 0 ? fu.scope_y[x] - (y0 + y1) / 2 : (y0 + y1) / 2 - fu.scope_y[x];
                    fu.scope_y[x] = (int16_t)((y0 + y1) / 2);
                }
            }
            if (!cv_pass2 && !t)
                fu.scope_diff = (int16_t)(moved * 10 / wd);
        }
        {                                /* the readouts: channels, time base, trigger, the peak */
            char s[24], u[12];
            float db = 20.0f * f_log2(fu.scope_pk > 1e-4f ? fu.scope_pk : 1e-4f) * 0.30103f;
            if (xy) {
                cv_text(x0 + 3, top + 1, &FONT_XS, "X L  Y R +90 DEG", SC_TEXT);
            } else if (two) {
                cv_text(x0 + 3, top + 1, &FONT_XS, "CH1 L", SC_TRACE);
                cv_text(x0 + 3, top + h / 2 + 1, &FONT_XS, "CH2 R", SC_TRACE2);
            } else {
                cv_text(x0 + 3, top + 1, &FONT_XS, "CH1 L+R", SC_TEXT);
            }
            s[0] = 0;
            if (cyc) {
                note_text(note, u);
                t_cat(s, u);
                t_cat(s, " ");
                t_int(u, cyc);
                t_cat(s, u);
                t_cat(s, cyc == 1 ? " CYCLE" : " CYCLES");
            } else {
                if (tm >= 3)
                    t_fix(s, SC_MS[tm], tm == 3 ? 1 : 0, 0);
                else
                    t_cat(s, "1");
                t_cat(s, " MS/DIV");
            }
            cv_text(x1 - 3 - text_w(&FONT_XS, s), top + 1, &FONT_XS, s, SC_TEXT);
            cv_text(x0 + 3, bot - 12, &FONT_XS, fu.scope_trig ? "TRIG RISE" : "AUTO", fu.scope_trig ? SC_TRACE : SC_TEXT);
            s[0] = 0;
            t_cat(s, "PK ");
            t_int(u, (int32_t)(db - 0.5f));
            t_cat(s, u);
            t_cat(s, " DB");
            cv_text(x1 - 3 - text_w(&FONT_XS, s), bot - 12, &FONT_XS, s, SC_TEXT);
        }
    }
}

static void draw_home(void)              /* the preset, large; the scope of the output below */
{
    char t[8];
    int32_t x;
    t[0] = (char)('0' + ES->preset / 10 % 10);
    t[1] = (char)('0' + ES->preset % 10);
    t[2] = 0;
    x = cv_text(10, 4, &FONT_L, t, C_AMB);
    {                                    /* the name: large if it fits, else the smaller bold */
        const felucca_font_t *f = x + 10 + text_w(&FONT_M, ES->name) + 12 <= 236 ? &FONT_M : &FONT_B;
        int32_t y = f == &FONT_M ? 10 : 14;
        x = cv_text(x + 10, y, f, ES->name, C_HI);
        if (ES->dirty)
            cv_text(x + 2, y, f, "*", C_WHITE);
    }
    draw_scope(SCOPE_Y, SCOPE_H);
}

static void draw_save(void)              /* the name, a letter to a cell, the cursor's lit; where it goes */
{
    char t[48], u[PRE_NAME + 1];
    int i;
    int32_t x;
    int sx = fu.sv_slot > NPRESETS ? fu.sv_slot - NPRESETS : 0;   /* (Appendix P) 1..3: a SYSEX entry */
    x = cv_text(10, 6, &FONT_S, "TO", C_GRAY);
    u[0] = (char)('0' + fu.sv_slot / 10);
    u[1] = (char)('0' + fu.sv_slot % 10);
    u[2] = 0;
    cv_text(x + 6, 0, &FONT_M, sx ? "SYSEX" : u, C_AMB);
    cv_rect(2, 28, 236, 40, C_LINE);
    cv_rect(3, 29, 234, 38, C_BLACK);
    for (i = 0; i < PRE_NAME_MAX; i++) {   /* 16 cells of 14 px: room for the large letters */
        char c[2] = {fu.sv_name[i], 0};
        int on = i == fu.sv_cur;
        const felucca_font_t *f = text_w(&FONT_M, c) <= 13 ? &FONT_M : &FONT_B;
        x = 8 + i * 14;
        if (on)
            cv_rect(x, 31, 14, 34, C_HI);
        if (c[0] == ' ')                 /* a space: a dot, so the cells can be counted */
            cv_rect(x + 6, 56, 2, 2, on ? C_BLACK : C_DIM);
        else
            cv_text(x + (14 - text_w(f, c)) / 2, f == &FONT_M ? 36 : 40, f, c, on ? C_BLACK : C_WHITE);
    }
    if (sx) {                            /* (Appendix P) out over USB: what goes, and how far a bulk has gone */
        t[0] = 0;
        if (sx == 1) {
            t_cat(t, "THIS SOUND, NAMED AS ABOVE");
        } else if (sx == 2) {
            t_cat(t, "SLOT ");
            t_int(u, ed_slot + 1);
            t_cat(t, u);
            t_cat(t, ": ITS 32 PRESETS");
        } else {
            t_cat(t, "ALL 128 PRESETS, 4 SLOTS");
        }
        cv_text(8, 78, &FONT_S, t, C_AMB);
        if (frx_tx.on) {
            int all = frx_tx.total;
            t[0] = 0;
            t_cat(t, "SENDING ");
            t_int(u, frx_tx.count);
            t_cat(t, u);
            t_cat(t, " OF ");
            t_int(u, all);
            t_cat(t, u);
            text_centre(104, &FONT_B, t, C_WHITE);
            cv_rect(20, 130, 200, 6, C_LINE);
            cv_rect(20, 130, 200 * frx_tx.count / (all ? all : 1), 6, C_HI);
        } else {
            text_centre(108, &FONT_B, "PRESS SAVE TO SEND", C_WHITE);
            text_centre(132, &FONT_XS, "AS SYSEX OVER USB (WEB EDITOR, DAW)", C_GRAY);
        }
        return;
    }
    t[0] = 0;
    t_cat(t, "NOW IN ");
    t_cat(t, u);
    t_cat(t, ": ");
    name_of(ed_slot, fu.sv_slot, u);
    t_cat(t, u);
    cv_text(8, 78, &FONT_S, t, fu.sv_slot == ES->preset ? C_GRAY : C_AMB);
    text_centre(108, &FONT_B, "PRESS SAVE TO WRITE", C_WHITE);
    text_centre(132, &FONT_XS, "ANY PAGE BUTTON LEAVES WITHOUT SAVING", C_GRAY);
}

static void draw_filter(void)            /* FX1: the filter's response, 20 Hz .. 20 kHz, +12 .. -36 dB */
{
    const int32_t top = 8, h = 110;
    float fc = cut_of(pv(ES, P_CUT)), k = 2.0f - 1.9f * (float)pv(ES, P_RES) * 0.01f;
    int32_t x, py = 0, xc, on = pv(ES, P_FLT_ON), ft = pd(ES, P_FTYPE);
    char t[40], u[16];
    for (x = 0; x < 240; x++) {          /* the state-variable filter's outputs: |H|^2 = num / den */
        float f = 20.0f * f_exp2((float)x * (10.0f / 240.0f)), wv = f / fc, w2 = wv * wv;
        float den = (1.0f - w2) * (1.0f - w2) + (wv * k) * (wv * k), num = 1.0f, db;
        int32_t y;
        switch (ft) {
        case FT_HIGH: num = w2 * w2; break;
        case FT_BAND: num = (wv * k) * (wv * k); break;
        case FT_NOTCH: num = (1.0f - w2) * (1.0f - w2); break;
        case FT_PEAK: num = (1.0f + w2) * (1.0f + w2); break;
        }
        num = num > 1e-9f ? num : 1e-9f;
        den = den > 1e-9f ? den : 1e-9f;
        db = on ? 10.0f * 0.30103f * (f_log2(num) - f_log2(den)) : 0.0f;
        if (ft == FT_LOW24 && on)        /* two in series */
            db *= 2.0f;
        y = top + (int32_t)((12.0f - db) * (float)h / 48.0f);
        y = y < top ? top : y > top + h ? top + h : y;
        cv_rect(x, y, 1, top + h - y + 1, C_LINE);
        if (x)
            cv_line(x - 1, py, x, y, on ? C_HI : C_DIM);
        py = y;
    }
    xc = (int32_t)(f_log2(fc / 20.0f) * 24.0f);
    vline_dotted(xc, top, top + h, 3, on ? C_WHITE : C_DIM);
    hline_dotted(top + h / 4, 6, C_DIM);   /* 0 dB */
    t[0] = 0;
    t_cat(t, FTYPE_NAME[ft % 6]);
    t_cat(t, "   DRIVE ");
    par_fmt(P_DRIVE, pv(ES, P_DRIVE), u);
    t_cat(t, u);
    cv_text(6, top + h + 12, &FONT_XS, t, C_GRAY);
}

static void draw_delay(void)             /* FX2: the repeats over two seconds, each bar its level */
{
    const int32_t base = 120, h = 96;
    int sync = pv(ES, P_DSYNC), halved = 0, on = pv(ES, P_DLY_ON), k;
    float tm = sync ? sync_time(ed_slot, pd(ES, P_DDIV), tempo_now(), &halved)
                    : dms_of(pv(ES, P_DTIME)) * 0.001f;
    float fb = (float)pv(ES, P_DFB) * 0.01f, a = (float)pv(ES, P_DMIX) * 0.01f;
    uint16_t c = on ? C_HI : C_DIM;
    char t[40], u[12];
    cv_rect(0, base + 1, 240, 1, C_LINE);
    vline_dotted(120, base - h, base, 4, C_LINE);   /* 1 s */
    cv_text(2, base + 5, &FONT_T, "0", C_GRAY);
    cv_text(112, base + 5, &FONT_T, "1 S", C_GRAY);
    cv_text(220, base + 5, &FONT_T, "2 S", C_GRAY);
    cv_rect(2, base - h, 4, h, on ? C_WHITE : C_GRAY);   /* the sound itself */
    for (k = 1; k < 64 && a > 0.01f; k++) {
        int32_t x = 2 + (int32_t)(tm * (float)k * 118.0f), bh = (int32_t)(a * (float)h);
        if (x > 236)
            break;
        cv_rect(x, base - bh, 3, bh, c);
        a *= fb;
    }
    if (sync) {                          /* the division at the tempo, and whether it was halved to fit */
        t[0] = 0;
        t_cat(t, SYN_DIV_NAME[pd(ES, P_DDIV) % SYN_NDIV]);
        t_cat(t, " = ");
        t_int(u, (int32_t)(tm * 1000.0f + 0.5f));
        t_cat(t, u);
        t_cat(t, halved ? " MS (HALVED TO FIT)" : " MS");
        cv_text(10, 4, &FONT_XS, t, C_GRAY);
    }
}

static void draw_chorus(void)            /* FX3: each tap's delay over one cycle of the chorus's LFO */
{
    const int32_t top = 14, h = 100;
    int fl = pv(ES, P_CTYPE) == CHO_FLANGER, on = pv(ES, P_CHO_ON), taps = fl ? 1 : 3, k;
    float depth = (float)pv(ES, P_CDEPTH) * 0.01f, maxd = fl ? 0.006f : 0.020f;
    int32_t x, py[3] = {0, 0, 0};
    cv_rect(0, top + h + 1, 240, 1, C_LINE);
    hline_dotted(top, 4, C_LINE);
    for (x = 0; x < 240; x++)
        for (k = 0; k < taps; k++) {     /* (as the render's chorus_delay) */
            float ph = (float)x / 240.0f + (float)k / 3.0f, uu = 0.5f + 0.5f * f_sin_turn(ph);
            float dl = fl ? 0.0003f + 0.0057f * uu * depth : 0.007f + 0.013f * uu * depth;
            int32_t y = top + h - (int32_t)(dl / maxd * (float)h);
            if (x)
                cv_line(x - 1, py[k], x, y, on ? (k ? C_AMB : C_HI) : C_DIM);
            py[k] = y;
        }
    cv_text(6, top + h + 6, &FONT_XS, fl ? "FLANGER 0.3-6 MS, FEEDBACK" : "CHORUS 3 TAPS 7-20 MS, STEREO", C_GRAY);
}

static void draw_dist(void)              /* FX4 DIST (Appendix H): what it does to a level, -1/2 .. 1/2 scale in */
{
    const int32_t top = 10, h = 104, cx = 120, cy = top + h / 2;
    int ty = pv(ES, P_XTYPE) % XT_N;
    float a = (float)pv(ES, P_XAMT) * 0.01f, mx = (float)pv(ES, P_XMIX) * 0.01f;
    float g = ty == XT_FOLD ? 1.0f + 7.0f * a : 1.0f + 30.0f * a * a, o = 0.7f * f_rsqrt(g);
    float q = 4.0f * f_exp2(11.0f - 9.0f * a);   /* (as synth.c's slot_chunk and slot_out) */
    int32_t x, py = 0;
    static const char *const TXT[XT_N] = {"FUZZ: A SOFT CLIP, LOUDER ROUNDER", "FOLD: LOUD PARTS FOLD BACK",
                                          "CRUSH: FEWER BITS, HELD SAMPLES"};
    cv_rect(0, cy, 240, 1, C_LINE);
    cv_rect(cx, top, 1, h, C_LINE);
    hline_dotted(top, 4, C_LINE);
    hline_dotted(top + h, 4, C_LINE);
    for (x = 0; x < 240; x++) {
        float in = ((float)x - 120.0f) / 240.0f, y;   /* -1/2 .. 1/2 */
        if (ty == XT_FUZZ)
            y = f_soft3(in * g) * o;
        else if (ty == XT_FOLD)
            y = o * fr_edge(FR_FOLD, in * g);
        else
            y = f_floor(in * q + 0.5f) / q;
        y = a > 0.004f ? in + (y - in) * mx : in;
        {
            int32_t yy = cy - (int32_t)(y * (float)h);
            yy = yy < top ? top : yy > top + h ? top + h : yy;
            if (x)
                cv_line(x - 1, py, x, yy, a > 0.004f ? C_HI : C_DIM);
            py = yy;
        }
    }
    cv_text(6, top + h + 6, &FONT_XS, a > 0.004f ? TXT[ty] : "AMOUNT 0: OFF", C_GRAY);
}

static void draw_comp(void)              /* FX5 COMP (Appendix H): level in against out, -48 .. 0 dB; the gain now */
{
    const int32_t top = 10, h = 104, x0 = 8, w = 160;
    float a = (float)pv(ES, P_KAMT) * 0.01f, thr = -30.0f * a, ratio = 1.0f + 7.0f * a;
    float mk = -thr * (1.0f - 1.0f / ratio) * 0.5f, gdb;
    int32_t i, px = 0, py = 0, on = a > 0.004f, gy;
    char t[16], u[8];
    cv_rect(x0, top, w, h, C_LINE);
    cv_rect(x0 + 1, top + 1, w - 2, h - 2, C_BLACK);
    cv_line(x0, top + h, x0 + w, top, C_LINE);   /* (unity) */
    for (i = 0; i <= 48; i++) {          /* dB in, -48 .. 0 */
        float in = (float)i - 48.0f, over = in - thr;
        float out = in + (on ? mk - (over > 0.0f ? over * (1.0f - 1.0f / ratio) : 0.0f) : 0.0f);
        int32_t x = x0 + i * w / 48, y = top + h - (int32_t)((out + 48.0f) * (float)h / 48.0f);
        y = y < top ? top : y > top + h ? top + h : y;
        if (i)
            cv_line(px, py, x, y, on ? C_HI : C_DIM);
        px = x;
        py = y;
    }
    gdb = 6.0206f * f_log2(f_max(syn_st[ed_slot].comp_gain, 1e-4f));   /* the gain now, -24 .. +12 dB */
    gdb = f_clamp(gdb, -24.0f, 12.0f);
    gy = top + (int32_t)((12.0f - gdb) * (float)h / 36.0f);
    cv_rect(196, top, 22, h, C_LINE);
    cv_rect(197, top + 1, 20, h - 2, C_BLACK);
    {
        int32_t y0 = top + h / 3;        /* (0 dB) */
        cv_rect(194, y0, 26, 1, C_GRAY);
        if (gy < y0)
            cv_rect(198, gy, 18, y0 - gy, C_AMB);
        else
            cv_rect(198, y0, 18, gy - y0 + 1, on ? C_HI : C_DIM);
    }
    t[0] = 0;
    if (gdb >= 0.05f)
        t_cat(t, "+");
    t_int(u, (int32_t)(gdb + (gdb < 0.0f ? -0.5f : 0.5f)));
    t_cat(t, u);
    t_cat(t, " DB");
    cv_text(207 - text_w(&FONT_XS, t) / 2, top + h + 6, &FONT_XS, t, C_GRAY);
    cv_text(6, top + h + 6, &FONT_XS, on ? "LEVEL IN > OUT; THE GAIN NOW" : "AMOUNT 0: OFF", C_GRAY);
}

static uint16_t mix565(uint16_t a, uint16_t b, float t);

/* FX6 REVERB (Appendix M.5): the tail's fall over 6 s at SIZE (a level line from 0 to -60 dB), brighter with TONE;
 * each slot's SEND as a bar in its colour (the reverb is shared) */
static void draw_reverb(void)
{
    const int32_t top = 10, h = 96, x0 = 8, w = 150;
    float t60 = (float)glob[P_RVSIZE] * 0.1f, tone = (float)glob[P_RVTONE] * 0.01f;
    uint16_t hi = mix565(C_DIM, C_HI, 0.35f + 0.65f * tone);
    int32_t i, s;
    char t[24], u[8];
    cv_rect(x0, top, w, h, C_LINE);
    cv_rect(x0 + 1, top + 1, w - 2, h - 2, C_BLACK);
    for (i = 1; i < 6; i++)              /* (a second a line) */
        cv_rect(x0 + i * w / 6, top + 1, 1, h - 2, C_LINE);
    for (i = 1; i < w - 1; i++) {        /* the tail: its level in dB (0 .. -60 over 0 .. 6 s), filled, shimmering as
                                            a reverb's echoes do; brighter with TONE */
        float sec = (float)i * 6.0f / (float)w, db = -60.0f * sec / t60, r;
        int32_t bh;
        r = (float)(f_hash((uint32_t)i * 2654435761u) & 255u) * (1.0f / 255.0f);
        db -= 8.0f * r * (0.3f + 0.7f * tone);
        bh = (int32_t)((60.0f + db) * (float)(h - 2) / 60.0f);
        if (bh > 0)
            cv_rect(x0 + i, top + h - 1 - bh, 1, bh, mix565(C_BLACK, hi, 0.25f + 0.75f * (float)bh / (float)h));
    }
    cv_text(x0, top + h + 3, &FONT_XS, "0", C_GRAY);
    cv_text(x0 + w - text_w(&FONT_XS, "6 S"), top + h + 3, &FONT_XS, "6 S", C_GRAY);
    for (s = 0; s < NSLOTS; s++) {       /* the sends */
        int32_t v = pv(&slot[s], P_RVSEND), bx = 174 + s * 16, bh = v * (h - 2) / 100;
        cv_rect(bx, top, 12, h, C_LINE);
        cv_rect(bx + 1, top + 1, 10, h - 2, C_BLACK);
        if (bh > 0)
            cv_rect(bx + 1, top + h - 1 - bh, 10, bh, s == ed_slot ? C_HI : C_DIM);
        t_int(u, s + 1);
        cv_text(bx + 6 - text_w(&FONT_XS, u) / 2, top + h + 3, &FONT_XS, u, s == ed_slot ? C_HI : C_GRAY);
    }
    t[0] = 0;
    t_cat(t, "ONE REVERB, EVERY SLOT");
    cv_text(6, top + h + 20, &FONT_XS, t, C_GRAY);
}

#define MTX_SHOWN 8                      /* (Appendix N) rows on the page at once: ROW scrolls through the 16 */
static void draw_matrix(void)            /* MATRIX: 8 of the 16 rows; the edited one lit; each row's amount now */
{
    int i, si = ed_slot, on = pv(ES, P_MTX_ON);
    char t[32], u[16];
    if (fu.mrow < fu.mtop)               /* (the edited row in view) */
        fu.mtop = fu.mrow;
    else if (fu.mrow >= fu.mtop + MTX_SHOWN)
        fu.mtop = (uint8_t)(fu.mrow - MTX_SHOWN + 1);
    {                                    /* the scroll bar: where the 8 shown are among the 16 */
        const int32_t th = 8 * 19 * MTX_SHOWN / PRE_ROWS;
        cv_rect(238, 1, 2, 8 * 19, C_LINE);
        cv_rect(238, 1 + fu.mtop * 19 * 8 / PRE_ROWS, 2, th, C_GRAY);
    }
    for (i = fu.mtop; i < fu.mtop + MTX_SHOWN && i < PRE_ROWS; i++) {
        const pre_row_t *r = &ES->mtx[i];
        int32_t y = 3 + (i - fu.mtop) * 19, x;
        int off = r->src == MS_OFF || r->src >= NMS, id = row_id(r);
        uint16_t c = off ? C_DIM : on ? C_WHITE : C_GRAY;
        if (i == fu.mrow)
            cv_rect(0, y - 2, 236, 18, C_LINE);
        t_int(t, i + 1);                 /* the large font where the row has room */
        cv_text(3, y - 1, &FONT_S, t, i == fu.mrow ? C_HI : C_GRAY);
        cv_text(21, y - 1, &FONT_S, off ? "OFF" : SRC_NAME[r->src], c);
        if (off)
            continue;
        cv_text(64, y - 1, &FONT_S, ">", C_GRAY);
        par_fmt(P_MD0, r->depth, u);
        cv_text(206 - text_w(&FONT_S, u), y - 1, &FONT_S, u, c);
        dst_label(id < NPARAM ? id : P_PITCH, t);
        {
            const felucca_font_t *f = 75 + text_w(&FONT_S, t) + 6 <= 206 - text_w(&FONT_S, u) ? &FONT_S : &FONT_XS;
            cv_text(75, f == &FONT_S ? y - 1 : y, f, t, c);
        }
        {                                /* the amount now: source x depth, from the centre */
            float a = f_clamp(syn_st[si].src[r->src] * syn_st[si].depth[i], -1.0f, 1.0f);
            int32_t len = (int32_t)(a * 14.0f);
            x = 221;
            cv_rect(x, y + 12, 1, 3, C_GRAY);
            if (len > 0)
                cv_rect(x, y + 5, len, 6, on ? C_HI : C_DIM);
            else if (len < 0)
                cv_rect(x + len, y + 5, -len, 6, on ? C_AMB : C_DIM);
        }
    }
}

/* (Appendix T) SEQ SONG: 8 of the song's entries (ENTRY scrolls), the edited one lit; each its preset's number and
 * name (or REST, or END) and its bars; the one playing marked, with how far through its bars it is */
static void text_fit(char *o, const char *m, int n, int32_t w)   /* m (up to n letters), cut to w pixels (FONT_XS) */
{
    int k;
    for (k = 0; k < n && m[k]; k++) {
        o[k] = m[k];
        o[k + 1] = 0;
        if (text_w(&FONT_XS, o) > w) {
            o[k] = 0;
            break;
        }
    }
    o[k] = 0;
}

static void draw_song(void)
{
    const song_ent_t *e = song[ed_slot];
    int i, n = song_len(ed_slot), live = song_live(ed_slot) && syn_st[ed_slot].seq_playing && sg[ed_slot].run;
    int shown = n < SONG_N ? n + 1 : SONG_N;   /* (the entries, and the END after them) */
    char t[24];
    if (fu.sg_cur < fu.sg_top)
        fu.sg_top = fu.sg_cur;
    else if (fu.sg_cur >= fu.sg_top + MTX_SHOWN)
        fu.sg_top = (uint8_t)(fu.sg_cur - MTX_SHOWN + 1);
    if (shown > MTX_SHOWN) {             /* the scroll bar */
        cv_rect(238, 1, 2, 8 * 19, C_LINE);
        cv_rect(238, 1 + fu.sg_top * 19 * 8 / shown, 2, 8 * 19 * MTX_SHOWN / shown, C_GRAY);
    }
    for (i = fu.sg_top; i < fu.sg_top + MTX_SHOWN && i < shown; i++) {
        int32_t y = 3 + (i - fu.sg_top) * 19, x;
        int play = live && i == sg[ed_slot].ent, pre = e[i].pre;
        uint16_t c = song_on[ed_slot] ? C_WHITE : C_GRAY;
        if (i == fu.sg_cur)
            cv_rect(0, y - 2, 236, 18, C_LINE);
        t_int(t, i + 1);
        cv_text(3, y - 1, &FONT_S, t, i == fu.sg_cur ? C_HI : C_GRAY);
        if (play)
            cv_text(24, y - 1, &FONT_S, ">", C_HI);
        if (pre == SONG_END) {
            cv_text(36, y - 1, &FONT_S, n ? "END: AGAIN FROM 1" : "END", C_DIM);
            continue;
        }
        song_pre_text(pre, t);
        x = cv_text(36, y - 1, &FONT_S, t, pre == SONG_REST || pre == SONG_SAME ? C_GRAY : c);
        if (pre >= SONG_PRE && pre < SONG_SAME) {   /* the preset's name, in the room before the sequence */
            char nm[PRE_NAME + 1];
            text_fit(nm, pre_names[ed_slot * NPRESETS + (pre - SONG_PRE) % NPRESETS], PRE_NAME, 136 - (x + 5));
            cv_text(x + 5, y, &FONT_XS, nm, c);
        }
        if (song_has_seq(pre)) {         /* (Appendix T.2) its sequence: OWN, P01 .. P32, S01 .. S16 */
            int v = sq_canon(song_seq[ed_slot][i], song_own(ed_slot, i));
            sq_text(v, t);
            cv_text(140, y, &FONT_XS, t, v == SQ_OWN ? C_GRAY : song_on[ed_slot] ? C_HI : C_GRAY);
        }
        t_int(t, e[i].bars);
        t_cat(t, e[i].bars == 1 ? " BAR" : " BARS");
        cv_text(206 - text_w(&FONT_XS, t), y, &FONT_XS, t, c);
        if (play) {                      /* how far through its bars: 0..1 over 20 px */
            int32_t start = (sg[ed_slot].next - e[i].bars) * 96, tk = syn_st[ed_slot].song_tk;
            float f = f_clamp((float)(tk - start) / (float)(e[i].bars * 96), 0.0f, 1.0f);
            cv_rect(212, y + 5, 20, 6, C_LINE);
            cv_rect(212, y + 5, (int32_t)(f * 20.0f), 6, C_HI);
        }
    }
    cv_text(6, MAIN_H - 12, &FONT_XS, song_on[ed_slot] ? "SONG ON: LONG SEQ TURNS IT OFF" :
                                                         "SONG OFF: LONG SEQ TURNS IT ON",
            song_on[ed_slot] ? C_GRAY : C_DIM);
}

/* (Appendix T.2) SEQ LIBRARY: the place K1 shows (a preset's sequence or the library's): its steps and how they
 * play, whether the slot has it now, and what SAVE and a long SEQ do here */
static void draw_glo(void)               /* GLO1: the scale on one octave's keys */
{
    static const uint8_t WHITE[7] = {0, 2, 4, 5, 7, 9, 11}, BLACK[5] = {1, 3, 6, 8, 10}, BX[5] = {1, 2, 4, 5, 6};
    const int32_t kx = 22, ky = 66, kw = 28, kh = 70;
    int i, sc = scale_eff(ES), root = pv(ES, P_ROOT), on = pv(ES, P_SCALE_ON);
    char t[24], u[8];
    int32_t x = cv_text(10, 6, &FONT_M, SCALE_NAME[pv(ES, P_SCALE)], on ? C_HI : C_DIM);
    if (!on)
        cv_text(x + 8, 12, &FONT_S, "OFF: CHROMATIC", C_GRAY);
    t[0] = 0;
    t_cat(t, "ROOT ");
    t_cat(t, NOTE_NAME[root]);
    t_cat(t, "   ");
    tempo_text(u);
    t_cat(t, u);
    t_cat(t, " BPM");
    cv_text(10, 38, &FONT_S, t, C_WHITE);
    for (i = 0; i < 7; i++) {            /* one octave from C: the key's notes lit, the root white */
        int pc = WHITE[i];
        uint16_t c = pc == root ? C_WHITE : scale_has(sc, root, pc) ? C_HI : C_DIM;
        cv_rect(kx + i * kw, ky, kw - 2, kh, c);
    }
    for (i = 0; i < 5; i++) {
        int pc = BLACK[i];
        uint16_t c = pc == root ? C_WHITE : scale_has(sc, root, pc) ? C_AMB : C_LINE;
        cv_rect(kx + BX[i] * kw - 9, ky, 16, kh * 6 / 10, C_BLACK);
        cv_rect(kx + BX[i] * kw - 8, ky, 14, kh * 6 / 10 - 1, c);
    }
}

/* (Appendix O) GLO2's meters: each slot's output (syn_st out_pk) in dB, -48 .. +6, falling 30 dB a second; its peak
 * held a second, then falling 20 dB a second */
#define VU_LO (-48.0f)
#define VU_HI 6.0f
static float vu_db[NSLOTS] = {VU_LO, VU_LO, VU_LO, VU_LO}, vu_pk[NSLOTS] = {VU_LO, VU_LO, VU_LO, VU_LO};
static uint32_t vu_pk_at[NSLOTS], vu_at;

static void vu_frame(uint32_t now)       /* each frame: the render's peaks taken */
{
    float dt = (float)(now - vu_at) * 0.001f;
    int s;
    vu_at = now;
    if (dt > 0.2f)
        dt = 0.2f;
    for (s = 0; s < NSLOTS; s++) {
        float p = syn_st[s].out_pk, d;
        syn_st[s].out_pk = 0.0f;
        d = p > 1e-6f ? f_clamp(6.0206f * f_log2(p), VU_LO, VU_HI) : VU_LO;   /* (20 log10) */
        vu_db[s] = f_max(d, vu_db[s] - 30.0f * dt);
        if (d >= vu_pk[s]) {
            vu_pk[s] = d;
            vu_pk_at[s] = now;
        } else if (now - vu_pk_at[s] > 1000u) {
            vu_pk[s] = f_max(VU_LO, vu_pk[s] - 20.0f * dt);
        }
    }
}

static int32_t vu_y(float d, int32_t top, int32_t h)   /* a level's height in a meter */
{
    return top + h - (int32_t)((d - VU_LO) * (float)h / (VU_HI - VU_LO) + 0.5f);
}

static void draw_slots(void)             /* GLO2 SLOTS (Appendix H; O: each slot's output, a meter in its colour; the
                                            LEVELs are the footer's) */
{
    const int32_t top = 22, h = 92, w = 30;
    int g;
    char t[24];
    for (g = 0; g < NSLOTS; g++) {
        int32_t x = 15 + g * 60, y = vu_y(vu_db[g], top, h), y0 = vu_y(0.0f, top, h), yp = vu_y(vu_pk[g], top, h);
        uint16_t c = slot_c1(g);
        float d;
        t_int(t, g + 1);
        cv_text(x + w / 2 - text_w(&FONT_B, t) / 2, 0, &FONT_B, t, g == ed_slot ? C_WHITE : C_GRAY);
        cv_rect(x, top, w, h, C_LINE);
        cv_rect(x + 1, top + 1, w - 2, h - 2, C_BLACK);
        for (d = -12.0f; d > VU_LO; d -= 12.0f)   /* (-12, -24, -36 dB) */
            cv_rect(x + 2, vu_y(d, top, h), w - 4, 1, C_LINE);
        if (vu_db[g] > VU_LO) {
            cv_rect(x + 2, y > y0 ? y : y0, w - 4, top + h - 1 - (y > y0 ? y : y0), c);
            if (y < y0)                  /* (past full scale: white) */
                cv_rect(x + 2, y, w - 4, y0 - y, C_WHITE);
        }
        if (vu_pk[g] > VU_LO)            /* the peak, held */
            cv_rect(x + 2, yp - 1, w - 4, 2, C_WHITE);
        cv_rect(x - 3, y0, w + 6, 1, C_GRAY);   /* (0 dB) */
        if (g == ed_slot)
            cv_rect(x - 2, top + h + 3, w + 4, 2, c);
        if (vu_pk[g] > VU_LO) {          /* the peak in dB */
            t_int(t, (int32_t)(vu_pk[g] + (vu_pk[g] < 0.0f ? -0.5f : 0.5f)));
            t_cat(t, " DB");
        } else {
            t[0] = 0;
            t_cat(t, "--");
        }
        cv_text(x + w / 2 - text_w(&FONT_XS, t) / 2, top + h + 8, &FONT_XS, t, C_GRAY);
    }
}

static void t_kv(char *t, const char *k, int32_t v)   /* (Appendix W) "  KEY n" onto t */
{
    char u[12];
    if (t[0])
        t_cat(t, "  ");
    t_cat(t, k);
    t_cat(t, " ");
    t_int(u, v);
    t_cat(t, u);
}

static void draw_glo3(void)              /* GLO3: the CPU meter, large, the worst block, and the slots' colours */
{
    char t[64], u[12];
    int i, s;
    int32_t x;
    const worst_t *w = worst_cur.load > worst_last.load ? &worst_cur : &worst_last;
    cv_text(10, 2, &FONT_S, "AUDIO LOAD", C_GRAY);
    t[0] = 0;
    t_cat(t, "XRUNS ");                  /* audio blocks missed since the start; SHED: voices the render dropped */
    t_int(u, (int32_t)plat_xruns());
    t_cat(t, u);
    t_cat(t, "  SHED ");
    t_int(u, (int32_t)syn_info.overloads);
    t_cat(t, u);
    cv_text(230 - text_w(&FONT_XS, t), 3, &FONT_XS, t, C_GRAY);
    t_int(t, pct(cpu_avg));
    t_cat(t, "%");
    x = cv_text(10, 16, &FONT_L, t, C_HI);
    t[0] = 0;
    t_cat(t, "PEAK ");
    t_int(u, pct(cpu_peak));
    t_cat(t, u);
    t_cat(t, "%");
    cv_text(x + 14, 30, &FONT_S, t, C_WHITE);
    /* (Appendix W) the worst block of the last 10 s: what the main loop was doing, on which page; what the render did
     * (oscillators: how many ran of each kind, chunks / 8); the hot blocks (over 80 %) by the main loop's stage */
    t[0] = 0;
    t_cat(t, "WORST ");
    t_int(u, pct(w->load));
    t_cat(t, u);
    t_cat(t, "%");
    if (w->load > 0.0f) {
        t_cat(t, "  IN ");
        t_cat(t, ML_NAME[w->ml % ML_N]);
        t_cat(t, "  ON ");
        t_cat(t, PG[w->page % NPAGE].title);
    }
    t_cat(t, "  (EVER ");
    t_int(u, pct(worst_ever.load));
    t_cat(t, u);
    t_cat(t, "%)");
    cv_text(10, 50, &FONT_T, t, C_WHITE);
    t[0] = 0;
    t_kv(t, "VOICES", w->b.voices);
    t_kv(t, "NOTES", w->b.notes);
    t_kv(t, "SLOTS", (w->b.slots + 7) / 8);
    t_kv(t, "DRUMS", (w->b.drum + 7) / 8);
    if (w->b.rev)
        t_cat(t, "  REVERB");
    cv_text(10, 61, &FONT_T, t, C_GRAY);
    t[0] = 0;
    t_kv(t, "TABLE", (w->b.tab + 7) / 8);
    t_kv(t, "FADE", (w->b.fade + 7) / 8);
    t_kv(t, "SLOW", (w->b.slow + 7) / 8);
    t_kv(t, "STRING", (w->b.str + 7) / 8);
    t_kv(t, "CHAOS", (w->b.cha + 7) / 8);
    cv_text(10, 72, &FONT_T, t, C_GRAY);
    {                                    /* (Appendix W) the last second: each busy stage's average load (the three with
                                            the most blocks), then where the time went */
        prof_t pr = prof_last;
        uint8_t done[ML_N] = {0};
        int k;
        t[0] = 0;
        t_cat(t, "BY STAGE:");
        for (k = 0; k < 3; k++) {
            int best = -1;
            for (i = 0; i < ML_N; i++)
                if (!done[i] && pr.st_n[i] && (best < 0 || pr.st_n[i] > pr.st_n[best]))
                    best = i;
            if (best < 0)
                break;
            done[best] = 1;
            t_cat(t, "  ");
            t_cat(t, ML_NAME[best]);
            t_cat(t, " ");
            t_int(u, pct(pr.st_avg[best]));
            t_cat(t, u);
            t_cat(t, "%");
        }
        cv_text(10, 83, &FONT_T, t, C_GRAY);
        t[0] = 0;
        t_cat(t, "TIME:");
        {
            static const struct { const char *n; uint8_t a, b; } TP[] = {
                {"VOICES", SYN_PR_VOICES, SYN_PR_VOICES}, {"DRUMS", SYN_PR_DRUMS, SYN_PR_DRUMS},
                {"FX", SYN_PR_FX1, SYN_PR_FX4}, {"REV", SYN_PR_REV, SYN_PR_REV}, {"CTRL", SYN_PR_CTRL, SYN_PR_CTRL}};
            float rest = pr.avg[SYN_PR_START] + pr.avg[SYN_PR_OUT] + pr.avg[PR_APP];
            for (k = 0; k < (int)(sizeof TP / sizeof TP[0]); k++) {
                float f = 0.0f;
                for (i = TP[k].a; i <= TP[k].b; i++)
                    f += pr.avg[i];
                t_cat(t, "  ");
                t_cat(t, TP[k].n);
                t_cat(t, " ");
                t_int(u, pct(f));
                t_cat(t, u);
                t_cat(t, "%");
            }
            t_cat(t, "  REST ");
            t_int(u, pct(rest));
            t_cat(t, u);
            t_cat(t, "%");
        }
        cv_text(10, 94, &FONT_T, t, C_GRAY);
    }
    /* (Appendix K) each slot's COLOUR1 over its COLOUR2, the one K1 picks outlined; the 32 colours below, its two
     * marked (1 above, 2 below) */
    for (s = 0; s < NSLOTS; s++) {
        int32_t sx = 10 + s * 56;
        cv_rect(sx, 108, 48, 14, COL32[slot_col[s][0] % NCOL].rgb);
        cv_rect(sx, 122, 48, 8, COL32[slot_col[s][1] % NCOL].rgb);
        t_int(u, s + 1);
        cv_text(sx + 20, 109, &FONT_XS, u, C_BLACK);
        if (s == fu.gslot) {
            cv_rect(sx - 2, 106, 52, 1, C_WHITE);
            cv_rect(sx - 2, 131, 52, 1, C_WHITE);
            cv_rect(sx - 2, 106, 1, 26, C_WHITE);
            cv_rect(sx + 49, 106, 1, 26, C_WHITE);
        }
    }
    for (i = 0; i < NCOL; i++) {
        int32_t sx = 8 + i * 7;
        cv_rect(sx, 144, 6, 12, COL32[i].rgb);
        if (i == slot_col[fu.gslot][0])
            cv_rect(sx, 140, 6, 2, C_WHITE);
        if (i == slot_col[fu.gslot][1])
            cv_rect(sx, 158, 6, 2, C_WHITE);
    }
}

/* GLO4 MIDI (Appendix J): which channel plays which slot; a slot's light flashes as its messages come in */
static void draw_midi(void)
{
    int g;
    char t[40];
    cv_text(10, 4, &FONT_S, "MIDI IN: USB AND TRS", C_GRAY);
    for (g = 0; g < NSLOTS; g++) {
        int32_t y = 26 + g * 26, ch = glob[g < NSLOTS - 1 ? P_MCH1 + g : P_MCHD];
        uint16_t c = slot_c1(g);
        t[0] = 0;
        t_cat(t, "SLOT ");
        t_int(t + 5, g + 1);
        t_cat(t, g == NSLOTS - 1 ? " DRUMS" : "");
        cv_rect(10, y + 3, 10, 10, plat_ms() < midi_lit[g] ? c : C_DIM);
        cv_text(28, y, &FONT_S, t, g == ed_slot ? C_WHITE : C_GRAY);
        t[0] = 0;
        if (ch) {
            t_cat(t, "CHANNEL ");
            t_int(t + 8, ch);
        } else {
            t_cat(t, "OFF");
        }
        cv_text(150, y, &FONT_S, t, ch ? c : C_DIM);
    }
    cv_text(10, 134, &FONT_XS, "OTHER CHANNELS PLAY THE EDITED SLOT;", C_GRAY);
    cv_text(10, 148, &FONT_XS, "TWO SLOTS ON ONE CHANNEL PLAY TOGETHER", C_GRAY);
}

static void draw_sync(void)              /* (Appendix M) GLO5 SYNC: the clock's state, what the CCs do */
{
    int m = glob[P_MCLK] % CLK_N, run = 0, s;
    char t[40], u[16];
    for (s = 0; s < NSLOTS; s++)
        run |= syn_st[s].seq_playing || syn_st[s].arp_step >= 0;
    cv_text(10, 4, &FONT_S, "MIDI CLOCK", C_GRAY);
    cv_text(10, 20, &FONT_M, REG[P_MCLK].list[m], C_HI);
    t[0] = 0;
    if (m == CLK_INT) {
        t_cat(t, "OWN TEMPO, NOTHING SENT");
    } else if (m == CLK_SEND) {
        t_cat(t, "TICKS OUT OVER USB, ");
        t_cat(t, run ? "RUNNING" : "STOPPED");
    } else if (syn_ext.alive && syn_ext.bpm > 0.0f) {
        t_cat(t, "IN: ");
        t_int(u, (int)(syn_ext.bpm + 0.5f));
        t_cat(t, u);
        t_cat(t, " BPM, ");
        t_cat(t, syn_ext.running ? "RUNNING" : "STOPPED");
    } else {
        t_cat(t, "WAITING FOR CLOCK (USB, TRS)");
    }
    cv_text(10, 46, &FONT_S, t, m == CLK_FOLLOW && !syn_ext.alive ? C_AMB : C_WHITE);
    cv_rect(214, 24, 12, 12, m == CLK_FOLLOW ? (syn_ext.alive ? C_HI : C_DIM) : m == CLK_SEND && run ? C_HI : C_DIM);
    cv_text(10, 74, &FONT_XS, glob[P_MCC] ? "CC 20-23: THE FOUR KNOBS ON SCREEN" : "CC: OFF", C_GRAY);
    if (glob[P_MCC]) {
        cv_text(10, 88, &FONT_XS, "64 SUSTAIN  1 WHEEL  74 CUTOFF  71 RESO", C_GRAY);
        cv_text(10, 102, &FONT_XS, "7 LEVEL  10 PAN  102-117 OSC ZOOM X Y MORPH", C_GRAY);
    }
    cv_text(10, 120, &FONT_XS, glob[P_MPC] == PC_128 ? "PROGRAM 0-127: SLOT 1 1-32 .. SLOT 4 1-32" :
            glob[P_MPC] == PC_SLOT ? "PROGRAM CHANGE 0-31: PRESETS 1-32" : "PROGRAM CHANGE: OFF", C_GRAY);
    cv_text(10, 142, &FONT_XS, "SEQ HERE OR ON GLO1: TAP THE TEMPO", C_HI);
}

/* the header's battery gauge (fm1-base's APP_BATTERY_RAW): a white outline under the slots' dots, as wide as
 * their row and against the screen's right edge, filled green by the level, red when low. The reading is ADC counts, where plat_battery's bars start at 531 / 561 / 591; the gauge
 * reads 501 as empty and 621 as full (an estimate: not measured against the cell's volts), and is red under 531 (no
 * bars) until 535. Charging (plat_battery_charging 2): the fill steps from the level to full, twice a second */
#define BAT_EMPTY 501
#define BAT_FULL 621
#define BAT_LOW 531
#define BAT_GREEN RGB(60, 210, 90)
#define BAT_RED RGB(240, 60, 50)
static uint8_t bat_low;                  /* the gauge is red */
#define BAT_X (236 - NSLOTS * 7 + 3)     /* the outline's left: the first slot dot's (draw_top: 4 px dots, 7 apart) */
static int32_t bat_w(void)               /* the outline's width: the dots' row, to the screen's right edge */
{
    return 236 - BAT_X;
}
static int32_t bat_fill(uint32_t now)    /* the fill's pixels, of bat_w() - 4; -1: not read yet */
{
    int32_t raw = plat_battery_raw(), wi = bat_w() - 4, f;
    if (raw <= 0)
        return -1;
    if (raw < BAT_LOW)
        bat_low = 1;
    else if (raw >= BAT_LOW + 4)
        bat_low = 0;
    f = ((raw - BAT_EMPTY) * wi + (BAT_FULL - BAT_EMPTY) / 2) / (BAT_FULL - BAT_EMPTY);   /* (rounded) */
    f = f < 0 ? 0 : f > wi ? wi : f;
    if (bat_low && f < 1)
        f = 1;                           /* (the red always shows) */
    if (plat_battery_charging() == 2)
        f += (wi - f) * (int32_t)(now / 500u % 4u) / 3;
    return f;
}
static void draw_battery(uint32_t now)
{
    int32_t w = bat_w(), x = BAT_X, f = bat_fill(now);
    cv_rect(x, 21, w, 1, C_WHITE);
    cv_rect(x, 29, w, 1, C_WHITE);
    cv_rect(x, 21, 1, 9, C_WHITE);
    cv_rect(x + w - 1, 21, 1, 9, C_WHITE);
    if (f > 0)
        cv_rect(x + 2, 23, f, 5, bat_low ? BAT_RED : BAT_GREEN);
}

static void draw_top(void)
{
    char t[48], u[16];
    int32_t x, xr = 236, w;
    int v = page_view(fu.page), s, i;
    uint32_t now = plat_ms();
    cv_begin(240, TOP_H, C_BLACK);
    /* the right: a dot per slot (its colour, lit while it sounds), the transport, the key and the tempo */
    for (s = NSLOTS - 1; s >= 0; s--) {
        uint16_t c = fu.sounding >> s & 1u ? slot_c1(s) : s == ed_slot ? C_GRAY : C_DIM;
        cv_rect(xr - 4, 9, 4, 4, c);
        xr -= 7;
    }
    if (syn_st[ed_slot].seq_playing) {   /* a play triangle */
        for (i = 0; i < 5; i++)
            cv_rect(xr - 7 + i, 6 + i, 1, 10 - 2 * i, C_WHITE);
        xr -= 11;
    }
    tempo_text(u);
    w = text_w(&FONT_XS, u);
    cv_text(xr - w, 6, &FONT_XS, u, C_WHITE);
    xr -= w + 8;
    /* (Appendix S) the key, bold and white, while KEY LOCK is on; off: not shown (the drums have no scale) */
    if (eng(ed_slot) != ENG_DRUMS && pv(ES, P_KLOCK)) {
        t[0] = 0;
        t_cat(t, NOTE_NAME[pv(ES, P_ROOT)]);
        t_cat(t, " ");
        t_cat(t, SCALE_NAME[pv(ES, P_SCALE)]);
        w = text_w(&FONT_B, t);
        cv_text(xr - w, 3, &FONT_B, t, C_WHITE);
        xr -= w + 8;
    }
    /* the left: slot, preset number and name, "*" if edited (PRESET turning: the preset it will load, dim) */
    {
        int n = fu.pre_pending ? fu.pre_target : ES->preset, dirty = ES->dirty && !fu.pre_pending;
        t_int(u, ed_slot + 1);
        x = cv_text(6, 3, &FONT_B, u, C_AMB);
        cv_rect(x + 2, 10, 2, 2, C_AMB);
        u[0] = (char)('0' + n / 10 % 10);
        u[1] = (char)('0' + n % 10);
        u[2] = 0;
        x = cv_text(x + 6, 3, &FONT_B, u, fu.pre_pending ? C_GRAY : C_AMB) + 6;
        if (fu.pre_pending)
            name_of(ed_slot, n, t);
        else {
            t[0] = 0;
            t_cat(t, ES->name);
        }
        w = xr - x - (dirty ? text_w(&FONT_B, "*") : 0);
        for (i = 0; t[i]; i++)
            ;
        while (--i >= 0 && text_w(&FONT_B, t) > w)   /* too long: shortened */
            t[i] = 0;
        x = cv_text(x, 3, &FONT_B, t, fu.pre_pending ? C_GRAY : C_HI);
        if (dirty)
            cv_text(x, 3, &FONT_B, "*", C_WHITE);
    }
    /* the second row: a message, the value just turned, or the page */
    if (now < fu.msg_until) {
        x = cv_text(6, 21, &FONT_XS, fu.msg[0], C_WHITE);
        cv_text(x + 8, 21, &FONT_XS, fu.msg[1], C_HI);
    } else if (fu.shown >= 0 && now < fu.shown_until) {
        x = cv_text(6, 21, &FONT_XS, ctl_name(fu.shown), C_GRAY);
        ctl_value(fu.shown, u);
        cv_text(x + 8, 20, &FONT_B, u, C_WHITE);
    } else {
        /* (Appendix K) the oscillators' pages: OSC1 FUNCTION, OSC1 SETTINGS, ...; a window's opened by a long SEL its
         * own name (LFO1 FUNCTION) */
        x = cv_text(6, 20, &FONT_B, is_opage(fu.page) && v >= 0 ? view_name(v) : pgp(fu.page)->title, C_HI);
        if (is_opage(fu.page) && v >= 0) {
            x = cv_text(x + 8, 21, &FONT_S, (fu.page - PG_EDIT1) % 2 ? "SETTINGS" : "FUNCTION", C_WHITE);
            cv_text(x + 8, 21, &FONT_S, FR_SHORT[ES->view[v].func], C_GRAY);
        } else if (fu.page == PG_REC && fu.rec_armed) {
            cv_rect(x + 8, 25, 8, 8, RGB(240, 60, 50));
            cv_text(x + 20, 21, &FONT_S, "ARMED", C_WHITE);
        } else if (fu.page == PG_HOME && eng(ed_slot) == ENG_DRUMS) {   /* (its only HOME page) */
            cv_text(x + 8, 21, &FONT_S, SYN_ENGINE_NAME[eng(ed_slot)], C_WHITE);
        } else if (eng(ed_slot) == ENG_DRUMS && ((fu.page >= PG_EDIT1 && fu.page <= PG_EDIT4) || fu.page == PG_SEQ_SET)) {
            cv_text(x + 8, 21, &FONT_S, SYN_TRACK_NAME[fu.dtrack], C_WHITE);
        } else if (pgp(fu.page)->sub) {
            cv_text(x + 8, 21, &FONT_S, pgp(fu.page)->sub, C_WHITE);
        } else if (v >= 0) {
            cv_text(x + 8, 21, &FONT_S, v == V_SEQ && pv(ES, P_SSRC) ? "RECORD" : FR_NAME[ES->view[v].func], C_WHITE);
        }
        if (fu.page == PG_GLO2 || fu.page == PG_GLO3) {   /* the CPU meter, while GLO2 or GLO3 is open */
            cpu_text(t);
            cv_text(BAT_X - 6 - text_w(&FONT_XS, t), 22, &FONT_XS, t, C_AMB);   /* (left of the battery) */
        }
    }
    if (fu.page == PG_SONG) {            /* (T.3) the song's length: its entries' bars, left of the battery */
        int bars = song_bars(ed_slot);
        t[0] = 0;
        t_cat(t, "TOTAL - ");
        t_int(u, bars);
        t_cat(t, u);
        t_cat(t, bars == 1 ? " BAR" : " BARS");
        cv_text(BAT_X - 6 - text_w(&FONT_XS, t), 22, &FONT_XS, t, C_WHITE);
    }
    draw_battery(now);
    cv_rect(0, TOP_H - 1, 240, 1, C_LINE);
    cv_blit(0, 0);
}

/* ARP STRUM: six strings and when the stroke reaches each (down: the lowest, drawn at the bottom, first), over
 * the 300 ms the slowest strum takes; what the ARP and the SEQ do with it */
static void draw_strum(void)
{
    const int32_t x0 = 30, x1 = 226, top = 14, gap = 15;
    int v = pv(ES, P_STRUM), stroke = pv(ES, P_STROKE), ch = pv(ES, P_SCHORD), ring = pv(ES, P_SRING), k;
    float dt = strum_of(v);
    int32_t px = 0, py = 0;
    char t[40];
    for (k = 0; k < 6; k++) {            /* k 0: the lowest string, at the bottom */
        int32_t y = top + (5 - k) * gap, i = stroke == STK_UP ? 5 - k : k, x;
        x = x0 + (int32_t)((float)i * dt * (float)(x1 - x0) / 0.3f);
        cv_rect(x0 - 8, y, x1 - x0 + 8, 1 + (k < 3), C_LINE);   /* (the lower three thicker) */
        cv_rect(x - 2, y - 2, 5, 5 + (k < 3), v ? C_HI : C_GRAY);
        if (k && v)
            cv_line(px, py, x, y, C_DIM);
        px = x;
        py = y;
    }
    t[0] = 0;
    t_cat(t, !v ? "OFF: CHORDS PLAY AT ONCE"
             : stroke == STK_UP ? "UP: HIGH STRING FIRST"
             : stroke == STK_ALT ? "ALTERNATE: DOWN, UP, DOWN"
             : stroke == STK_FRACTAL ? "FRACTAL: THE WINDOW CHOOSES"
                                     : "DOWN: LOW STRING FIRST");
    text_centre(top + 5 * gap + 14, &FONT_S, t, v ? C_WHITE : C_GRAY);
    t[0] = 0;
    t_cat(t, v ? "ARP: ALL HELD NOTES   " : "ARP: ONE NOTE   ");
    t_cat(t, "SEQ: ");
    t_cat(t, ch == CHD_NOTE ? (v ? "ONE STRING" : "ONE NOTE") : SYN_CHORD_NAME[ch]);
    if (ring)
        t_cat(t, "   RING");
    cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
}

/* DRUMS' pages (section 8.6) */
static uint16_t mix565(uint16_t a, uint16_t b, float t)   /* a to b, t 0..1 */
{
    int32_t k = (int32_t)(f_clamp(t, 0.0f, 1.0f) * 32.0f), r, g, bl;
    r = ((a >> 11) * (32 - k) + (b >> 11) * k) >> 5;
    g = (((a >> 5) & 63) * (32 - k) + ((b >> 5) & 63) * k) >> 5;
    bl = ((a & 31) * (32 - k) + (b & 31) * k) >> 5;
    return (uint16_t)(r << 11 | g << 5 | bl);
}

/* KIT: the 8 pads, each lit as its drum sounds; the edited one outlined, its TUNE and DECAY as bars */
static void draw_kit(void)
{
    int tr;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t x = 4 + (tr & 3) * 59, y = 6 + (tr >> 2) * 64, w = 54, h = 58;
        float l = syn_dst.lvl[tr];
        uint16_t bg = mix565(C_BLACK, C_HI, l * 0.8f);
        cv_rect(x, y, w, h, tr == fu.dtrack ? C_WHITE : C_LINE);
        cv_rect(x + 1, y + 1, w - 2, h - 2, C_BLACK);
        cv_rect(x + 3, y + 3, w - 6, h - 6, bg);
        cv_text(x + (w - text_w(&FONT_XS, SYN_TRACK_NAME[tr])) / 2, y + 8, &FONT_XS, SYN_TRACK_NAME[tr],
                l > 0.4f ? C_BLACK : tr == fu.dtrack ? C_WHITE : C_GRAY);
        {                                /* TUNE: from the middle, -24..24 semitones */
            int32_t tu = pv(ES, P_DTUNE0 + tr) * (w / 2 - 6) / 24;
            cv_rect(tu < 0 ? x + w / 2 + tu : x + w / 2, y + h - 16, (tu < 0 ? -tu : tu) + 1, 3, C_AMB);
        }
        cv_rect(x + 6, y + h - 10, (w - 12) * pv(ES, P_DDEC0 + tr) / 100, 3, C_GRAY);
    }
    cv_text(6, MAIN_H - 22, &FONT_XS, "KEYS 1-8 THE PADS   9-27 FRACT, PITCHED", C_GRAY);
}

static const char *const DR_SHORT[SYN_TRACKS] = {"BD", "SD", "CP", "CH", "OH", "TM", "PC", "FR"};

/* MIX: each track's LEVEL as a bar, its PAN as a dot below; DRIVE as the bar's top tick */
static void draw_dmix(void)
{
    const int32_t top = 10, h = 96;
    int tr;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t x = 6 + tr * 29, lv = pv(ES, P_DLEV0 + tr) * h / 100, pan = pv(ES, P_DPAN0 + tr);
        int32_t dr = pv(ES, P_DDRV0 + tr);
        uint16_t c = tr == fu.dtrack ? C_WHITE : C_HI;
        float l = syn_dst.lvl[tr];
        cv_rect(x, top, 22, h, C_LINE);
        cv_rect(x + 1, top + 1, 20, h - 2, C_BLACK);
        cv_rect(x + 3, top + h - lv, 16, lv, mix565(c == C_WHITE ? C_GRAY : C_DIM, c, 0.5f + 0.5f * l));
        if (dr)
            cv_rect(x + 3, top + h - lv - 3, 16 * dr / 100 + 1, 2, C_AMB);
        hline_dotted(top + h + 14, 6, C_LINE);
        cv_rect(x + 11 + pan * 11 / 50 - 2, top + h + 12, 5, 5, c);
        cv_text(x + (22 - text_w(&FONT_XS, DR_SHORT[tr])) / 2, top + h + 22, &FONT_XS, DR_SHORT[tr],
                tr == fu.dtrack ? C_WHITE : C_GRAY);
    }
}

/* SHAPE and COLOR (Appendix F): each track a column, its three values as bars (a bipolar one from the middle), the
 * edited track lit, each lit as it sounds */
static void draw_dvals(int id0, int id1, int id2)
{
    const int32_t top = 8, h = 34;
    const int ids[3] = {id0, id1, id2};
    int tr, k;
    for (k = 0; k < 3; k++) {
        hline_dotted(top + k * (h + 4) + h / 2, 8, REG[ids[k]].lo < 0 ? C_LINE : C_BLACK);
    }
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t x = 6 + tr * 29;
        uint16_t c = tr == fu.dtrack ? C_WHITE : C_HI;
        float l = syn_dst.lvl[tr];
        for (k = 0; k < 3; k++) {
            int id = ids[k] + tr, v = pv(ES, id), y = top + k * (h + 4);
            cv_rect(x, y, 22, h, C_LINE);
            cv_rect(x + 1, y + 1, 20, h - 2, C_BLACK);
            if (REG[id].lo < 0) {        /* from the middle */
                int32_t d = v * (h / 2 - 2) / REG[id].hi;
                cv_rect(x + 3, d > 0 ? y + h / 2 - d : y + h / 2, 16, (d < 0 ? -d : d) + 1,
                        mix565(C_DIM, c, 0.5f + 0.5f * l));
            } else {
                int32_t d = v * (h - 4) / REG[id].hi;
                cv_rect(x + 3, y + h - 2 - d, 16, d, mix565(C_DIM, c, 0.5f + 0.5f * l));
            }
        }
        cv_text(x + (22 - text_w(&FONT_XS, DR_SHORT[tr])) / 2, top + 3 * (h + 4) + 2, &FONT_XS, DR_SHORT[tr],
                tr == fu.dtrack ? C_WHITE : C_GRAY);
    }
}

/* SEQ, SEQ DRUM and REC: the 8 tracks' steps as they play (an accent full, a hit smaller), the step playing, the
 * edited track lit; on REC the cursor; behind a fractal track, its fractal (Appendix K) */
static void draw_grid(int rec)
{
    const int32_t top = 14, rh = 15, lx = 54;
    int n = clampi(pv(ES, P_SSTEPS), 1, SYN_MAX_STEPS), tr, i, cur = syn_st[ed_slot].seq_playing ? syn_st[ed_slot].seq_step : -1;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t y = top + tr * rh, f = pv(ES, P_DFUNC0 + tr);
        char u[8];
        u[0] = f == DF_RECORD ? 'R' : f == DF_EUCLID ? 'E' : 'F';
        u[1] = 0;
        cv_text(2, y + 2, &FONT_T, SYN_TRACK_NAME[tr], tr == fu.dtrack ? C_WHITE : C_GRAY);
        cv_text(lx - 9, y + 2, &FONT_T, u, f == DF_RECORD ? C_DIM : C_AMB);
        if (tr == fu.dtrack)
            cv_rect(lx - 1, y, 240 - lx + 1, 1, C_LINE);
        for (i = 0; i < n; i++) {
            int32_t xa = lx + i * (240 - lx) / n, xb = lx + (i + 1) * (240 - lx) / n, v = syn_drum[tr][i];
            int32_t w = xb - xa - 2;
            uint16_t c = i == cur ? C_WHITE : tr == fu.dtrack ? C_HI : C_AMB;
            if (f >= DF_FRAC0 && !rec) {   /* the fractal at this track's step: how near it is to DENSITY */
                int32_t g = (dr_fv[tr][drum_at(ES, tr, i)] + 127) * (rh - 4) / 254;
                cv_rect(xa + 1, y + rh - 2 - g, w, g, C_LINE);
            }
            if (v == 2)
                cv_rect(xa + 1, y + 2, w, rh - 4, c);
            else if (v == 1)
                cv_rect(xa + 1 + w / 4, y + 4, w - w / 2 > 1 ? w - w / 2 : 1, rh - 8, c);
            else if (i % 4 == 0)
                cv_pset(xa + 1 + w / 2, y + rh / 2, C_DIM);
            else if (i == cur)
                cv_pset(xa + 1 + w / 2, y + rh / 2, C_GRAY);
        }
    }
    if (n > 16) {                        /* (Appendix N) the 16 steps the white keys play: a bar above them */
        int32_t a = drum_page(), b = a + 16 < n ? a + 16 : n;
        int32_t xa = lx + a * (240 - lx) / n, xb = lx + b * (240 - lx) / n;
        cv_rect(xa, top - 6, xb - xa - 1, 2, C_GRAY);
    }
    if (rec) {                           /* the cursor: its column, the edited track's step outlined */
        int32_t i = fu.rec_cur % n, xa = lx + i * (240 - lx) / n, xb = lx + (i + 1) * (240 - lx) / n;
        int32_t y = top + fu.dtrack * rh;
        cv_rect(xa, top - 3, xb - xa - 1, 2, C_WHITE);
        cv_rect(xa, y, xb - xa - 1, 1, C_WHITE);
        cv_rect(xa, y + rh - 1, xb - xa - 1, 1, C_WHITE);
        cv_rect(xa, y, 1, rh, C_WHITE);
        cv_rect(xb - 2, y, 1, rh, C_WHITE);
        if (fu.rec_armed) {
            const char *m = syn_st[ed_slot].seq_playing ? "REC" : "STEP REC";
            int32_t w = text_w(&FONT_XS, m);
            cv_rect(236 - w - 12, MAIN_H - 20, 8, 8, RGB(240, 60, 50));
            cv_text(236 - w, MAIN_H - 22, &FONT_XS, m, C_WHITE);
        }
    }
    {
        char t[48], u[16];
        t[0] = 0;
        t_cat(t, SYN_TRACK_NAME[fu.dtrack]);
        t_cat(t, ": ");
        int f = pv(ES, P_DFUNC0 + fu.dtrack);
        t_cat(t, SYN_DFUNC_NAME[f % DF_N]);
        if (f == DF_EUCLID) {            /* its hits; a fractal's ZOOM and X */
            t_cat(t, " ");
            t_int(u, drum_hits(ES, fu.dtrack));
            t_cat(t, u);
            t_cat(t, " HITS");
        } else if (f >= DF_FRAC0) {
            t_cat(t, " ZOOM ");
            t_int(u, pv(ES, P_DDENS0 + fu.dtrack));
            t_cat(t, u);
            t_cat(t, " X ");
            t_int(u, pv(ES, P_DX0 + fu.dtrack));
            t_cat(t, u);
            t_cat(t, " Y ");             /* (Appendix V) */
            t_int(u, pv(ES, P_DROT0 + fu.dtrack));
            t_cat(t, u);
        }
        cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
    }
}

static void draw_main_area(void)
{
    int p = fu.page, v = page_view(p);
    if (fu.rndall) {                     /* (Appendix N.5) ENV + GLO: the question, over any page */
        text_centre(14, &FONT_M, "RANDOMIZE", C_HI);
        text_centre(40, &FONT_M, "ALL PRESETS?", C_HI);
        text_centre(72, &FONT_S, "ARE YOU SURE YOU WANT TO", C_WHITE);
        text_centre(88, &FONT_S, "RANDOMIZE ALL PRESETS?", C_WHITE);
        text_centre(104, &FONT_XS, "EVERY SLOT: NEW SOUNDS, NAMES KEPT", C_GRAY);
        text_centre(124, &FONT_B, "PLAY FOR YES", C_AMB);
        text_centre(146, &FONT_S, "ANY OTHER KEY FOR NO", C_GRAY);
        return;
    }
    switch (p) {
    case PG_HOME:
    case PG_MIX1:                        /* (Appendix K: HOME2 LEVELS and HOME3 TUNING show the scope too) */
    case PG_MIX2:
        if (fu.remake) {                 /* SAVE held at power-on */
            text_centre(20, &FONT_M, "REMAKE PRESETS", C_HI);
            text_centre(52, &FONT_B, "ALL 32 OF EVERY SLOT", C_WHITE);
            text_centre(74, &FONT_S, "THE FACTORY SET: SAVED ONES GO", C_GRAY);   /* (Appendix R) */
            text_centre(108, &FONT_B, "PRESS SAVE TO REMAKE", C_AMB);
            text_centre(130, &FONT_S, "ANY OTHER BUTTON: KEEP THEM", C_GRAY);
            break;
        }
        draw_home();
        break;
    case PG_SAVE: draw_save(); break;
    case PG_REC:
        if (eng(ed_slot) == ENG_DRUMS)
            draw_grid(1);
        else
            draw_rec();
        break;
    case PG_FX1: draw_filter(); break;
    case PG_FX2: draw_delay(); break;
    case PG_FX3: draw_chorus(); break;
    case PG_FX4: draw_dist(); break;
    case PG_FX5: draw_comp(); break;
    case PG_FX6: draw_reverb(); break;
    case PG_MTX: draw_matrix(); break;
    case PG_ENV1: draw_env(P_ATK, P_DEC, P_SUS, P_REL); break;
    case PG_ENV2: draw_env(P_E2A, P_E2D, P_E2S, P_E2R); draw_unused(MS_ENV2, 0); break;
    case PG_ENV3: draw_env(P_E3A, P_E3D, P_E3S, P_E3R); draw_unused(MS_ENV3, 0); break;   /* (Appendix N) */
    case PG_GLO1: draw_glo(); break;
    case PG_GLO2: draw_slots(); break;
    case PG_GLO3: draw_glo3(); break;
    case PG_GLO4: draw_midi(); break;
    case PG_GLO5: draw_sync(); break;
    case PG_GLO6: draw_scope(4, MAIN_H - 8); break;   /* (Appendix S) the scope, larger */
    case PG_EDIT1:
    case PG_EDIT2:
    case PG_EDIT3:
    case PG_EDIT4:
        if (eng(ed_slot) == ENG_DRUMS && (p > PG_EDIT2 || fu.edit_view == V_OSC)) {
            if (p == PG_EDIT1)
                draw_kit();
            else if (p == PG_EDIT2)
                draw_dmix();
            else if (p == PG_EDIT3)
                draw_dvals(P_DSWP0, P_DBEND0, P_DSNAP0);
            else
                draw_dvals(P_DNOIS0, P_DATK0, P_DVEL0);
            break;
        }
        if (v >= 0)
            draw_view_area(v, 0);
        break;
    case PG_STRUM: draw_strum(); break;
    case PG_SONG: draw_song(); break;
    default:
        /* (T.3) SEQ COPY TO LIBRARY: the slot's sequence, as SEQ SETTINGS shows it */
        if (eng(ed_slot) == ENG_DRUMS && (p == PG_SEQ || p == PG_SEQ_SET || p == PG_SEQLIB)) {
            draw_grid(0);
            break;
        }
        if (v >= 0)
            draw_view_area(v, p == PG_ARP_SET || p == PG_SEQ_SET || p == PG_SEQLIB || p == PG_LFO1_SET ||
                              p == PG_LFO2_SET || p == PG_LFO3_SET);
        break;
    }
    draw_off_tag();
}

/* The main area in two halves (Appendix F: the canvas is half its height, the pool's 39 KB for slots 2 and 3's
 * oscillators): fn draws it all each time, clipped to the half; what a drawing remembers (a smoothed scale, the
 * scope's state) it updates in the first pass only (cv_pass2) */
static void main_halves(void (*fn)(void))
{
    int k;
    for (k = 0; k < 2; k++) {
        cv_begin(240, MAIN_H / 2, C_BLACK);
        cv_oy = -k * (MAIN_H / 2);
        cv_pass2 = (uint8_t)k;
        fn();
        cv_oy = 0;
        cv_blit(0, MAIN_Y + (uint32_t)(k * (MAIN_H / 2)));
    }
    cv_pass2 = 0;
}
static void draw_main(void) { main_halves(draw_main_area); }

/* control i's place in its range, 0..1 (0: it has none, e.g. a list of names or a SAVE cell) */
static int ctl_frac(int i, float *f)
{
    int c = page_ctl(i), v = page_view(fu.page);
    const fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    float x;
    if (c >= 0) {
        int id = ctl_param(c);
        if (REG[id].hi <= REG[id].lo)
            return 0;
        x = (float)(pv(ES, id) - REG[id].lo) / (float)(REG[id].hi - REG[id].lo);
    } else if (IS_SLEV(c)) {
        x = (float)(pv(&slot[SLEV_OF(c)], P_LEVEL) - REG[P_LEVEL].lo) / (float)(REG[P_LEVEL].hi - REG[P_LEVEL].lo);
    } else if (IS_WIN(c) && w && w->func == FR_SKETCH && c != C_FUNC) {   /* the pen; SMOOTH */
        if (c == C_ZOOM)
            x = (float)(w->detail % FR_SK_N) / (float)(FR_SK_N - 1);
        else if (c == C_X)
            x = (float)fr_sk_get(w, w->detail % FR_SK_N) / (float)(FR_SK_LV - 1);
        else if (c == C_Y)
            x = (float)w->rsv * 0.5f;
        else
            return 0;
    } else if (IS_WIN(c) && w) {
        int is2d = fr_is2d(w->func);
        switch (c) {
        case C_ZOOM:
            if (fr_zoom_max(w->func) <= 0)   /* (STRING, CHAOS: no ZOOM) */
                return 0;
            {
                int lo = zoom_lo(v, w->func);
                x = f_clamp((float)(w->zoom - lo) / (float)(fr_zoom_max(w->func) - lo), 0.0f, 1.0f);
            }
            break;
        case C_X: x = is2d ? (fr_re_centre(w) + 2.0f) * 0.25f : (float)(w->x >> 8) * (1.0f / 16777216.0f); break;
        case C_Y: x = 0.5f + w->y * (is2d ? 0.25f : 0.5f); break;
        case C_MORPH: x = (float)w->morph * 0.001f; break;
        case C_MORPH2: x = (float)w->morph2 * 0.001f; break;
        case C_DETAIL:
            if (fr_is_basic(w->func))
                return 0;
            x = (float)w->detail * 0.01f;
            break;
        case C_EDGE:
            if (is2d)
                return 0;
            x = (float)w->edge / (float)(FR_NEDGE - 1);
            break;
        case C_FUNC:
            x = v == V_SEQ ? (pv(ES, P_SSRC) ? (float)FR_NWIN : (float)w->func) / (float)FR_NWIN
                : is_osc(v) ? (float)w->func / (float)(FR_NFUNC - 1)
                            : (float)w->func / (float)(FR_NWIN - 1);
            break;
        default: return 0;
        }
    } else if (c == C_MDEP) {
        x = (float)(ES->mtx[fu.mrow].depth + 100) * 0.005f;
    } else {
        return 0;
    }
    *f = f_clamp(x, 0.0f, 1.0f);
    return 1;
}

/* the footer: per knob, its name, its value (as large as fits) and a track: where the value sits in its range,
 * and, while the matrix moves it (section 3.2), where it is now (amber, from the set value's white tick) */
static void draw_foot(void)
{
    char u[16];
    int i;
    uint32_t now = plat_ms();
    cv_begin(240, FOOT_H, C_BLACK);
    cv_rect(0, 0, 240, 1, C_LINE);
    for (i = 0; i < 4; i++) {
        int soon = page_ctl(i) == C_SOON, lit = fu.turned_at[i] && now - fu.turned_at[i] < LIT_MS;
        int id = ctl_id(page_ctl(i), page_view(fu.page)), modded = id >= 0 && mod_routed(ES, id);
        int32_t x = i * 60;
        float f;
        const felucca_font_t *vf;
        if (i)
            cv_rect(x, 4, 1, FOOT_H - 8, C_LINE);
        cv_text(x + 4, 1, &FONT_XS, ctl_name(i), soon ? C_DIM : modded ? C_AMB : C_GRAY);
        ctl_value(i, u);                 /* the large font if it fits the cell's 54 px, else smaller */
        vf = text_w(&FONT_M, u) <= 54 ? &FONT_M : text_w(&FONT_B, u) <= 54 ? &FONT_B : &FONT_XS;
        {
            int n = 0;
            while (u[n])
                n++;
            while (n > 1 && text_w(vf, u) > 55)
                u[--n] = 0;
        }
        cv_text(x + 4, vf == &FONT_M ? 11 : vf == &FONT_B ? 15 : 17, vf, u,
                soon ? C_DIM : lit ? C_WHITE : C_HI);
        if (!soon && ctl_frac(i, &f)) {
            const int32_t tx = x + 4, tw = 52, ty = FOOT_H - 4;
            int32_t b = tx + (int32_t)(f * (float)(tw - 1));
            cv_rect(tx, ty, tw, 2, C_LINE);
            if (modded) {                /* the value now: the set one plus the matrix's offset */
                float g = f_clamp(f + mod_sum(ES, id), 0.0f, 1.0f);
                int32_t m = tx + (int32_t)(g * (float)(tw - 1));
                if (m >= b)
                    cv_rect(b, ty - 1, m - b + 1, 4, C_AMB);
                else
                    cv_rect(m, ty - 1, b - m + 1, 4, C_AMB);
                cv_rect(m - 1, ty - 3, 3, 6, C_AMB);
                cv_rect(b, ty - 3, 1, 6, C_WHITE);
            } else {
                cv_rect(tx, ty, b - tx + 1, 2, lit ? C_WHITE : C_GRAY);
            }
        }
    }
    cv_blit(0, FOOT_Y);
}

/* ================================================================ contract */
static int16_t fz_delay[SYN_DLY_TOTAL] PLAT_POOL;        /* the slots' delay lines: int16 at 22.05 kHz, 743/371 ms */
static int16_t fz_rev[SYN_RV_N] PLAT_POOL;               /* (Appendix M.5) the reverb's lines */
static float fz_cho[NSLOTS * SYN_CHO_N] PLAT_POOL;       /* each slot's chorus line: 23 ms */
static int16_t fz_str[SYN_STR_LINES * SYN_STR_N];   /* the string lines: int16 in RAM, 16 KB (Appendix G) */

/* the render's notes, to USB: slot s on channel s + 1 (DRUMS: the General MIDI drum channel, 10) */
static void midi_out_cb(int s, int on, int note, int vel)
{
    uint32_t ch = mch_out(s);
    if (on)
        plat_midi_send(0x09u | (0x90u | ch) << 8 | (uint32_t)note << 16 | (uint32_t)vel << 24, TO_USB);
    else
        plat_midi_send(0x08u | (0x80u | ch) << 8 | (uint32_t)note << 16, TO_USB);
}

/* (Appendix M) CLOCK SEND: the render says when each tick, Start and Stop is due (at the time the block it is
 * rendering will be heard: its start, plus where in it, plus one block of output), and app_tick_fast (10 kHz) sends
 * each one then with plat_midi_rt, ahead of anything queued */
#define CLK_Q 16u
static volatile uint32_t clk_q_t[CLK_Q]; /* each message's due time (plat_ticks24) */
static volatile uint8_t clk_q_m[CLK_Q];  /* ... and its status byte */
static volatile uint32_t clk_q_w, clk_q_r;
static uint32_t rnd_t0;                  /* plat_ticks24 as the block being rendered started */
#define T24_PER_SAMPLE (24000000.0f / SYN_SR)

static void clock_out_cb(int what, float at)   /* (the render) */
{
    static const uint8_t ST[3] = {0xF8u, 0xFAu, 0xFCu};   /* CO_TICK, CO_START, CO_STOP */
    uint32_t w = clk_q_w;
    if (w - clk_q_r >= CLK_Q)            /* (full: dropped) */
        return;
    clk_q_t[w % CLK_Q] = rnd_t0 + (uint32_t)((at + (float)APP_BLOCK) * T24_PER_SAMPLE);
    clk_q_m[w % CLK_Q] = ST[what % 3];
    clk_q_w = w + 1u;
}

void app_tick_fast(void)                 /* 10 kHz, in the timer interrupt: a due clock message out */
{
    uint32_t r = clk_q_r;
    if (r == clk_q_w)
        return;
#ifndef PLAT_HOST                        /* (the harness sends them as it renders) */
    if ((int32_t)(plat_ticks24() - clk_q_t[r % CLK_Q]) < 0)
        return;
#endif
    if (plat_midi_rt(0x0Fu | (uint32_t)clk_q_m[r % CLK_Q] << 8))   /* (CIN 15: one byte) */
        clk_q_r = r + 1u;
}

static void midi_one(int s, uint32_t st, uint32_t d1, uint32_t d2);

static void midi_in(void)                /* in the render: the packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu, ch = st & 0x0Fu;
        int s, any = 0;
        if (st >= 0xF0u) {               /* (Appendix M) the clock, followed with CLOCK on FOLLOW */
            if (glob[P_MCLK] == CLK_FOLLOW) {
                uint32_t t = plat_midi_in_t24();
                if (st == 0xF8u)
                    synth_clock_in(CI_TICK, t, 0);
                else if (st == 0xFAu)
                    synth_clock_in(CI_START, t, 0);
                else if (st == 0xFBu)
                    synth_clock_in(CI_CONT, t, 0);
                else if (st == 0xFCu)
                    synth_clock_in(CI_STOP, t, 0);
                else if (st == 0xF2u)
                    synth_clock_in(CI_SPP, t, (int32_t)(d1 | d2 << 7));
            }
            continue;
        }
        if (st < 0x80u)
            continue;
        for (s = 0; s < NSLOTS; s++)     /* GLO4 MIDI (Appendix J): every slot on this channel (two on one: layered) */
            if (midi_ch[s] == (int8_t)ch) {
                midi_one(s, st, d1, d2);
                midi_seen = (uint8_t)(midi_seen | 1u << s);
                any = 1;
            }
        if (!any) {                      /* a channel no slot has: the edited slot */
            midi_one(ed_slot, st, d1, d2);
            midi_seen = (uint8_t)(midi_seen | 1u << ed_slot);
        }
    }
}

static void midi_one(int s, uint32_t st, uint32_t d1, uint32_t d2)   /* a channel message for slot s */
{
    switch (st & 0xF0u) {
    case 0x90u:                      /* (a note on at velocity 0 is a note off) */
        if (d2)
            synth_event_now(s, EV_NOTE_ON, (int32_t)d1, (int32_t)(d2 | SYN_NO_ECHO));
        else
            synth_event_now(s, EV_NOTE_OFF, (int32_t)d1, 0);
        break;
    case 0x80u:
        synth_event_now(s, EV_NOTE_OFF, (int32_t)d1, 0);
        break;
    case 0xE0u:
        synth_event_now(s, EV_BEND, (int32_t)(d1 | d2 << 7), 0);
        break;
    case 0xD0u:                      /* channel pressure: the matrix's PRESS */
        synth_event_now(s, EV_PRESS, (int32_t)d1, 0);
        break;
    case 0xB0u:
        if (d1 == 123u || d1 == 120u)
            synth_event_now(s, EV_ALL_OFF, 0, 0);
        else if (glob[P_MCC] != CC_OFF) {   /* (Appendix M) the pedal and the wheel here; the rest in the main loop */
            if (d1 == 64u)
                synth_event_now(s, EV_SUS, d2 >= 64u, 0);
            else if (d1 == 1u)
                synth_event_now(s, EV_WHEEL, (int32_t)d2, 0);
            else
                cc_push(s, 0u, d1, d2);
        }
        break;
    case 0xC0u:                          /* (Appendix M) a preset */
        if (glob[P_MPC])
            cc_push(s, 1u, d1, 0u);
        break;
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t t0 = plat_ticks24();
    float load;
    rnd_t0 = t0;
    midi_in();
    synth_render(lr, n, (float)master_q12 * (1.0f / 4096.0f) * 8300000.0f);
    {                                    /* the scope's tap (section 6.8): L and R, 24 bits to 16 */
        uint32_t i, w = scope_w;
        for (i = 0; i < n; i++) {
            int32_t l = lr[2u * i] >> 8, r = lr[2u * i + 1u] >> 8;
            scope_l[(w + i) & (SCOPE_N - 1u)] = (int16_t)(l > 32767 ? 32767 : l < -32767 ? -32767 : l);
            scope_r[(w + i) & (SCOPE_N - 1u)] = (int16_t)(r > 32767 ? 32767 : r < -32767 ? -32767 : r);
        }
        scope_w = w + n;
    }
    if (sv_mute || sv_gain < 1.0f) {     /* (M.7) the screensaver's mute: a 10 ms ramp, after the scope's tap */
        uint32_t i;
        float tg = sv_mute ? 0.0f : 1.0f, g = sv_gain;
        for (i = 0; i < n; i++) {
            g += (tg - g) * 0.002f;
            lr[2u * i] = (int32_t)((float)lr[2u * i] * g);
            lr[2u * i + 1u] = (int32_t)((float)lr[2u * i + 1u] * g);
        }
        sv_gain = f_abs(g - tg) < 1e-4f ? tg : g;
    }
    /* ticks / (n frames in ticks) = ticks * SR / (24e6 * n) */
    load = (float)(plat_ticks24() - t0) * (SYN_SR / ((float)PLAT_TICKS_PER_US * 1000000.0f)) / (float)(n ? n : 1u);
    cpu_avg += (load - cpu_avg) * 0.03f;
    if (load < 0.9f)                     /* (Appendix W) app_overload's run of slow blocks ends */
        over_run = 0;
    shed_gap += shed_gap < 1000u;
    if (load > cpu_win)
        cpu_win = load;
    cpu_win_n += n;
    {                                    /* (Appendix W) the worst block, and the hot ones by the main loop's stage */
        uint8_t ml = ml_at < ML_N ? ml_at : ML_OTHER, pg = fu.page;
        float tk = SYN_SR / ((float)PLAT_TICKS_PER_US * 1000000.0f) / (float)(n ? n : 1u), rest = load;
        int k;
        for (k = 0; k < SYN_PR_N; k++) { /* the parts: ticks to a share of the block */
            float f = (float)syn_prof[k] * tk;
            rest -= f;
            pr_sum[k] += f;
            pr_max[k] = f > pr_max[k] ? f : pr_max[k];
        }
        rest = rest > 0.0f ? rest : 0.0f;
        pr_sum[PR_APP] += rest;
        pr_max[PR_APP] = rest > pr_max[PR_APP] ? rest : pr_max[PR_APP];
        pr_blocks++;
        st_sum[ml] += load;
        st_cnt[ml] = (uint16_t)(st_cnt[ml] < 0xFFFFu ? st_cnt[ml] + 1u : st_cnt[ml]);
        worst_note(&worst_cur, load, ml, pg);
        worst_note(&worst_ever, load, ml, pg);
        worst_note(&worst_sec, load, ml, pg);
        worst_n += n;
        if (worst_n >= WORST_WIN) {
            worst_last = worst_cur;
            __builtin_memset(&worst_cur, 0, sizeof worst_cur);
            worst_n = 0;
        }
    }
    if (cpu_win_n >= 44100u) {           /* a whole second: its peak, and its worst block (Appendix W) */
        cpu_peak = cpu_win;
        cpu_win = 0.0f;
        cpu_win_n = 0;
        worst_sec_last = worst_sec;
        __builtin_memset(&worst_sec, 0, sizeof worst_sec);
        {                                /* (Appendix W) the second's profile */
            int k;
            for (k = 0; k < PR_N; k++) {
                prof_last.avg[k] = pr_blocks ? pr_sum[k] / (float)pr_blocks : 0.0f;
                prof_last.max[k] = pr_max[k];
                pr_sum[k] = pr_max[k] = 0.0f;
            }
            for (k = 0; k < ML_N; k++) {
                prof_last.st_n[k] = st_cnt[k];
                prof_last.st_avg[k] = st_cnt[k] ? st_sum[k] / (float)st_cnt[k] : 0.0f;
                st_sum[k] = 0.0f;
                st_cnt[k] = 0;
            }
            pr_blocks = 0;
        }
        worst_sec_n++;
    }
}

#ifdef APP_STATS
/* (Appendix W) the debug stats' 7 bytes (fm1.toml debug_stats; APP_STATS_LAYOUT names them): the worst block since
 * the start, in % of its time, the main loop's stage then (ML_*), its voices, its oscillators on the slow path and
 * fading (chunks / 8: how many ran), and the hot blocks since the start */
void app_stats(uint8_t out[PLAT_STATS_APP])
{
    const worst_t *w = &worst_ever;
    uint32_t hot = 0, i, p = (uint32_t)pct(w->load);
    for (i = 0; i < ML_N; i++)
        hot += w->hot[i];
    out[0] = (uint8_t)(p < 255u ? p : 255u);
    out[1] = w->ml;
    out[2] = (uint8_t)w->b.voices;
    out[3] = (uint8_t)((w->b.slow + 7u) / 8u);
    out[4] = (uint8_t)((w->b.fade + 7u) / 8u);
    out[5] = (uint8_t)(hot < 0xFFFFu ? hot : 0xFFFFu);
    out[6] = (uint8_t)((hot < 0xFFFFu ? hot : 0xFFFFu) >> 8);
}

int app_stats_quiet(void)                /* a flash write now disturbs nothing: no sequence, ARP or note sounding */
{
    int s;
    for (s = 0; s < NSLOTS; s++)
        if (syn_st[s].seq_playing || syn_st[s].arp_step >= 0)
            return 0;
    return syn_info.voices_on == 0;
}
#endif

void app_panic(void) { synth_panic(); }
/* (Appendix W) fm1-base calls this after any block over 90 % of its time. One such block is not a reason to cut a note
 * (with audio_ahead a late block plays whole if the next catches up): a voice is shed only when the load stays high,
 * the smoothed load over 95 % or 8 blocks running over 90 % (46 ms), and at most one each 8 blocks */
void app_overload(void)
{
    over_run++;
    if ((cpu_avg > 0.95f || over_run >= 8u) && shed_gap >= 8u) {
        synth_shed();
        shed_gap = 0;
        over_run = 0;
    }
}

static uint8_t bank_miss[NSLOTS];        /* each slot's banks not in the store (first_run_make writes them) */

static void load_all(void)               /* the settings, the names and the slots' presets, as at power-on */
{
    int s, b, i;
    settings_load();
    names_load();
#ifndef PLAT_HOST
    fac_seed ^= plat_ticks24() * 0x9E3779B9u;   /* (each FM-1, each time, its own set; the harness: the same) */
#endif
    first_run = 0;                       /* a bank not there (a first run, or an FM-1 from before Appendix F): its
                                          * factory set, made by app_ui_init. Never over a bank that exists, but
                                          * once (Appendix H): banks from before FAC_GEN are all made anew */
    for (s = 0; s < NSLOTS; s++) {
        bank_miss[s] = (uint8_t)(banks_made < FAC_GEN ? (1u << NBANKS) - 1u : ~bank_found[s] & ((1u << NBANKS) - 1u));
        first_run |= bank_miss[s] != 0;
        for (b = 0; b < NBANKS; b++)     /* the missing banks' names now, as first_run_make will write them */
            if (bank_miss[s] >> b & 1u)
                for (i = 0; i < PRE_PER_BANK; i++) {
                    slot_factory(&pre_tmp, s, b * PRE_PER_BANK + i, 0);
                    __builtin_memcpy(pre_names[s * NPRESETS + b * PRE_PER_BANK + i], pre_tmp.name, PRE_NAME);
                }
    }
    for (s = 0; s < NSLOTS; s++) {
        int n = slot[s].preset >= 1 && slot[s].preset <= NPRESETS ? slot[s].preset : 1;
        if (s == 0 && migrated)
            continue;
        if (bank_miss[s] >> ((n - 1) / PRE_PER_BANK) & 1u) {   /* (its bank made later: the factory's now) */
            slot_factory(&pre_tmp, s, n - 1, 0);
            pre_to_slot(&pre_tmp, &slot[s]);
            slot[s].preset = (uint8_t)n;
            slot[s].dirty = 0;
        } else
            slot_from_preset(s, n);
    }
    themes_init();
    fu.pre_pending = 0;
    fu.rnd_at = 0;
}

void app_init(void)
{
    int v, s;
    load_all();
    if (gscale_from) {                   /* (older settings: GLO1's SCALE and ROOT were slot 1's preset's) */
        glob[P_GSCALE] = slot[0].val[P_SCALE];
        glob[P_GROOT] = slot[0].val[P_ROOT];
        gscale_from = 0;
    }
    dst_init(eng(ed_slot));
    plat_stats_enable(1);                /* (Appendix W) the debug stats' snapshots, every 5 minutes (fm1.toml) */
    synth_init(fz_delay, fz_cho, fz_str);
    syn_set_reverb(fz_rev);
    for (s = 0; s < NSLOTS; s++) {
        synth_defaults(&syn_par[s]);
        disc_init(&slot[s]);
        slot_apply(&slot[s]);
        for (v = 0; v < NVIEW; v++) {
            slot[s].vdirty[v] = 1;
            slot[s].want[v] = slot[s].view[v];
        }
    }
    syn_midi_out = midi_out_cb;
    syn_clock_out = clock_out_cb;
    themes_init();
    cols_init();
    job.busy = 0;
    while (jobs_pending()) {             /* every window ready before the first note */
        syn_osc_settle();                /* (no render yet: each table taken as it is published) */
        jobs_run(0);
    }
    fu.mini_func = -1;
}

static const char *making_line;          /* making_screen's second line */
static void making_draw(void)
{
    text_centre(50, &FONT_M, "MAKING PRESETS", C_HI);
    text_centre(84, &FONT_XS, making_line, C_GRAY);
}
static void making_screen(const char *line)   /* "MAKING PRESETS" over the main area */
{
    making_line = line;
    main_halves(making_draw);
}

static void first_run_make(void)         /* the missing banks (Appendix F): about a second, with the sound running */
{
    int s;
    making_screen("NEW SOUNDS IN EVERY SLOT");
    for (s = 0; s < NSLOTS; s++)
        slot_banks_make(s, bank_miss[s], 0);
    banks_made = FAC_GEN;
    first_run = 0;
    settings_save();
}

/* SAVE held at power-on, then SAVE (Appendix H): every preset of every slot made again (Appendix R: slots 1-3 the
 * named sounds, the drums a new draw; the saved ones go too). The slots that weren't edited load their new sound */
static void factory_remake(void)
{
    int s;
#ifndef PLAT_HOST
    fac_seed = f_hash(fac_seed ^ plat_ticks24());
#else
    fac_seed = f_hash(fac_seed);
#endif
    making_screen("THE FACTORY SET IN EVERY SLOT");
    for (s = 0; s < NSLOTS; s++)
        slot_banks_make(s, (1u << NBANKS) - 1u, 0);
    banks_made = FAC_GEN;
    settings_save();
    for (s = 0; s < NSLOTS; s++)
        if (!slot[s].dirty) {
            slot_from_preset(s, slot[s].preset >= 1 && slot[s].preset <= NPRESETS ? slot[s].preset : 1);
            slot_loaded(s);
        }
    app_say("ALL PRESETS", "REMADE");
}

/* (Appendix N.5) ENV + GLO, then PLAY: every preset of every slot a new random sound, each keeping its name; every
 * slot loads its new sound (edits not saved go) */
static void randomize_all(void)
{
    int s;
#ifndef PLAT_HOST
    fac_seed = f_hash(fac_seed ^ plat_ticks24());
#else
    fac_seed = f_hash(fac_seed);
#endif
    making_screen("NEW SOUNDS, THE SAME NAMES");
    for (s = 0; s < NSLOTS; s++)
        slot_banks_make(s, (1u << NBANKS) - 1u, 1);
    banks_made = FAC_GEN;
    settings_save();
    for (s = 0; s < NSLOTS; s++) {
        slot_from_preset(s, slot[s].preset >= 1 && slot[s].preset <= NPRESETS ? slot[s].preset : 1);
        slot_loaded(s);
    }
    app_say("ALL PRESETS", "RANDOMIZED");
}

/* ============================================================ the intro */
/* (Appendix J, K) At the start: a zoom into the Mandelbrot set, coloured by escape time with the colours turning, for
 * INTRO_ZOOM_MS, then FRACTAL SCOPE over it until INTRO_MS. A frame is worked out whole first (the escape colour of
 * each 2 x 2 point, a byte, in the canvas's tail: IB_OFF), then sent in five bands of 48 rows one after another, so
 * the screen never shows two frames' bands for longer than a transfer (Appendix K: the tearing). The zoom follows the
 * clock, so a slower frame shows less of it, never a longer intro. Any button or key ends it (that press does nothing
 * else). Turning K1..K4 takes the zoom over (Appendix K): K1 ZOOM, K2 X, K3 Y, K4 JULIA (the set morphs into the
 * Julia set of the point in the middle); it then stays, the colours turning, until a button or a key. */
#define INTRO_ZOOM_MS 3600u
#define INTRO_MS 5200u
#define INTRO_OCT 10.5f                  /* the zoom, octaves: 3.2 wide at the start, 3.2 / 2^10.5 at the end */
#define INTRO_OCT_MAX 16.0f              /* the deepest a hand can take it (float's precision) */
#define INTRO_BAND 48                    /* rows a transfer: 240 x 48 in the canvas's head */
#define IB_OFF (CV_MAX - 120u * 120u / 2u)   /* the escape bytes: the canvas's tail, in pixels (14,400 bytes) */
#define INTRO_CX (-0.743643887f)         /* the Seahorse Valley */
#define INTRO_CY 0.131825904f
static uint8_t intro_on, intro_hand;     /* the intro has the screen; a knob has taken it over */
static uint8_t intro_dirty;              /* (hand) the view moved: work the frame out again */
static uint32_t intro_t0, intro_said;    /* its start; (hand) the last turn, for the caption */
static float intro_cx, intro_cy, intro_oct, intro_jul;   /* (hand) the view: its middle, zoom, Julia morph 0..1 */
static uint16_t intro_pal[64];           /* the colours by escape time: a hue circle */

static uint8_t *intro_ib(void) { return (uint8_t *)(void *)(cv_px + IB_OFF); }

static void intro_palette(void)
{
    int i;
    for (i = 0; i < 64; i++) {           /* a smooth hue circle: three sines a third of a turn apart */
        float t = (float)i / 64.0f;
        float r = 0.5f + 0.5f * f_sin_turn(t), g = 0.5f + 0.5f * f_sin_turn(t + 0.3333f),
              b = 0.5f + 0.5f * f_sin_turn(t + 0.6667f);
        intro_pal[i] = RGB((uint32_t)(r * 255.0f), (uint32_t)(g * 255.0f), (uint32_t)(b * 255.0f));
    }
}

static void intro_start(void)
{
    intro_palette();
    intro_on = 1;
    intro_hand = 0;
    intro_t0 = plat_ms();
}

/* a point's escape byte: 0 inside, else 1 + the colour (the smooth escape time: the iterations less how far past the
 * radius it went) */
static uint8_t esc_byte(float zr, float zi, float cr, float ci, int maxit)
{
    float r2 = zr * zr, i2 = zi * zi;
    int it = 0;
    while (it < maxit && r2 + i2 < 4.0f) {
        zi = 2.0f * zr * zi + ci;
        zr = r2 - i2 + cr;
        r2 = zr * zr;
        i2 = zi * zi;
        it++;
    }
    if (it < maxit)
        return (uint8_t)(1 + (((int)(((float)it + 1.0f - f_log2(0.5f * f_log2(r2 + i2))) * 2.5f)) & 63));
    return 0;
}

/* the frame's escape bytes (0: inside; else 1 + the colour), 120 x 120 points across 3.2 / 2^oct, Julia morph jul */
static void intro_work(float cx, float cy, float oct, float jul)
{
    uint8_t *ib = intro_ib();
    float step = 3.2f * f_exp2(-oct) / 120.0f, jr = jul * cx, ji = jul * cy, mj = 1.0f - jul;
    int maxit = 48 + (int)(16.0f * oct), py, px;
    cv_begin(240, INTRO_BAND, C_BLACK);  /* (waits for the last transfer, which may have read the tail) */
    for (py = 0; py < 120; py++) {
        float pi = cy + ((float)py - 60.0f) * step;
        for (px = 0; px < 120; px++) {
            float pr = cx + ((float)px - 60.0f) * step;
            float cr = mj * pr + jr, ci = mj * pi + ji;   /* (jul 0: Mandelbrot) */
            ib[py * 120 + px] = esc_byte(jul * pr, jul * pi, cr, ci, maxit);
        }
    }
}

static void intro_text_c(int32_t y, const felucca_font_t *f, const char *s, uint16_t c, int shadow)
{
    int32_t x = (240 - text_w(f, s)) / 2;
    if (shadow)
        cv_text(x + 2, y + 2, f, s, C_BLACK);
    cv_text(x, y, f, s, c);
}

/* the worked-out frame onto the screen, the colours turned by shift; dim: darkened, for text over it */
static const char *intro_top;           /* a line at the top (the screensaver's), or 0 */
static void (*intro_band_cb)(void);     /* after each band sent (the screensaver: the buttons read meanwhile) */

static void intro_show(int shift, int dim, int title, const char *cap)
{
    const uint8_t *ib = intro_ib();
    int band;
    for (band = 0; band < 240 / INTRO_BAND; band++) {
        int32_t y0 = band * INTRO_BAND, py, px;
        cv_begin(240, INTRO_BAND, C_BLACK);
        for (py = 0; py < INTRO_BAND / 2; py++)
            for (px = 0; px < 120; px++) {
                uint8_t b = ib[(y0 / 2 + py) * 120 + px];
                if (b) {
                    uint16_t c = intro_pal[(b - 1 + shift) & 63];
                    if (dim)
                        c = (uint16_t)((c >> 1) & 0x7BEFu);
                    cv_rect(px * 2, py * 2, 2, 2, c);
                }
            }
        cv_oy = -y0;                     /* (the text at screen rows, clipped to the band) */
        if (title) {
            intro_text_c(84, &FONT_L, "FRACTAL", C_WHITE, 1);
            intro_text_c(120, &FONT_L, "SCOPE", C_WHITE, 1);
            intro_text_c(220, &FONT_XS, "FOR THE M-VAVE FM-1", C_GRAY, 0);
        }
        if (cap) {
            cv_rect(0, 222, 240, 18, C_BLACK);
            intro_text_c(224, &FONT_XS, cap, C_WHITE, 0);
        }
        if (intro_top) {                 /* (the screensaver's: the sound's state) */
            cv_rect(0, 0, 240, 18, C_BLACK);
            intro_text_c(3, &FONT_XS, intro_top, sv_mute ? C_GRAY : C_WHITE, 0);
        }
        cv_oy = 0;
        cv_blit(0, (uint32_t)y0);
        if (intro_band_cb)
            intro_band_cb();
    }
}

static void intro_frame(uint32_t now)
{
    uint32_t t = now - intro_t0;
    int shift = (int)(t / 40u);
    if (intro_hand) {                    /* the knobs' view: worked out again only when it moved */
        char cap[48] = "", u[12];
        if (intro_dirty) {
            intro_work(intro_cx, intro_cy, intro_oct, intro_jul);
            intro_dirty = 0;
        }
        if (now - intro_said < 2500u) {  /* what the knobs did, for a while after a turn */
            t_cat(cap, "ZOOM ");
            t_int(u, (int)(intro_oct * 10.0f + 0.5f) / 10);
            t_cat(cap, u);
            t_cat(cap, ".");
            t_int(u, (int)(intro_oct * 10.0f + 0.5f) % 10);
            t_cat(cap, u);
            t_cat(cap, "   JULIA ");
            t_int(u, (int)(intro_jul * 100.0f + 0.5f));
            t_cat(cap, u);
            t_cat(cap, " %   ANY BUTTON: PLAY");
        }
        intro_show(shift, 0, 0, cap[0] ? cap : 0);
        return;
    }
    {
        float z = (float)(t < INTRO_ZOOM_MS ? t : INTRO_ZOOM_MS) / (float)INTRO_ZOOM_MS;
        z = z * z * (3.0f - 2.0f * z);   /* (eased: slow, fast, slow) */
        intro_work(INTRO_CX, INTRO_CY, INTRO_OCT * z, 0.0f);
        intro_show(shift, t >= INTRO_ZOOM_MS, t >= INTRO_ZOOM_MS, 0);
    }
}

/* the knobs while the intro has the screen: K1..K4 take the zoom over; the others are read and dropped */
static void intro_knobs(uint32_t now)
{
    int k;
    for (k = 0; k < NE; k++) {
        int32_t d = plat_enc(k);
        float sc;
        if (!d || k < EN_K1)
            continue;
        if (!intro_hand) {               /* where the zoom is now */
            uint32_t t = now - intro_t0;
            float z = (float)(t < INTRO_ZOOM_MS ? t : INTRO_ZOOM_MS) / (float)INTRO_ZOOM_MS;
            intro_hand = 1;
            intro_cx = INTRO_CX;
            intro_cy = INTRO_CY;
            intro_oct = INTRO_OCT * z * z * (3.0f - 2.0f * z);
            intro_jul = 0.0f;
        }
        sc = 3.2f * f_exp2(-intro_oct);  /* the view's width */
        if (d > 4 || d < -4)             /* (a fast turn goes further) */
            d *= 3;
        if (k == EN_K1)
            intro_oct = f_clamp(intro_oct + 0.125f * (float)d, 0.0f, INTRO_OCT_MAX);
        else if (k == EN_K2)
            intro_cx = f_clamp(intro_cx + (float)d * sc / 48.0f, -2.5f, 1.5f);
        else if (k == EN_K3)
            intro_cy = f_clamp(intro_cy - (float)d * sc / 48.0f, -1.6f, 1.6f);
        else
            intro_jul = f_clamp(intro_jul + 0.02f * (float)d, 0.0f, 1.0f);
        intro_dirty = 1;
        intro_said = now;
    }
}

static int intro_run(uint32_t now)       /* app_frame's: 1 while the intro has the screen */
{
    uint32_t btn = plat_buttons(), keys, k;
    if (!intro_on)
        return 0;
    touch_poll();
    keys = touch_keys();
    intro_knobs(now);
    if ((btn & ~fu.btn) || (keys & ~fu.keys) || (!intro_hand && now - intro_t0 >= INTRO_MS)) {
        intro_on = 0;                    /* over: what is held now does nothing at its release */
        fu.btn = btn;
        for (k = 0; k < NB; k++)
            fu.long_done[k] = (uint8_t)(btn >> k & 1u);
        fu.keys = keys;
        fu.shown = -1;
        fu.redraw = RD_ALL;
        lcd_fill(0, 0, 240, 240, C_BLACK);
        return 0;
    }
    fu.btn = btn;
    fu.keys = keys;
    jobs_run(2u);                        /* (the windows' tables meanwhile) */
    intro_frame(now);
    return 1;
}

/* ============================================================ the screensaver (Appendix M.6, M.7) */
/* OCT- and OCT+ together, or SAVER_MS with nothing touched while nothing sounds: an extremely sparse tune (notes drawn
 * from each slot's SEQ window, in GLO1's scale) on strange sounds drawn for it (M.7: each slot's sound pushed to
 * extremes, long tails, the reverb; the slots' own sounds kept and put back), and a Julia set that drifts round the
 * Mandelbrot set's edge, pushed by the sound's level, its colours turned by each note. It starts MUTED: PLAY turns
 * the sound on and off; any other key, button or knob ends it (that press does nothing else) and the page it was on
 * comes back, with the slots' sounds as they were and every sequence stopped */
#define SAVER_MS 600000u                 /* 10 minutes */
#define SAVER_CHANCE 24u                 /* a slot 1-3 plays on one 1/8 step in this many (one at a time) */
#define SAVER_DRUM 16u                   /* the drums: one step in this many */
static struct {
    uint8_t on;
    uint32_t t0, next, step;             /* its start; the next 1/8 step's time; steps so far */
    int16_t note[NSLOTS];                /* each slot's note sounding (-1: none) */
    uint32_t off[NSLOTS];                /* ... and when it ends */
    float lvl;                           /* the sound's level, smoothed (0..1) */
    int32_t kick;                        /* the colours' turn the notes have added */
    uint32_t notes;                      /* notes played (the harness) */
    uint8_t dirty[NSLOTS];               /* the slots' edited marks */
    uint8_t row;                         /* the picture being worked out: its next row (0..120: then it is shown) */
    float cr, ci, wd;                    /* ... its Julia point and width */
    uint32_t eb, ek, lb, lk;             /* presses seen (buttons, keys) since the frame began; the last state read */
} sv;
static preset_t sv_keep[NHYB];           /* slots 1-3's sounds while it runs (the DRUMS': pre_undo; RANDOMIZE's undo
                                          * goes) */

static preset_t *saver_keep(int s) { return s < NHYB ? &sv_keep[s] : &pre_undo; }

/* (M.7) slot s's sound for the screensaver: RANDOMIZE's draw (pre_tmp as the scratch), then pushed further: slow
 * swells and long releases, oscillators an odd interval apart in RING, PM and FEED, CHAOS and STRING often, glide, a
 * long delay and a big reverb send; the drums detuned with long decays. (N.7) A matrix full of random sources on
 * random destinations, deep, with very slow LFOs and envelopes */
static void saver_weird(int s)
{
    static const int8_t IV[] = {-24, -17, -12, -7, -5, 0, 0, 3, 7, 12, 19, 24};   /* semitones */
    preset_t *p = &pre_tmp;
    uint32_t *g = &rng_state;
    int k;
    slot_to_pre(&slot[s], p);
    pre_randomize(p, g, 1, 100);
    if (eng(s) == ENG_DRUMS) {
        for (k = 0; k < SYN_TRACKS; k++) {
            p->val[P_DTUNE0 + k] = (int16_t)rng_range(g, -24, 24);
            p->val[P_DDEC0 + k] = (int16_t)rng_range(g, 70, 100);
            p->val[P_DTONE0 + k] = (int16_t)rng_range(g, 0, 100);
        }
    } else {
        p->val[P_ATK] = (int16_t)(rng_range(g, 0, 2) ? rng_range(g, 0, 40) : rng_range(g, 70, 110));
        p->val[P_DEC] = (int16_t)rng_range(g, 85, 127);
        p->val[P_SUS] = (int16_t)rng_range(g, 40, 100);
        p->val[P_REL] = (int16_t)rng_range(g, 100, 124);
        p->val[P_GLIDE] = (int16_t)(rng_range(g, 0, 1) ? rng_range(g, 40, 95) : 0);
        p->val[P_CUT] = (int16_t)rng_range(g, 45, 120);
        p->val[P_RES] = (int16_t)rng_range(g, 30, 85);
        p->val[P_DLY_ON] = 1;
        p->val[P_DTIME] = (int16_t)rng_range(g, 40, 202);
        p->val[P_DFB] = (int16_t)rng_range(g, 55, 85);
        p->val[P_DMIX] = (int16_t)rng_range(g, 20, 45);
        p->val[P_CHO_ON] = (int16_t)rng_range(g, 0, 1);
        p->val[P_LRATE] = (int16_t)rng_range(g, 30, 95);   /* (Appendix N.7: 180 s .. 2.4 s, very slow) */
        p->val[P_L2RATE] = (int16_t)rng_range(g, 30, 95);
        for (k = 0; k < 4; k++) {        /* three oscillators heard (the fourth off: the CPU's sake) */
            int r = rng_range(g, 0, 99);
            p->val[P_OPIT[k]] = IV[rng_range(g, 0, (int)sizeof IV - 1)];
            p->val[P_ODET[k]] = (int16_t)rng_range(g, -50, 50);
            p->val[P_OLEV[k]] = (int16_t)(k < 3 ? rng_range(g, 40, 100) : 0);
            if (k)
                p->val[P_OMOD[k]] = (int16_t)(k < 3 ? rng_range(g, 0, OM_N - 1) : OM_MIX);
            if (k < 3 && r < 30)
                pre_random_func(p, PW_OSCN[k], FR_CHAOS, g);
            else if (k < 3 && r < 50)
                pre_random_func(p, PW_OSCN[k], FR_STRING, g);
        }
        /* (Appendix N.7) ENV2, ENV3 and the LFOs very slow, their swings large: row 1 VEL -> AMP, then 9-14 rows
         * from random sources to random destinations, deep */
        p->val[P_L3RATE] = (int16_t)rng_range(g, 30, 95);   /* (180 s .. 2.4 s) */
        p->val[P_E2A] = (int16_t)rng_range(g, 70, 120);
        p->val[P_E2D] = (int16_t)rng_range(g, 90, 127);
        p->val[P_E2S] = (int16_t)rng_range(g, 10, 100);
        p->val[P_E2R] = (int16_t)rng_range(g, 100, 127);
        p->val[P_E3A] = (int16_t)rng_range(g, 80, 127);
        p->val[P_E3D] = (int16_t)rng_range(g, 90, 127);
        p->val[P_E3S] = (int16_t)rng_range(g, 0, 100);
        p->val[P_E3R] = (int16_t)rng_range(g, 100, 127);
        pre_wild_rows(p, g, 1, rng_range(g, 9, 14), 45, 100, ENG_FRACTAL);
    }
    if (eng(s) == ENG_DRUMS)             /* (the drums: their own wild rows, from the top) */
        pre_wild_rows(p, g, 0, rng_range(g, 6, 10), 40, 100, ENG_DRUMS);
    p->val[P_RVSEND] = (int16_t)rng_range(g, 55, 100);
    pre_seal(p);
    pre_to_slot(p, &slot[s]);
    slot_apply(&slot[s]);
}

static int saver_is_on(void) { return sv.on; }

static void saver_start(uint32_t now)
{
    int s;
    sv.on = 1;
    sv.t0 = sv.next = now;
    sv.step = 0;
    sv.lvl = 0.0f;
    sv.row = 0;
    sv.eb = sv.ek = 0;                   /* (what is held now, OCT- and OCT+, is not a press) */
    sv.lb = plat_buttons();
    sv.lk = fu.keys;
    sv_mute = 1;                         /* (M.7) it starts muted */
    if (!rng_state)
        rng_state = 0x2545F491u;
#ifndef PLAT_HOST
    rng_state ^= plat_ticks24();
#endif
    fu.rnd_at = 0;                       /* (pre_undo keeps the DRUMS' sound now) */
    for (s = 0; s < NSLOTS; s++) {       /* the slots' sounds kept, their sequences stopped, their notes off */
        sv.note[s] = -1;
        if (syn_st[s].seq_playing)
            synth_event(s, EV_SEQ_STOP, 0, 0);
        synth_event(s, EV_ALL_OFF, 0, 0);
        slot_to_pre(&slot[s], saver_keep(s));
        sv.dirty[s] = slot[s].dirty;
        saver_weird(s);
    }
    intro_palette();
}

static void saver_stop(uint32_t btn, uint32_t keys)   /* (what is held now does nothing at its release) */
{
    uint32_t k;
    int s;
    for (s = 0; s < NSLOTS; s++) {       /* the slots' own sounds again, every sequence stopped */
        if (sv.note[s] >= 0) {
            synth_event(s, EV_NOTE_OFF, sv.note[s], 0);
            sv.note[s] = -1;
        }
        synth_event(s, EV_ALL_OFF, 0, 0);
        synth_event(s, EV_SEQ_STOP, 0, 0);   /* (the owner: a sequence stays stopped after it) */
        pre_to_slot(saver_keep(s), &slot[s]);
        slot[s].dirty = sv.dirty[s];
        slot_apply(&slot[s]);
    }
    sv.on = 0;
    sv_mute = 0;
    fu.btn = btn;
    for (k = 0; k < NB; k++)
        fu.long_done[k] = (uint8_t)(btn >> k & 1u);
    fu.keys = keys;
    fu.active_at = plat_ms();
    fu.shown = -1;
    fu.redraw = RD_ALL;
    lcd_fill(0, 0, 240, 240, C_BLACK);
}

static void saver_tune(uint32_t now)     /* the notes: on the 1/8 steps at the tempo */
{
    int s;
    uint32_t st = (uint32_t)(30000.0f / tempo_now());   /* a 1/8 step, ms */
    for (s = 0; s < NSLOTS; s++)
        if (sv.note[s] >= 0 && (int32_t)(now - sv.off[s]) >= 0) {
            synth_event(s, EV_NOTE_OFF, sv.note[s], 0);
            sv.note[s] = -1;
        }
    if ((int32_t)(now - sv.next) < 0)
        return;
    sv.next = (int32_t)(now - sv.next) > (int32_t)st ? now + st : sv.next + st;
    sv.step++;
    for (s = 0; s < NSLOTS; s++) {
        slot_t *sl = &slot[s];
        if (sv.note[s] >= 0)
            continue;
        if (eng(s) == ENG_DRUMS) {       /* a soft hit of its pattern's first track that has steps */
            int tr, i, pick = 0;
            if (rng_next(&rng_state) % SAVER_DRUM)
                continue;
            for (tr = SYN_TRACKS - 1; tr >= 0; tr--)
                for (i = 0; i < SYN_MAX_STEPS; i++)
                    if (syn_drum[tr][i])
                        pick = tr;
            synth_event(s, EV_NOTE_ON, SYN_TRACK_GM[pick], (int32_t)(36u + rng_next(&rng_state) % 20u) | SYN_NO_ECHO);
            sv.notes++;
        } else if (!(rng_next(&rng_state) % SAVER_CHANCE)) {
            /* the SEQ window's curve at a slowly moving place: a degree of the scale over two octaves */
            const fr_cols_t *c = wcols(sl, V_SEQ);
            int col = (int)((sv.step * 3u + (uint32_t)s * 41u) % FR_COLS), y = (c->lo[col] + c->hi[col]) / 2;
            int deg = (y + 127) * 14 / 255, note = 48 + pv(sl, P_ROOT) + scale_note(pv(sl, P_SCALE), deg);
            note = clampi(note, 24, 108);
            synth_event(s, EV_NOTE_ON, note, (int32_t)(48u + rng_next(&rng_state) % 24u) | SYN_NO_ECHO);
            sv.note[s] = (int16_t)note;
            sv.off[s] = now + st * (3u + rng_next(&rng_state) % 6u);   /* (M.7: 3 to 8 steps) */
            sv.kick += 3 + note % 12;
            sv.notes++;
        }
    }
}

/* (M.7) the buttons and keys, read several times a frame: a frame here is long on the FM-1 (the picture, and the render
 * busy with the strange sounds), and a press that came and went between two reads of what is held would be lost */
static void saver_poll(void)
{
    uint32_t b = plat_buttons(), k;
    touch_poll();
    k = touch_keys();
    sv.eb |= b & ~sv.lb;
    sv.ek |= k & ~sv.lk;
    sv.lb = b;
    sv.lk = k;
}

#define SAVER_IT 48                      /* the Julia set's iterations at most */
#define SAVER_T24 (5u * 24000u)          /* the rows' time a frame: 5 ms (plat_ticks24) */
static void saver_frame(uint32_t now)    /* the picture: a Julia set breathing with the sound, worked out a few rows a
                                            frame and shown when whole */
{
    uint32_t t = now - sv.t0;
#ifndef PLAT_HOST
    uint32_t t0 = plat_ticks24();
#endif
    uint8_t *ib = intro_ib();
    int px, n = 0;
    if (!sv.row) {                       /* a new picture: the point and width from the sound's level now */
        uint32_t i, w = scope_w;
        float pk = 0.0f, th, r;
        for (i = 0; i < 512u; i++) {     /* the level: the tap's peak over 12 ms */
            uint32_t j = (w - 1u - i) & (SCOPE_N - 1u);
            float a = (float)(scope_l[j] + scope_r[j]) * (1.0f / 32768.0f);
            a = a < 0.0f ? -a : a;
            pk = a > pk ? a : pk;
        }
        pk = f_clamp(pk * 2.0f, 0.0f, 1.0f);
        sv.lvl += (pk - sv.lvl) * (pk > sv.lvl ? 0.5f : 0.04f);
        th = (float)t * (1.0f / 50000.0f);   /* (turns: once round in 50 s) */
        r = 0.7885f + 0.06f * sv.lvl;
        sv.cr = r * f_sin_turn(th + 0.25f);
        sv.ci = r * f_sin_turn(th);
        sv.wd = 3.0f * (1.0f - 0.25f * sv.lvl);
        cv_begin(240, INTRO_BAND, C_BLACK);  /* (waits for the last transfer, which may have read the tail) */
    }
    while (sv.row < 120u) {
        float half = sv.wd * 0.5f, y = (float)sv.row * sv.wd / 120.0f - half;
        for (px = 0; px < 120; px++)
            ib[sv.row * 120u + (uint32_t)px] = esc_byte((float)px * sv.wd / 120.0f - half, y, sv.cr, sv.ci, SAVER_IT);
        sv.row++;
        n++;
        if ((n & 7) == 0)
            saver_poll();
#ifdef PLAT_HOST
        if (n >= 40)                     /* (the harness: a picture every three frames, the same each run) */
            break;
#else
        if (plat_ticks24() - t0 > SAVER_T24)
            break;
#endif
    }
    if (sv.row < 120u)
        return;
    sv.row = 0;
    intro_top = sv_mute ? "MUTED - PLAY: SOUND ON" : "PLAY: MUTE";
    intro_band_cb = saver_poll;
    intro_show((int)(t / 80u) + sv.kick, 0, 0, "PRESS ANY KEY - EXCEPT PLAY");
    intro_band_cb = 0;
    intro_top = 0;
}

static int saver_run(uint32_t now)       /* app_frame's: 1 while the screensaver has the screen */
{
    uint32_t btn, keys, k;
    int moved = 0;
    if (!sv.on)
        return 0;
    saver_poll();                        /* (and the presses seen while the last frame was worked out) */
    btn = sv.lb;
    keys = sv.lk;
    for (k = 0; k < NE; k++)
        moved |= plat_enc((int)k) != 0;
    if (sv.eb == 1u << B_PLAY && !sv.ek && !moved) {
        sv_mute = !sv_mute;              /* (M.7) PLAY: the sound on and off */
    } else if (sv.eb || sv.ek || moved) {   /* any other press: back to normal */
        sv.eb = sv.ek = 0;
        saver_stop(btn, keys);
        return 0;
    }
    sv.eb = sv.ek = 0;
    fu.btn = btn;
    fu.keys = keys;
    plat_lights(sv_mute ? 0u : LED_PLAY_GREEN, 0u, 1u << B_PLAY, 0u, 1);   /* PLAY: green with the sound on */
    plat_lights_mid(0u, 0u);
    syn_rev.size = 4.5f;                 /* (a big reverb while it runs; FX6's again after) */
    syn_rev.damp = 0.3f;
    cc_frame();                          /* (MIDI still plays; its CCs and presets too) */
    jobs_run(2u);
    saver_tune(now);
    saver_frame(now);
    return 1;
}

/* the boot screen (APP_SPLASH, Appendix K): instead of the platform's name on paper, the intro's first frame, so the
 * zoom starts from what is already there */
void app_splash(void)
{
    intro_palette();
    intro_work(INTRO_CX, INTRO_CY, 0.0f, 0.0f);
    intro_show(0, 0, 0, 0);
}

void app_ui_init(void)
{
    uint32_t k;
    touch_on(1);
    slot_palette(ed_slot);
    fu.btn = plat_buttons();             /* buttons held at power-on: no presses at their release */
    for (k = 0; k < NB; k++)
        fu.long_done[k] = (uint8_t)(fu.btn >> k & 1u);
    if (first_run)
        first_run_make();
    else if (fu.btn >> B_SAVE & 1u)      /* SAVE held: ask to remake the factory presets */
        fu.remake = 1;
    if (migrated) {
        app_say("V1 SOUND IN SLOT 1", "SAVE TO KEEP");
        fu.msg_until = plat_ms() + 4000u;
    }
    fu.page = PG_HOME;
    fu.edit_view = V_OSC;
    fu.shown = -1;
    fu.redraw = RD_ALL;
    fu.last_arp = fu.last_seq = -2;
#ifndef PLAT_HOST
    if (!fu.remake)                      /* (the harness: only when a script asks, "intro") */
        intro_start();
#endif
    if (!intro_on)                       /* (the intro goes on from the boot screen's frame: no black between) */
        lcd_fill(0, 0, 240, 240, C_BLACK);
}

static void frame_run(void)
{
    uint32_t now = plat_ms(), i;
    int v = page_view(fu.page), s;
    uint8_t snd = 0;
    ml_at = ML_SAVER;                    /* (Appendix W: what the main loop is doing, for the worst block) */
    if (intro_run(now))
        return;
    if (saver_run(now))
        return;
    ml_at = ML_INPUT;
    input();
    if (sv.on)                           /* (OCT- + OCT+ just started it) */
        return;
    ml_at = ML_OTHER;
    {                                    /* (Appendix N.7) an LFO runs while a row reads it, and while its own page is
                                            open (its picture moves; with no row it is still heard nowhere) */
        int p = fu.page;
        syn_par[ed_slot].lfo_on[0] = row_uses(ES, MS_LFO1) || p == PG_LFO1 || p == PG_LFO1_SET;
        syn_par[ed_slot].lfo_on[1] = row_uses(ES, MS_LFO2) || p == PG_LFO2 || p == PG_LFO2_SET;
        syn_par[ed_slot].lfo_on[2] = row_uses(ES, MS_LFO3) || p == PG_LFO3 || p == PG_LFO3_SET;
    }
    cc_frame();
    if (!bu_held)                        /* (Appendix T; a backup or restore has fz_io) */
        song_frame();
    ml_at = ML_SYSEX;
    frx_frame(now);                       /* (Appendix P) a SysEx bulk going out */
    frx_perf_frame();                     /* (Appendix W) the load reports */
    ml_at = ML_OTHER;
    vu_frame(now);                       /* (Appendix O) GLO2's meters */
    syn_rev.size = (float)glob[P_RVSIZE] * 0.1f;   /* (Appendix M.5) FX6's SIZE and TONE */
    syn_rev.damp = 0.6f - 0.0055f * (float)glob[P_RVTONE];
    syn_clk.mode = glob[P_MCLK];         /* (Appendix M) the clock: GLO5's mode, the followed tempo */
    syn_clk.bpm = tempo_now();
    if (glob[P_MCLK] == CLK_FOLLOW) {
        int b = syn_ext.alive ? (int)(syn_ext.bpm + 0.5f) : -1;
        if (b != fu.ext_shown) {
            fu.ext_shown = (int16_t)b;
            fu.redraw |= RD_TOP;
        }
        if (syn_ext.bpm > 0.0f && (syn_ext.bpm > fu.ext_applied + 1.0f || syn_ext.bpm < fu.ext_applied - 1.0f)) {
            fu.ext_applied = syn_ext.bpm;   /* (FX2's SYNC time follows it) */
            for (s = 0; s < NSLOTS; s++)
                slot_apply(&slot[s]);
        }
    }
    {                                    /* (Appendix M.6) the screensaver after SAVER_MS of quiet */
        int quiet = !midi_seen && !fu.sounding;
        for (s = 0; s < NSLOTS; s++)
            quiet &= !syn_st[s].seq_playing && syn_st[s].arp_step < 0 && !(eng(s) != ENG_DRUMS && pv(&slot[s], P_LATCH));
        if (!quiet)
            fu.active_at = now;
        else if ((int32_t)(now - fu.active_at) >= (int32_t)SAVER_MS) {   /* (signed: the screensaver's end, in this
                                                                              frame, sets it later than now) */
            saver_start(now);
            return;
        }
    }
    /* the speaker's output (GLO3 SPEAKER, Appendix H): headphones in, stereo as it is */
    syn_speaker = plat_headphones() == 1 ? SPK_STEREO : glob[P_SPEAKER] % SPK_N;
    for (s = 0; s < NSLOTS; s++)          /* GLO4 MIDI (Appendix J): each slot's channel, 0-based (-1 off), for the
                                             render's midi_in */
        midi_ch[s] = (int8_t)(glob[s < NSLOTS - 1 ? P_MCH1 + s : P_MCHD] - 1);
    if (midi_seen) {                     /* the lights on GLO4: 150 ms from a slot's last message */
        uint8_t m = midi_seen;
        midi_seen = 0;
        for (s = 0; s < NSLOTS; s++)
            if (m >> s & 1u)
                midi_lit[s] = now + 150u;
    }
    for (s = 0; s < SYN_NLFO; s++)       /* the LFOs' trace (a CHAOS one is drawn from it) */
        lfo_hist[s][lfo_hist_w] = (int8_t)(syn_st[ed_slot].lfo_val[s] * 127.0f);
    lfo_hist_w = (uint8_t)((lfo_hist_w + 1u) % 240u);
    v = page_view(fu.page);
    ml_at = ML_MATRIX;
    mod_frame();
    ml_at = ML_TABLES;
    if (jobs_run(4u))
        fu.redraw |= RD_MAIN;
    ml_at = ML_OTHER;
    if (job.busy && job.slot == ed_slot && job.view == v)   /* the progress bar */
        fu.redraw |= RD_MAIN;
    if (syn_st[ed_slot].arp_step != fu.last_arp || syn_st[ed_slot].seq_step != fu.last_seq ||
        syn_st[ed_slot].seq_playing != fu.last_play) {
        fu.last_arp = syn_st[ed_slot].arp_step;
        fu.last_seq = syn_st[ed_slot].seq_step;
        fu.last_play = syn_st[ed_slot].seq_playing;
        if (v == V_ARP || v == V_SEQ || (fu.page == PG_REC && eng(ed_slot) == ENG_DRUMS))
            fu.redraw |= RD_MAIN;
        fu.redraw |= RD_TOP;
    }
    for (s = 0; s < NSLOTS; s++) {       /* the header's dots: which slots sound */
        if (syn_st[s].notes[0] | syn_st[s].notes[1] | syn_st[s].notes[2] | syn_st[s].notes[3])
            snd |= (uint8_t)(1u << s);
        if (eng(s) == ENG_DRUMS) {       /* (the drums: a drum still ringing) */
            int tr;
            for (tr = 0; tr < SYN_TRACKS; tr++)
                if (syn_dst.lvl[tr] > 0.05f)
                    snd |= (uint8_t)(1u << s);
        }
    }
    if (snd != fu.sounding) {
        fu.sounding = snd;
        fu.redraw |= RD_TOP;
    }
    for (s = 0; s < NSLOTS; s++)         /* recording: the edited slot's keys play, never transpose */
        syn_par[s].rec_live = fu.rec_armed && s == ed_slot;
    {                                    /* the ARP's pool changed: its lines */
        int32_t h = syn_st[ed_slot].arp_held, j;
        for (j = 0; j < syn_st[ed_slot].arp_held && j < SYN_HELD; j++)
            h = h * 131 + syn_st[ed_slot].held[j];
        if (h != fu.last_held) {
            fu.last_held = h;
            if (v == V_ARP)
                fu.redraw |= RD_MAIN;
        }
    }
    if ((is_lfo(v) || fu.page == PG_MTX || fu.page == PG_HOME || fu.page == PG_FX5 || fu.page == PG_SONG ||
         fu.page == PG_GLO2 || fu.page == PG_GLO4 || fu.page == PG_GLO5 || fu.page == PG_GLO6 || fu.page == PG_MIX1 ||
         fu.page == PG_MIX2 ||
         (fu.page >= PG_EDIT1 && fu.page <= PG_EDIT4 && eng(ed_slot) == ENG_DRUMS)) &&
        now - fu.last_anim >= 33u) {
        fu.last_anim = now;              /* the LFO's dot, the matrix's amounts, the scope, the string, the orbit, the
                                          * modulated mix, the pads, COMP's gain, the MIDI lights, GLO2's meters: 30 a
                                          * second */
        fu.redraw |= RD_MAIN;
    }
    if (pv(ES, P_MTX_ON) && now - fu.last_mod >= 50u) {   /* the footer's modulation bars, 20 times a second */
        int k, any = 0;
        for (k = 0; k < 4; k++)
            any |= ctl_id(page_ctl(k), v) >= 0 && mod_routed(ES, ctl_id(page_ctl(k), v));
        if (any) {
            fu.last_mod = now;
            fu.redraw |= RD_FOOT;
        }
    }
    {                                    /* the battery gauge: looked at four times a second, drawn when it changes */
        static uint32_t bat_at;
        static int32_t bat_was = -2;
        if (now - bat_at >= 250u) {
            int32_t k = bat_fill(now) * 2 + bat_low;
            bat_at = now;
            if (k != bat_was) {
                bat_was = k;
                fu.redraw |= RD_TOP;
            }
        }
    }
    {                                    /* the CPU meter, twice a second */
        static uint32_t cpu_at;
        if ((fu.page == PG_GLO2 || fu.page == PG_GLO3) && now - cpu_at >= 500u) {
            cpu_at = now;
            fu.redraw |= RD_TOP | RD_MAIN;
        }
    }
    if (fu.pre_pending && now - fu.pre_at >= PRE_LOAD_MS) {   /* PRESET paused: load it */
        fu.pre_pending = 0;
        if (fu.pre_target != ES->preset || ES->dirty) {
            ml_at = ML_STORE;            /* (a preset read from the flash) */
            slot_from_preset(ed_slot, fu.pre_target);
            slot_loaded(ed_slot);
            settings_touch();
            pc_out(ed_slot);
            ml_at = ML_OTHER;
        }
        fu.redraw |= RD_ALL;
    }
    if (fu.rnd_at && now - fu.rnd_at >= UNDO_MS)
        fu.rnd_at = 0;
    if (set_due && (int32_t)(now - set_due) >= 0 && !bu_held) {
        ml_at = ML_STORE;
        settings_save();
        ml_at = ML_OTHER;
    }
    if (fu.msg_until && now >= fu.msg_until) {
        fu.msg_until = 0;
        fu.redraw |= RD_TOP;
    }
    if (fu.shown >= 0 && now >= fu.shown_until) {
        fu.shown = -1;
        fu.redraw |= RD_TOP;
    }
    for (i = 0; i < 4u; i++)             /* a turned control's highlight goes out */
        if (fu.turned_at[i] && now - fu.turned_at[i] >= LIT_MS) {
            fu.turned_at[i] = 0;
            fu.redraw |= RD_FOOT;
        }
    lights();
    if (ann_on())
        ann_tick(now);
    ml_at = ML_DRAW;
    if (fu.redraw & RD_TOP)
        draw_top();
    if (fu.redraw & RD_MAIN)
        draw_main();
    if (fu.redraw & RD_FOOT)
        draw_foot();
    fu.redraw = 0;
}

void app_frame(void)
{
    frame_run();
    ml_at = ML_IDLE;                     /* (Appendix W) outside the app's frame: the platform's own work */
}

/* backup and restore over USB (fm1-base device/backup.c) */
int app_backup_playing(void)             /* a restore waits for the transport to stop */
{
    int s;
    for (s = 0; s < NSLOTS; s++)
        if (syn_st[s].seq_playing)
            return 1;
    return 0;
}

void app_backup_flush(void)              /* a backup starts: the settings due are written first */
{
    if (set_due)
        settings_save();
}

void app_backup_hold(int on) { bu_held = (uint8_t)(on != 0); }

void app_backup_restored(void)           /* everything from the flash again, as at power-on (then app_ui_init) */
{
    int s;
    load_all();
    for (s = 0; s < NSLOTS; s++) {
        synth_event(s, EV_ALL_OFF, 0, 0);
        slot_apply(&slot[s]);
    }
}

#ifdef PLAT_HOST
static int name_is(const char *a, const char *b) { return t_eq(a, b); }
static uint32_t mark_slide, mark_refin, mark_full;

int app_expect(const char *what, int *got)
{
    if (!strncmp(what, "scset_", 6))     /* (Appendix S) scset_K: GLO6 SCOPE's setting K (CHANNELS .. GAIN) */
        *got = sc_set[atoi(what + 6) & 3];
    else if (!strcmp(what, "page"))
        *got = fu.page;
    else if (!strcmp(what, "dirty"))
        *got = ES->dirty;
    else if (!strcmp(what, "sx_taken"))  /* (Appendix P) SysEx dumps taken; the last ACK's status; a bulk going out,
                                            its presets sent */
        *got = frx_taken;
    else if (!strcmp(what, "sx_err"))
        *got = frx_err;
    else if (!strcmp(what, "sx_tx"))
        *got = frx_tx.on;
    else if (!strcmp(what, "sx_count"))
        *got = frx_tx.count;
    else if (!strncmp(what, "sxv_", 4) && strchr(what + 4, '_'))   /* sxv_S_ID: slot S's value ID */
        *got = pv(&slot[atoi(what + 4) % NSLOTS], atoi(strchr(what + 4, '_') + 1) % NPARAM);
    else if (!strncmp(what, "sxdirty_", 8))   /* sxdirty_S: slot S has edits */
        *got = slot[atoi(what + 8) % NSLOTS].dirty;
    else if (!strncmp(what, "sxrow_", 6) && strchr(what + 6, '_'))   /* sxrow_S_R: slot S's row R: source x 1000 +
                                                                       depth + 100 */
    {
        const pre_row_t *r = &slot[atoi(what + 6) % NSLOTS].mtx[atoi(strchr(what + 6, '_') + 1) % PRE_ROWS];
        *got = r->src * 1000 + r->depth + 100;
    }
    else if (!strncmp(what, "sxname_", 7))   /* sxname_S: slot S's name's first letter */
        *got = (unsigned char)slot[atoi(what + 7) % NSLOTS].name[0];
    else if (!strncmp(what, "sxfunc_", 7) && strchr(what + 7, '_'))   /* sxfunc_S_V: slot S's window V's function */
        *got = slot[atoi(what + 7) % NSLOTS].view[atoi(strchr(what + 7, '_') + 1) % NVIEW].func;
    else if (!strncmp(what, "vu_", 3))   /* (Appendix O) vu_N: slot N's meter on GLO2, dB (-48: silent) */
        *got = iround(vu_db[atoi(what + 3) % NSLOTS]);
    else if (!strncmp(what, "vupk_", 5))   /* vupk_N: its peak held, dB */
        *got = iround(vu_pk[atoi(what + 5) % NSLOTS]);
    else if (!strncmp(what, "lfo_on_", 7))   /* (Appendix N.7) lfo_on_K: LFO1 (0), LFO2 (1) or LFO3 (2) runs */
        *got = syn_par[ed_slot].lfo_on[atoi(what + 7) % SYN_NLFO];
    else if (!strcmp(what, "saver"))     /* (Appendix M) the screensaver is on; the notes it has played */
        *got = sv.on;
    else if (!strcmp(what, "saver_notes"))
        *got = (int)sv.notes;
    else if (!strcmp(what, "saver_mute"))   /* (M.7) muted; the output's gain now, % */
        *got = sv_mute;
    else if (!strcmp(what, "out_gain"))
        *got = iround(sv_gain * 100.0f);
    else if (!strcmp(what, "ext_bpm"))   /* the followed tempo (0: none), its Start */
        *got = (int)(syn_ext.bpm + 0.5f);
    else if (!strcmp(what, "ext_run"))
        *got = syn_ext.running;
    else if (!strncmp(what, "wheel_", 6) && atoi(what + 6) < NSLOTS)   /* wheel_N: slot N's WHEEL source, 0..127 */
        *got = iround(syn_st[atoi(what + 6)].src[SM_WHEEL] * 127.0f);
    else if (!strncmp(what, "oct_", 4) && atoi(what + 4) < NSLOTS)   /* oct_N: slot N's OCTAVE */
        *got = pv(&slot[atoi(what + 4)], P_OCT);
    else if (!strcmp(what, "voices"))
        *got = (int)syn_info.voices_on;
    else if (!strcmp(what, "seq"))
        *got = syn_st[ed_slot].seq_playing;
    else if (!strncmp(what, "seq_", 4) && what[4] >= '0' && what[4] <= '9' && atoi(what + 4) < NSLOTS)   /* seq_N: slot N's sequence plays (Appendix H) */
        *got = syn_st[atoi(what + 4)].seq_playing;
    else if (!strncmp(what, "sstep_", 6) && atoi(what + 6) < NSLOTS) /* sstep_N: slot N's SEQ step */
        *got = syn_st[atoi(what + 6)].seq_step;
    else if (!strncmp(what, "astep_", 6) && atoi(what + 6) < NSLOTS) /* astep_N: slot N's ARP step (-1: stopped) */
        *got = syn_st[atoi(what + 6)].arp_step;
    else if (!strncmp(what, "snotes_", 7) && atoi(what + 7) < NSLOTS) {   /* snotes_N: notes slot N sounds */
        int i, n = 0;
        for (i = 0; i < 128; i++)
            n += (int)(syn_st[atoi(what + 7)].notes[i >> 5] >> (i & 31) & 1u);
        *got = n;
    } else if (!strncmp(what, "slev_", 5) && atoi(what + 5) < NSLOTS)   /* slev_N: slot N's LEVEL (GLO2) */
        *got = pv(&slot[atoi(what + 5)], P_LEVEL);
    else if (!strcmp(what, "speaker"))   /* the output as the audio has it (synth.h SPK_*) */
        *got = (int)syn_speaker;
    else if (!strcmp(what, "func"))
        *got = ES->view[V_OSC].func;
    else if (!strcmp(what, "intro"))     /* the start's animation has the screen */
        *got = intro_on;
    else if (!strncmp(what, "kctl_", 5)) {   /* (Appendix V) kctl_K: the value knob K+1 edits on the page now (its
                                                registry ID; < 0 a control, -1 none), kctl_K = 1000 + ID when named Y */
        int c = page_ctl(atoi(what + 5) & 3);
        *got = c >= 0 ? ctl_param(c) : c;
        if (c >= 0 && !strcmp(ctl_name(atoi(what + 5) & 3), "Y"))
            *got += 1000;
    } else if (!strcmp(what, "introhand")) /* ... and a knob has taken its zoom over (Appendix K) */
        *got = intro_on && intro_hand;
    else if (!strcmp(what, "introzoom")) /* ... the zoom, tenths of an octave */
        *got = (int)(intro_oct * 10.0f + 0.5f);
    else if (!strcmp(what, "lfofunc"))   /* LFO1's window's function (Appendix J: CHAOS may be one) */
        *got = ES->view[V_LFO].func;
    else if (!strcmp(what, "lfocha"))    /* the synth runs LFO1 as an attractor */
        *got = (int)syn_par[ed_slot].lfo_cha[0];
    else if (!strncmp(what, "lfocha_", 7))   /* (Appendix O) lfocha_K: the synth runs LFO K+1 as an attractor */
        *got = (int)syn_par[ed_slot].lfo_cha[atoi(what + 7) % SYN_NLFO];
    else if (!strncmp(what, "vxq_", 4))  /* vxq_V: window V's X, in 1024ths of the period */
        *got = (int)(ES->view[atoi(what + 4) % NVIEW].x >> 22);
    else if (!strncmp(what, "vy_", 3))   /* vy_V: window V's Y, x100 */
        *got = iround(ES->view[atoi(what + 3) % NVIEW].y * 100.0f);
    else if (!strcmp(what, "lfov"))      /* LFO1's value now, x100 */
        *got = (int)(syn_st[ed_slot].lfo_val[0] * 100.0f + (syn_st[ed_slot].lfo_val[0] < 0.0f ? -0.5f : 0.5f));
    else if (!strcmp(what, "zoom"))
        *got = ES->view[V_OSC].zoom;
    else if (!strcmp(what, "registry"))
        *got = par_registry_ok();
    else if (!strcmp(what, "nslots"))
        *got = NSLOTS;
    else if (!strcmp(what, "slot"))
        *got = ed_slot;
    else if (!strcmp(what, "edit_view"))
        *got = fu.edit_view;
    else if (!strcmp(what, "armed"))
        *got = fu.rec_armed;
    else if (!strncmp(what, "rec_", 4) && what[4] >= '0' && what[4] <= '9')   /* rec_I: step I's note (0 GEN, 1 REST) */
        *got = ES->rec[atoi(what + 4) % PRE_STEPS].note;
    else if (!strcmp(what, "rec_cur"))
        *got = fu.rec_cur;
    else if (!strcmp(what, "rec_n"))     /* steps recorded (not GEN) */
        for (int i = *got = 0; i < PRE_STEPS; i++)
            *got += ES->rec[i].note != REC_GEN;
    else if (!strcmp(what, "engine"))    /* the edited slot's engine (ENG_*) */
        *got = eng(ed_slot);
    else if (!strcmp(what, "n_pre"))     /* its engine's presets */
        *got = NPRESETS;
    else if (!strcmp(what, "slot_bytes"))   /* a slot's working copy and windows in RAM */
        *got = (int)sizeof(slot_t);
    else if (!strcmp(what, "rec_ties"))  /* SUSTAIN steps */
        for (int i = *got = 0; i < PRE_STEPS; i++)
            *got += ES->rec[i].note == REC_TIE;
    else if (!strcmp(what, "seq_held10"))   /* the SEQ note last started: its gate in tenths of a step */
        *got = (int)(syn_st[ed_slot].seq_held * 10.0f + 0.5f);
    else if (!strcmp(what, "seq_step"))
        *got = syn_st[ed_slot].seq_step;
    else if (!strcmp(what, "arp_held"))
        *got = syn_st[ed_slot].arp_held;
    else if (!strcmp(what, "scope_trig"))   /* the last trace stood on a note's period */
        *got = fu.scope_trig;
    else if (!strcmp(what, "keylock_shown"))   /* (Appendix S) the header shows the key (KEY LOCK on, not DRUMS) */
        *got = eng(ed_slot) != ENG_DRUMS && pv(ES, P_KLOCK);
    else if (!strcmp(what, "scope_diff"))   /* its movement since the frame before, tenths of a row */
        *got = fu.scope_diff;
    else if (!strcmp(what, "scope_pk"))     /* its scale: the recent peak, thousandths of full scale */
        *got = (int)(fu.scope_pk * 1000.0f);
    else if (!strcmp(what, "theme"))
        *got = slot_col[ed_slot][0];
    else if (!strcmp(what, "themes_differ")) {   /* the four slots' colours all differ */
        int a, b;
        for (*got = 1, a = 0; a < NSLOTS; a++)
            for (b = a + 1; b < NSLOTS; b++)
                if (slot_col[a][0] == slot_col[b][0] && slot_col[a][1] == slot_col[b][1])
                    *got = 0;
    }
    else if (!strcmp(what, "name_v1"))
        *got = t_eq(ES->name, "V1 SOUND");
    else if (!strcmp(what, "preset"))    /* the edited slot's preset number */
        *got = ES->preset;
    else if (!strncmp(what, "sq", 2) && strchr(what, '_')) {   /* (Appendix T.2) sqX_S[_Q]: slot S's sequences */
        const char *a = strchr(what, '_') + 1, *b = strchr(a, '_');
        int sl = atoi(a) % NSLOTS, q = b ? atoi(b + 1) % (NPRESETS + SQ_N) : 0;
        sq_rec_t r;
        if (!strncmp(what, "sqcur_", 6))     /* the sequence the working copy has (SQ_*: 0 OWN, 1.. P, 33.. S) */
            *got = sq_cur[sl];
        else if (!strncmp(what, "sqok_", 5)) /* place Q (0..31 P, 32..47 S) holds a sequence */
            *got = sq_read(sl, q, &r);
        else if (!strncmp(what, "sqsteps_", 8))   /* place Q's STEPS (0: empty) */
            *got = sq_read(sl, q, &r) ? r.v[0] : 0;
        else if (!strncmp(what, "sqrec_", 6))     /* place Q's first recorded step's note */
            *got = sq_read(sl, q, &r) ? r.rec[0].note : -1;
        else
            return 0;
    }
    else if (!strncmp(what, "slsteps_", 8))  /* slot S's working copy's STEPS, first step's note, SEQ window's func */
        *got = pv(&slot[atoi(what + 8) % NSLOTS], P_SSTEPS);
    else if (!strncmp(what, "slrec_", 6))
        *got = slot[atoi(what + 6) % NSLOTS].rec[0].note;
    else if (!strncmp(what, "slssrc_", 7))
        *got = pv(&slot[atoi(what + 7) % NSLOTS], P_SSRC);
    else if (!strncmp(what, "song", 4) && strchr(what, '_')) {   /* (Appendix T) songX_S[_K]: slot S's song */
        const char *a = strchr(what, '_') + 1, *b = strchr(a, '_');
        int sl = atoi(a) % NSLOTS, k = b ? atoi(b + 1) % SONG_N : 0;
        if (!strncmp(what, "songent_", 8))   /* the entry playing (-1: not following) */
            *got = sg[sl].run ? sg[sl].ent : -1;
        else if (!strncmp(what, "songlen_", 8))
            *got = song_len(sl);
        else if (!strncmp(what, "songtotal_", 10))   /* (T.3) the header's TOTAL */
            *got = song_bars(sl);
        else if (!strncmp(what, "songon_", 7))
            *got = song_on[sl];
        else if (!strncmp(what, "songpre_", 8))   /* songpre_S_K: entry K's pre (0 END, 1 REST, 2 + preset - 1) */
            *got = song[sl][k].pre;
        else if (!strncmp(what, "songbars_", 9))
            *got = song[sl][k].bars;
        else if (!strncmp(what, "songseq_", 8))  /* songseq_S_K: entry K's sequence as stored (SQ_*) */
            *got = song_seq[sl][k];
        else if (!strncmp(what, "songtk_", 7))   /* the render's ticks since step 1 */
            *got = syn_st[sl].song_tk;
        else if (!strncmp(what, "songsil_", 8))  /* the sequence steps silently (a REST) */
            *got = !syn_par[sl].seq_on;
        else if (!strncmp(what, "songpreset_", 11))   /* the slot's preset */
            *got = slot[sl].preset;
        else
            return 0;
    }
    else if (!strcmp(what, "batfill"))   /* the battery gauge's fill in pixels (-1: not read yet) */
        *got = bat_fill(plat_ms());
    else if (!strcmp(what, "batlow"))    /* the gauge is red */
        *got = bat_low;
    else if (!strcmp(what, "slsrc"))     /* (T.3) SEQ COPY TO LIBRARY's SOURCE place (0..47) */
        *got = fu.sl_place;
    else if (!strcmp(what, "pending"))   /* PRESET turned, not loaded yet: the target (0: none) */
        *got = fu.pre_pending ? fu.pre_target : 0;
    else if (!strcmp(what, "migrated"))
        *got = migrated;
    else if (!strcmp(what, "banks_made"))
        *got = banks_made;
    else if (!strcmp(what, "name_init"))
        *got = name_is(ES->name, "INIT");
    else if (!strcmp(what, "ldiv_v11")) {   /* (Appendix S) a version-11 preset's LFO SYNC RATEs 4, 10, 0 made
                                               version 12: LFO1 x 10000 + LFO2 x 100 + LFO3 (1/4, 1/16T, 4 BAR) */
        slot_to_pre(ES, &pre_tmp);
        pre_tmp.val[P_LDIV] = 4;
        pre_tmp.val[P_L2DIV] = 10;
        pre_tmp.val[P_L3DIV] = 0;
        pre_tmp.version = 11u;
        pre_tmp.crc = pre_crc(&pre_tmp);
        *got = pre_v11(&pre_tmp) && pre_ok(&pre_tmp)
                   ? pre_tmp.val[P_LDIV] * 10000 + pre_tmp.val[P_L2DIV] * 100 + pre_tmp.val[P_L3DIV] : -1;
    }
    else if (!strcmp(what, "dseq_bad")) {   /* (Appendix S) of 200 draws of the DRUMS slot's sequence, those whose KICK
                                               misses a step of 1 and 3 or whose SNARE misses the backbeat, or where
                                               no other track plays; the slot as it was after */
        int k, bad = 0, n = drum_steps(ES), i, tr;
        preset_t keep;
        slot_to_pre(ES, &keep);
        for (k = 0; k < 200; k++) {
            int others = 0;
            fu.drnd_at = 0;
            drum_seq_random();
            for (i = 0; i < n; i += 8)
                bad += !syn_drum[0][i] || !syn_drum[1][(i + 4) % n];
            for (tr = 2; tr < SYN_TRACKS; tr++)
                for (i = 0; i < n; i++)
                    others += syn_drum[tr][i] != 0;
            bad += !others;
        }
        pre_to_slot(&keep, ES);
        slot_loaded(ed_slot);
        *got = bad;
    }
    else if (!strcmp(what, "fac_bad")) {   /* (Appendix R) the recipes' tokens that don't read, all 96 made */
        int g, n;
        fac_bad = 0;
        for (g = 0; g < 3; g++)
            for (n = 0; n < NPRESETS; n++)
                fac_named(&pre_tmp, g, n);
        *got = fac_bad;
    }
    else if (!strcmp(what, "rnd_steps_bad")) {   /* (Appendix R) of 1000 random draws, ARP or SEQ STEPS not 4, 8,
                                                     16 or 32 */
        uint32_t r = 12345u;
        int i, a, q;
        *got = 0;
        for (i = 0; i < 1000; i++) {
            pre_init_eng(&pre_tmp, ENG_FRACTAL);
            pre_randomize(&pre_tmp, &r, 0, i % 101);
            a = pre_tmp.val[P_ASTEPS];
            q = pre_tmp.val[P_SSTEPS];
            *got += !(a == 4 || a == 8 || a == 16 || a == 32) || !(q == 4 || q == 8 || q == 16 || q == 32);
        }
    }
    else if (!strcmp(what, "name_fac1")) {   /* the name is slot 1's first factory preset's */
        slot_factory(&pre_tmp, 0, 0, 0);
        *got = name_is(ES->name, pre_tmp.name);
    }
    else if (!strcmp(what, "name_len"))
        for (*got = 0; ES->name[*got]; ++*got)
            ;
    else if (!strncmp(what, "name_", 5) && what[5] >= '0' && what[5] <= '9')   /* name_I: the name's letter I */
        *got = atoi(what + 5) < PRE_NAME ? (int)(unsigned char)ES->name[atoi(what + 5)] : -1;
    else if (!strncmp(what, "pname_", 6))    /* pname_N: preset N's name table entry, its first letter */
        *got = (int)(unsigned char)pre_names[(atoi(what + 6) - 1) % NALLPRE][0];
    else if (!strcmp(what, "sv_slot"))
        *got = fu.sv_slot;
    else if (!strcmp(what, "sv_cur"))
        *got = fu.sv_cur;
    else if (!strcmp(what, "undo"))      /* RANDOMIZE can be undone */
        *got = fu.rnd_at != 0;
    else if (!strcmp(what, "random_ok")) {   /* every value with a random range inside it */
        int i;
        *got = 1;
        for (i = 0; i < NPARAM; i++)
            if (REG[i].scope == SC_PRESET && REG[i].rlo <= REG[i].rhi &&
                (ES->val[i] < REG[i].rlo || ES->val[i] > REG[i].rhi))
                *got = 0;
    } else if (!strcmp(what, "rows"))      /* matrix rows in use */
    {
        int i;
        *got = 0;
        for (i = 0; i < PRE_ROWS; i++)
            *got += ES->mtx[i].src != MS_OFF;
    }
    else if (!strcmp(what, "cpu_meter"))  /* the meter has run: a peak was published */
        *got = cpu_peak > 0.0f;
    else if (!strncmp(what, "blk_", 4)) {   /* (Appendix W) the last block's counts (synth.h syn_blk_t) */
        const char *k = what + 4;
        *got = !strcmp(k, "voices") ? syn_blk.voices : !strcmp(k, "notes") ? syn_blk.notes : !strcmp(k, "tab") ? syn_blk.tab
             : !strcmp(k, "fade") ? syn_blk.fade : !strcmp(k, "slow") ? syn_blk.slow : !strcmp(k, "str") ? syn_blk.str
             : !strcmp(k, "cha") ? syn_blk.cha : !strcmp(k, "drum") ? syn_blk.drum : !strcmp(k, "slots") ? syn_blk.slots
             : !strcmp(k, "rev") ? syn_blk.rev : -1;
    } else if (!strcmp(what, "worst_seen"))   /* a worst block recorded since the start (and this second's) */
        *got = worst_ever.load > 0.0f && worst_sec_last.load > 0.0f;
    else if (!strcmp(what, "worst_secs"))    /* whole seconds the 1-second record has moved on */
        *got = (int)worst_sec_n;
    else if (!strcmp(what, "perf_on"))       /* PERF reports streaming */
        *got = frx_perf.on;
    else if (!strcmp(what, "prof_parts")) {  /* the last second's parts that took any time */
        int k;
        *got = 0;
        for (k = 0; k < PR_N; k++)
            *got += prof_last.avg[k] > 0.0f;
    } else if (!strcmp(what, "stage_blocks")) {   /* the last second's blocks, counted by stage */
        int k;
        *got = 0;
        for (k = 0; k < ML_N; k++)
            *got += prof_last.st_n[k];
    }
    else if (!strcmp(what, "morph"))     /* the oscillator's window */
        *got = ES->view[V_OSC].morph;
    else if (!strcmp(what, "morph2"))
        *got = ES->view[V_OSC].morph2;
    else if (!strcmp(what, "detail"))
        *got = ES->view[V_OSC].detail;
    else if (!strcmp(what, "edge"))
        *got = ES->view[V_OSC].edge;
    else if (!strcmp(what, "xstep"))     /* X's place in table samples from 0 */
        *got = (int)((int32_t)ES->view[V_OSC].x / (int32_t)x_step(&ES->view[V_OSC], SYN_TABLE));
    else if (!strcmp(what, "lfo2_func"))
        *got = ES->view[V_LFO2].func;
    else if (!strcmp(what, "mrow"))
        *got = fu.mrow;
    else if (!strcmp(what, "row_src"))   /* the MATRIX page's row */
        *got = ES->mtx[fu.mrow].src;
    else if (!strcmp(what, "row_dst"))
        *got = row_id(&ES->mtx[fu.mrow]);
    else if (!strcmp(what, "row_depth"))
        *got = ES->mtx[fu.mrow].depth;
    else if (!strcmp(what, "mtop"))      /* (Appendix N) the first row the MATRIX page shows */
        *got = fu.mtop;
    else if (!strncmp(what, "rsrc_", 5)) /* rsrc_N, rdst_N, rdep_N: row N's (from 0) source, destination, depth */
        *got = ES->mtx[atoi(what + 5) % PRE_ROWS].src;
    else if (!strncmp(what, "rdst_", 5))
        *got = row_id(&ES->mtx[atoi(what + 5) % PRE_ROWS]);
    else if (!strncmp(what, "rdep_", 5))
        *got = ES->mtx[atoi(what + 5) % PRE_ROWS].depth;
    else if (!strncmp(what, "srcv_", 5)) /* srcv_N: the matrix's source N now (the edited slot's), x100 */
        *got = iround(syn_st[ed_slot].src[atoi(what + 5) % SYN_NSRC] * 100.0f);
    else if (!strncmp(what, "ex_on_", 6))   /* ex_on_N: ENV3 (0) is worked out (ENV4, 1: gone, always 0) */
        *got = atoi(what + 6) < SYN_EX ? syn_par[ed_slot].ex_on[atoi(what + 6)] : 0;
    else if (!strcmp(what, "row_md"))    /* ... as compiled for the render */
        *got = syn_par[ed_slot].row[fu.mrow].dst;
    else if (!strncmp(what, "eff_", 4))  /* eff_N: value N as the matrix moves it now (the main loop's lists) */
        *got = pd(ES, atoi(what + 4));
    else if (!strcmp(what, "dly_ms"))    /* the delay time the engine has */
        *got = (int)(syn_par[ed_slot].dly_time * 1000.0f + 0.5f);
    else if (!strcmp(what, "ftype"))
        *got = syn_par[ed_slot].ftype;
    else if (!strcmp(what, "level"))     /* LEVEL as the engine has it, x100 */
        *got = (int)(syn_par[ed_slot].level * 100.0f + 0.5f);
    else if (!strcmp(what, "glide_ms"))
        *got = (int)(syn_par[ed_slot].glide * 1000.0f + 0.5f);
    else if (!strcmp(what, "lfo_phase2"))   /* LFO2's start phase in degrees */
        *got = (int)(syn_par[ed_slot].lfo_phase[1] * 360.0f + 0.5f);
    else if (!strcmp(what, "press"))
        *got = fu.press;
    else if (!strcmp(what, "mark")) {    /* (counts from here: n_slide, n_refin, n_full) */
        mark_slide = n_slide;
        mark_refin = n_refin;
        mark_full = n_full;
        *got = 0;
    } else if (!strcmp(what, "n_slide"))   /* the window paths taken since the mark */
        *got = (int)(n_slide - mark_slide);
    else if (!strcmp(what, "n_refin"))
        *got = (int)(n_refin - mark_refin);
    else if (!strcmp(what, "n_full"))
        *got = (int)(n_full - mark_full);
    else if (!strncmp(what, "rdepth_", 7))   /* row N's depth now, as the render has it (%) */
        *got = iround(syn_st[ed_slot].depth[atoi(what + 7) & 7] * 100.0f);
    else if (!strncmp(what, "dsti_", 5))     /* dsti_N: registry value N's place in the destinations */
        *got = dst_index(atoi(what + 5));
    else if (!strcmp(what, "dst_index"))     /* the MATRIX row's destination's place in the list */
        *got = dst_index(row_id(&ES->mtx[fu.mrow]));
    else if (!strncmp(what, "dst_at_", 7))   /* dst_at_N: the destination list's entry N (a registry value) */
        *got = atoi(what + 7) < n_dst ? dst_list[atoi(what + 7)] : -1;
    else if (!strcmp(what, "n_dst"))
        *got = n_dst;
    else if (!strcmp(what, "held"))      /* the oscillator's placement is held (a slide moved it) */
        *got = wwin(ES, V_OSC)->held;
    else if (!strcmp(what, "osc_busy"))  /* a full build of the oscillator is running */
        *got = job.busy;
    else if (!strcmp(what, "osc_have_x"))   /* the built window's X, in table samples from 0 */
        *got = (int)((int32_t)wwin(ES, V_OSC)->have.x / (int32_t)x_step(&wwin(ES, V_OSC)->have, SYN_TABLE));
    else if (!strcmp(what, "func2"))     /* the second oscillator's function */
        *got = ES->view[V_OSC2].func;
    else if (!strcmp(what, "osc2_noise"))   /* the render's NOISE segments for OSC2 (0: not NOISE) */
        *got = (int)syn_par[ed_slot].osc[1].noise;
    else if (!strcmp(what, "osc_mix"))   /* OSC2's share as the engine has it, x100 */
        *got = (int)(syn_par[ed_slot].osc[1].level * 100.0f + 0.5f);
    else if (!strcmp(what, "remake"))    /* asking to remake presets 1..32 */
        *got = fu.remake;
    else if (!strcmp(what, "rndall"))    /* (Appendix N.5) asking to randomize every preset */
        *got = fu.rndall;
    else if (!strcmp(what, "rnd_changed"))   /* ... presets whose values it changed, and whose names it kept */
        *got = rnd_changed;
    else if (!strcmp(what, "rnd_named"))
        *got = rnd_named;
    else if (!strncmp(what, "vzoom_", 6))   /* vzoom_V: window V's ZOOM */
        *got = ES->view[atoi(what + 6) % NVIEW].zoom;
    else if (!strcmp(what, "pview"))     /* the window the page shows (-1: none) */
        *got = page_view(fu.page);
    else if (!strncmp(what, "lfo_mhz_", 8))   /* (Appendix N) lfo_mhz_N: the edited slot's LFO N+1's rate, mHz */
        *got = iround(syn_par[ed_slot].lfo_hz[atoi(what + 8) % SYN_NLFO] * 1000.0f);
    else if (!strncmp(what, "lrate_old_", 10))   /* lrate_old_N: an old-scale RATE N on the new scale */
        *got = lrate_from_old(atoi(what + 10));
    else if (!strcmp(what, "dpage"))     /* (Appendix N) DRUMS: the white keys' first step, 0 or 16 */
        *got = drum_page();
    else if (!strcmp(what, "dtrack"))    /* DRUMS: the edited track */
        *got = fu.dtrack;
    else if (!strncmp(what, "drum_", 5)) {   /* drum_T_S: track T's step S as it plays (0 off, 1 hit, 2 accent) */
        const char *u = strchr(what + 5, '_');
        *got = syn_drum[atoi(what + 5) & 7][u ? atoi(u + 1) % SYN_MAX_STEPS : 0];
    } else if (!strncmp(what, "dpat_", 5)) {   /* dpat_T_S: track T's stored step S */
        const char *u = strchr(what + 5, '_');
        *got = drum_get(ES, atoi(what + 5) & 7, u ? atoi(u + 1) % SYN_MAX_STEPS : 0);
    } else if (!strncmp(what, "dcount_", 7)) {   /* dcount_T: track T's steps that play (of STEPS) */
        int i, tr = atoi(what + 7) & 7;
        for (*got = 0, i = 0; i < drum_steps(ES); i++)
            *got += syn_drum[tr][i] != 0;
    } else if (!strncmp(what, "dfunc_", 6))   /* dfunc_T: track T's FUNCTION */
        *got = pv(ES, P_DFUNC0 + (atoi(what + 6) & 7));
    else if (!strncmp(what, "dhits_", 6))   /* dhits_T: track T's hits since boot */
        *got = (int)syn_dst.hits[atoi(what + 6) & 7];
    else if (!strncmp(what, "dlvl_", 5))   /* dlvl_T: track T's level now, x100 */
        *got = iround(syn_dst.lvl[atoi(what + 5) & 7] * 100.0f);
    else if (!strncmp(what, "vfunc_", 6))   /* vfunc_V: window V's FUNCTION (V_*: 1 LFO1, 3 ARP ..) */
        *got = ES->view[atoi(what + 6) % NVIEW].func;
    else if (!strncmp(what, "ofunc_", 6))   /* ofunc_N: oscillator N's FUNCTION */
        *got = ES->view[V_OSCN[(atoi(what + 6) - 1) & 3]].func;
    else if (!strncmp(what, "okind_", 6))   /* okind_N: oscillator N's kind in the engine (OK_*) */
        *got = syn_par[ed_slot].osc[(atoi(what + 6) - 1) & 3].kind;
    else if (!strncmp(what, "sk_", 3)) {   /* sk_I: the edited window's sketch point I (0..15) */
        int v = page_view(fu.page);
        *got = v >= 0 ? fr_sk_get(&ES->view[v], atoi(what + 3) % FR_SK_N) : -1;
    } else if (!strcmp(what, "osel")) {  /* MIX2: the oscillator it edits, 1..4 */
        *got = fu.osel + 1;
    } else if (!strcmp(what, "names_max")) {   /* the longest name in the name table */
        int n, i;
        for (*got = 0, n = 0; n < NPRESETS; n++) {
            for (i = 0; i < PRE_NAME && pre_names[n][i]; i++)
                ;
            *got = i > *got ? i : *got;
        }
    } else if (!strcmp(what, "rows_max")) {   /* the most matrix rows in a factory preset (presets 1..32) */
        int n, i, r;
        for (*got = 0, n = 0; n < PRE_FACTORY; n++) {
            bank_read(0, n / PRE_PER_BANK);
            for (r = 0, i = 0; i < PRE_ROWS; i++)
                r += (BK->p[n % PRE_PER_BANK].mtx[i].b[0] & 31u) != MS_OFF;
            *got = r > *got ? r : *got;
        }
    } else if (what[0] == 'p' && what[1] >= '0' && what[1] <= '9' && atoi(what + 1) < NPARAM)
        *got = pv(ES, atoi(what + 1));   /* pN: registry value N of the edited slot (or the global) */
    else
        return 0;
    return 1;
}

/* the host's "v4store": slot 2's first bank as Appendix F saved it ("FRB2"): its preset 1 a sound with the string
 * and the attractor layers (pre_from_v4 makes them OSC3 and OSC4), presets 2-4 unreadable (INIT) */
void app_host_v4store(void)
{
    static uint8_t b[BANK4_SIZE] __attribute__((aligned(4)));
    uint8_t *q = b + 8;
    uint32_t magic = BANK4_MAGIC, crc;
    uint16_t sz = (uint16_t)BANK4_SIZE, cnt = PRE_PER_BANK, ver = 4, nv = 296;
    int i;
    __builtin_memset(b, 0, sizeof b);
    __builtin_memcpy(b, &magic, 4);
    __builtin_memcpy(b + 4, &sz, 2);
    __builtin_memcpy(b + 6, &cnt, 2);
    __builtin_memcpy(q + 4, &ver, 2);
    __builtin_memcpy(q + 6, &nv, 2);
    {
        static const char NM[PRE_NAME] = "OLD STRING";
        __builtin_memcpy(q + 8, NM, PRE_NAME);
    }
    for (i = 0; i < 296; i++) {
        int16_t v = i < NPARAM ? REG[i].def : 0;
        if (i == P_ENGINE) v = ENG_FRACTAL;
        if (i == P_LFRAC) v = 50;
        if (i == P_OMIX) v = 40;
        if (i == P_OMODE) v = OM_MIX;
        if (i == P_LSTR) v = 80;
        if (i == P_STRSEMI) v = 12;
        if (i == P_LCHA) v = 60;
        if (i == P_CCHAOS) v = 300;
        __builtin_memcpy(q + 26 + 2 * i, &v, 2);
    }
    for (i = 0; i < 5; i++) {            /* the windows: each as its default */
        fr_view_t w;
        pre_view_default(&w, i);
        __builtin_memcpy(q + 618 + 20 * i, &w, 20);
    }
    crc = crc_of(q, 816u);
    __builtin_memcpy(q + 816, &crc, 4);
    plat_store_save(bank_obj(1, 0), b, sizeof b);
}

/* (Appendix N) the host's "v3store": slot 1's first bank as Appendix G .. M saved it ("FRB3", 912-byte presets):
 * preset 1 version 8 ("OLD BANK": LFO1's RATE 64 on the old scale, v1's FLT ENV ID at 77, SEND 25, rows 1 and 8),
 * preset 2 version 9 (RATE 150 on the new scale), presets 3 and 4 unreadable (INIT) */
void app_host_v3store(void)
{
    static uint8_t b[BANK3_SIZE] __attribute__((aligned(4)));
    uint32_t magic = BANK3_MAGIC, crc, pm = PRE_MAGIC;
    uint16_t sz = (uint16_t)BANK3_SIZE, cnt = PRE_PER_BANK, nv = 312;
    int i, k;
    __builtin_memset(b, 0, sizeof b);
    __builtin_memcpy(b, &magic, 4);
    __builtin_memcpy(b + 4, &sz, 2);
    __builtin_memcpy(b + 6, &cnt, 2);
    for (k = 0; k < 2; k++) {
        uint8_t *q = b + 8 + PRE3_SIZE * (uint32_t)k;
        uint16_t ver = (uint16_t)(8 + k);
        static const char NM[2][PRE_NAME] = {"OLD BANK", "OLD BANK TWO"};
        __builtin_memcpy(q, &pm, 4);
        __builtin_memcpy(q + 4, &ver, 2);
        __builtin_memcpy(q + 6, &nv, 2);
        __builtin_memcpy(q + 8, NM[k], PRE_NAME);
        for (i = 0; i < 312; i++) {
            int16_t v = REG[i].def;
            if (i == P_ENGINE) v = ENG_FRACTAL;
            if (i == P_LRATE) v = (int16_t)(k ? 150 : 64);
            if (i == P_FENV) v = 77;
            if (i == P_RVSEND) v = 25;
            __builtin_memcpy(q + 26 + 2 * i, &v, 2);
        }
        for (i = 0; i < PRE_NVIEW; i++) {
            fr_view_t w;
            pre_view_default(&w, i);
            __builtin_memcpy(q + 650 + 20 * i, &w, 20);
        }
        {                                /* rows 1 and 8: LFO1 -> CUTOFF 40 %, ENV2 -> PITCH -20 % */
            uint8_t r0[4] = {MS_LFO1, (uint8_t)P_CUT, 0, 40}, r7[4] = {MS_ENV2, (uint8_t)P_PITCH, 0, (uint8_t)-20};
            __builtin_memcpy(q + 810, r0, 4);
            __builtin_memcpy(q + 810 + 28, r7, 4);
        }
        crc = crc_of(q, 908u);
        __builtin_memcpy(q + 908, &crc, 4);
    }
    plat_store_save(bank_obj(0, 0), b, sizeof b);
}

/* (Appendix O) the host's "v10store": slot 1's first bank as Appendix N saved it (FRB4, version 10): preset 1
 * ("V10 BANK") with LFO3 SQUARE at RATE 120, RETRIG NOTE, ENV4's and LFO4's old values after it and row 1 LFO3 ->
 * PITCH 10 %; presets 2-4 INIT */
void app_host_v10store(void)
{
    static bank_t b;
    static const int16_t OLD[14] = {24, 85, 60, 82, LS_SQUARE, 120, 0, 4, 1, LS_TRI, 100, 0, 2, 0};   /* 312-325 */
    preset_t *p = &b.p[0];
    pre_row_t r = {MS_LFO3, (uint8_t)P_PITCH, 0, 10};
    int i;
    for (i = 0; i < PRE_PER_BANK; i++)
        pre_init(&b.p[i]);
    p->val[P_ENGINE] = ENG_FRACTAL;
    for (i = 0; i < 14; i++)
        p->val[P_W5_0 + i] = OLD[i];
    pre_row_put(p, 0, &r);
    pre_name(p, "V10 BANK");
    p->version = 10u;
    p->crc = pre_crc(p);
    b.magic = BANK_MAGIC;
    b.size = (uint16_t)sizeof b;
    b.count = PRE_PER_BANK;
    plat_store_save(bank_obj(0, 0), &b, sizeof b);
}

void app_host_intro(void) { intro_start(); }   /* the host's "intro": the start's animation, now */

/* the host's "v1store": the store holds a sound as v1 saved it (35 values; ARP in LATCH, the theme RED) */
void app_host_v1store(void)
{
    static fz_v1set_t st;
    slot_t tmp;
    int i;
    slot_defaults(&tmp);
    st.magic = V1_MAGIC;
    st.nparam = V1_NPARAM;
    st.size = (uint16_t)((V1_HEAD + 2u * V1_NPARAM + 3u) & ~3u);   /* (v1's struct, padded to 4 bytes) */
    for (i = 0; i < 4; i++) {            /* v1's 16-byte window: zoom in quarter octaves, MORPH 0..100, DETAIL 0..10 */
        static const uint8_t V1V[4] = {V_OSC, V_LFO, V_ARP, V_SEQ};
        const fr_view_t *w = &tmp.view[V1V[i]];
        int16_t z = (int16_t)(w->zoom / 4);
        uint8_t *b = st.view[i];
        __builtin_memset(b, 0, 16);
        __builtin_memcpy(b, &w->x, 4);
        __builtin_memcpy(b + 4, &w->y, 4);
        __builtin_memcpy(b + 8, &z, 2);
        b[10] = w->func;
        b[11] = w->edge;
        b[12] = (uint8_t)(w->morph / 10);
        b[13] = (uint8_t)(w->detail / 10);
    }
    for (i = 0; i < V1_NPARAM; i++)
        st.p[i] = REG[i].def;
    st.p[P_AMODE] = ARP_LATCH;
    st.p[P_THEME] = 3;
    plat_store_save(OBJ_SETTINGS, &st, st.size);
}
#endif
