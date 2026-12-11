/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the slots and their windows: slot_t, the views, the oscillators as built.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* =================================================================== slots */
/* the windows (V_LFO .. V_SEQ and V_LFO3: the small ones); v3: the same order as a preset's (PW_*) */
enum { V_OSC, V_LFO, V_LFO2, V_ARP, V_SEQ, V_OSC2, V_OSC3, V_LFO3, NVIEW };
static const uint8_t V_PW[NVIEW] = {PW_OSC, PW_LFO1, PW_LFO2, PW_ARP, PW_SEQ, PW_OSC2, PW_OSC3,
                                    PW_LFO3};   /* each one's place in a preset */
static const uint8_t V_OSCN[SYN_OSC] = {V_OSC, V_OSC2, V_OSC3};   /* OSC1 .. OSC3's windows */
static int is_osc(int v) { return v == V_OSC || v == V_OSC2 || v == V_OSC3; }
static int is_lfo(int v) { return v == V_LFO || v == V_LFO2 || v == V_LFO3; }
static int lfo_of(int v) { return v == V_LFO3 ? 2 : v - V_LFO; }   /* an LFO window's LFO: 0 .. 2 */
static int small_of(int v) { return v == V_LFO3 ? 4 : v - V_LFO; }   /* a small window's place (wr[], fz_sunf) */
static int osc_of(int v) { return v == V_OSC ? 0 : v - V_OSC2 + 1; }   /* the render's oscillator: 0 .. 2 */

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
#define NHYB 3                           /* slots 1-3 run FRACTAL (Appendix F): each its OSC1 .. OSC3 windows */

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
/* (v3) MUTE and SOLO (GLO2's and HOME2's LEVEL knobs turned fast: clockwise SOLO, anticlockwise MUTE; not stored) */
static uint8_t mute_mask, solo_mask;     /* bit s: slot s */
static int slot_muted(int s) { return (mute_mask >> s & 1u) || (solo_mask && !(solo_mask >> s & 1u)); }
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
