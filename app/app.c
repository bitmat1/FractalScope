/* SPDX-License-Identifier: MPL-2.0 */
/* FRACTAL: the app. A window onto a fractal function is the oscillator's waveform; the LFO, the arpeggiator and the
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
#include "dsp/chaos.h"
#include "params.h"
#include "params.c"                      /* (the unity build: fm1-base compiles app.c alone) */
#include "presets.h"
#include "presets.c"

/* =================================================================== slots */
enum { V_OSC, V_LFO, V_LFO2, V_ARP, V_SEQ, V_OSC2, NVIEW };   /* V_LFO .. V_SEQ: the small windows */
static const uint8_t V_PW[NVIEW] = {PW_OSC, PW_LFO1, PW_LFO2, PW_ARP, PW_SEQ, PW_OSC2};   /* each one's place in a preset */
static int is_osc(int v) { return v == V_OSC || v == V_OSC2; }
static int osc_of(int v) { return v == V_OSC2; }   /* the render's oscillator: 0 OSC1, 1 OSC2 */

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
#define NSMALL 4                         /* the small windows: V_LFO .. V_SEQ */
#define NHYB 3                           /* slots 1-3 run FRACTAL (Appendix F): each its OSC1 and OSC2 windows */

/* the main loop's own matrix destinations that are not windows: lists and steps (section 7.4, class S) */
static const uint8_t DISC[] = {P_FTYPE, P_ADIV, P_ASTEPS, P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS, P_SCALE, P_ROOT,
                               P_LDIV, P_L2DIV, P_DDIV};
#define NDISC ((int)sizeof DISC)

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
    wrt_t wr[NSMALL];                    /* LFO1, LFO2, ARP, SEQ as built (the oscillators': osc_rt) */
    uint8_t vdirty[NVIEW];               /* build the window again in full (a preset loaded, its steps changed) */
    float arp_v[SYN_MAX_STEPS];          /* the arpeggiator's step values, for the screen */
    uint8_t lfo_back[2];                 /* each LFO's back table (fz_lfo: the render reads the other) */
    int16_t disc[NDISC];                 /* DISC's values with the matrix's offsets (= the values without them) */
    uint8_t xmod[NVIEW];                 /* a row moves the window's X (its slides snap to whole samples) */
} slot_t;
static slot_t slot[NSLOTS] PLAT_POOL;   /* (the pool: 4 x ~10 KB, docs/PLAN-V2.md section 10) */
static wrt_t osc_rt[NHYB][2];            /* slots 1-3's OSC1 and OSC2 as built */
static int slot_of(const slot_t *s);
static int hyb(int si) { return si < NHYB && SYN_ENGINE[si] == ENG_FRACTAL; }   /* a FRACTAL slot (1-3) */
/* an oscillator window (mip-mapped: slot 1's 1024 points, slots 2 and 3's 512, synth.h SYN_TAB_BASE) */
static int big(const slot_t *s, int v) { return is_osc(v) && hyb(slot_of(s)); }
static wrt_t *wrt(slot_t *s, int v)
{
    return is_osc(v) ? &osc_rt[hyb(slot_of(s)) ? slot_of(s) : 0][v == V_OSC2] : &s->wr[v - V_LFO];
}
static win_t *wwin(slot_t *s, int v) { return &wrt(s, v)->win; }
static fr_ctx_t *wctx(slot_t *s, int v) { return &wrt(s, v)->ctx; }
static fr_cols_t *wcols(slot_t *s, int v) { return &wrt(s, v)->cols; }
static int eng(int si) { return SYN_ENGINE[si]; }
static int has_view(int si, int v) { return !is_osc(v) || hyb(si); }   /* (OSC1/OSC2: slots 1-3's) */
static int16_t glob[NPARAM];             /* the global values (scope SC_GLOBAL) by registry ID */
static uint8_t ed_slot;                  /* the slot the keys, knobs and screen are on */
#define ES (&slot[ed_slot])

static int pv(const slot_t *s, int id) { return REG[id].scope == SC_GLOBAL ? glob[id] : s->val[id]; }

static void pset(slot_t *s, int id, int v)
{
    if (REG[id].scope == SC_GLOBAL)
        glob[id] = (int16_t)v;
    else
        s->val[id] = (int16_t)v;
}

static int slot_of(const slot_t *s) { return (int)(s - slot); }   /* (declared above) */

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

/* ================================================================ settings */
/* "FRC2" (object 0, v1's number): what the instrument keeps apart from its presets: the global values, each slot's
 * preset and colour, the edited slot, and whether the factory banks were made. v1 (and v2's phases 0-1) stored the
 * sound itself here as "FRC1": that object loads into slot 1 (settings_load) and stays until that sound is saved or
 * another preset replaces it in slot 1, so a power cut before then loses nothing. */
#define SET_MAGIC 0x32435246u            /* "FRC2" */
typedef struct {
    uint32_t magic;
    uint16_t size, nparam;               /* bytes stored; values in g[] */
    uint8_t preset[4];                   /* each slot's preset, 1..64 */
    uint8_t theme[4];                    /* slots 2..4's colours (slot 1's is THEME, a global value) */
    uint8_t ed_slot, banks_made, rsv[2];
    int16_t g[NPARAM];                   /* the global values by registry ID (the others 0) */
} fz_settings_t;
#define SET_HEAD ((uint32_t)__builtin_offsetof(fz_settings_t, g))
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
static uint8_t banks_made;               /* the first run wrote the 16 banks */
static uint8_t migrated;                 /* slot 1 holds the FRC1 sound, not saved as a preset yet */
static uint8_t first_run;                /* no banks: app_ui_init makes them */
static uint8_t bu_held;                  /* a backup streams: no saving (app_backup_hold) */
static uint32_t set_due;                 /* plat_ms() when the settings are to be written; 0: nothing to write */

static int view_bad(const fr_view_t *w)
{
    return w->func >= FR_NFUNC || w->edge >= FR_NEDGE || w->detail > FR_DETAIL_MAX || w->morph > FR_MORPH_MAX ||
           w->morph2 > FR_MORPH_MAX || w->zoom < 0 ||
           w->zoom > fr_zoom_max(w->func) || !(w->y == w->y) || w->y > 8.0f || w->y < -8.0f;
}

static void view_default(slot_t *s, int v) { pre_view_default(&s->view[v], V_PW[v]); }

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
    for (i = 0; i < NVIEW; i++)
        if (view_bad(&s->view[i]))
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

static void settings_load(void)
{
    static union { fz_settings_t s; fz_v1set_t v; } u;
    int i, s, n;
    glob_defaults();
    for (s = 0; s < NSLOTS; s++) {
        slot_defaults(&slot[s]);
        slot[s].preset = 1;              /* (each its engine's first) */
        slot[s].dirty = 0;
        name_set(&slot[s], "INIT");
        theme_x[s] = 0xFF;               /* (themes_init gives them colours) */
    }
    ed_slot = 0;
    banks_made = migrated = 0;
    n = plat_store_load(OBJ_SETTINGS, &u, sizeof u);
    if (n > (int)SET_HEAD && u.s.magic == SET_MAGIC && n == (int)u.s.size && u.s.nparam >= 1 &&
        u.s.nparam <= NPARAM && u.s.size >= SET_HEAD + 2u * u.s.nparam) {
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
    } else if (n > (int)V1_HEAD && u.v.magic == V1_MAGIC && n == (int)u.v.size && u.v.nparam >= 1 &&
               u.v.nparam <= NPARAM && u.v.size >= V1_HEAD + 2u * u.v.nparam) {
        static const uint8_t V1V[4] = {V_OSC, V_LFO, V_ARP, V_SEQ};
        slot_t *sl = &slot[0];           /* v1's sound (or phase 1's) into slot 1, to be saved as a preset */
        for (i = 0; i < 4; i++)
            pre_view_v1(u.v.view[i], &sl->view[V1V[i]]);
        for (i = 0; i < u.v.nparam; i++)
            pset(sl, i, u.v.p[i]);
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
}

static int settings_save(void)
{
    static fz_settings_t st;
    int i, s;
    set_due = 0;
    if (migrated)                        /* (FRC1 stays until slot 1's old sound is saved or replaced) */
        return 0;
    st.magic = SET_MAGIC;
    st.size = (uint16_t)(SET_HEAD + 2u * NPARAM);
    st.nparam = NPARAM;
    for (s = 0; s < 4; s++) {
        st.preset[s] = (uint8_t)(s < NSLOTS ? slot[s].preset : s + 1);
        st.theme[s] = (uint8_t)(s < NSLOTS && s ? theme_x[s] : 0);
    }
    st.ed_slot = ed_slot;
    st.banks_made = banks_made;
    st.rsv[0] = st.rsv[1] = 0;
    for (i = 0; i < NPARAM; i++)
        st.g[i] = (int16_t)(REG[i].scope == SC_GLOBAL ? glob[i] : 0);
    return plat_store_save(OBJ_SETTINGS, &st, st.size);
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
static preset_t pre_tmp;                 /* a slot's working copy on its way to a bank */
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

/* The FRACTAL engine's factory sounds (Appendix F; generated): slot 1's (the oscillators lead), slot 2's (the string
 * leads) and slot 3's (the attractor leads), presets 1..16 each. Each row: OSC1's and OSC2's functions, MIX, MODE,
 * OSC2's PITCH; the layers FRACTAL, STRING, CHAOS, FEED; STR PITCH, CHA PITCH; the string's DECAY, DAMP, POSITION,
 * STIFF, NOISE, BOW, BODY, SIZE; STRUM, STROKE, CHORD, RING; the attractor's SYSTEM, CHAOS (thousandths), SHAPE,
 * VIEW, FOLD, LOCK, SYNC, DRIFT; ENV1; the filter's CUTOFF, RESO, TYPE, DRIVE; the delay's mix (0: off), the chorus;
 * a matrix row (its source, destination, depth; MS_OFF: none) and its LFO's rate */
typedef struct {
    const char *name;
    uint8_t f1, f2, omix, omode;
    int8_t o2semi;
    uint8_t lf, ls, lc, feed;
    int8_t ssemi, csemi;
    uint8_t sdec, sdamp, spos, sstiff, snoise, sbow, sbody, ssize, strum, stroke, chord, ring;
    uint8_t csys;
    int16_t cchaos;
    uint8_t cshape, cview, cfold, lock, csync, cdrift, atk, dec, sus, rel, cut, res, ftype, drive, dly, cho, msrc;
    uint16_t mdst;
    int8_t mdep;
    uint8_t lrate;
} hyb_fac_t;
static const hyb_fac_t HYB_FACTORY[NHYB * PRE_FACTORY] = {
    {"MANDEL MADNESS", FR_MANDEL, FR_SAW, 0, OM_MIX, 0, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 10, 85, 70, 70, 95, 25, FT_LOW, 10, 0, 0, MS_LFO2,
     P_WIN(PW_OSC, WF_X), 12, 50},
    {"WEIERD SCIENCE", FR_WEIER, FR_SAW, 30, OM_MIX, 0, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 5, 80, 80, 75, 100, 15, FT_LOW, 10, 0, 1, MS_LFO1,
     P_WIN(PW_OSC, WF_MORPH), 20, 40},
    {"JULIA JAMS", FR_JULIA, FR_SAW, 0, OM_MIX, 0, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 2, 70, 60, 60, 105, 30, FT_LOW, 10, 20, 0, MS_LFO1,
     P_WIN(PW_OSC, WF_Y), 10, 55},
    {"TAKAGI ME HOME", FR_TAKAGI, FR_TRI, 40, OM_MIX, 0, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 80, 100, 90, 100, 85, 10, FT_LOW, 10, 25, 1,
     MS_LFO1, P_WIN(PW_OSC, WF_X), 10, 20},
    {"BURNIN' SHIP", FR_SHIP, FR_SAW, 0, OM_MIX, 0, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 75, 70, 60, 90, 55, FT_LOW24, 40, 0, 0, MS_ENV2, P_CUT, 40,
     64},
    {"RIEMANN IN BLACK", FR_RIEMANN, FR_SAW, 0, OM_MIX, 0, 100, 35, 0, 20, 0, 0, 80, 30, 20, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 95, 50, 90, 110, 10, FT_LOW, 10, 15, 0, MS_OFF,
     0, 0, 64},
    {"CANTOR SING", FR_CANTOR, FR_SAW, 0, OM_MIX, 0, 100, 0, 30, 0, 0, 12, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 80, 50, 0, 0, 70, 0, 0, 30, 90, 80, 85, 100, 20, FT_LOW, 10, 0, 1, MS_OFF, 0, 0, 64},
    {"FERN-TASTIC", FR_FBM, FR_SAW, 0, OM_MIX, 0, 100, 40, 0, 0, 0, 0, 90, 40, 25, 0, 10, 60, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 70, 100, 90, 100, 95, 20, FT_LOW, 10, 25, 1, MS_OFF, 0, 0, 64},
    {"SELF SIMILARITEA", FR_WEIER, FR_WEIER, 45, OM_MIX, 12, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 40, 100, 85, 95, 90, 20, FT_LOW, 10, 20, 1, MS_OFF,
     0, 0, 64},
    {"ATTRACTOR FACTOR", FR_MANDEL, FR_SAW, 0, OM_MIX, 0, 70, 0, 50, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_LORENZ, 600, 50, 0, 0, 70, 0, 0, 20, 95, 80, 90, 100, 20, FT_LOW, 10, 0, 0, MS_LFO1,
     P_LCHA, 40, 30},
    {"ZOOM WITH A VIEW", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 10, 90, 80, 80, 105, 20, FT_LOW, 10, 20, 0, MS_LFO1,
     P_WIN(PW_OSC, WF_ZOOM), 30, 25},
    {"HAUSDORFF & AWAY", FR_TAKAGI, FR_SINE, 60, OM_RING, 7, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 80, 40, 70, 110, 20, FT_LOW, 10, 30, 0, MS_OFF,
     0, 0, 64},
    {"PEANO BUTTER", FR_TAKAGI, FR_SINE, 35, OM_PM, 0, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 70, 70, 40, 75, 25, FT_LOW24, 10, 0, 0, MS_OFF, 0, 0, 64},
    {"KOCH ON ROCKS", FR_TAKAGI, FR_SAW, 0, OM_MIX, 0, 60, 60, 0, 30, 0, 0, 60, 50, 30, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 80, 60, 70, 115, 20, FT_LOW, 10, 0, 0, MS_OFF, 0,
     0, 64},
    {"RECURSIVE RAVE", FR_SHIP, FR_STAIRS, 30, OM_MIX, 0, 100, 0, 0, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 60, 50, 50, 70, 60, FT_LOW24, 30, 20, 0, MS_ENV2,
     P_CUT, 50, 64},
    {"COASTLINE CRUISE", FR_FBM, FR_SAW, 0, OM_MIX, 0, 80, 0, 25, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_THOMAS, 300, 50, 0, 0, 70, 0, 0, 50, 100, 90, 100, 90, 20, FT_LOW, 10, 30, 1, MS_LFO1, P_LCHA,
     25, 20},
    {"MANDEL-LIN", FR_MANDEL, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 60, 20, 15, 5, 15, 0, 50, 20, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 85, 100, 85, 127, 0, FT_LOW, 0, 0, 0, MS_OFF, 0, 0, 64},
    {"KOCH GUITAR", FR_TAKAGI, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 75, 60, 30, 0, 5, 0, 60, 55, 55, STK_ALT,
     CHD_TRIAD, 1, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 85, 100, 90, 127, 0, FT_LOW, 0, 0, 0, MS_OFF, 0, 0, 64},
    {"CANTOR HARP", FR_CANTOR, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 92, 35, 45, 0, 0, 0, 30, 40, 75, STK_UP,
     CHD_SEVENTH, 1, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 85, 100, 100, 127, 0, FT_LOW, 0, 18, 0, MS_OFF, 0, 0,
     64},
    {"JULIA CELLO", FR_JULIA, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 80, 50, 20, 0, 10, 60, 70, 100, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 70, 85, 100, 100, 127, 0, FT_LOW, 0, 0, 0, MS_OFF, 0, 0, 64},
    {"TAKAGI KOTO", FR_TAKAGI, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 65, 15, 10, 15, 20, 0, 40, 30, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 85, 100, 80, 127, 0, FT_LOW, 0, 0, 0, MS_OFF, 0, 0, 64},
    {"RIEMANN BELL", FR_RIEMANN, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 105, 5, 35, 70, 0, 0, 10, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 85, 100, 105, 127, 0, FT_LOW, 0, 15, 0, MS_OFF, 0, 0, 64},
    {"FERN DULCIMER", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 85, 10, 12, 8, 10, 0, 45, 35, 40,
     STK_FRACTAL, CHD_POWER, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 85, 100, 95, 127, 0, FT_LOW, 0, 0, 1, MS_OFF,
     0, 0, 64},
    {"BOWED SHIP", FR_SHIP, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 95, 30, 25, 20, 5, 35, 50, 70, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 60, 85, 100, 105, 127, 0, FT_LOW, 0, 20, 0, MS_OFF, 0, 0, 64},
    {"FEEDBACK HARP", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 60, 0, 0, 90, 30, 30, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 10, 85, 100, 100, 127, 0, FT_LOW, 0, 20, 0, MS_OFF, 0, 0, 64},
    {"CHAOS ZITHER", FR_CANTOR, FR_SAW, 0, OM_MIX, 0, 0, 100, 10, 50, 0, 0, 85, 25, 20, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 250, 50, 0, 0, 70, 0, 0, 0, 85, 100, 95, 127, 0, FT_LOW, 0, 0, 1, MS_OFF, 0,
     0, 64},
    {"SITAR ORBIT", FR_RIEMANN, FR_SAW, 0, OM_MIX, 0, 0, 100, 20, 0, 0, 12, 80, 15, 8, 25, 25, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 120, 50, 0, 0, 70, 0, 0, 0, 85, 100, 90, 127, 0, FT_LOW, 0, 0, 0, MS_OFF, 0,
     0, 64},
    {"PIANO FRACTAL", FR_TAKAGI, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 100, 45, 12, 40, 5, 0, 20, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 85, 100, 80, 127, 0, FT_LOW, 0, 0, 0, MS_OFF, 0,
     0, 64},
    {"ECHO MANDOLIN", FR_MANDEL, FR_SAW, 0, OM_MIX, 0, 0, 100, 0, 0, 0, 0, 55, 25, 18, 0, 10, 0, 55, 25, 30,
     STK_DOWN, CHD_TRIAD, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 85, 100, 90, 127, 0, FT_LOW, 0, 35, 0, MS_OFF,
     0, 0, 64},
    {"GHOST BOW", FR_FBM, FR_SINE, 0, OM_MIX, 0, 20, 100, 0, 0, 0, 0, 100, 55, 30, 0, 10, 80, 40, 80, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 85, 85, 100, 105, 127, 0, FT_LOW, 0, 25, 1, MS_OFF, 0, 0, 64},
    {"OCTAVE PLUCK", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 40, 100, 0, 0, -12, 0, 70, 35, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_ROSSLER, 100, 50, 0, 0, 70, 0, 0, 0, 80, 40, 80, 110, 10, FT_LOW, 0, 0, 0, MS_OFF, 0,
     0, 64},
    {"STRANGE GUITAR", FR_SHIP, FR_SAW, 0, OM_MIX, 0, 0, 100, 15, 45, 0, 0, 80, 40, 22, 0, 10, 0, 60, 60, 0,
     STK_DOWN, CHD_NOTE, 0, CS_LORENZ, 500, 50, 0, 0, 70, 0, 0, 0, 85, 100, 90, 100, 20, FT_LOW, 45, 0, 0, MS_OFF, 0,
     0, 64},
    {"ROSSLER TONE", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 80, 50, 0, 0, 90, 0, 0, 2, 85, 80, 60, 110, 10, FT_LOW, 10, 0, 0, MS_OFF, 0, 0, 64},
    {"PERIOD DOUBLE", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 330, 50, 30, 10, 90, 0, 0, 4, 85, 70, 70, 105, 10, FT_LOW, 10, 20, 0, MS_OFF, 0, 0, 64},
    {"FEIGENBAUM", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 380, 45, 15, 0, 80, 0, 0, 10, 90, 80, 75, 110, 10, FT_LOW, 10, 25, 1, MS_LFO1,
     P_CCHAOS, 35, 14},
    {"LORENZ WINGS", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_LORENZ, 700, 50, 60, 0, 60, 0, 20, 20, 90, 80, 85, 100, 10, FT_LOW, 10, 25, 1, MS_OFF, 0, 0, 64},
    {"BUTTERFLY PAD", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_LORENZ, 1000, 40, 100, 0, 40, 0, 35, 70, 100, 90, 100, 90, 10, FT_LOW, 10, 30, 1, MS_LFO1,
     P_CCHAOS, 20, 8},
    {"THOMAS CYCLE", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_THOMAS, 300, 50, 20, 20, 90, 0, 0, 0, 80, 70, 65, 115, 10, FT_LOW, 10, 0, 0, MS_OFF, 0, 0, 64},
    {"HALVORSEN", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_HALVORSEN, 500, 50, 50, 30, 80, 0, 10, 6, 85, 75, 75, 105, 10, FT_LOW, 10, 20, 0, MS_OFF, 0, 0,
     64},
    {"STRANGE BELL", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 900, 60, 40, 40, 70, 4, 0, 0, 108, 0, 100, 120, 10, FT_LOW, 10, 25, 0, MS_OFF, 0, 0,
     64},
    {"CHAOS CHOIR", FR_FBM, FR_SAW, 0, OM_MIX, 0, 40, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_LORENZ, 450, 50, 70, 0, 70, 0, 0, 60, 100, 90, 100, 95, 10, FT_LOW, 10, 20, 1, MS_OFF, 0, 0, 64},
    {"LORENZ STRINGS", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 50, 100, 0, 0, 0, 95, 40, 25, 0, 10, 50, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_LORENZ, 650, 50, 0, 0, 70, 0, 0, 50, 85, 90, 100, 100, 10, FT_LOW, 10, 0, 1, MS_OFF,
     0, 0, 64},
    {"THOMAS BASS", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, -12, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_THOMAS, 200, 50, 0, 25, 70, 0, 0, 0, 70, 80, 40, 80, 30, FT_LOW24, 10, 0, 0, MS_OFF, 0, 0, 64},
    {"ORBIT PLUCK", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 60, 60, 0, 0, 0, 65, 30, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 150, 50, 0, 0, 70, 0, 0, 0, 75, 30, 70, 115, 10, FT_LOW, 10, 0, 0, MS_OFF, 0, 0, 64},
    {"STRANGE PAD", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_HALVORSEN, 800, 50, 60, 0, 70, 0, 0, 90, 100, 90, 105, 90, 10, FT_LOW, 10, 30, 1, MS_LFO1,
     P_CCHAOS, 25, 10},
    {"BIFURCATE LEAD", FR_SHIP, FR_SAW, 0, OM_MIX, 0, 50, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_ROSSLER, 350, 50, 0, 0, 70, 0, 0, 2, 80, 80, 55, 105, 30, FT_LOW, 10, 0, 0, MS_LFO1, P_CCHAOS,
     40, 30},
    {"HALVORSEN HUM", FR_WEIER, FR_SAW, 0, OM_MIX, 0, 0, 40, 100, 40, 0, 0, 90, 40, 25, 0, 10, 0, 30, 50, 0,
     STK_DOWN, CHD_NOTE, 0, CS_HALVORSEN, 400, 50, 0, 0, 70, 0, 0, 30, 85, 85, 90, 100, 10, FT_LOW, 10, 0, 0, MS_OFF,
     0, 0, 64},
    {"DOUBLE SCROLL", FR_JULIA, FR_SAW, 0, OM_MIX, 0, 45, 0, 100, 0, 0, 0, 70, 40, 25, 0, 10, 0, 30, 50, 0, STK_DOWN,
     CHD_NOTE, 0, CS_LORENZ, 850, 50, 80, 15, 70, 0, 0, 15, 95, 75, 85, 115, 10, FT_LOW, 10, 25, 0, MS_LFO2, P_LFRAC,
     -40, 20},
};

static void hyb_factory(preset_t *p, int g, int n)   /* slot g's (1-3) preset n (0..31) as its first run makes it */
{
    pre_init_eng(p, ENG_FRACTAL);
    if (n < PRE_FACTORY) {
        const hyb_fac_t *f = &HYB_FACTORY[g * PRE_FACTORY + n];
        fr_view_t w;
        pre_view_default(&w, PW_OSC);
        fr_defaults(&w, f->f1);
        pre_view_put(p, PW_OSC, &w);
        pre_view_default(&w, PW_OSC2);
        fr_defaults(&w, f->f2);
        pre_view_put(p, PW_OSC2, &w);
        p->val[P_OMIX] = f->omix;
        p->val[P_OMODE] = f->omode;
        p->val[P_O2SEMI] = f->o2semi;
        p->val[P_LFRAC] = f->lf;
        p->val[P_LSTR] = f->ls;
        p->val[P_LCHA] = f->lc;
        p->val[P_FEED] = f->feed;
        p->val[P_STRSEMI] = f->ssemi;
        p->val[P_CHASEMI] = f->csemi;
        p->val[P_SDECAY] = f->sdec;
        p->val[P_SDAMP] = f->sdamp;
        p->val[P_SPOS] = f->spos;
        p->val[P_SSTIFF] = f->sstiff;
        p->val[P_SNOISE] = f->snoise;
        p->val[P_SBOW] = f->sbow;
        p->val[P_SBODY] = f->sbody;
        p->val[P_SSIZE] = f->ssize;
        p->val[P_STRUM] = f->strum;
        p->val[P_STROKE] = f->stroke;
        p->val[P_SCHORD] = f->chord;
        p->val[P_SRING] = f->ring;
        p->val[P_CSYS] = f->csys;
        p->val[P_CCHAOS] = f->cchaos;
        p->val[P_CSHAPE] = f->cshape;
        p->val[P_CVIEW] = f->cview;
        p->val[P_CFOLD] = f->cfold;
        p->val[P_CLOCK] = f->lock;
        p->val[P_CSYNC] = f->csync;
        p->val[P_CDRIFT] = f->cdrift;
        p->val[P_ATK] = f->atk;
        p->val[P_DEC] = f->dec;
        p->val[P_SUS] = f->sus;
        p->val[P_REL] = f->rel;
        p->val[P_CUT] = f->cut;
        p->val[P_RES] = f->res;
        p->val[P_FTYPE] = f->ftype;
        p->val[P_DRIVE] = f->drive;
        p->val[P_DLY_ON] = f->dly > 0;
        p->val[P_DMIX] = f->dly;
        p->val[P_CHO_ON] = f->cho;
        if (f->msrc != MS_OFF) {         /* the row; its source on */
            p->mtx[0].src = f->msrc;
            p->mtx[0].dst_lo = (uint8_t)(f->mdst & 255u);
            p->mtx[0].dst_hi = (uint8_t)(f->mdst >> 8);
            p->mtx[0].depth = f->mdep;
            if (f->msrc == MS_LFO1) {
                p->val[P_LRATE] = f->lrate;
                p->val[P_LFO1_ON] = 1;
            } else if (f->msrc == MS_LFO2) {
                p->val[P_L2RATE] = f->lrate;
                p->val[P_LFO2_ON] = 1;
            } else if (f->msrc == MS_ENV2) {
                p->val[P_ENV2_ON] = 1;
            }
        }
        pre_name(p, f->name);
    }
    pre_seal(p);
}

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
                p->val[P_DFUNC0 + tr] = t[0] == 'G' ? DF_GROOVE : DF_EUCLID;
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
    }
    pre_seal(p);
}

static void slot_factory(preset_t *p, int g, int n)   /* slot g's preset n (0..31) as its first run makes it */
{
    if (eng(g) == ENG_DRUMS)
        drm_factory(p, n);
    else
        hyb_factory(p, g, n);
}

/* slot g's bank b into fz_io (a preset that won't read, or another engine's: INIT); 1: it was there */
static int bank_read(int g, int b)
{
    int n = plat_store_load(bank_obj(g, b), fz_io, sizeof fz_io), i;
    int ok = n == (int)sizeof(bank_t) && BK->magic == BANK_MAGIC && BK->size == sizeof(bank_t) &&
             BK->count == PRE_PER_BANK;
    for (i = 0; i < PRE_PER_BANK; i++)
        if (!ok || !pre_ok(&BK->p[i]) || pre_engine(&BK->p[i]) != eng(g))
            pre_init_eng(&BK->p[i], eng(g));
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
static void slot_banks_make(int g, uint32_t mask)
{
    int b, i;
    for (b = 0; b < NBANKS; b++)
        if (mask >> b & 1u) {
            for (i = 0; i < PRE_PER_BANK; i++)
                slot_factory(&BK->p[i], g, b * PRE_PER_BANK + i);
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
    __builtin_memcpy(p->mtx, s->mtx, sizeof p->mtx);
    __builtin_memcpy(p->rec, s->rec, sizeof p->rec);
    pre_name(p, s->name);
    pre_seal(p);
}

static void pre_to_slot(const preset_t *p, slot_t *s)   /* (values a preset doesn't have: their defaults) */
{
    int i;
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_PRESET)
            s->val[i] = i < p->nvals ? p->val[i] : REG[i].def;
    for (i = 0; i < NVIEW; i++)
        pre_view_get(p, V_PW[i], &s->view[i]);
    __builtin_memcpy(s->mtx, p->mtx, sizeof s->mtx);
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

static void slot_from_preset(int si, int n)   /* slot si's preset n into its working copy, clean */
{
    bank_read(si, (n - 1) / PRE_PER_BANK);
    pre_to_slot(&BK->p[(n - 1) % PRE_PER_BANK], &slot[si]);
    slot[si].preset = (uint8_t)n;
    slot[si].dirty = 0;
}

/* The matrix (docs/PLAN-V2.md section 7): a row's destination, as the render works it out (MD_*), and the
 * destination's change at depth 100 % in the engine's units. A destination the render doesn't work out (a list, a
 * step count, a window's value) is the main loop's (MD_NONE): it reads the sources and depths from syn_st. */
static int row_dst(int id, float *unit)
{
    static const struct { uint8_t id, md; float unit; } MAP[] = {
        {P_PITCH, MD_PITCH, 24.0f}, {P_AMP, MD_AMP, 1.0f}, {P_WARP, MD_WARP, 1.0f},   /* semitones; gain; WARP */
        {P_OMIX, MD_MIX, 1.0f}, {P_O2SEMI, MD_PITCH2, 24.0f},                        /* OSC2's share; semitones */
        {P_CUT, MD_CUT, 127.0f / 12.7f}, {P_RES, MD_RES, 1.0f},                      /* octaves (the knob's span) */
        {P_ATK, MD_ATK, 127.0f / 10.5f}, {P_DEC, MD_DEC, 127.0f / 10.5f}, {P_SUS, MD_SUS, 1.0f},
        {P_REL, MD_REL, 127.0f / 10.5f}, {P_E2A, MD_E2A, 127.0f / 10.5f}, {P_E2D, MD_E2D, 127.0f / 10.5f},
        {P_E2S, MD_E2S, 1.0f}, {P_E2R, MD_E2R, 127.0f / 10.5f}, {P_GLIDE, MD_GLIDE, 127.0f / 10.5f},
        {P_LEVEL, MD_LEVEL, 1.25f}, {P_PAN, MD_PAN, 1.0f}, {P_DRIVE, MD_DRIVE, 1.0f},
        {P_DTIME, MD_DTIME, SYN_DLY_MAX - 0.01f}, {P_DFB, MD_DFB, 0.95f}, {P_DMIX, MD_DMIX, 1.0f},
        {P_CRATE, MD_CRATE, 107.0f / 14.6f}, {P_CDEPTH, MD_CDEPTH, 1.0f}, {P_CMIX, MD_CMIX, 1.0f},
        {P_LRATE, MD_L1RATE, 127.0f / 14.6f}, {P_L2RATE, MD_L2RATE, 127.0f / 14.6f},
        {P_LPHASE, MD_L1PH, 1.0f}, {P_L2PHASE, MD_L2PH, 1.0f}, {P_AGATE, MD_AGATE, 0.95f}, {P_SGATE, MD_SGATE, 0.95f},
        {P_SDECAY, MD_SDECAY, 127.0f / 16.6f}, {P_SDAMP, MD_SDAMP, 1.0f}, {P_SSTIFF, MD_SSTIFF, 1.0f},   /* octaves */
        {P_SBOW, MD_SBOW, 1.0f}, {P_SPOS, MD_SPOS, 1.0f}, {P_SNOISE, MD_SNOISE, 1.0f}, {P_SBODY, MD_SBODY, 1.0f},
        {P_SSIZE, MD_SSIZE, 1.0f}, {P_SSPREAD, MD_SSPREAD, 1.0f},
        {P_CCHAOS, MD_CCHAOS, 1.0f}, {P_CSHAPE, MD_CSHAPE, 1.0f}, {P_CVIEW, MD_CVIEW, 1.0f}, {P_CFOLD, MD_CFOLD, 1.0f},
        {P_LFRAC, MD_LFRAC, 1.0f}, {P_LSTR, MD_LSTR, 1.0f}, {P_LCHA, MD_LCHA, 1.0f}, {P_FEED, MD_FEED, 1.0f},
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
static int drum_at(const slot_t *sl, int tr, int i)   /* the stored step that plays at step i (ROTATE: later) */
{
    int n = drum_steps(sl);
    return ((i - pv(sl, P_DROT0 + tr)) % n + n) % n;
}

static int8_t dr_gv[SYN_TRACKS][SYN_MAX_STEPS];   /* the GROOVE window at each track's steps, x127 (win_publish) */

/* each track's steps as they play, into the engine: its own (RECORD), the GROOVE window above DENSITY (well above:
 * an accent; each track reads the window an eighth further on), or DENSITY's share of the steps spread evenly
 * (EUCLID: the first an accent). ROTATE moves them later */
static void drum_publish(const slot_t *sl)
{
    int n = drum_steps(sl), tr, i;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int f = pv(sl, P_DFUNC0 + tr), dens = pv(sl, P_DDENS0 + tr), k = (dens * n + 50) / 100;
        float thr = 1.0f - 2.0f * (float)dens * 0.01f;
        for (i = 0; i < SYN_MAX_STEPS; i++) {
            int j = drum_at(sl, tr, i), v = 0;
            if (i < n) {
                if (f == DF_GROOVE) {
                    float g = (float)dr_gv[tr][j] * (1.0f / 127.0f);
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
    s->dly_time = P(P_DSYNC) ? sync_time(slot_of(sl), pd(sl, P_DDIV), (float)glob[P_TEMPO], 0)
                             : dms_of(P(P_DTIME)) * 0.001f;
    s->dly_fb = (float)P(P_DFB) * 0.01f;
    s->dly_mix = (float)P(P_DMIX) * 0.01f;
    s->cho_type = P(P_CTYPE);
    s->cho_rate = lfohz_of(P(P_CRATE));
    s->cho_depth = (float)P(P_CDEPTH) * 0.01f;
    s->cho_mix = (float)P(P_CMIX) * 0.01f;
    s->lfo_hz[0] = lfohz_of(P(P_LRATE));
    s->lfo_hz[1] = lfohz_of(P(P_L2RATE));
    s->lfo_phase[0] = (float)P(P_LPHASE) * (5.0f / 360.0f);
    s->lfo_phase[1] = (float)P(P_L2PHASE) * (5.0f / 360.0f);
    s->lfo_sync[0] = P(P_LSYNC);
    s->lfo_sync[1] = P(P_L2SYNC);
    s->lfo_div[0] = pd(sl, P_LDIV);
    s->lfo_div[1] = pd(sl, P_L2DIV);
    s->lfo_retrig[0] = P(P_LRETRIG);
    s->lfo_retrig[1] = P(P_L2RETRIG);
    s->lfo_on[0] = P(P_LFO1_ON);
    s->lfo_on[1] = P(P_LFO2_ON);
    s->arp_mode = !P(P_ARP_ON) ? ARP_OFF : P(P_LATCH) ? ARP_LATCH : ARP_ON;
    s->arp_div = pd(sl, P_ADIV);
    s->arp_order = P(P_AORDER);
    s->arp_steps = pd(sl, P_ASTEPS);
    s->arp_gate = (float)P(P_AGATE) * 0.01f;
    s->seq_steps = pd(sl, P_SSTEPS);
    s->seq_div = pd(sl, P_SDIV);
    s->seq_keys = P(P_SKEYS);
    s->seq_gate = (float)P(P_SGATE) * 0.01f;
    s->seq_on = P(P_SEQ_ON);
    s->flt_on = P(P_FLT_ON);
    s->dly_on = P(P_DLY_ON);
    s->cho_on = P(P_CHO_ON);
    s->env2_on = P(P_ENV2_ON);
    s->latch = P(P_LATCH);
    s->scale = scale_eff(sl);
    s->root = pd(sl, P_ROOT);
    s->voices = P(P_VOICES);
    s->bend_range = 2.0f;
    s->level = (float)P(P_LEVEL) * (1.0f / 80.0f);   /* 80: unity, v1's level */
    s->pan = (float)P(P_PAN) * 0.02f;
    s->glide = P(P_GLIDE) ? time_of(P(P_GLIDE)) : 0.0f;
    s->osc_mix = (float)P(P_OMIX) * 0.01f;
    s->osc_mode = P(P_OMODE);
    s->osc2_semi = (float)P(P_O2SEMI) + (float)P(P_O2DET) * 0.01f;
    s->str_decay = ring_of(P(P_SDECAY));
    s->str_damp = (float)P(P_SDAMP) * 0.01f;
    s->str_pos = (float)P(P_SPOS) * 0.01f;
    s->str_stiff = (float)P(P_SSTIFF) * 0.01f;
    s->str_noise = (float)P(P_SNOISE) * 0.01f;
    s->str_bow = (float)P(P_SBOW) * 0.01f;
    s->str_body = (float)P(P_SBODY) * 0.01f;
    s->str_size = (float)P(P_SSIZE) * 0.01f;
    s->str_spread = (float)P(P_SSPREAD) * 0.01f;
    s->str_strum = strum_of(P(P_STRUM));
    s->str_stroke = P(P_STROKE);
    s->str_chord = P(P_SCHORD);
    s->str_ring = P(P_SRING);
    s->cha_sys = P(P_CSYS);
    s->cha_chaos = (float)P(P_CCHAOS) * 0.001f;
    s->cha_shape = (float)P(P_CSHAPE) * 0.01f;
    s->cha_view = (float)P(P_CVIEW) * 0.01f;
    s->cha_lock = (float)P(P_CLOCK) * 0.01f;
    s->cha_sync = P(P_CSYNC);
    s->cha_fold = (float)P(P_CFOLD) * 0.01f;
    s->cha_drift = (float)P(P_CDRIFT) * 0.01f;
    s->lay_frac = (float)P(P_LFRAC) * 0.01f;
    s->lay_str = (float)P(P_LSTR) * 0.01f;
    s->lay_cha = (float)P(P_LCHA) * 0.01f;
    s->feed = (float)P(P_FEED) * 0.01f;
    s->str_semi = (float)P(P_STRSEMI);
    s->cha_semi = (float)P(P_CHASEMI);
    s->str_exc = P(P_SEXC);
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
    syn_clk.bpm = (float)glob[P_TEMPO];  /* (the clock: global) */
    syn_clk.swing = (float)glob[P_SWING] * 0.005f;
}

/* ============================================================ fractal jobs */
/* Each window keeps its unfolded values (the cache: before the window's placement and EDGE). A change follows the
 * cheapest path that gives the same result (docs/PLAN-V2.md section 6.11): re-finish the cache (Y, EDGE), slide it
 * (X by whole samples: only the new points), or build it in full. The oscillator's full build (1024 points) is
 * sliced over frames, one at a time for every slot, the edited slot first; the others' (256 points) are whole.
 * Finished tables are published by a pointer swap; the render crossfades the oscillator's over about the time
 * between swaps, gliding across a slide's shift (synth.h syn_set_osc, the tag), so an oscillator table is only ever
 * written into a buffer the render no longer reads (syn_osc_uses). */
#define SMALL_N 256u
#define SETTLE_MS 500u                   /* after a slide: a full build this long after the movement stops */
static float fz_unf[2][SYN_TABLE] PLAT_POOL;                  /* slot 1's OSC1 and OSC2 windows, unfolded */
static float fz_unf_s[NHYB - 1][2][SYN_SMALL] PLAT_POOL;       /* slots 2 and 3's (half size: the pool) */
static float fz_sunf[NSLOTS][4][SMALL_N] PLAT_POOL;           /* its LFO1, LFO2, ARP and SEQ windows, unfolded */
static float fz_raw[SYN_TABLE] PLAT_POOL;                      /* a window being finished */
#define NMIP 4                           /* each slot's tables: playing, fading out, waiting for the fade, being built */
static float fz_mip[2][NMIP][SYN_MIP_ALLOC] PLAT_POOL;   /* (slot 1's, each oscillator's) */
#define NMIP_S 2                         /* slots 2 and 3's: playing and fading out (a new one waits for the fade) */
static float fz_mip_s[NHYB - 1][2][NMIP_S][SYN_MIP_SMALL] PLAT_POOL;
static float osc_tag[NHYB][2];           /* the next table's phase tag (synth.h syn_set_osc): a slide adds its shift */
static float fz_lfo[NSLOTS][2][2][SYN_LFO_N] PLAT_POOL;        /* each LFO's table, double buffered */
static float fz_grv[SYN_EXC_N] PLAT_POOL;    /* DRUMS' GROOVE window as a tone (one buffer, for the pool: a hit while
                                               * it is rewritten may read old and new, a table blended) */
static struct {
    fr_ctx_t c;
    uint32_t pos;
    uint8_t busy, slot, view, done;      /* view: V_OSC or V_OSC2; done: evaluated, waiting for a free table */
} job;

static uint32_t n_slide, n_refin, n_full;   /* the paths taken, counted (the harness's checks) */

static float *win_cache(slot_t *s, int v)
{
    int si = slot_of(s);
    return big(s, v) ? (si ? fz_unf_s[si - 1][osc_of(v)] : fz_unf[osc_of(v)]) : fz_sunf[si][v - V_LFO];
}
static uint32_t win_n(const slot_t *s, int v)
{
    return big(s, v) ? SYN_TABLE - SYN_TAB_BASE[slot_of(s)] / 2u : SMALL_N;
}

static int view_same(const fr_view_t *a, const fr_view_t *b)
{
    return a->x == b->x && a->y == b->y && a->zoom == b->zoom && a->morph == b->morph && a->morph2 == b->morph2 &&
           a->func == b->func && a->edge == b->edge && a->detail == b->detail;
}

static uint32_t x_step(const fr_view_t *w, uint32_t n)   /* one of n samples across the window, in Q32 */
{
    return (uint32_t)(f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT) * (F_Q32 / (float)n) + 0.5f);
}

static float *free_mip(int si, int o)    /* oscillator o's table buffer the render doesn't read (0: none yet) */
{
    int b;
    if (si)
        for (b = 0; b < NMIP_S; b++) {
            if (!syn_osc_uses(si, o, fz_mip_s[si - 1][o][b]))
                return fz_mip_s[si - 1][o][b];
        }
    else
        for (b = 0; b < NMIP; b++)
            if (!syn_osc_uses(si, o, fz_mip[o][b]))
                return fz_mip[o][b];
    return 0;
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
        float *dst = free_mip(si, o);
        if (!dst)
            return 0;
        copy_f(fz_raw, win_cache(s, v), n);
        mean = fr_finish(c, fz_raw, n, nm, wcols(s, v));   /* (the DC: taken off in the table) */
        syn_build_mip(dst, fz_raw, mean, SYN_TAB_BASE[si]);
        *syn_mip_tag(dst, SYN_TAB_BASE[si]) = osc_tag[si][o];
        syn_par[si].osc_noise[o] = fr_noise_segs(&c->v);   /* NOISE: played as fresh noise (a word: no tearing) */
        syn_set_osc(si, o, dst);         /* published: the next block plays it */
        return 1;
    }
    copy_f(fz_raw, win_cache(s, v), n);
    mean = fr_finish(c, fz_raw, n, nm, wcols(s, v));
    if (v == V_LFO || v == V_LFO2) {
        int k = v - V_LFO;
        float *t = fz_lfo[si][k][s->lfo_back[k]];
        copy_f(t, fz_raw, SYN_LFO_N);
        syn_set_lfo(si, k, t);
        s->lfo_back[k] ^= 1u;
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
        if (eng(si) == ENG_DRUMS) {      /* DRUMS: the GROOVE window: each track's steps, and the FRACTAL track's tone */
            float *t = fz_grv;
            int tr;
            for (tr = 0; tr < SYN_TRACKS; tr++)
                for (j = 0; j < steps && j < SYN_MAX_STEPS; j++) {
                    float u = ((float)j + 0.5f) / (float)steps + 0.125f * (float)tr;
                    int k = (int)((u - f_floor(u)) * (float)SMALL_N) & (int)(SMALL_N - 1u);
                    dr_gv[tr][j] = (int8_t)(int32_t)(f_clamp(fz_raw[k], -1.0f, 1.0f) * 127.0f);
                }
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
    n_full++;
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
    if (big(s, v) && !free_mip(slot_of(s), osc_of(v)))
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
        n_slide++;
        if (big(s, v)) {                 /* new(p) = old(p + k/n): the render glides across it (synth.h) */
            float *tg = &osc_tag[slot_of(s)][osc_of(v)];
            *tg += (float)k / (float)n;
            *tg -= f_floor(*tg);
        }
    } else {                             /* a re-finish: Y and EDGE only act in fr_finish */
        (*wctx(s, v)).v.y = g.y;
        (*wctx(s, v)).v.edge = g.edge;
        n_refin++;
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
    *w = s->view[v];
    s->xmod[v] = 0;
    if (!pv(s, P_MTX_ON))
        return;
    for (f = 0; f < NWF; f++)
        o[f] = mod_routed(s, P_WIN(V_PW[v], f)) ? mod_sum(s, P_WIN(V_PW[v], f)) : 0.0f;
    s->xmod[v] = (uint8_t)mod_routed(s, P_WIN(V_PW[v], WF_X));
    if (o[WF_FUNC] != 0.0f)
        w->func = (uint8_t)clampi(w->func + iround(o[WF_FUNC] * (float)(FR_NFUNC - 1)), 0, FR_NFUNC - 1);
    if (o[WF_EDGE] != 0.0f)
        w->edge = (uint8_t)clampi(w->edge + iround(o[WF_EDGE] * (float)(FR_NEDGE - 1)), 0, FR_NEDGE - 1);
    w->zoom = (int16_t)clampi(w->zoom + iround(o[WF_ZOOM] * 384.0f), 0, fr_zoom_max(w->func));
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
    for (i = 0; i < 2 * NHYB; i++) {     /* the oscillators (the edited slot's first): fast paths now; a full build,
                                            one at a time */
        int si = hyb(ed_slot) ? (ed_slot + i / 2) % NHYB : i / 2, ov = i & 1 ? V_OSC2 : V_OSC;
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
/* The pages: a ring of 31 that SELECT steps through, forward or back (docs/PLAN-V2.md section 3.1); a page button
 * jumps to its group's first page, and steps through the group when pressed again. K1..K4 always edit the page's
 * four footer values. Controls that later phases build show "--" (C_SOON). */
enum { PG_HOME, PG_SAVE, PG_ARP, PG_ARP_SET, PG_SEQ, PG_SEQ_SET, PG_REC, PG_FX1, PG_FX2, PG_FX3, PG_MTX, PG_ENV1,
       PG_ENV2, PG_LFO1, PG_LFO1_SET, PG_LFO2, PG_LFO2_SET, PG_EDIT1, PG_EDIT2, PG_EDIT3, PG_EDIT4, PG_MIX,
       PG_LAYER, PG_TUNE, PG_STR, PG_BODY, PG_STRUM, PG_ATTR, PG_ORBIT,   /* (Appendix F: slots 1-3's layers) */
       PG_GLO1, PG_GLO2, NPAGE };
/* a control: >= 0 a registry value; < 0 one of these */
enum { C_NONE = -1, C_SOON = -2,         /* C_SOON: built in a later phase; its name is the page's soon[] */
       C_ZOOM = -3, C_X = -4, C_Y = -5, C_FUNC = -6, C_MORPH = -7, C_DETAIL = -8, C_EDGE = -9, C_MORPH2 = -10,
       C_THEME = -11,                    /* the edited slot's colour (section 8.1) */
       C_SV_SLOT = -12, C_SV_CUR = -13, C_SV_LET = -14, C_SV_SPC = -15,   /* the SAVE page (section 5.4) */
       C_MROW = -16, C_MSRC = -17, C_MDST = -18, C_MDEP = -19,            /* the MATRIX page (section 7.1) */
       C_RSTEP = -20, C_RNOTE = -21,                                      /* the REC page (section 6.10) */
       C_TRACK = -22, C_DVAL = -23 };                                     /* DRUMS: the track; a step's value */
#define IS_WIN(c) ((c) <= C_ZOOM && (c) >= C_MORPH2)
#define IS_SV(c) ((c) <= C_SV_SLOT && (c) >= C_SV_SPC)
#define IS_MTX(c) ((c) <= C_MROW && (c) >= C_MDEP)
#define IS_REC(c) ((c) == C_RSTEP || (c) == C_RNOTE)
#define IS_DRM(c) ((c) == C_TRACK || (c) == C_DVAL)
#define V_CTX (-2)                       /* a page's window: the one the EDIT pages were opened for */
#define WAVE4 {C_ZOOM, C_X, C_Y, C_FUNC}
typedef struct {
    const char *title, *sub;             /* the header's second row; sub 0: the window's function */
    uint8_t button;                      /* the button whose group it is in */
    int8_t view;                         /* the window it shows: V_*, V_CTX, or -1 */
    int16_t ctl[4];                      /* K1..K4 */
    const char *soon[4];                 /* the names of its C_SOON controls */
} page_t;
static const page_t PG[NPAGE] = {
    [PG_HOME] = {"HOME", 0, B_HOME, -1, {P_LEVEL, P_PAN, P_OCT, P_GLIDE}, {0}},
    [PG_SAVE] = {"SAVE", "PRESET", B_SAVE, -1, {C_SV_SLOT, C_SV_CUR, C_SV_LET, C_SV_SPC}, {0}},
    [PG_ARP] = {"ARP", 0, B_ARP, V_ARP, WAVE4, {0}},
    [PG_ARP_SET] = {"ARP", "SETTINGS", B_ARP, V_ARP, {P_ADIV, P_AGATE, P_ASTEPS, P_AORDER}, {0}},
    [PG_SEQ] = {"SEQ", 0, B_SEQ, V_SEQ, WAVE4, {0}},
    [PG_SEQ_SET] = {"SEQ", "SETTINGS", B_SEQ, V_SEQ, {P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS}, {0}},
    [PG_REC] = {"REC", "RECORD", B_REC, V_SEQ, {C_RSTEP, C_RNOTE, P_SGATE, P_SKEYS}, {0}},
    [PG_FX1] = {"FX1", "FILTER", B_FX, -1, {P_CUT, P_RES, P_DRIVE, P_FTYPE}, {0}},
    [PG_FX2] = {"FX2", "DELAY", B_FX, -1, {P_DTIME, P_DFB, P_DMIX, P_DSYNC}, {0}},
    [PG_FX3] = {"FX3", "CHORUS", B_FX, -1, {P_CTYPE, P_CRATE, P_CDEPTH, P_CMIX}, {0}},
    [PG_MTX] = {"MATRIX", "MODULATION", B_SEL, -1, {C_MROW, C_MSRC, C_MDST, C_MDEP}, {0}},
    [PG_ENV1] = {"ENV1", "AMP", B_ENV, -1, {P_ATK, P_DEC, P_SUS, P_REL}, {0}},
    [PG_ENV2] = {"ENV2", "MOD", B_ENV, -1, {P_E2A, P_E2D, P_E2S, P_E2R}, {0}},
    [PG_LFO1] = {"LFO1", 0, B_LFO, V_LFO, WAVE4, {0}},
    [PG_LFO1_SET] = {"LFO1", "SETTINGS", B_LFO, V_LFO, {P_LRATE, P_LSYNC, P_LRETRIG, P_LPHASE}, {0}},
    [PG_LFO2] = {"LFO2", 0, B_LFO, V_LFO2, WAVE4, {0}},
    [PG_LFO2_SET] = {"LFO2", "SETTINGS", B_LFO, V_LFO2, {P_L2RATE, P_L2SYNC, P_L2RETRIG, P_L2PHASE}, {0}},
    [PG_EDIT1] = {"EDIT1", 0, B_EDIT, V_CTX, {C_ZOOM, C_X, C_Y, C_DETAIL}, {0}},
    [PG_EDIT2] = {"EDIT2", 0, B_EDIT, V_CTX, {C_MORPH, C_MORPH2, C_EDGE, C_FUNC}, {0}},
    [PG_EDIT3] = {"EDIT3", 0, B_EDIT, V_OSC2, {C_ZOOM, C_X, C_Y, C_DETAIL}, {0}},
    [PG_EDIT4] = {"EDIT4", 0, B_EDIT, V_OSC2, {C_MORPH, C_MORPH2, C_EDGE, C_FUNC}, {0}},
    [PG_MIX] = {"MIX", "OSC1 + OSC2", B_EDIT, -1, {P_OMIX, P_OMODE, P_O2SEMI, P_O2DET}, {0}},
    /* Appendix F: the string and the attractor, layers of every voice beside the oscillators */
    [PG_LAYER] = {"EDIT6", "LAYERS", B_EDIT, -1, {P_LFRAC, P_LSTR, P_LCHA, P_FEED}, {0}},
    [PG_TUNE] = {"EDIT7", "TUNE", B_EDIT, -1, {P_STRSEMI, P_CHASEMI, P_SNOISE, P_SEXC}, {0}},
    [PG_STR] = {"EDIT8", "STRING", B_EDIT, -1, {P_SDECAY, P_SDAMP, P_SPOS, P_SSTIFF}, {0}},
    [PG_BODY] = {"EDIT9", "BODY", B_EDIT, -1, {P_SBOW, P_SBODY, P_SSIZE, P_SSPREAD}, {0}},
    [PG_STRUM] = {"EDIT10", "STRUM", B_EDIT, -1, {P_STRUM, P_STROKE, P_SCHORD, P_SRING}, {0}},
    [PG_ATTR] = {"EDIT11", "ATTRACTOR", B_EDIT, -1, {P_CSYS, P_CCHAOS, P_CSHAPE, P_CVIEW}, {0}},
    [PG_ORBIT] = {"EDIT12", "ORBIT", B_EDIT, -1, {P_CLOCK, P_CSYNC, P_CFOLD, P_CDRIFT}, {0}},
    [PG_GLO1] = {"GLO1", "GLOBAL", B_GLO, -1, {P_SCALE, P_ROOT, P_TEMPO, P_LATCH}, {0}},
    [PG_GLO2] = {"GLO2", "GLOBAL", B_GLO, -1, {P_SWING, P_VOICES, P_KLOCK, C_THEME}, {0}},
};
/* DRUMS' own pages (section 8.6): the kit (each track's values: TRACK picks it, as the last pad played does), the
 * sequencer's grid over the GROOVE window, its settings, and REC (a step of the track) */
static const page_t PG_DRM[7] = {
    {"EDIT1", "KIT", B_EDIT, -1, {C_TRACK, P_DTUNE0, P_DDEC0, P_DTONE0}, {0}},
    {"EDIT2", "MIX", B_EDIT, -1, {C_TRACK, P_DLEV0, P_DPAN0, P_DDRV0}, {0}},
    {"EDIT3", "SHAPE", B_EDIT, -1, {C_TRACK, P_DSWP0, P_DBEND0, P_DSNAP0}, {0}},   /* (Appendix F) */
    {"EDIT4", "COLOR", B_EDIT, -1, {C_TRACK, P_DNOIS0, P_DATK0, P_DVEL0}, {0}},
    {"SEQ", "GROOVE", B_SEQ, V_SEQ, WAVE4, {0}},
    {"SEQ", "SETTINGS", B_SEQ, V_SEQ, {P_SSTEPS, P_SDIV, P_DFUNC0, P_DDENS0}, {0}},
    {"REC", "RECORD", B_REC, V_SEQ, {C_TRACK, C_RSTEP, C_DVAL, P_DROT0}, {0}},
};
static const page_t *pgp(int p);         /* page p as the edited slot's engine has it */
/* the button groups, in ring order */
static const struct { uint8_t button, first, n; } GROUP[] = {
    {B_HOME, PG_HOME, 1}, {B_SAVE, PG_SAVE, 1}, {B_ARP, PG_ARP, 2}, {B_SEQ, PG_SEQ, 2}, {B_REC, PG_REC, 1},
    {B_FX, PG_FX1, 3}, {B_SEL, PG_MTX, 1}, {B_ENV, PG_ENV1, 2}, {B_LFO, PG_LFO1, 4}, {B_EDIT, PG_EDIT1, 12},
    {B_GLO, PG_GLO1, 2},
};
#define NGROUP ((int)(sizeof GROUP / sizeof GROUP[0]))
static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                       "PLAY", "REC", "OCT-", "OCT+"};
static const char *const VIEW_NAME[NVIEW] = {"OSC1", "LFO1", "LFO2", "ARP", "SEQ", "OSC2"};
static const char *view_name(int v) { return VIEW_NAME[v]; }
static const char *const SRC_NAME[NMS] = {"OFF", "ENV1", "ENV2", "LFO1", "LFO2", "ARP", "SEQ1", "SEQ2", "VEL", "KEY",
                                          "PRESS", "RAND"};

#define LONG_MS 500u                     /* a button held this long: its long press (fires once, while held) */
#define SHOW_MS 1500u                    /* a turned value, large in the header */
#define LIT_MS 400u                      /* a turned value's footer cell, bright */
#define PRE_LOAD_MS 300u                 /* PRESET: the preset loads this long after the last detent */
#define WARN_MS 2000u                    /* PRESET on an edited slot: a turn within this of the warning goes ahead */
#define UNDO_MS 3000u                    /* RANDOMIZE: a long EDIT within this undoes it */
#define REC_LATE 0.6f                    /* a key played this far into a step records on the next one */
#define SCOPE_N 1024u                    /* the scope's tap: the last samples of the mix (23 ms) */
#define SCOPE_Y 46                       /* the scope's top row in the main area, its height */
#define SCOPE_H 112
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
    uint8_t sounding;                    /* bit s: slot s has a note on (the header's dots) */
    uint32_t last_anim;
    int32_t last_arp, last_seq, last_play;
    uint8_t pre_pending;                 /* PRESET turned: pre_target loads PRE_LOAD_MS after pre_at */
    uint8_t pre_target;
    uint32_t pre_at, warn_until;
    uint8_t sv_slot, sv_cur;             /* the SAVE page: the preset written to (1..64), the cursor (0..17) */
    char sv_name[PRE_NAME + 1];          /* ... and the name, padded with spaces */
    uint32_t rnd_at;                     /* RANDOMIZE's time (0: no undo) */
    uint8_t mini[64 * 40];               /* a 2-D function's overview, for the minimap */
    int16_t mini_func, mini_morph, mini_morph2;
    uint8_t mrow;                        /* the MATRIX page's row (0..7) */
    uint8_t press;                       /* the held keys' pressure, as last sent (EV_PRESS) */
    uint32_t last_mod;                   /* the footer's modulation bars: last drawn */
    uint8_t rec_cur;                     /* the REC page's cursor: the step a key or NOTE writes (0..31) */
    uint8_t dtrack;                      /* DRUMS: the track the kit and REC pages edit (the last pad played) */
    uint8_t rec_at[NKEYS];               /* a key recorded in real time: its step + 1 (0: none), for SUSTAIN at its release */
    uint8_t rec_from[NKEYS];             /* ... and the step playing when it was pressed */
    int32_t last_held;                   /* the ARP's pool as last drawn: its size and notes, hashed */
    int16_t scope_y[240];                /* the scope's trace as last drawn: each column's centre row */
    uint8_t scope_trig;                  /* the last trace stood on a note's period (0: free running) */
    int16_t scope_diff;                  /* how far the trace moved since the frame before (tenths of a row) */
    float scope_pk;                      /* the trace's scale: the recent peak (full scale 1) */
} fu;
static int16_t scope_buf[SCOPE_N];       /* the tap: (L + R) / 2 at 16 bits, written by the render */
static volatile uint32_t scope_w;        /* samples written to it so far (the render's only; the screen reads) */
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

static void theme_step(int s, int d)     /* the next colour no other slot has */
{
    int t = slot_theme(s), step = d < 0 ? -1 : 1, n = d < 0 ? -d : d, tries;
    while (n--)
        for (tries = 0; tries < NTHEME; tries++) {
            t = (t + step + NTHEME) % NTHEME;
            if (!theme_used(t, s))
                break;
        }
    if (s == 0)
        glob[P_THEME] = (int16_t)t;
    else
        theme_x[s] = (uint8_t)t;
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

/* ------------------------------------------------------------- controls */
static int page_view(int p)              /* the window page p shows (-1: none) */
{
    int v = pgp(p)->view;
    return v == V_CTX ? fu.edit_view : v;
}

static int in_group(int p, int b)        /* page p is in button b's group */
{
    return pgp(p)->button == b;
}

static int ctl_param(int c)              /* the parameter a control edits now (RATE and TIME follow SYNC; a DRUMS kind:
                                            the track's) */
{
    if (P_IS_DRUM(c) && P_DTRACK(c) == 0)
        return c + fu.dtrack;
    if (c == P_LRATE && pv(ES, P_LSYNC))
        return P_LDIV;
    if (c == P_L2RATE && pv(ES, P_L2SYNC))
        return P_L2DIV;
    if (c == P_DTIME && pv(ES, P_DSYNC))
        return P_DDIV;
    return c;
}

/* the matrix's destinations (section 7.3): every registry value it may move, grouped in page order; a synced
 * division is moved through its RATE or TIME */
static uint8_t dst_list[NPARAM];         /* (8 bits: every modulated value's ID is below 256) */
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
    static const char *const ORDER[] = {"VOICE", "OSC", "OSC2", "MIX", "LAYERS", "TUNE", "STRING", "BODY", "ATTRACTOR",
                                        "ORBIT", "KICK", "SNARE", "CLAP", "C-HAT", "O-HAT", "TOM", "PERC", "FRACTAL",
                                        "LFO1", "LFO2", "ARP", "SEQ", "REC", "FX1", "FX2", "FX3", "ENV1", "ENV2",
                                        "HOME", "GLO1", "MATRIX"};
    int k, i;
    n_dst = 0;
    for (k = 0; k < (int)(sizeof ORDER / sizeof ORDER[0]); k++)
        for (i = 0; i < NPARAM; i++)
            if (REG[i].cls != MOD_NONE && t_eq(REG[i].page, ORDER[k]) && i != P_LDIV && i != P_L2DIV && i != P_DDIV &&
                par_in_eng(i, e))
                dst_list[n_dst++] = (uint8_t)i;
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
    if (IS_WIN(c) && v >= 0)
        return P_WIN(V_PW[v], WF[C_ZOOM - c]);
    return -1;
}

static const char *ctl_name(int i)
{
    int c = pgp(fu.page)->ctl[i];
    switch (c) {
    case C_ZOOM: return "ZOOM";
    case C_X: return "X";
    case C_Y: return "Y";
    case C_FUNC: return "FUNCTION";
    case C_MORPH:                        /* a basic shape's own names: WIDTH, SYNC, FOLD ... */
    case C_MORPH2: {
        int v = page_view(fu.page);
        const char *n = v >= 0 ? fr_morph_name(ES->view[v].func, c == C_MORPH2) : 0;
        return n ? n : c == C_MORPH ? "MORPH" : "MORPH2";
    }
    case C_DETAIL: return "DETAIL";
    case C_EDGE: return "EDGE";
    case C_THEME: return "THEME";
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
    return REG[ctl_param(c)].name;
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
    int c = pgp(fu.page)->ctl[i], v = page_view(fu.page);
    const fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    const pre_row_t *mr = &ES->mtx[fu.mrow];
    int is2d = w ? fr_is2d(w->func) : 0;
    o[0] = 0;
    if (IS_WIN(c) && !w)                 /* a window's control, and no window */
        return;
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
    case C_THEME:
        t_cat(o, THEME_NAME[slot_theme(ed_slot) % NTHEME]);
        break;
    case C_SV_SLOT:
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
    case C_SOON:
        t_cat(o, "--");
        break;
    case C_NONE:
        break;
    default: {
        int id = ctl_param(c);
        par_fmt(id, pv(ES, id), o);
        if (id == P_DDIV) {              /* longer than the delay holds: halved, and marked */
            int h;
            sync_time(ed_slot, pv(ES, id), (float)glob[P_TEMPO], &h);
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
static void view_changed(int v)          /* (the jobs see the new view next and take the cheapest path to it) */
{
    (void)v;
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

static void param_changed(int id)
{
    int s;
    if (REG[id].scope == SC_GLOBAL) {    /* the clock, the screen: the settings, not the preset; every slot */
        for (s = 0; s < NSLOTS; s++)
            slot_apply(&slot[s]);
        settings_touch();
    } else {
        slot_apply(ES);
        ES->dirty = 1;
    }
    fu.redraw |= RD_ALL;
    if (id == P_ASTEPS)
        ES->vdirty[V_ARP] = 1;
    if (id == P_SSTEPS || id == P_SRANGE || id == P_SDENS || id == P_SCALE || id == P_SCALE_ON)
        ES->vdirty[V_SEQ] = 1;
    if ((id == P_ARP_ON || id == P_LATCH) && !pv(ES, id))   /* the arpeggiator's held (or latched) notes go */
        synth_event(ed_slot, EV_ARP_CLEAR, 0, 0);
}

/* the SAVE page's name editor (section 5.4) */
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
        fu.sv_slot = (uint8_t)((fu.sv_slot - 1 + d % NPRESETS + NPRESETS) % NPRESETS + 1);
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
    case C_MSRC:
        r->src = (uint8_t)((r->src + (uint32_t)(d % NMS + NMS)) % NMS);
        break;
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
            : eng(ed_slot) == ENG_DRUMS && !syn_st[ed_slot].seq_playing ? "KEYS ARE THE STEPS"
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

/* key k on the DRUMS slot: keys 1-8 play the tracks (and pick the one edited); the keys above, the FRACTAL track at
 * their pitch. Armed with the transport running: the pads record in real time; stopped: the 16 keys from F3 are the
 * track's steps 1-16 (OCT+: 17-32), each press OFF, HIT, ACCENT, OFF */
static void drum_key(int k, int vel)
{
    int playing = syn_st[ed_slot].seq_playing, n = rec_steps();
    if (fu.rec_armed && !playing) {
        int i = k + (pv(ES, P_OCT) > 0 ? 16 : 0);
        if (k < 16 && i < n) {
            fu.rec_cur = (uint8_t)i;
            drum_step_set(fu.dtrack, i, (syn_drum[fu.dtrack][i] + 1) % 3);
        }
        return;
    }
    if (k < SYN_TRACKS) {
        fu.dtrack = (uint8_t)k;
        fu.redraw |= RD_ALL;
        synth_event(ed_slot, EV_NOTE_ON, SYN_TRACK_GM[k], vel);
        if (fu.rec_armed) {              /* real time: this step, or the next one late in it */
            int cur = syn_st[ed_slot].seq_step, i = cur < 0 ? 0 : syn_st[ed_slot].seq_pos < REC_LATE ? cur : (cur + 1) % n;
            if (cur >= 0 && i != cur)    /* it sounds now: the next step doesn't play it again */
                synth_event(ed_slot, EV_REC_SKIP, i + SYN_MAX_STEPS * (k + 1), 0);
            drum_step_set(k, i, vel > 100 ? 2 : 1);
        }
    } else {
        int note = clampi(53 + k + 12 * pv(ES, P_OCT), 0, 127);
        synth_event(ed_slot, EV_NOTE_ON, note, vel);
    }
}

static void turn(int i, int32_t d, int mult)   /* K1..K4: d detents at speed mult (1, 4 or 16) */
{
    int c = pgp(fu.page)->ctl[i], v = page_view(fu.page);
    int m16 = mult;
    fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    if (c == C_NONE)
        return;
    if (c == C_SOON) {
        app_say(ctl_name(i), "COMING IN V2");
        return;
    }
    if (c == C_THEME) {
        theme_step(ed_slot, d);
        palette_set((uint32_t)slot_theme(ed_slot));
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
    if (c >= 0) {                        /* a parameter */
        int id = ctl_param(c), x = par_step(id, pv(ES, id), d, mult);
        if (x != pv(ES, id)) {
            pset(ES, id, x);
            param_changed(id);
        }
        return;
    }
    if (!w)
        return;
    /* a window (section 6.11): a slow detent is the finest step, a fast spin 16 of them */
    switch (c) {
    case C_ZOOM:                         /* 1/16 octave */
        w->zoom = (int16_t)clampi(w->zoom + d * m16, 0, fr_zoom_max(w->func));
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
            int n = FR_NFUNC + 1, f = pv(ES, P_SSRC) ? FR_NFUNC : (int)w->func;
            f = (int)((f + d % n + n) % n);
            pset(ES, P_SSRC, f == FR_NFUNC);
            param_changed(P_SSRC);
            if (f == FR_NFUNC || f == (int)w->func)
                break;
            fr_defaults(w, f);
        } else {
            fr_defaults(w, (int)((w->func + (uint32_t)(d % FR_NFUNC + FR_NFUNC)) % FR_NFUNC));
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
}

static int is_edit(int p) { return p >= PG_EDIT1 && p <= PG_ORBIT; }   /* the EDIT group */
static int win_page(int p)               /* an LFO, ARP or SEQ page: a long EDIT edits its window */
{
    return pgp(p)->view >= V_LFO && pgp(p)->view <= V_SEQ;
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
 * and EDIT2 a window's when a long EDIT opened them), no ARP and no ENV pages (its SEQ, SEQ SET and REC are its own) */
static int pg_ok(int p)
{
    int e = eng(ed_slot);
    if (e == ENG_FRACTAL)
        return 1;
    if (is_edit(p))
        return p <= PG_EDIT4 && (p <= PG_EDIT2 || fu.edit_view == V_OSC);
    if (e == ENG_DRUMS && (p == PG_ARP || p == PG_ARP_SET || p == PG_ENV1 || p == PG_ENV2))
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
    if (is_edit(p) && (!is_edit(fu.page) || p > PG_EDIT2))   /* reached any way but a long EDIT: OSC1 */
        fu.edit_view = V_OSC;
    if (p == PG_SAVE && fu.page != PG_SAVE)
        sv_init();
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

/* EDIT: the oscillators' pages, EDIT1 .. MIX in turn (from any other page: EDIT1, OSC1). A long EDIT on an LFO, ARP
 * or SEQ page opens EDIT1/EDIT2 for that page's window instead (EDIT then turns between those two) */
static void edit_button(void)
{
    if (is_edit(fu.page) && fu.edit_view != V_OSC && fu.page <= PG_EDIT2) {
        fu.page = fu.page == PG_EDIT1 ? PG_EDIT2 : PG_EDIT1;   /* (go_page would go back to OSC1) */
        fu.shown = -1;
        fu.redraw |= RD_ALL;
        return;
    }
    if (is_edit(fu.page))
        go_page(ring_step(fu.page, 1) > fu.page && is_edit(ring_step(fu.page, 1)) ? ring_step(fu.page, 1) : PG_EDIT1);
    else
        go_page(PG_EDIT1);
}

static void edit_window(void)            /* a long EDIT on a window page: EDIT1 for its window */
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
    if (o < -3 || o > 3)
        return;
    pset(ES, P_OCT, o);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
    t_int(t, o);
    if (o > 0) {
        char u[8] = "+";
        t_cat(u, t);
        app_say("OCTAVE", u);
    } else {
        app_say("OCTAVE", t);
    }
}

static void slot_loaded(int si)          /* a slot's working copy replaced: into the engine, the windows again */
{
    if (si == 0 && migrated) {           /* slot 1's old sound is gone: the settings may replace FRC1 now */
        migrated = 0;
        settings_touch();
    }
    slot_apply(&slot[si]);
    synth_event(si, EV_ARP_CLEAR, 0, 0);
    fu.rnd_at = 0;
    fu.redraw |= RD_ALL;
}

static int preset_write(int si, int n)   /* slot si's working copy into its preset n: one bank rewritten */
{
    int b = (n - 1) / PRE_PER_BANK;
    if (bu_held)
        return -1;
    slot_to_pre(&slot[si], &pre_tmp);
    bank_read(si, b);
    BK->p[(n - 1) % PRE_PER_BANK] = pre_tmp;
    if (bank_write(si, b) != 0)
        return -1;
    names_from_bank(si, b);
    slot[si].preset = (uint8_t)n;
    slot[si].dirty = 0;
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
    } else {
        app_say("SAVE", bu_held ? "BUSY: BACKUP" : "FAILED");
    }
    fu.redraw |= RD_ALL;
}

static void save(void) { save_to(ES->preset, 0); }   /* quick save (long SAVE): over the slot's own preset */

static void randomize(void)              /* long EDIT on the EDIT pages (section 6.12): the sound; within 3 s: undo */
{
    uint32_t now = plat_ms();
    if (fu.rnd_at && now - fu.rnd_at < UNDO_MS && undo_slot == ed_slot) {
        pre_to_slot(&pre_undo, ES);
        ES->dirty = undo_dirty;
        slot_loaded(ed_slot);
        app_say("RANDOMIZE", "UNDONE");
        return;
    }
    slot_to_pre(ES, &pre_undo);
    undo_dirty = ES->dirty;
    undo_slot = ed_slot;
    pre_tmp = pre_undo;
#ifndef PLAT_HOST
    rng_state ^= plat_ticks24();         /* every press a new sound (the harness: the same draws every run) */
#endif
    if (!rng_state)
        rng_state = 0x2545F491u;
    pre_randomize(&pre_tmp, &rng_state, 1);   /* the sound alone: the ARP, SEQ and REC stay */
    pre_to_slot(&pre_tmp, ES);
    ES->dirty = 1;
    slot_loaded(ed_slot);
    fu.rnd_at = now ? now : 1;
    app_say("RANDOMIZED", "HOLD EDIT: UNDO");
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

static void transport(void)              /* PLAY: the one transport, every slot */
{
    int s, run = !syn_st[ed_slot].seq_playing;
    for (s = 0; s < NSLOTS; s++)
        synth_event(s, run ? EV_SEQ_PLAY : EV_SEQ_STOP, 0, 0);
    if (!run)
        app_say("STOP", "");
    else
        app_say("PLAY", pv(ES, P_SEQ_ON) ? "" : "SEQ IS OFF: HOLD SEQ");
}

static void toggle(int id)               /* a long press: an on/off value */
{
    int on = !pv(ES, id);
    pset(ES, id, on);
    param_changed(id);
    app_say(REG[id].name, on ? "ON" : id == P_FLT_ON ? "BYPASS" : "OFF");
}

static void long_press(int b)
{
    int s, p = fu.page;
    switch (b) {
    case B_HOME:                         /* everything quiet: every slot's notes off, the transport stopped */
        for (s = 0; s < NSLOTS; s++) {
            synth_event(s, EV_ALL_OFF, 0, 0);
            synth_event(s, EV_SEQ_STOP, 0, 0);
        }
        app_say("ALL NOTES OFF", "");
        break;
    case B_SAVE: save(); break;          /* quick save */
    case B_ARP: toggle(P_ARP_ON); break;
    case B_SEQ: toggle(P_SEQ_ON); break;
    case B_REC: rec_clear(); break;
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
    case B_SEL: toggle(P_MTX_ON); break;
    case B_ENV: toggle(P_ENV2_ON); break;
    case B_LFO: toggle(p == PG_LFO2 || p == PG_LFO2_SET ? P_LFO2_ON : P_LFO1_ON); break;
    case B_GLO: toggle(P_SCALE_ON); break;
    case B_EDIT:                         /* (only on the EDIT and window pages: has_long) */
        if (win_page(p))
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
        if (fu.page == PG_SAVE)
            save_to(fu.sv_slot, fu.sv_name);
        else
            go_page(PG_SAVE);
        break;
    case B_REC: rec_arm(); break;
    case B_EDIT: edit_button(); break;
    default: group_button(b); break;
    }
}

static int acts_on_press(int b) { return b == B_PLAY || b == B_OCTDN || b == B_OCTUP; }
static int has_long(int b) { return !acts_on_press(b) && (b != B_EDIT || is_edit(fu.page) || win_page(fu.page)); }

static void press_now(int b)
{
    if (b == B_PLAY)
        transport();
    else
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

static void input(void)
{
    uint32_t btn = plat_buttons(), keys, k, now = plat_ms();
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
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
            if (acts_on_press((int)k))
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
        mult = enc_speed((int)k, d, now);
        if (k == EN_SELECT) {            /* the ring, one page a detent */
            go_page(ring_step(fu.page, d));
        } else if (k == EN_ALGO) {       /* the edited slot: its engine, colour, pages and destinations */
            char t[24] = "SLOT ", u[8];
            ed_slot = (uint8_t)((ed_slot + (d % NSLOTS) + NSLOTS) % NSLOTS);
            palette_set((uint32_t)slot_theme(ed_slot));
            dst_init(eng(ed_slot));
            if (!pg_ok(fu.page))
                go_page(PG_HOME);
            fu.mrow = 0;
            t_int(u, ed_slot + 1);
            t_cat(t, u);
            app_say(t, SYN_ENGINE_NAME[eng(ed_slot)]);
            fu.pre_pending = 0;
            settings_touch();
            fu.redraw |= RD_ALL;
        } else if (k == EN_PRESET) {
            preset_turn(d, now);
        } else {
            int i = (int)(k - EN_K1);
            turn(i, d, mult);
            fu.turned_at[i] = now;
            if (pgp(fu.page)->ctl[i] != C_SOON) {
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
    if (pv(ES, P_SEQ_ON))
        dim |= 1u << B_SEQ;
    if (pv(ES, P_FLT_ON) || pv(ES, P_DLY_ON) || pv(ES, P_CHO_ON))
        dim |= 1u << B_FX;
    if (pv(ES, P_MTX_ON))
        dim |= 1u << B_SEL;
    if (pv(ES, P_LFO1_ON) || pv(ES, P_LFO2_ON))
        dim |= 1u << B_LFO;
    if (pv(ES, P_SCALE_ON))
        dim |= 1u << B_GLO;
    if (pv(ES, P_ENV2_ON))
        dim |= 1u << B_ENV;
    if (eng(ed_slot) == ENG_DRUMS) {     /* DRUMS: armed, the track's steps (lit an accent, half a hit, the playhead
                                            lit); else the pads as their tracks sound, the edited one half */
        int n = rec_steps(), page = pv(ES, P_OCT) > 0 ? 16 : 0, cur = syn_st[ed_slot].seq_step;
        keys &= ~0xFFFFu;
        for (k = 0; k < 16u; k++) {
            int i = (int)k + page;
            if (fu.rec_armed) {
                if (i >= n)
                    continue;
                if (syn_drum[fu.dtrack][i] == 2 || (syn_st[ed_slot].seq_playing && cur == i))
                    keys |= 1u << k;
                else if (syn_drum[fu.dtrack][i] == 1)
                    mid |= 1u << k;
            } else if (k < SYN_TRACKS) {
                if (syn_dst.lvl[k] > 0.05f || (fu.keys >> k & 1u))
                    keys |= 1u << k;
                else if (k == fu.dtrack)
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
    if (v == V_LFO || v == V_LFO2) {     /* the LFO's position on its curve */
        int k = v - V_LFO;
        int32_t x = (int32_t)(syn_st[ed_slot].lfo_phase[k] * 240.0f);
        int32_t y = wy((int32_t)(syn_st[ed_slot].lfo_val[k] * 127.0f), mid, amp);
        vline_dotted(x, mid - amp, mid + amp, 2, C_GRAY);
        cv_rect(x - 2, y - 2, 5, 5, C_WHITE);
    }
    if (is2d)
        draw_minimap(v);
    if (is_osc(v) && job.busy && job.slot == ed_slot && job.view == v)   /* evaluating: how far */
        cv_rect(0, h - 2, (int32_t)(job.pos * 240u / win_n(ES, v)), 2, C_AMB);
}

static float col_at(const fr_cols_t *cl, float t)   /* a window's value at t (0..1 of its width), -1..1 */
{
    int32_t c = (int32_t)((t - (float)(int32_t)t) * (float)FR_COLS);
    c = c < 0 ? 0 : c >= FR_COLS ? FR_COLS - 1 : c;
    return (float)(cl->lo[c] + cl->hi[c]) * (0.5f / 127.0f);
}

/* MIX: the two windows small, and below one period of OSC1 with OSC2 added as the voice adds it (synth.c:
 * MIX crossfades, RING multiplies, PM bends OSC1's phase), OSC2 at its pitch; the mix as the matrix has it now */
static void draw_mix(void)
{
    const fr_cols_t *a = wcols(ES, V_OSC), *b = wcols(ES, V_OSC2);
    const int32_t ty = 31, th = 12, mid = 106, amp = 44;
    int mode = pv(ES, P_OMODE);
    float m = (float)pv(ES, P_OMIX) * 0.01f, r = f_exp2((float)pv(ES, P_O2SEMI) * (1.0f / 12.0f));
    int32_t c, py = 0;
    char t[24];
    if (mod_routed(ES, P_OMIX))
        m = f_clamp(m + mod_sum(ES, P_OMIX), 0.0f, 1.0f);
    t[0] = 0;
    t_cat(t, "OSC1 ");
    t_cat(t, FR_SHORT[ES->view[V_OSC].func]);
    cv_text(4, 0, &FONT_XS, t, C_GRAY);
    t[0] = 0;
    t_cat(t, "OSC2 ");
    t_cat(t, FR_SHORT[ES->view[V_OSC2].func]);
    cv_text(124, 0, &FONT_XS, t, m > 0.0005f ? C_GRAY : C_DIM);
    {                                    /* the windows, small, joined up */
        int32_t pa = 0, pb = 0;
        for (c = 0; c < 112; c++) {
            int32_t ya = ty - (int32_t)(col_at(a, (float)c / 112.0f) * (float)th);
            int32_t yb = ty - (int32_t)(col_at(b, (float)c / 112.0f) * (float)th);
            if (c) {
                cv_line(4 + c - 1, pa, 4 + c, ya, C_WHITE);
                cv_line(124 + c - 1, pb, 124 + c, yb, m > 0.0005f ? C_WHITE : C_DIM);
            }
            pa = ya;
            pb = yb;
        }
    }
    cv_rect(0, 50, 240, 1, C_LINE);
    hline_dotted(mid, 3, C_DIM);
    cv_rect(0, mid - amp - 1, 240, 1, C_LINE);
    cv_rect(0, mid + amp + 1, 240, 1, C_LINE);
    for (c = 0; c < 240; c++) {          /* the voice's wave: one period of OSC1 */
        float ph = (float)c / 240.0f, s2 = col_at(b, ph * r), s1, y;
        int32_t yy;
        if (mode == OM_PM)
            s1 = col_at(a, ph + m * 0.7f * s2 + 4.0f);
        else
            s1 = col_at(a, ph);
        y = mode == OM_RING ? s1 * (1.0f - m + m * s2) : mode == OM_MIX ? s1 + m * (s2 - s1) : s1;
        yy = mid - (int32_t)(f_clamp(y, -1.0f, 1.0f) * (float)amp);
        if (c)
            cv_line(c - 1, py, c, yy, C_HI);
        py = yy;
    }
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

static int32_t pct(float f) { return (int32_t)(f * 100.0f + 0.5f); }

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
    case PG_SEQ: case PG_SEQ_SET: return P_SEQ_ON;
    case PG_FX1: return P_FLT_ON;
    case PG_FX2: return P_DLY_ON;
    case PG_FX3: return P_CHO_ON;
    case PG_MTX: return P_MTX_ON;
    case PG_ENV2: return P_ENV2_ON;
    case PG_LFO1: case PG_LFO1_SET: return P_LFO1_ON;
    case PG_LFO2: case PG_LFO2_SET: return P_LFO2_ON;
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

/* The scope (section 6.8): the tap's last SCOPE_N samples. With a note sounding in the edited slot, 2 of its periods
 * from a rising zero crossing (the steepest in the last period that leaves room for them), so a held note stands
 * still; otherwise 10 ms, free running. A min/max line per column, scaled to the recent peak. */
static void draw_scope(int32_t top, int32_t h)
{
    static int16_t b[SCOPE_N];           /* (static: the second half draws the first's copy, main_halves) */
    static uint32_t start;
    static float span;
    volatile syn_status_t *st = &syn_st[ed_slot];
    const int32_t mid = top + h / 2, amp = h / 2 - 2;
    uint32_t w = scope_w, i, sounding = st->notes[0] | st->notes[1] | st->notes[2] | st->notes[3];
    float pk = 0.0f, g;
    int note = st->last_note, x, moved = 0;
    if (!cv_pass2) {
        for (i = 0; i < SCOPE_N; i++)    /* oldest first */
            b[i] = scope_buf[(w + i) & (SCOPE_N - 1u)];
        start = SCOPE_N - 441u;
        span = 441.0f;
        fu.scope_trig = 0;
    }
    if (!cv_pass2 && sounding && note >= 0) {
        float per = SYN_SR / (440.0f * f_exp2((float)(note - 69) * (1.0f / 12.0f)));
        float sp = per * 2.0f > (float)(SCOPE_N - 8u) ? per : per * 2.0f;
        if (per >= 8.0f && sp <= (float)(SCOPE_N - 8u)) {
            int32_t last = (int32_t)(SCOPE_N - 4u) - (int32_t)sp, first = last - (int32_t)per, k, best = -1, slope = 0;
            for (k = last; k >= first && k >= 1; k--)
                if (b[k - 1] < 0 && b[k] >= 0 && b[k + 3] - b[k - 1] > slope) {
                    slope = b[k + 3] - b[k - 1];
                    best = k;
                }
            if (best >= 0) {
                start = (uint32_t)best;
                span = sp;
                fu.scope_trig = 1;
            }
        }
    }
    for (i = start; i < start + (uint32_t)span && i < SCOPE_N; i++) {
        float a = (float)(b[i] < 0 ? -b[i] : b[i]) * (1.0f / 32768.0f);
        pk = a > pk ? a : pk;
    }
    if (!cv_pass2)
        fu.scope_pk = pk > fu.scope_pk ? pk : fu.scope_pk * 0.95f + pk * 0.05f;
    g = (float)amp / ((fu.scope_pk > 1.0f / 64.0f ? fu.scope_pk : 1.0f / 64.0f) * 32768.0f);
    hline_dotted(mid, 3, C_DIM);
    for (x = 0; x < 240; x++) {
        uint32_t a = start + (uint32_t)((float)x * span * (1.0f / 240.0f));
        uint32_t e = start + (uint32_t)((float)(x + 1) * span * (1.0f / 240.0f));
        int32_t lo = 32767, hi = -32768, y0, y1;
        if (e >= SCOPE_N)
            e = SCOPE_N - 1u;
        for (i = a; i <= e; i++) {       /* (to the next column's first sample: the line joins) */
            lo = b[i] < lo ? b[i] : lo;
            hi = b[i] > hi ? b[i] : hi;
        }
        y0 = clampi(mid - (int32_t)((float)hi * g), top, top + h - 1);
        y1 = clampi(mid - (int32_t)((float)lo * g), top, top + h - 1);
        cv_rect(x, y0, 1, y1 - y0 + 1, C_HI);
        if (!cv_pass2) {
            moved += (y0 + y1) / 2 - fu.scope_y[x] < 0 ? fu.scope_y[x] - (y0 + y1) / 2 : (y0 + y1) / 2 - fu.scope_y[x];
            fu.scope_y[x] = (int16_t)((y0 + y1) / 2);
        }
    }
    if (!cv_pass2)
        fu.scope_diff = (int16_t)(moved * 10 / 240);
    {                                    /* what it shows */
        char t[16];
        t[0] = 0;
        if (fu.scope_trig)
            note_text(note, t);
        else
            t_cat(t, "10 MS");
        cv_text(236 - text_w(&FONT_XS, t), top, &FONT_XS, t, C_GRAY);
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
    x = cv_text(10, 6, &FONT_S, "TO", C_GRAY);
    u[0] = (char)('0' + fu.sv_slot / 10);
    u[1] = (char)('0' + fu.sv_slot % 10);
    u[2] = 0;
    cv_text(x + 6, 0, &FONT_M, u, C_AMB);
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
    float tm = sync ? sync_time(ed_slot, pd(ES, P_DDIV), (float)glob[P_TEMPO], &halved)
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

static void draw_matrix(void)            /* MATRIX: the 8 rows; the edited one lit; each row's amount now */
{
    int i, si = ed_slot, on = pv(ES, P_MTX_ON);
    char t[32], u[16];
    for (i = 0; i < PRE_ROWS; i++) {
        const pre_row_t *r = &ES->mtx[i];
        int32_t y = 3 + i * 19, x;
        int off = r->src == MS_OFF || r->src >= NMS, id = row_id(r);
        uint16_t c = off ? C_DIM : on ? C_WHITE : C_GRAY;
        if (i == fu.mrow)
            cv_rect(0, y - 2, 240, 18, C_LINE);
        t_int(t, i + 1);                 /* the large font where the row has room */
        cv_text(4, y - 1, &FONT_S, t, i == fu.mrow ? C_HI : C_GRAY);
        cv_text(18, y - 1, &FONT_S, off ? "OFF" : SRC_NAME[r->src], c);
        if (off)
            continue;
        cv_text(62, y - 1, &FONT_S, ">", C_GRAY);
        par_fmt(P_MD0, r->depth, u);
        cv_text(206 - text_w(&FONT_S, u), y - 1, &FONT_S, u, c);
        dst_label(id < NPARAM ? id : P_PITCH, t);
        {
            const felucca_font_t *f = 74 + text_w(&FONT_S, t) + 6 <= 206 - text_w(&FONT_S, u) ? &FONT_S : &FONT_XS;
            cv_text(74, f == &FONT_S ? y - 1 : y, f, t, c);
        }
        {                                /* the amount now: source x depth, from the centre */
            float a = f_clamp(syn_st[si].src[r->src] * syn_st[si].depth[i], -1.0f, 1.0f);
            int32_t len = (int32_t)(a * 14.0f);
            x = 222;
            cv_rect(x, y + 12, 1, 3, C_GRAY);
            if (len > 0)
                cv_rect(x, y + 5, len, 6, on ? C_HI : C_DIM);
            else if (len < 0)
                cv_rect(x + len, y + 5, -len, 6, on ? C_AMB : C_DIM);
        }
    }
}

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
    t_int(u, glob[P_TEMPO]);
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

static void draw_glo2(void)              /* GLO2: the CPU meter, large, and the slots' colours */
{
    char t[40], u[12];
    int i, s;
    int32_t x;
    cv_text(10, 6, &FONT_S, "AUDIO LOAD", C_GRAY);
    t_int(t, pct(cpu_avg));
    t_cat(t, "%");
    x = cv_text(10, 24, &FONT_L, t, C_HI);
    t[0] = 0;
    t_cat(t, "PEAK ");
    t_int(u, pct(cpu_peak));
    t_cat(t, u);
    t_cat(t, "%");
    cv_text(x + 14, 38, &FONT_S, t, C_WHITE);
    t[0] = 0;
    t_cat(t, "XRUNS ");                  /* audio blocks missed since the start; SHED: voices the render dropped */
    t_int(u, (int32_t)plat_xruns());
    t_cat(t, u);
    t_cat(t, "   SHED ");
    t_int(u, (int32_t)syn_info.overloads);
    t_cat(t, u);
    cv_text(10, 64, &FONT_XS, t, C_GRAY);
    cv_text(10, 96, &FONT_XS, "SLOT COLOURS", C_GRAY);
    for (i = 0; i < NTHEME; i++) {       /* each theme; the slots that have it numbered above */
        int32_t sx = 10 + i * 44;
        cv_rect(sx, 118, 40, 22, PALETTES[i].c[4]);
        if (i == slot_theme(ed_slot)) {
            cv_rect(sx - 2, 116, 44, 1, C_WHITE);
            cv_rect(sx - 2, 141, 44, 1, C_WHITE);
        }
        for (s = 0; s < NSLOTS; s++)
            if (slot_theme(s) == i) {
                t_int(u, s + 1);
                cv_text(sx + 16, 124, &FONT_XS, u, C_BLACK);
            }
    }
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
        uint16_t c = fu.sounding >> s & 1u ? PALETTES[slot_theme(s) % NTHEME].c[4] : s == ed_slot ? C_GRAY : C_DIM;
        cv_rect(xr - 4, 9, 4, 4, c);
        xr -= 7;
    }
    if (syn_st[ed_slot].seq_playing) {   /* a play triangle */
        for (i = 0; i < 5; i++)
            cv_rect(xr - 7 + i, 6 + i, 1, 10 - 2 * i, C_WHITE);
        xr -= 11;
    }
    t[0] = 0;
    t_cat(t, NOTE_NAME[pv(ES, P_ROOT)]);
    t_cat(t, " ");
    t_cat(t, SCALE_NAME[pv(ES, P_SCALE)]);
    t_cat(t, "  ");
    t_int(u, glob[P_TEMPO]);
    t_cat(t, u);
    w = text_w(&FONT_XS, t);
    cv_text(xr - w, 6, &FONT_XS, t, pv(ES, P_SCALE_ON) ? C_WHITE : C_GRAY);
    xr -= w + 8;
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
        x = cv_text(6, 20, &FONT_B, pgp(fu.page)->title, C_HI);
        if (is_edit(fu.page) && v >= 0) {
            x = cv_text(x + 8, 21, &FONT_S, view_name(v), C_WHITE);
            cv_text(x + 8, 21, &FONT_S, FR_NAME[ES->view[v].func], C_GRAY);
        } else if (fu.page == PG_REC && fu.rec_armed) {
            cv_rect(x + 8, 25, 8, 8, RGB(240, 60, 50));
            cv_text(x + 20, 21, &FONT_S, "ARMED", C_WHITE);
        } else if (fu.page == PG_HOME) {
            cv_text(x + 8, 21, &FONT_S, SYN_ENGINE_NAME[eng(ed_slot)], C_WHITE);
        } else if (eng(ed_slot) == ENG_DRUMS && ((fu.page >= PG_EDIT1 && fu.page <= PG_EDIT4) || fu.page == PG_SEQ_SET)) {
            cv_text(x + 8, 21, &FONT_S, SYN_TRACK_NAME[fu.dtrack], C_WHITE);
        } else if (pgp(fu.page)->sub) {
            cv_text(x + 8, 21, &FONT_S, pgp(fu.page)->sub, C_WHITE);
        } else if (v >= 0) {
            cv_text(x + 8, 21, &FONT_S, v == V_SEQ && pv(ES, P_SSRC) ? "RECORD" : FR_NAME[ES->view[v].func], C_WHITE);
        }
        if (fu.page == PG_GLO2) {        /* the CPU meter, while GLO2 is open */
            cpu_text(t);
            cv_text(236 - text_w(&FONT_XS, t), 22, &FONT_XS, t, C_AMB);
        }
    }
    cv_rect(0, TOP_H - 1, 240, 1, C_LINE);
    cv_blit(0, 0);
}

/* STRING's EDIT3: the newest voice's string between its bridges, as it moves (the render's snapshot, 30 times a
 * second), the pluck's POSITION; no voice: the string at rest */
static void draw_string(void)
{
    static float pk = 0.05f;             /* the drawing's scale: the recent peak */
    const int32_t x0 = 14, x1 = 226, mid = 62, amp = 46;
    static float y[SYN_SHAPE_N];         /* (the second half: the first's copy) */
    static int32_t on;
    float beta = 0.02f + 0.48f * (float)pv(ES, P_SPOS) * 0.01f, m = 0.0f;
    int32_t j, px = x0, py = mid;
    if (!cv_pass2)
        on = syn_shape.on;
    char t[40], u[16];
    cv_rect(x0 - 3, mid - 16, 3, 33, C_GRAY);   /* the bridges */
    cv_rect(x1 + 1, mid - 16, 3, 33, C_GRAY);
    hline_dotted(mid, 6, C_LINE);
    vline_dotted(x0 + (int32_t)(beta * (float)(x1 - x0)), mid - amp, mid + amp, 3, C_DIM);   /* POSITION */
    for (j = 0; j < SYN_SHAPE_N; j++) {
        if (!cv_pass2)
            y[j] = on ? syn_shape.y[j] : 0.0f;
        m = f_max(m, f_abs(y[j]));
    }
    if (!cv_pass2)                            /* (a quick rise, a slow fall: the string is seen dying away) */
        pk = f_max(m > pk ? m : pk * 0.9f + m * 0.1f, 0.02f);
    for (j = 0; j <= SYN_SHAPE_N; j++) {      /* (fixed at both ends: the line's period, wrapped) */
        float v = j < SYN_SHAPE_N ? y[j] : y[0];
        int32_t x = x0 + j * (x1 - x0) / SYN_SHAPE_N;
        int32_t yy = mid - (int32_t)(f_clamp(v / pk, -1.0f, 1.0f) * (float)amp);
        if (j)
            cv_line(px, py, x, yy, on ? C_HI : C_GRAY);
        px = x;
        py = yy;
    }
    t[0] = 0;
    if (on) {
        t_int(t, (int32_t)(SYN_SR / f_max(syn_shape.period, 1.0f) + 0.5f));
        t_cat(t, " HZ   ");
    } else {
        t_cat(t, "PLAY A KEY   ");
    }
    t_cat(t, "DECAY ");
    par_fmt(P_SDECAY, pv(ES, P_SDECAY), u);
    t_cat(t, u);
    cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
}

/* STRING's EDIT4: the body's response (its two resonances, from 40 Hz to 2.5 kHz), BOW and SPREAD */
static void draw_body(void)
{
    const int32_t top = 10, h = 96, base = top + h;
    float body = (float)pv(ES, P_SBODY) * 0.01f, f0 = 420.0f * f_exp2(-2.2f * (float)pv(ES, P_SSIZE) * 0.01f);
    int32_t x, py = base, sp = (int32_t)((float)pv(ES, P_SSPREAD) * 0.9f), k;
    char t[40], u[16];
    for (x = 0; x < 240; x++) {          /* 1 + 1.6 BODY (band-passes at f0 and 2.35 f0, unity peaks), in dB */
        float f = 40.0f * f_exp2((float)x * (6.0f / 240.0f)), g = 1.0f, db;
        int32_t y;
        for (k = 0; k < 2; k++) {
            float w = f / (k ? 2.35f * f0 : f0), a = 0.35f * w, d = (1.0f - w * w) * (1.0f - w * w) + a * a;
            g += 1.6f * body * (k ? 0.7f : 1.0f) * a * f_rsqrt(f_max(d, 1e-9f));
        }
        db = 20.0f * 0.30103f * f_log2(g);   /* 0 .. ~9 dB */
        y = base - (int32_t)(db * (float)h / 10.0f);
        y = y < top ? top : y;
        cv_rect(x, y, 1, base - y + 1, C_LINE);
        if (x)
            cv_line(x - 1, py, x, y, C_HI);
        py = y;
    }
    vline_dotted((int32_t)(f_log2(f0 / 40.0f) * 40.0f), top, base, 3, C_DIM);
    cv_rect(120 - sp, base + 14, 3, 9, C_WHITE);   /* SPREAD: the strings' places, left and right */
    cv_rect(120 + sp - 2, base + 14, 3, 9, C_WHITE);
    hline_dotted(base + 18, 4, C_LINE);
    t[0] = 0;
    t_cat(t, "AIR ");
    t_int(u, (int32_t)(f0 + 0.5f));
    t_cat(t, u);
    t_cat(t, " HZ   BOW ");
    par_fmt(P_SBOW, pv(ES, P_SBOW), u);
    t_cat(t, u);
    cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
}

/* EDIT10 STRUM: six strings and when the stroke reaches each (down: the lowest, drawn at the bottom, first), over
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

/* The attractor's pictures (docs/PLAN-V2.md section 8.5): EDIT11 the orbit (the edited slot's newest voice's, from
 * the render; no voice: a preview the main loop integrates into the same ring), EDIT12 the bifurcation picture: CHAOS
 * across, the orbit's peaks up, worked out a few columns a frame while the page is open */
#define BIF_ROWS 8
#define BIF_H 112                        /* the picture's rows */
static uint8_t fz_bif[240][BIF_ROWS] PLAT_POOL;   /* each column's last 8 peaks: p1 -1..2.25 as 0..254 (255: none) */
static struct {
    ch_v3 st;                            /* the preview's orbit */
    int16_t sys, chaos, shape, ok;       /* ... what it is for */
    ch_v3 bst;                           /* the bifurcation column being worked: the orbit, */
    float b1, b2, pk[BIF_ROWS];          /* ... its last two p1, the peaks seen (newest last) */
    int16_t bsys, bshape, bok, col;      /* the picture: what for; columns done */
    int16_t qlo, qhi;                    /* ... the lowest and highest peak in it (drawn to fit) */
    int32_t bn, npk;                     /* ... steps into the column, peaks seen */
} cz;

/* each CHAOS slot's seed (synth.h syn_cseed): where its notes start, on the attractor at a turn's start; worked out
 * here when SYSTEM, CHAOS or SHAPE change (40 ms apart at most): 64 turns from the start, 16 from the last seed */
static struct { int16_t sys, chaos, shape, ok; uint32_t at; } cseed_k[NSLOTS];
static void chaos_seed(int s, uint32_t now)
{
    const slot_t *sl = &slot[s];
    int sys = pv(sl, P_CSYS), ch = pv(sl, P_CCHAOS), sh = pv(sl, P_CSHAPE), n, i, spt, b = (syn_cseed_i[s] + 1) & 1;
    volatile syn_cseed_t *k = &syn_cseed[s][syn_cseed_i[s] & 1], *o = &syn_cseed[s][b];
    ch_sys_t c;
    ch_v3 st;
    float h, sum = 0.0f, prev, u, thr;
    if (cseed_k[s].ok && cseed_k[s].sys == sys && cseed_k[s].chaos == ch && cseed_k[s].shape == sh)
        return;
    if (cseed_k[s].ok && now - cseed_k[s].at < 40u)
        return;
    ch_setup(&c, sys, (float)ch * 0.001f, (float)sh * 0.01f);
    spt = 32 * ch_steps(&c, c.t0 * (1.0f / 32.0f), &h);
    n = k->ok && cseed_k[s].ok && cseed_k[s].sys == sys ? 16 : 64;
    if (n == 16)
        st.x = k->x, st.y = k->y, st.z = k->z;
    else
        st = ch_start(sys);
    for (i = 0; i < n * spt; i++) {      /* onto the attractor; u's mean over the last 8 turns */
        ch_rk2(&c, &st, h);
        if (i >= (n - 8) * spt)
            sum += ch_u(&c, st);
    }
    thr = sum / (float)(8 * spt);
    prev = ch_u(&c, st);
    for (i = 0; i < 4 * spt; i++) {      /* on to a turn's start */
        ch_rk2(&c, &st, h);
        u = ch_u(&c, st);
        if (prev < thr && u >= thr)
            break;
        prev = u;
    }
    if (ch_bad(&c, st) || !(thr == thr)) /* (not settled: the next try from the start) */
        st = ch_start(sys), thr = ch_u(&c, st), n = 0;
    o->x = st.x, o->y = st.y, o->z = st.z, o->thr = thr;
    o->ok = 1;
    syn_cseed_i[s] = b;                  /* (published: the render reads the other half from its next note) */
    cseed_k[s].sys = (int16_t)sys, cseed_k[s].chaos = (int16_t)ch, cseed_k[s].shape = (int16_t)sh;
    cseed_k[s].ok = (int16_t)(n > 0);
    cseed_k[s].at = now;
}

static void orbit_put(float h, float v)  /* a point into the screen's orbit ring */
{
    uint32_t w = syn_orbit.w % SYN_ORBIT_N;
    if (!(h == h) || !(v == v))          /* (an orbit diverging: not a number) */
        h = v = 0.0f;
    syn_orbit.h[w] = (int16_t)(int32_t)f_clamp(h * 8192.0f, -32767.0f, 32767.0f);
    syn_orbit.v[w] = (int16_t)(int32_t)f_clamp(v * 8192.0f, -32767.0f, 32767.0f);
    syn_orbit.w = w + 1u;
}

/* no voice sounding: the orbit as the edited values make it, n points more (about 42 a turn, 6 turns on screen) */
static void chaos_preview(int n)
{
    ch_sys_t c;
    int sys = pv(ES, P_CSYS), ch = pv(ES, P_CCHAOS), sh = pv(ES, P_CSHAPE), i;
    float view = (float)pv(ES, P_CVIEW) * 0.01f, cv = f_cos_turn(0.25f * view), sv = f_sin_turn(0.25f * view), dt;
    float p1, p2, p3;
    ch_setup(&c, sys, (float)ch * 0.001f, (float)sh * 0.01f);
    dt = c.t0 * (1.0f / 42.0f);
    if (!cz.ok || cz.sys != sys || cz.chaos != ch || cz.shape != sh || ch_bad(&c, cz.st)) {
        if (!cz.ok || cz.sys != sys || ch_bad(&c, cz.st))   /* (CHAOS or SHAPE moved: on from where it is) */
            cz.st = ch_start(sys);
        float h;
        int k = ch_steps(&c, dt, &h) * 42 * 24;
        for (i = 0; i < k; i++)          /* onto the attractor: 24 turns */
            ch_rk2(&c, &cz.st, h);
        cz.ok = 1, cz.sys = (int16_t)sys, cz.chaos = (int16_t)ch, cz.shape = (int16_t)sh;
        n = SYN_ORBIT_N;
    }
    for (i = 0; i < n; i++) {
        float h;
        int j, k = ch_steps(&c, dt, &h);
        for (j = 0; j < k; j++)
            ch_rk2(&c, &cz.st, h);
        if (ch_bad(&c, cz.st))           /* diverged: from the start next frame */
            break;
        ch_proj(&c, cz.st, &p1, &p2, &p3);
        orbit_put(p1 * cv + p2 * sv, p3);
    }
    if (ch_bad(&c, cz.st))
        cz.ok = 0;
}

static void draw_attractor(void)
{
    static float sc = 0.0f;              /* the drawing's scale (8192ths a pixel), smoothed */
    const int32_t cx = 120, cy = 62, hw = 112, hh = 56;
    int32_t i, px = 0, py = 0, on = syn_orbit.on;
    uint32_t w = syn_orbit.w;
    float m = 1.0f, s;
    char t[40], u[16];
    static uint32_t w0;                  /* (the second half: the first's ring place) */
    if (!on && !cv_pass2)
        chaos_preview(10);
    if (!cv_pass2)
        w0 = syn_orbit.w;
    w = w0;
    for (i = 0; i < SYN_ORBIT_N; i++)
        m = f_max(m, f_max(f_abs((float)syn_orbit.h[i]) / (float)hw, f_abs((float)syn_orbit.v[i]) / (float)hh));
    if (!cv_pass2)
        sc = m > sc || sc <= 0.0f ? m : sc * 0.9f + m * 0.1f;
    s = 1.0f / sc;
    hline_dotted(cy, 6, C_LINE);
    vline_dotted(cx, cy - hh, cy + hh, 6, C_LINE);
    for (i = 0; i < SYN_ORBIT_N; i++) {  /* oldest to newest: the newest half lit */
        uint32_t k = (w + (uint32_t)i) % SYN_ORBIT_N;
        int32_t x = cx + (int32_t)((float)syn_orbit.h[k] * s), y = cy - (int32_t)((float)syn_orbit.v[k] * s);
        if (i)
            cv_line(px, py, x, y, i < SYN_ORBIT_N / 2 ? C_DIM : on ? C_HI : C_GRAY);
        px = x;
        py = y;
    }
    if (on)
        cv_rect(px - 2, py - 2, 5, 5, C_WHITE);
    t[0] = 0;
    t_cat(t, SYN_CSYS_NAME[pv(ES, P_CSYS) & 3]);
    t_cat(t, "   CHAOS ");
    par_fmt(P_CCHAOS, pv(ES, P_CCHAOS), u);
    t_cat(t, u);
    if (!on)
        t_cat(t, "   PLAY A KEY");
    cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
}

/* the bifurcation picture's next steps (main loop, while CHAOS's EDIT2 is open): a column a CHAOS value, the orbit
 * carried on from the column before; 24 turns to settle, then the peaks of p1 over 16 turns. 1: a column finished */
static int bif_run(uint32_t budget)
{
    ch_sys_t c;
    int sys = pv(ES, P_CSYS), sh = pv(ES, P_CSHAPE), done = 0;
    uint32_t t0 = plat_ms(), k = 0;
    if (!cz.bok || cz.bsys != sys || cz.bshape != sh) {   /* a new system or SHAPE: from the start */
        cz.bok = 1, cz.bsys = (int16_t)sys, cz.bshape = (int16_t)sh, cz.col = 0, cz.bn = 0, cz.npk = 0;
        cz.bst = ch_start(sys);
        cz.b1 = cz.b2 = 0.0f;
        cz.qlo = 254, cz.qhi = 0;
        __builtin_memset(fz_bif, 255, sizeof fz_bif);
    }
    while (cz.col < 240 && k < budget) {
        float dt, p1, p2, p3;
        int32_t spt, settle, i;
        ch_setup(&c, sys, (float)cz.col * (1.0f / 239.0f), (float)sh * 0.01f);
        spt = 32 * ch_steps(&c, c.t0 * (1.0f / 32.0f), &dt);   /* steps a turn (stable) */
        settle = (cz.col ? 24 : 64) * spt;
        for (i = 0; i < 64 && cz.bn < settle + 16 * spt; i++, cz.bn++) {
            ch_rk2(&c, &cz.bst, dt);
            if (cz.bn < settle)
                continue;
            ch_proj(&c, cz.bst, &p1, &p2, &p3);
            if (cz.b1 > cz.b2 && cz.b1 >= p1) {   /* a peak */
                int32_t j;
                for (j = 0; j < BIF_ROWS - 1; j++)
                    cz.pk[j] = cz.pk[j + 1];
                cz.pk[BIF_ROWS - 1] = cz.b1;
                cz.npk++;
            }
            cz.b2 = cz.b1;
            cz.b1 = p1;
        }
        k += (uint32_t)i;
        if (ch_bad(&c, cz.bst)) {        /* diverged: this column empty, the next from the start */
            cz.bst = ch_start(sys);
            cz.npk = 0;
            cz.bn = settle + 16 * spt;
        }
        if (cz.bn >= settle + 16 * spt) { /* the column: its last peaks */
            int32_t j, n = cz.npk < BIF_ROWS ? cz.npk : BIF_ROWS;
            for (j = 0; j < BIF_ROWS; j++)
                fz_bif[cz.col][j] = 255;
            for (j = 0; j < n; j++) {
                int q = clampi(iround((cz.pk[BIF_ROWS - 1 - j] + 1.0f) * (254.0f / 3.25f)), 0, 254);
                fz_bif[cz.col][j] = (uint8_t)q;
                cz.qlo = (int16_t)(q < cz.qlo ? q : cz.qlo);
                cz.qhi = (int16_t)(q > cz.qhi ? q : cz.qhi);
            }
            cz.col++, cz.bn = 0, cz.npk = 0;
            done = 1;
        }
        if (plat_ms() - t0 >= 3u)
            break;
    }
    return done;
}

static void draw_bif(void)
{
    const int32_t top = 6;
    int32_t x, j, cur = pv(ES, P_CCHAOS) * 239 / 1000, lo = cz.qlo - 2, span = cz.qhi - cz.qlo + 4;
    char t[48], u[16];
    if (span < 16)                       /* (one orbit so far: a line across the middle) */
        lo -= (16 - span) / 2, span = 16;
    for (x = 0; x < 240; x++) {
        if (x >= cz.col) {               /* not worked out yet */
            if (x % 4 == 0)
                cv_pset(x, top + BIF_H / 2, C_LINE);
            continue;
        }
        for (j = 0; j < BIF_ROWS; j++)
            if (fz_bif[x][j] != 255)
                cv_pset(x, top + (BIF_H - 1) - (fz_bif[x][j] - lo) * (BIF_H - 1) / span, x == cur ? C_WHITE : C_HI);
    }
    vline_dotted(cur, top, top + BIF_H, 2, C_WHITE);
    cv_rect(0, top + BIF_H + 2, 240, 1, C_LINE);
    if (cz.col < 240)
        cv_rect(0, top + BIF_H + 2, cz.col, 2, C_AMB);
    t[0] = 0;
    t_cat(t, "LOCK ");
    par_fmt(P_CLOCK, pv(ES, P_CLOCK), u);
    t_cat(t, u);
    t_cat(t, "   SYNC ");
    par_fmt(P_CSYNC, pv(ES, P_CSYNC), u);
    t_cat(t, u);
    cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
    cv_text(6, top + BIF_H - 12, &FONT_XS, "ORDER", C_DIM);
    cv_text(234 - text_w(&FONT_XS, "CHAOS"), top + BIF_H - 12, &FONT_XS, "CHAOS", C_DIM);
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
/* EDIT6 LAYERS (Appendix F): each layer a row, its level as a bar and a small picture of it (OSC1's window, the
 * string, the orbit); FEED as an arrow into the string */
static void draw_layers(void)
{
    static const char *const NAME[3] = {"FRACTAL", "STRING", "CHAOS"};
    const int ids[3] = {P_LFRAC, P_LSTR, P_LCHA};
    const fr_cols_t *cl = wcols(ES, V_OSC);
    int k, x;
    for (k = 0; k < 3; k++) {
        int32_t y = 6 + k * 40, lv = pv(ES, ids[k]), mid = y + 15;
        uint16_t c = lv ? C_HI : C_DIM;
        char t[8];
        cv_text(6, y + 2, &FONT_S, NAME[k], lv ? C_AMB : C_GRAY);
        t[0] = 0;
        t_int(t, lv);
        t_cat(t, "%");
        cv_text(6, y + 18, &FONT_XS, t, C_GRAY);
        cv_rect(78, y + 10, 60, 10, C_LINE);
        cv_rect(79, y + 11, 58 * lv / 100, 8, c);
        cv_rect(150, y, 86, 30, C_LINE);
        cv_rect(151, y + 1, 84, 28, C_BLACK);
        if (k == 0) {                    /* OSC1's window */
            int32_t py = mid;
            for (x = 0; x < 80; x++) {
                int32_t yy = mid - (int32_t)(col_at(cl, (float)x / 80.0f) * 12.0f);
                if (x)
                    cv_line(152 + x, py, 153 + x, yy, c);
                py = yy;
            }
        } else if (k == 1) {             /* the string, as it moves */
            int32_t py = mid;
            for (x = 0; x <= SYN_SHAPE_N; x++) {
                float v = syn_shape.on ? syn_shape.y[x % SYN_SHAPE_N] : 0.0f;
                int32_t yy = mid - (int32_t)(f_clamp(v * 40.0f, -1.0f, 1.0f) * 12.0f), xx = 152 + x * 82 / SYN_SHAPE_N;
                if (x)
                    cv_line(xx - 82 / SYN_SHAPE_N, py, xx, yy, c);
                py = yy;
            }
        } else {                         /* the orbit, as it turns (its last points) */
            uint32_t w = syn_orbit.w;
            int32_t px = 0, py = 0;
            for (x = 0; x < 96; x++) {
                uint32_t i = (w + SYN_ORBIT_N - 96u + (uint32_t)x) % SYN_ORBIT_N;
                int32_t xx = 193 + syn_orbit.h[i] * 40 / 8192, yy = mid - syn_orbit.v[i] * 13 / 8192;
                xx = clampi(xx, 152, 234);
                yy = clampi(yy, y + 2, y + 28);
                if (x && syn_orbit.on)
                    cv_line(px, py, xx, yy, c);
                px = xx;
                py = yy;
            }
        }
    }
    {                                    /* FEED */
        int f = pv(ES, P_FEED);
        char t[48], u[8];
        t[0] = 0;
        if (f) {
            t_cat(t, "FEED ");
            t_int(u, f);
            t_cat(t, u);
            t_cat(t, "%: FRACTAL + CHAOS INTO THE STRING");
        } else {
            t_cat(t, "FEED OFF");
        }
        if (f)
            cv_rect(140, 22, 3, 40, C_AMB);
        cv_text(6, MAIN_H - 22, &FONT_XS, t, f ? C_AMB : C_GRAY);
    }
}

/* EDIT7 TUNE: the string's and the attractor's pitch against the note, and the window that plucks the string */
static void draw_tune(void)
{
    const fr_cols_t *cl = wcols(ES, pv(ES, P_SEXC) ? V_OSC2 : V_OSC);
    char t[40], u[16];
    int x, k;
    int32_t py = 0;
    for (k = 0; k < 2; k++) {            /* the pitches: a line from the note (the middle), an octave a 40 px */
        int st = pv(ES, k ? P_CHASEMI : P_STRSEMI);
        int32_t y = 12 + k * 30, xx = 120 + st * 40 / 12;
        hline_dotted(y + 10, 6, C_LINE);
        cv_rect(120, y + 4, 1, 13, C_GRAY);
        cv_rect(xx - 2, y + 6, 5, 9, pv(ES, k ? P_LCHA : P_LSTR) ? C_HI : C_DIM);
        t[0] = 0;
        t_cat(t, k ? "CHAOS " : "STRING ");
        par_fmt(k ? P_CHASEMI : P_STRSEMI, st, u);
        t_cat(t, u);
        cv_text(6, y + 2, &FONT_XS, t, C_GRAY);
    }
    cv_rect(6, 74, 228, 50, C_LINE);     /* the pluck: the window, and its noise */
    cv_rect(7, 75, 226, 48, C_BLACK);
    for (x = 0; x < 224; x++) {
        float v = col_at(cl, (float)x / 224.0f) * (1.0f - 0.01f * (float)pv(ES, P_SNOISE));
        int32_t yy;
        v += 0.01f * (float)pv(ES, P_SNOISE) * (float)(int32_t)f_hash((uint32_t)x * 2654435761u) * (1.0f / 2147483648.0f);
        yy = 99 - (int32_t)(f_clamp(v, -1.0f, 1.0f) * 22.0f);
        if (x)
            cv_line(8 + x, py, 9 + x, yy, C_HI);
        py = yy;
    }
    t[0] = 0;
    t_cat(t, "PLUCKED BY ");
    t_cat(t, pv(ES, P_SEXC) ? "OSC2" : "OSC1");
    t_cat(t, ", NOISE ");
    par_fmt(P_SNOISE, pv(ES, P_SNOISE), u);
    t_cat(t, u);
    cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
}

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

/* SEQ, SEQ SETTINGS and REC: the 8 tracks' steps as they play (an accent full, a hit smaller), the step playing, the
 * edited track lit; on REC the cursor; behind a GROOVE track, its window */
static void draw_grid(int rec)
{
    const int32_t top = 14, rh = 15, lx = 54;
    int n = clampi(pv(ES, P_SSTEPS), 1, SYN_MAX_STEPS), tr, i, cur = syn_st[ed_slot].seq_playing ? syn_st[ed_slot].seq_step : -1;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t y = top + tr * rh, f = pv(ES, P_DFUNC0 + tr);
        char u[8];
        u[0] = (char)"RGE"[f % DF_N];
        u[1] = 0;
        cv_text(2, y + 2, &FONT_T, SYN_TRACK_NAME[tr], tr == fu.dtrack ? C_WHITE : C_GRAY);
        cv_text(lx - 9, y + 2, &FONT_T, u, f == DF_RECORD ? C_DIM : C_AMB);
        if (tr == fu.dtrack)
            cv_rect(lx - 1, y, 240 - lx + 1, 1, C_LINE);
        for (i = 0; i < n; i++) {
            int32_t xa = lx + i * (240 - lx) / n, xb = lx + (i + 1) * (240 - lx) / n, v = syn_drum[tr][i];
            int32_t w = xb - xa - 2;
            uint16_t c = i == cur ? C_WHITE : tr == fu.dtrack ? C_HI : C_AMB;
            if (f == DF_GROOVE && !rec) {   /* the window at this track's step: how near it is to DENSITY */
                int32_t g = (dr_gv[tr][drum_at(ES, tr, i)] + 127) * (rh - 4) / 254;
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
        t_cat(t, SYN_DFUNC_NAME[pv(ES, P_DFUNC0 + fu.dtrack) % DF_N]);
        if (pv(ES, P_DFUNC0 + fu.dtrack) != DF_RECORD) {
            t_cat(t, " ");
            par_fmt(P_DDENS0 + fu.dtrack, pv(ES, P_DDENS0 + fu.dtrack), u);
            t_cat(t, u);
        }
        cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
    }
}

static void draw_main_area(void)
{
    int p = fu.page, v = page_view(p);
    switch (p) {
    case PG_HOME:
        if (fu.remake) {                 /* SAVE held at power-on */
            text_centre(20, &FONT_M, "REMAKE PRESETS", C_HI);
            text_centre(52, &FONT_B, "1-16 OF EACH SLOT", C_WHITE);
            text_centre(74, &FONT_S, "17-32 ARE KEPT", C_GRAY);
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
    case PG_MTX: draw_matrix(); break;
    case PG_ENV1: draw_env(P_ATK, P_DEC, P_SUS, P_REL); break;
    case PG_ENV2: draw_env(P_E2A, P_E2D, P_E2S, P_E2R); break;
    case PG_GLO1: draw_glo(); break;
    case PG_GLO2: draw_glo2(); break;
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
    case PG_MIX: draw_mix(); break;
    case PG_LAYER: draw_layers(); break;
    case PG_TUNE: draw_tune(); break;
    case PG_STR: draw_string(); break;
    case PG_BODY: draw_body(); break;
    case PG_STRUM: draw_strum(); break;
    case PG_ATTR: draw_attractor(); break;
    case PG_ORBIT: draw_bif(); break;
    default:
        if (eng(ed_slot) == ENG_DRUMS && (p == PG_SEQ || p == PG_SEQ_SET)) {
            draw_grid(0);
            break;
        }
        if (v >= 0)
            draw_view_area(v, p == PG_ARP_SET || p == PG_SEQ_SET || p == PG_LFO1_SET || p == PG_LFO2_SET);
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
    int c = pgp(fu.page)->ctl[i], v = page_view(fu.page);
    const fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    float x;
    if (c >= 0) {
        int id = ctl_param(c);
        if (REG[id].hi <= REG[id].lo)
            return 0;
        x = (float)(pv(ES, id) - REG[id].lo) / (float)(REG[id].hi - REG[id].lo);
    } else if (IS_WIN(c) && w) {
        int is2d = fr_is2d(w->func);
        switch (c) {
        case C_ZOOM: x = (float)w->zoom / (float)fr_zoom_max(w->func); break;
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
            x = v == V_SEQ ? (pv(ES, P_SSRC) ? (float)FR_NFUNC : (float)w->func) / (float)FR_NFUNC
                           : (float)w->func / (float)(FR_NFUNC - 1);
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
        int soon = pgp(fu.page)->ctl[i] == C_SOON, lit = fu.turned_at[i] && now - fu.turned_at[i] < LIT_MS;
        int id = ctl_id(pgp(fu.page)->ctl[i], page_view(fu.page)), modded = id >= 0 && mod_routed(ES, id);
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
static float fz_cho[NSLOTS * SYN_CHO_N] PLAT_POOL;       /* each slot's chorus line: 23 ms */
static int16_t fz_str[SYN_STR_LINES * SYN_STR_N];       /* the string lines: int16 in RAM (Appendix F: 12 KB) */

/* the render's notes, to USB: slot s on channel s + 1 (DRUMS: the General MIDI drum channel, 10) */
static void midi_out_cb(int s, int on, int note, int vel)
{
    uint32_t ch = eng(s) == ENG_DRUMS ? 9u : (uint32_t)s;
    if (on)
        plat_midi_send(0x09u | (0x90u | ch) << 8 | (uint32_t)note << 16 | (uint32_t)vel << 24, TO_USB);
    else
        plat_midi_send(0x08u | (0x80u | ch) << 8 | (uint32_t)note << 16, TO_USB);
}

static void midi_in(void)                /* in the render: the packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu, ch = st & 0x0Fu;
        int s = ch < (uint32_t)NSLOTS ? (int)ch : ed_slot;   /* channel n: slot n; the others: the edited slot */
        if (ch == 9u)                    /* channel 10, the drum channel: the DRUMS slot */
            s = NSLOTS - 1;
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
            break;
        }
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t t0 = plat_ticks24();
    float load;
    midi_in();
    synth_render(lr, n, (float)master_q12 * (1.0f / 4096.0f) * 8300000.0f);
    {                                    /* the scope's tap (section 6.8): (L + R) / 2, 24 bits to 16 */
        uint32_t i, w = scope_w;
        for (i = 0; i < n; i++)
            scope_buf[(w + i) & (SCOPE_N - 1u)] = (int16_t)((lr[2u * i] >> 9) + (lr[2u * i + 1u] >> 9));
        scope_w = w + n;
    }
    /* ticks / (n frames in ticks) = ticks * SR / (24e6 * n) */
    load = (float)(plat_ticks24() - t0) * (SYN_SR / ((float)PLAT_TICKS_PER_US * 1000000.0f)) / (float)(n ? n : 1u);
    cpu_avg += (load - cpu_avg) * 0.03f;
    if (load > cpu_win)
        cpu_win = load;
    cpu_win_n += n;
    if (cpu_win_n >= 44100u) {
        cpu_peak = cpu_win;
        cpu_win = 0.0f;
        cpu_win_n = 0;
    }
}

void app_panic(void) { synth_panic(); }
void app_overload(void) { synth_shed(); }

static uint8_t bank_miss[NSLOTS];        /* each slot's banks not in the store (first_run_make writes them) */

static void load_all(void)               /* the settings, the names and the slots' presets, as at power-on */
{
    int s, b, i;
    settings_load();
    names_load();
    first_run = 0;                       /* a bank not there (a first run, or an FM-1 from before Appendix F): its
                                          * factory set, made by app_ui_init. Never over a bank that exists */
    for (s = 0; s < NSLOTS; s++) {
        bank_miss[s] = (uint8_t)(~bank_found[s] & ((1u << NBANKS) - 1u));
        first_run |= bank_miss[s] != 0;
        for (b = 0; b < NBANKS; b++)     /* the missing banks' names now, as first_run_make will write them */
            if (bank_miss[s] >> b & 1u)
                for (i = 0; i < PRE_PER_BANK; i++) {
                    slot_factory(&pre_tmp, s, b * PRE_PER_BANK + i);
                    __builtin_memcpy(pre_names[s * NPRESETS + b * PRE_PER_BANK + i], pre_tmp.name, PRE_NAME);
                }
    }
    for (s = 0; s < NSLOTS; s++) {
        int n = slot[s].preset >= 1 && slot[s].preset <= NPRESETS ? slot[s].preset : 1;
        if (s == 0 && migrated)
            continue;
        if (bank_miss[s] >> ((n - 1) / PRE_PER_BANK) & 1u) {   /* (its bank made later: the factory's now) */
            slot_factory(&pre_tmp, s, n - 1);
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
    dst_init(eng(ed_slot));
    synth_init(fz_delay, fz_cho, fz_str);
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
    themes_init();
    job.busy = 0;
    while (jobs_pending())
        jobs_run(0);                     /* every window ready before the first note */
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
    making_screen("16 SOUNDS AND 16 INITS EACH SLOT");
    for (s = 0; s < NSLOTS; s++)
        slot_banks_make(s, bank_miss[s]);
    banks_made = 1;
    first_run = 0;
    settings_save();
}

/* SAVE held at power-on, then SAVE: each slot's presets 1..16 made again as this version's factory sounds; 17..32
 * (the user's) kept. The slots on presets 1..16 that weren't edited load their new sound */
static void factory_remake(void)
{
    int s;
    making_screen("1 TO 16 OF EACH SLOT");
    for (s = 0; s < NSLOTS; s++)
        slot_banks_make(s, (1u << (PRE_FACTORY / PRE_PER_BANK)) - 1u);
    for (s = 0; s < NSLOTS; s++)
        if (slot[s].preset >= 1 && slot[s].preset <= PRE_FACTORY && !slot[s].dirty) {
            slot_from_preset(s, slot[s].preset);
            slot_loaded(s);
        }
    app_say("FACTORY PRESETS", "REMADE");
}

void app_ui_init(void)
{
    uint32_t k;
    touch_on(1);
    palette_set((uint32_t)slot_theme(ed_slot));
    lcd_fill(0, 0, 240, 240, C_BLACK);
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
}

void app_frame(void)
{
    uint32_t now = plat_ms(), i;
    int v = page_view(fu.page), s;
    uint8_t snd = 0;
    input();
    v = page_view(fu.page);
    mod_frame();
    if (jobs_run(4u))
        fu.redraw |= RD_MAIN;
    syn_view_slot = ed_slot;             /* (the render's string and orbit pictures: the edited slot's voices) */
    for (s = 0; s < NSLOTS; s++)
        if (eng(s) != ENG_DRUMS)         /* (a slot's chaos layer: its seed; kept until its knobs move) */
            chaos_seed(s, now);
    if (fu.page == PG_ORBIT && !job.busy && bif_run(3072u))
        fu.redraw |= RD_MAIN;            /* CHAOS's bifurcation picture: a few columns more */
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
    if ((v == V_LFO || v == V_LFO2 || fu.page == PG_MTX || fu.page == PG_HOME ||
         fu.page == PG_STR || fu.page == PG_ATTR ||
         (fu.page >= PG_EDIT1 && fu.page <= PG_EDIT4 && eng(ed_slot) == ENG_DRUMS)) &&
        now - fu.last_anim >= 33u) {
        fu.last_anim = now;              /* the LFO's dot, the matrix's amounts, the scope, the string, the orbit, the
                                          * pads: 30 a second */
        fu.redraw |= RD_MAIN;
    }
    if (pv(ES, P_MTX_ON) && now - fu.last_mod >= 50u) {   /* the footer's modulation bars, 20 times a second */
        int k, any = 0;
        for (k = 0; k < 4; k++)
            any |= ctl_id(pgp(fu.page)->ctl[k], v) >= 0 && mod_routed(ES, ctl_id(pgp(fu.page)->ctl[k], v));
        if (any) {
            fu.last_mod = now;
            fu.redraw |= RD_FOOT;
        }
    }
    if (fu.page == PG_GLO2 && now - fu.last_anim >= 500u) {   /* the CPU meter, twice a second */
        fu.last_anim = now;
        fu.redraw |= RD_TOP | RD_MAIN;
    }
    if (fu.pre_pending && now - fu.pre_at >= PRE_LOAD_MS) {   /* PRESET paused: load it */
        fu.pre_pending = 0;
        if (fu.pre_target != ES->preset || ES->dirty) {
            slot_from_preset(ed_slot, fu.pre_target);
            slot_loaded(ed_slot);
            settings_touch();
        }
        fu.redraw |= RD_ALL;
    }
    if (fu.rnd_at && now - fu.rnd_at >= UNDO_MS)
        fu.rnd_at = 0;
    if (set_due && (int32_t)(now - set_due) >= 0 && !bu_held)
        settings_save();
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
    if (fu.redraw & RD_TOP)
        draw_top();
    if (fu.redraw & RD_MAIN)
        draw_main();
    if (fu.redraw & RD_FOOT)
        draw_foot();
    fu.redraw = 0;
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
    if (!strcmp(what, "page"))
        *got = fu.page;
    else if (!strcmp(what, "dirty"))
        *got = ES->dirty;
    else if (!strcmp(what, "voices"))
        *got = (int)syn_info.voices_on;
    else if (!strcmp(what, "seq"))
        *got = syn_st[ed_slot].seq_playing;
    else if (!strcmp(what, "func"))
        *got = ES->view[V_OSC].func;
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
    else if (!strcmp(what, "scope_diff"))   /* its movement since the frame before, tenths of a row */
        *got = fu.scope_diff;
    else if (!strcmp(what, "scope_pk"))     /* its scale: the recent peak, thousandths of full scale */
        *got = (int)(fu.scope_pk * 1000.0f);
    else if (!strcmp(what, "theme"))
        *got = slot_theme(ed_slot);
    else if (!strcmp(what, "themes_differ")) {   /* the four slots' colours all differ */
        int a, b;
        for (*got = 1, a = 0; a < NSLOTS; a++)
            for (b = a + 1; b < NSLOTS; b++)
                if (slot_theme(a) == slot_theme(b))
                    *got = 0;
    }
    else if (!strcmp(what, "name_v1"))
        *got = t_eq(ES->name, "V1 SOUND");
    else if (!strcmp(what, "preset"))    /* the edited slot's preset number */
        *got = ES->preset;
    else if (!strcmp(what, "pending"))   /* PRESET turned, not loaded yet: the target (0: none) */
        *got = fu.pre_pending ? fu.pre_target : 0;
    else if (!strcmp(what, "migrated"))
        *got = migrated;
    else if (!strcmp(what, "banks_made"))
        *got = banks_made;
    else if (!strcmp(what, "name_init"))
        *got = name_is(ES->name, "INIT");
    else if (!strcmp(what, "name_mandel"))   /* the first factory preset's name */
        *got = name_is(ES->name, HYB_FACTORY[0].name);
    else if (!strcmp(what, "name_len"))
        for (*got = 0; ES->name[*got]; ++*got)
            ;
    else if (!strncmp(what, "name_", 5) && what[5] >= '0' && what[5] <= '9')   /* name_I: the name's letter I */
        *got = atoi(what + 5) < PRE_NAME ? (int)(unsigned char)ES->name[atoi(what + 5)] : -1;
    else if (!strcmp(what, "shape_on"))  /* STRING: the render shows a voice's string (EDIT3) */
        *got = syn_shape.on;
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
        *got = (int)syn_par[ed_slot].osc_noise[1];
    else if (!strcmp(what, "osc_mix"))   /* OSC2's share as the engine has it, x100 */
        *got = (int)(syn_par[ed_slot].osc_mix * 100.0f + 0.5f);
    else if (!strcmp(what, "remake"))    /* asking to remake presets 1..32 */
        *got = fu.remake;
    else if (!strcmp(what, "pview"))     /* the window the page shows (-1: none) */
        *got = page_view(fu.page);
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
    else if (!strcmp(what, "orbit_on"))  /* CHAOS: a voice writes the screen's orbit */
        *got = syn_orbit.on;
    else if (!strcmp(what, "orbit_span")) {   /* the orbit's widest extent (8192ths) */
        int i, lo = 32767, hi = -32767;
        for (i = 0; i < SYN_ORBIT_N; i++)
            lo = syn_orbit.h[i] < lo ? syn_orbit.h[i] : lo, hi = syn_orbit.h[i] > hi ? syn_orbit.h[i] : hi;
        *got = hi - lo;
    } else if (!strcmp(what, "bif_col"))     /* CHAOS: the bifurcation picture's columns done */
        *got = cz.col;
    else if (!strncmp(what, "bif_n_", 6)) {  /* bif_n_X: the picture's peaks in column X (distinct rows) */
        int x = atoi(what + 6) % 240, j, k, n = 0;
        for (j = 0; j < BIF_ROWS; j++) {
            int dup = fz_bif[x][j] == 255;
            for (k = 0; k < j && !dup; k++)
                dup = fz_bif[x][k] / 3 == fz_bif[x][j] / 3;
            n += !dup;
        }
        *got = n;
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
                r += BK->p[n % PRE_PER_BANK].mtx[i].src != MS_OFF;
            *got = r > *got ? r : *got;
        }
    } else if (what[0] == 'p' && what[1] >= '0' && what[1] <= '9' && atoi(what + 1) < NPARAM)
        *got = pv(ES, atoi(what + 1));   /* pN: registry value N of the edited slot (or the global) */
    else
        return 0;
    return 1;
}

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
