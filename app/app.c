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
#include "params.h"
#include "params.c"                      /* (the unity build: fm1-base compiles app.c alone) */
#include "presets.h"
#include "presets.c"

/* =================================================================== slots */
enum { V_OSC, V_LFO, V_ARP, V_SEQ, NVIEW };
static const uint8_t V_PW[NVIEW] = {PW_OSC, PW_LFO1, PW_ARP, PW_SEQ};   /* each window's place in a preset */

typedef struct {
    int16_t val[NPARAM];                 /* the preset's values by registry ID (SC_GLOBAL ones: glob[] instead) */
    fr_view_t view[NVIEW];               /* its fractal windows */
    fr_view_t lfo2;                      /* LFO2's window (kept for the preset until phase 3 builds LFO2) */
    pre_row_t mtx[PRE_ROWS];             /* the matrix rows (kept for the preset until phase 4 builds the matrix) */
    pre_step_t rec[PRE_STEPS];           /* the recorded steps (phase 5) */
    uint8_t dirty;                       /* changed since the last save: SAVE is lit, the header shows "*" */
    uint8_t preset;                      /* 1..64: the preset it holds */
    char name[PRE_NAME + 1];
    /* the windows as evaluated */
    fr_ctx_t ctx[NVIEW];                 /* each window as last prepared */
    fr_cols_t cols[NVIEW];               /* what each window shows */
    uint8_t vdirty[NVIEW];               /* a window changed: evaluate it again */
    float arp_v[SYN_MAX_STEPS];          /* the arpeggiator's step values, for the screen */
    float lfo[2][SYN_LFO_N];             /* the LFO's table, double buffered (the render reads the other) */
    uint8_t back, lfo_back;              /* the back buffers: of fz_mip[slot], of lfo */
} slot_t;
static slot_t slot[NSLOTS];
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

static int slot_of(const slot_t *s) { return (int)(s - slot); }

static int scale_eff(const slot_t *s)    /* the scale in use: with the scale off (GLO long press), CHROMATIC */
{
    return pv(s, P_SCALE_ON) ? pv(s, P_SCALE) : 0;
}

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
    fr_view_t view[4];                   /* OSC, LFO1, ARP, SEQ */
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
    return w->func >= FR_NFUNC || w->edge >= FR_NEDGE || w->detail > FR_DETAIL_MAX || w->morph > 100 || w->zoom < 0 ||
           w->zoom > fr_zoom_max(w->func) || !(w->y == w->y) || w->y > 8.0f || w->y < -8.0f;
}

static void view_default(slot_t *s, int v) { pre_view_default(&s->view[v], V_PW[v]); }

static void slot_defaults(slot_t *s)
{
    int i;
    for (i = 0; i < NVIEW; i++)
        view_default(s, i);
    pre_view_default(&s->lfo2, PW_LFO2);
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
    if (view_bad(&s->lfo2))
        pre_view_default(&s->lfo2, PW_LFO2);
    for (i = 0; i < NPARAM; i++)
        if (pv(s, i) < REG[i].lo || pv(s, i) > REG[i].hi)
            pset(s, i, REG[i].def);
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
        slot[s].preset = (uint8_t)(s + 1);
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
        slot_t *sl = &slot[0];           /* v1's sound (or phase 1's) into slot 1, to be saved as a preset */
        for (i = 0; i < 4; i++)
            sl->view[i] = u.v.view[i];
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
        sl->preset = PRE_FACTORY + 1;    /* 33, the first INIT: a quick save keeps the factory presets */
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
static char pre_names[NPRESETS][PRE_NAME];   /* every preset's name: PRESET and SAVE read no flash */
static preset_t pre_tmp;                 /* a slot's working copy on its way to a bank */
static preset_t pre_undo;                /* the edited slot before RANDOMIZE (section 6.12) */
static uint8_t undo_dirty, undo_slot;
static uint32_t rng_state;               /* xorshift32: the first run's draw, then RANDOMIZE's */
static uint32_t rng_seed;                /* the first run's seed */

static int bank_read(int b)              /* bank b into fz_io (a preset that won't read: INIT); 1: it was there */
{
    int n = plat_store_load((uint32_t)(OBJ_BANK0 + b), fz_io, sizeof fz_io), i;
    int ok = n == (int)sizeof(bank_t) && BK->magic == BANK_MAGIC && BK->size == sizeof(bank_t) &&
             BK->count == PRE_PER_BANK;
    for (i = 0; i < PRE_PER_BANK; i++)
        if (!ok || !pre_ok(&BK->p[i]))
            pre_init(&BK->p[i]);
    return ok;
}

static int bank_write(int b)
{
    BK->magic = BANK_MAGIC;
    BK->size = (uint16_t)sizeof(bank_t);
    BK->count = PRE_PER_BANK;
    return plat_store_save((uint32_t)(OBJ_BANK0 + b), fz_io, sizeof(bank_t));
}

static void names_from_bank(int b)
{
    int i;
    for (i = 0; i < PRE_PER_BANK; i++)
        __builtin_memcpy(pre_names[b * PRE_PER_BANK + i], BK->p[i].name, PRE_NAME);
}

static int names_load(void)              /* the name table from the banks; the banks found */
{
    int b, found = 0;
    for (b = 0; b < NBANKS; b++) {
        found += bank_read(b);
        names_from_bank(b);
    }
    return found;
}

static void name_of(int n, char *o)      /* preset n's (1..64) name, terminated */
{
    int i;
    for (i = 0; i < PRE_NAME && pre_names[n - 1][i]; i++)
        o[i] = pre_names[n - 1][i];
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
    pre_view_put(p, PW_LFO2, &s->lfo2);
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
    pre_view_get(p, PW_LFO2, &s->lfo2);
    __builtin_memcpy(s->mtx, p->mtx, sizeof s->mtx);
    __builtin_memcpy(s->rec, p->rec, sizeof s->rec);
    for (i = 0; i < PRE_NAME && p->name[i]; i++)
        s->name[i] = p->name[i];
    s->name[i] = 0;
    slot_sanitise(s);
    for (i = 0; i < NVIEW; i++)
        s->vdirty[i] = 1;
}

static void slot_from_preset(int si, int n)   /* preset n (1..64) into slot si's working copy, clean */
{
    bank_read((n - 1) / PRE_PER_BANK);
    pre_to_slot(&BK->p[(n - 1) % PRE_PER_BANK], &slot[si]);
    slot[si].preset = (uint8_t)n;
    slot[si].dirty = 0;
}

static uint32_t seed_make(void)          /* the first run's seed: every FM-1 its own factory set (section 5.3) */
{
#ifdef PLAT_HOST
    return 0x2545F491u;                  /* the harness: the same set every run */
#else
    uint32_t h = 2166136261u ^ plat_ticks24();
    const uint8_t *uid = plat_chip_uid();
    int i, n = plat_store_load(OBJ_PANEL, fz_io, sizeof fz_io);   /* the unit's own key calibration */
    for (i = 0; i < n; i++)
        h = (h ^ fz_io[i]) * 16777619u;
    for (i = 0; uid && i < 16; i++)
        h = (h ^ uid[i]) * 16777619u;
    h ^= plat_ticks24();
    return h ? h : 0x2545F491u;
#endif
}

static void factory_bank(int b, uint32_t *rng)   /* bank b as the first run makes it, into fz_io */
{
    int i;
    for (i = 0; i < PRE_PER_BANK; i++)
        pre_factory(&BK->p[i], b * PRE_PER_BANK + i, rng);
}

static void slot_apply(const slot_t *sl)  /* a slot's values into the engine */
{
    syn_params_t *s = &syn_par[slot_of(sl)];
#define P(id) pv(sl, id)
    s->atk = time_of(P(P_ATK));
    s->dec = time_of(P(P_DEC));
    s->sus = (float)P(P_SUS) * 0.01f;
    s->rel = time_of(P(P_REL));
    s->cutoff = cut_of(P(P_CUT));
    s->reso = (float)P(P_RES) * 0.01f;
    s->fenv = (float)P(P_FENV) * 0.05f;  /* up to 5 octaves */
    s->keytrack = 0.5f;
    s->drive = 1.0f + 7.0f * (float)(P(P_DRIVE) * P(P_DRIVE)) * 0.0001f;
    s->dly_time = dms_of(P(P_DTIME)) * 0.001f;
    s->dly_fb = (float)P(P_DFB) * 0.01f;
    s->dly_mix = (float)P(P_DMIX) * 0.01f;
    s->lfo_hz = lfohz_of(P(P_LRATE));
    s->lfo_depth = P(P_LFO1_ON) ? (float)P(P_LDEPTH) * 0.01f : 0.0f;
    s->lfo_dest = P(P_LDEST);
    s->lfo_sync = P(P_LSYNC);
    s->lfo_div = P(P_LDIV);
    s->arp_mode = !P(P_ARP_ON) ? ARP_OFF : P(P_LATCH) ? ARP_LATCH : ARP_ON;
    s->arp_div = P(P_ADIV);
    s->arp_oct = P(P_AOCT);
    s->arp_steps = P(P_ASTEPS);
    s->arp_gate = (float)P(P_AGATE) * 0.01f;
    s->seq_steps = P(P_SSTEPS);
    s->seq_div = P(P_SDIV);
    s->seq_keys = P(P_SKEYS);
    s->seq_gate = (float)P(P_SGATE) * 0.01f;
    s->seq_on = P(P_SEQ_ON);
    s->flt_on = P(P_FLT_ON);
    s->dly_on = P(P_DLY_ON);
    s->scale = scale_eff(sl);
    s->root = P(P_ROOT);
    s->voices = P(P_VOICES);
    s->bend_range = 2.0f;
#undef P
    syn_clk.bpm = (float)glob[P_TEMPO];  /* (the clock: global) */
    syn_clk.swing = (float)glob[P_SWING] * 0.005f;
}

/* ============================================================ fractal jobs */
/* An oscillator window: 1024 points, evaluated a slice a frame into fz_raw (one job at a time, for any slot), then
 * finished, mip-mapped into the slot's back table and published (a pointer swap). The other windows: 256 points each,
 * whole in one frame. The edited slot goes first. */
#define SMALL_N 256u
static float fz_raw[SYN_TABLE] PLAT_POOL;
static float fz_mip[NSLOTS][2][SYN_MIP_SIZE] PLAT_POOL;
static float fz_small[SMALL_N];
static struct {
    fr_ctx_t c;
    uint32_t pos;
    uint8_t busy, slot;
} job;

static void small_view(slot_t *s, int v)  /* a 256-point window, whole, with its patterns */
{
    int si = slot_of(s), j, steps;
    fr_ctx_t *c = &s->ctx[v];
    syn_pattern_t *pat = &syn_pat[si];
    fr_norm_t nm;
    fr_prep(c, &s->view[v]);
    fr_raw_block(c, fz_small, 0, SMALL_N, SMALL_N);
    nm = fr_measure(c, fz_small, SMALL_N);
    fr_finish(c, fz_small, SMALL_N, &nm, &s->cols[v]);
    if (v == V_LFO) {
        float *t = s->lfo[s->lfo_back];
        for (j = 0; j < (int)SYN_LFO_N; j++)
            t[j] = fz_small[j];
        syn_set_lfo(si, t);
        s->lfo_back ^= 1u;
    } else if (v == V_ARP) {
        steps = pv(s, P_ASTEPS);
        for (j = 0; j < steps; j++)
            pat->arp_v[j] = s->arp_v[j] = fr_value(c, ((float)j + 0.5f) / (float)steps - 0.5f, &nm);
    } else if (v == V_SEQ) {
        float vals[SYN_MAX_STEPS], rough[SYN_MAX_STEPS];
        steps = pv(s, P_SSTEPS);
        for (j = 0; j < steps; j++)
            vals[j] = fr_value(c, ((float)j + 0.5f) / (float)steps - 0.5f, &nm);
        mus_roughness(fz_small, (int)SMALL_N, steps, rough);
        mus_seq_build(vals, rough, steps, pv(s, P_SRANGE), scale_eff(s), pv(s, P_SDENS), pat->seq_deg,
                      pat->seq_gate, pat->seq_vel);
    }
}

static void osc_finish(void)
{
    slot_t *s = &slot[job.slot];
    fr_norm_t nm = fr_measure(&job.c, fz_raw, SYN_TABLE);
    float *dst = fz_mip[job.slot][s->back];
    float mean = fr_finish(&job.c, fz_raw, SYN_TABLE, &nm, &s->cols[V_OSC]);   /* (the DC: taken off in the table) */
    syn_build_mip(dst, fz_raw, mean);
    syn_set_osc(job.slot, dst);          /* published: the next block plays it */
    s->back ^= 1u;
    s->ctx[V_OSC] = job.c;
    job.busy = 0;
}

static int next_slot(int (*want)(const slot_t *))   /* the edited slot if it wants work, else the next that does */
{
    int i;
    for (i = 0; i < NSLOTS; i++) {
        int si = (ed_slot + i) % NSLOTS;
        if (want(&slot[si]))
            return si;
    }
    return -1;
}

static int want_osc(const slot_t *s) { return s->vdirty[V_OSC]; }
static int want_small(const slot_t *s) { return s->vdirty[V_LFO] | s->vdirty[V_ARP] | s->vdirty[V_SEQ]; }

/* returns 1 when something on the screen changed */
static int jobs_run(uint32_t budget_ms)
{
    uint32_t t0 = plat_ms();
    int v, si, changed = 0;
    if (job.busy && slot[job.slot].vdirty[V_OSC])   /* its window changed again: start over */
        job.busy = 0;
    if (!job.busy && (si = next_slot(want_osc)) >= 0) {
        slot[si].vdirty[V_OSC] = 0;
        fr_prep(&job.c, &slot[si].view[V_OSC]);
        job.slot = (uint8_t)si;
        job.pos = 0;
        job.busy = 1;
    }
    while (job.busy) {
        uint32_t end = job.pos + 32u;
        fr_raw_block(&job.c, fz_raw, job.pos, end, SYN_TABLE);
        job.pos = end;
        if (job.pos >= SYN_TABLE) {
            osc_finish();
            changed = 1;
            break;
        }
        if (budget_ms && plat_ms() - t0 >= budget_ms)
            break;
    }
    if ((si = next_slot(want_small)) >= 0)   /* one small window a frame */
        for (v = V_LFO; v < NVIEW; v++)
            if (slot[si].vdirty[v]) {
                slot[si].vdirty[v] = 0;
                small_view(&slot[si], v);
                changed = 1;
                break;
            }
    return changed;
}

static int jobs_pending(void)
{
    return job.busy || next_slot(want_osc) >= 0 || next_slot(want_small) >= 0;
}

/* ================================================================== the UI */
/* The pages: a ring of 21 that SELECT steps through, forward or back (docs/PLAN-V2.md section 3.1); a page button
 * jumps to its group's first page, and steps through the group when pressed again. K1..K4 always edit the page's
 * four footer values. Controls that later phases build show "--" (C_SOON), and so do pages (draw_soon). */
enum { PG_HOME, PG_SAVE, PG_ARP, PG_ARP_SET, PG_SEQ, PG_SEQ_SET, PG_REC, PG_FX1, PG_FX2, PG_FX3, PG_MTX, PG_ENV1,
       PG_ENV2, PG_LFO1, PG_LFO1_SET, PG_LFO2, PG_LFO2_SET, PG_EDIT1, PG_EDIT2, PG_GLO1, PG_GLO2, NPAGE };
/* a control: >= 0 a registry value; < 0 one of these */
enum { C_NONE = -1, C_SOON = -2,         /* C_SOON: built in a later phase; its name is the page's soon[] */
       C_ZOOM = -3, C_X = -4, C_Y = -5, C_FUNC = -6, C_MORPH = -7, C_DETAIL = -8, C_EDGE = -9,
       C_THEME = -10,                    /* the edited slot's colour (section 8.1) */
       C_SV_SLOT = -11, C_SV_CUR = -12, C_SV_LET = -13, C_SV_SPC = -14 };   /* the SAVE page (section 5.4) */
#define V_CTX (-2)                       /* a page's window: the one the EDIT pages were opened for */
#define WAVE4 {C_ZOOM, C_X, C_Y, C_FUNC}
#define SOON4 {C_SOON, C_SOON, C_SOON, C_SOON}
typedef struct {
    const char *title, *sub;             /* the header's second row; sub 0: the window's function */
    uint8_t button;                      /* the button whose group it is in */
    int8_t view;                         /* the window it shows: V_*, V_CTX, or -1 */
    uint8_t phase;                       /* a page still to come: the plan's phase that builds it (0: built) */
    int16_t ctl[4];                      /* K1..K4 */
    const char *soon[4];                 /* the names of its C_SOON controls */
} page_t;
/* Until their v2 controls are built, some v1 controls keep a place: FLT ENV is FX1's K4 (TYPE in phase 3), OCTAVES
 * ARP SET's K4 (TRIGGER in phase 5), DEPTH and DEST LFO1 SET's K3 and K4 (RETRIG and PHASE in phase 3; depth and
 * destination move to the matrix in phase 4) */
static const page_t PG[NPAGE] = {
    [PG_HOME] = {"HOME", 0, B_HOME, -1, 0, {C_SOON, C_SOON, P_OCT, C_SOON}, {"LEVEL", "PAN", 0, "GLIDE"}},
    [PG_SAVE] = {"SAVE", "PRESET", B_SAVE, -1, 0, {C_SV_SLOT, C_SV_CUR, C_SV_LET, C_SV_SPC}, {0}},
    [PG_ARP] = {"ARP", 0, B_ARP, V_ARP, 0, WAVE4, {0}},
    [PG_ARP_SET] = {"ARP", "SETTINGS", B_ARP, V_ARP, 0, {P_ADIV, P_AGATE, P_ASTEPS, P_AOCT}, {0}},
    [PG_SEQ] = {"SEQ", 0, B_SEQ, V_SEQ, 0, WAVE4, {0}},
    [PG_SEQ_SET] = {"SEQ", "SETTINGS", B_SEQ, V_SEQ, 0, {P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS}, {0}},
    [PG_REC] = {"REC", "RECORD", B_REC, V_SEQ, 0, {C_SOON, C_SOON, P_SGATE, P_SKEYS}, {"STEP", "NOTE"}},
    [PG_FX1] = {"FX1", "FILTER", B_FX, -1, 0, {P_CUT, P_RES, P_DRIVE, P_FENV}, {0}},
    [PG_FX2] = {"FX2", "DELAY", B_FX, -1, 0, {P_DTIME, P_DFB, P_DMIX, C_SOON}, {0, 0, 0, "SYNC"}},
    [PG_FX3] = {"FX3", "CHORUS", B_FX, -1, 3, SOON4, {"TYPE", "RATE", "DEPTH", "MIX"}},
    [PG_MTX] = {"MATRIX", "MODULATION", B_SEL, -1, 4, SOON4, {"ROW", "SOURCE", "DEST", "DEPTH"}},
    [PG_ENV1] = {"ENV1", "AMP", B_ENV, -1, 0, {P_ATK, P_DEC, P_SUS, P_REL}, {0}},
    [PG_ENV2] = {"ENV2", "MOD", B_ENV, -1, 3, SOON4, {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"}},
    [PG_LFO1] = {"LFO1", 0, B_LFO, V_LFO, 0, WAVE4, {0}},
    [PG_LFO1_SET] = {"LFO1", "SETTINGS", B_LFO, V_LFO, 0, {P_LRATE, P_LSYNC, P_LDEPTH, P_LDEST}, {0}},
    [PG_LFO2] = {"LFO2", "WINDOW", B_LFO, -1, 3, SOON4, {"ZOOM", "X", "Y", "FUNCTION"}},
    [PG_LFO2_SET] = {"LFO2", "SETTINGS", B_LFO, -1, 3, SOON4, {"RATE", "SYNC", "RETRIG", "PHASE"}},
    [PG_EDIT1] = {"EDIT1", 0, B_EDIT, V_CTX, 0, {C_ZOOM, C_X, C_Y, C_DETAIL}, {0}},
    [PG_EDIT2] = {"EDIT2", 0, B_EDIT, V_CTX, 0, {C_MORPH, C_SOON, C_EDGE, C_FUNC}, {0, "MORPH2"}},
    [PG_GLO1] = {"GLO1", "GLOBAL", B_GLO, -1, 0, {P_SCALE, P_ROOT, P_TEMPO, P_LATCH}, {0}},
    [PG_GLO2] = {"GLO2", "GLOBAL", B_GLO, -1, 0, {P_SWING, P_VOICES, P_KLOCK, C_THEME}, {0}},
};
/* the button groups, in ring order */
static const struct { uint8_t button, first, n; } GROUP[] = {
    {B_HOME, PG_HOME, 1}, {B_SAVE, PG_SAVE, 1}, {B_ARP, PG_ARP, 2}, {B_SEQ, PG_SEQ, 2}, {B_REC, PG_REC, 1},
    {B_FX, PG_FX1, 3}, {B_SEL, PG_MTX, 1}, {B_ENV, PG_ENV1, 2}, {B_LFO, PG_LFO1, 4}, {B_EDIT, PG_EDIT1, 2},
    {B_GLO, PG_GLO1, 2},
};
#define NGROUP ((int)(sizeof GROUP / sizeof GROUP[0]))
static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                       "PLAY", "REC", "OCT-", "OCT+"};
static const char *const VIEW_NAME[NVIEW] = {"OSC", "LFO1", "ARP", "SEQ"};

#define LONG_MS 500u                     /* a button held this long: its long press (fires once, while held) */
#define SHOW_MS 1500u                    /* a turned value, large in the header */
#define LIT_MS 400u                      /* a turned value's footer cell, bright */
#define PRE_LOAD_MS 300u                 /* PRESET: the preset loads this long after the last detent */
#define WARN_MS 2000u                    /* PRESET on an edited slot: a turn within this of the warning goes ahead */
#define UNDO_MS 3000u                    /* RANDOMIZE: a long EDIT within this undoes it */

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
    uint8_t rec_armed;                   /* record armed (REC long press; not stored) */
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
    int16_t mini_func, mini_morph;
} fu;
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
    int v = PG[p].view;
    return v == V_CTX ? fu.edit_view : v;
}

static int in_group(int p, int b)        /* page p is in button b's group */
{
    return PG[p].button == b;
}

static int ctl_param(int c)              /* the parameter a control edits now (LFO RATE follows SYNC) */
{
    if (c == P_LRATE && pv(ES, P_LSYNC))
        return P_LDIV;
    return c;
}

static const char *ctl_name(int i)
{
    int c = PG[fu.page].ctl[i];
    switch (c) {
    case C_ZOOM: return "ZOOM";
    case C_X: return "X";
    case C_Y: return "Y";
    case C_FUNC: return "FUNCTION";
    case C_MORPH: return "MORPH";
    case C_DETAIL: return "DETAIL";
    case C_EDGE: return "EDGE";
    case C_THEME: return "THEME";
    case C_SV_SLOT: return "SLOT";
    case C_SV_CUR: return "CURSOR";
    case C_SV_LET: return "LETTER";
    case C_SV_SPC: return "SPC/DEL";
    case C_SOON: return PG[fu.page].soon[i] ? PG[fu.page].soon[i] : "";
    case C_NONE: return "";
    }
    return REG[ctl_param(c)].name;
}

static void ctl_value(int i, char *o)
{
    int c = PG[fu.page].ctl[i], v = page_view(fu.page);
    const fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    int is2d = w ? fr_is2d(w->func) : 0;
    o[0] = 0;
    if (c <= C_ZOOM && c >= C_EDGE && !w)   /* a window's control, and no window */
        return;
    switch (c) {
    case C_ZOOM: {
        float mag = f_exp2((float)w->zoom / (float)FR_ZOOM_PER_OCT);
        t_cat(o, "x");
        if (mag < 10.0f)
            t_fix(o + 1, mag, 1, 0);
        else if (mag < 1000.0f)
            t_int(o + 1, (int32_t)(mag + 0.5f));
        else if (mag < 1000000.0f) {
            t_fix(o + 1, mag * 0.001f, mag < 10000.0f ? 1 : 0, 0);
            t_cat(o, "K");
        } else {
            t_fix(o + 1, mag * 0.000001f, 1, 0);
            t_cat(o, "M");
        }
        break;
    }
    case C_X:
        if (is2d)                        /* the window's centre on the real axis */
            t_fix(o, fr_re_centre(w), w->zoom > 24 ? 4 : 3, 0);
        else                             /* the centre's place in the period */
            t_fix(o, (float)(w->x >> 8) * (1.0f / 16777216.0f), 3, 0);
        break;
    case C_Y:
        if (is2d) {
            t_fix(o, w->y, w->zoom > 24 ? 4 : 3, 0);
            t_cat(o, "I");
        } else {
            t_fix(o, w->y, 2, 1);
        }
        break;
    case C_FUNC:
        t_cat(o, FR_SHORT[w->func]);
        break;
    case C_MORPH:
        t_int(o, w->morph);
        break;
    case C_DETAIL:
        t_int(o, w->detail);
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
    case C_SOON:
        t_cat(o, "--");
        break;
    case C_NONE:
        break;
    default:
        par_fmt(ctl_param(c), pv(ES, ctl_param(c)), o);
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
static void view_changed(int v)
{
    ES->vdirty[v] = 1;
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

static void param_changed(int id)
{
    slot_apply(ES);
    if (REG[id].scope == SC_GLOBAL)      /* the clock, the screen: the settings, not the preset */
        settings_touch();
    else
        ES->dirty = 1;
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
        char c = ES->name[i];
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
    for (i = 0; i < PRE_NAME; i++)
        if (fu.sv_name[i] != ' ')
            end = i + 1;
    fu.sv_cur = (uint8_t)(end < PRE_NAME ? end : PRE_NAME - 1);   /* after the name: ready to add to it */
}

static void save_turn(int c, int32_t d)
{
    int i, n = d < 0 ? -d : d;
    char *nm = fu.sv_name;
    switch (c) {
    case C_SV_SLOT:
        fu.sv_slot = (uint8_t)((fu.sv_slot - 1 + d % NPRESETS + NPRESETS) % NPRESETS + 1);
        break;
    case C_SV_CUR: {
        int k = fu.sv_cur + d;
        fu.sv_cur = (uint8_t)(k < 0 ? 0 : k > PRE_NAME - 1 ? PRE_NAME - 1 : k);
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
                for (i = PRE_NAME - 1; i > fu.sv_cur; i--)
                    nm[i] = nm[i - 1];
                nm[fu.sv_cur] = ' ';
            } else {
                for (i = fu.sv_cur; i < PRE_NAME - 1; i++)
                    nm[i] = nm[i + 1];
                nm[PRE_NAME - 1] = ' ';
            }
        }
        break;
    }
    fu.redraw |= RD_MAIN;
}

static void turn(int i, int32_t d, int mult)   /* K1..K4: d detents at speed mult (1, 4 or 16) */
{
    int c = PG[fu.page].ctl[i], v = page_view(fu.page);
    int m4 = mult < 4 ? mult : 4, m16 = mult;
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
    if (c <= C_SV_SLOT && c >= C_SV_SPC) {   /* the SAVE page */
        save_turn(c, d);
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
    switch (c) {                         /* a window: a slow detent is the finest step, a fast spin up to 4 or 16 */
    case C_ZOOM: {                       /* a quarter octave a detent */
        int z = w->zoom + d * m4, zm = fr_zoom_max(w->func);
        w->zoom = (int16_t)(z < 0 ? 0 : z > zm ? zm : z);
        break;
    }
    case C_X: {                          /* a 256th of the window a detent */
        float width = f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT);
        w->x += (uint32_t)(int32_t)((float)(d * m16) * width * (1.0f / 256.0f) * F_Q32);
        break;
    }
    case C_Y:
        if (fr_is2d(w->func)) {          /* the scanline: a 256th of the window's width */
            float width = 4.0f * f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT);
            w->y = f_clamp(w->y + (float)(d * m16) * width * (1.0f / 256.0f), -2.0f, 2.0f);
        } else {                         /* a 64th of the window's height */
            w->y = f_clamp(w->y + (float)(d * m16) * (1.0f / 64.0f), -8.0f, 8.0f);
        }
        break;
    case C_FUNC:
        fr_defaults(w, (int)((w->func + (uint32_t)(d % FR_NFUNC + FR_NFUNC)) % FR_NFUNC));
        break;
    case C_MORPH: {
        int m = w->morph + d * m4;
        w->morph = (uint8_t)(m < 0 ? 0 : m > 100 ? 100 : m);
        break;
    }
    case C_DETAIL: {
        int m = w->detail + d;
        w->detail = (uint8_t)(m < 0 ? 0 : m > FR_DETAIL_MAX ? FR_DETAIL_MAX : m);
        break;
    }
    case C_EDGE:
        w->edge = (uint8_t)((w->edge + (uint32_t)(d % FR_NEDGE + FR_NEDGE)) % FR_NEDGE);
        break;
    }
    view_changed(v);
}

static int is_edit(int p) { return p == PG_EDIT1 || p == PG_EDIT2; }

static void go_page(int p)
{
    if (is_edit(p) && !is_edit(fu.page))   /* the EDIT pages reached any way but EDIT on a window: the oscillator */
        fu.edit_view = V_OSC;
    if (p == PG_SAVE && fu.page != PG_SAVE)
        sv_init();
    fu.page = (uint8_t)p;
    fu.shown = -1;
    fu.redraw |= RD_ALL;
}

static void group_button(int b)          /* the group's first page; pressed again in the group, its next */
{
    int g;
    for (g = 0; g < NGROUP; g++)
        if (GROUP[g].button == b) {
            int p = fu.page;
            if (p >= GROUP[g].first && p < GROUP[g].first + GROUP[g].n)
                go_page(GROUP[g].first + (p - GROUP[g].first + 1) % GROUP[g].n);
            else
                go_page(GROUP[g].first);
            return;
        }
}

static void edit_button(void)            /* EDIT follows the window on screen (section 3.1) */
{
    int v = page_view(fu.page);
    if (is_edit(fu.page)) {
        go_page(fu.page == PG_EDIT1 ? PG_EDIT2 : PG_EDIT1);
        return;
    }
    fu.page = PG_EDIT1;                  /* (go_page would reset the window) */
    fu.edit_view = (uint8_t)(v >= 0 ? v : V_OSC);
    fu.shown = -1;
    fu.redraw |= RD_ALL;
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

static int preset_write(int si, int n)   /* slot si's working copy into preset n (1..64): one bank rewritten */
{
    int b = (n - 1) / PRE_PER_BANK;
    if (bu_held)
        return -1;
    slot_to_pre(&slot[si], &pre_tmp);
    bank_read(b);
    BK->p[(n - 1) % PRE_PER_BANK] = pre_tmp;
    if (bank_write(b) != 0)
        return -1;
    names_from_bank(b);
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

static void randomize(void)              /* long EDIT on EDIT1/EDIT2 (section 6.12); again within 3 s: undo */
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
    pre_randomize(&pre_tmp, &rng_state);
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
    static const uint8_t SOON_ON[] = {P_CHO_ON, P_MTX_ON, P_ENV2_ON, P_LFO2_ON};
    int on = !pv(ES, id), k;
    const char *what = on ? "ON" : id == P_FLT_ON ? "BYPASS" : "OFF";
    pset(ES, id, on);
    param_changed(id);
    for (k = 0; k < (int)sizeof SOON_ON; k++)
        if (SOON_ON[k] == id)
            what = on ? "ON - COMING IN V2" : "OFF - COMING IN V2";
    app_say(REG[id].name, what);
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
    case B_REC:
        fu.rec_armed ^= 1u;
        app_say(fu.rec_armed ? "RECORD ARMED" : "RECORD OFF", fu.rec_armed ? "RECORDING COMES IN V2" : "");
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
    case B_SEL: toggle(P_MTX_ON); break;
    case B_ENV: toggle(P_ENV2_ON); break;
    case B_LFO: toggle(p == PG_LFO2 || p == PG_LFO2_SET ? P_LFO2_ON : P_LFO1_ON); break;
    case B_GLO: toggle(P_SCALE_ON); break;
    case B_EDIT: randomize(); break;     /* (only on EDIT1/EDIT2: has_long) */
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
    case B_REC:
        if (fu.page == PG_REC)
            app_say("REC", "NOTHING RECORDED YET");
        else
            go_page(PG_REC);
        break;
    case B_EDIT: edit_button(); break;
    default: group_button(b); break;
    }
}

static int acts_on_press(int b) { return b == B_PLAY || b == B_OCTDN || b == B_OCTUP; }
static int has_long(int b) { return !acts_on_press(b) && (b != B_EDIT || is_edit(fu.page)); }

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

static void input(void)
{
    uint32_t btn = plat_buttons(), keys, k, now = plat_ms();
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(fu.keys & bit)) {
            int note = 53 + (int)k + 12 * pv(ES, P_OCT);
            if (pv(ES, P_KLOCK))
                note = scale_quantize(scale_eff(ES), pv(ES, P_ROOT), note);
            note = note < 0 ? 0 : note > 127 ? 127 : note;
            fu.key_note[k] = (uint8_t)note;
            fu.key_slot[k] = ed_slot;
            synth_event(ed_slot, EV_NOTE_ON, note, touch_vel(k));
        } else if (!(keys & bit) && (fu.keys & bit)) {
            synth_event(fu.key_slot[k], EV_NOTE_OFF, fu.key_note[k], 0);
        }
    }
    for (k = 0; k < NB; k++) {
        uint32_t on = btn >> k & 1u, was = fu.btn >> k & 1u;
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
            go_page((int)((fu.page + (d % NPAGE) + NPAGE) % NPAGE));
        } else if (k == EN_ALGO) {       /* the edited slot */
            char t[24] = "SLOT ", u[8];
            ed_slot = (uint8_t)((ed_slot + (d % NSLOTS) + NSLOTS) % NSLOTS);
            palette_set((uint32_t)slot_theme(ed_slot));
            t_int(u, ed_slot + 1);
            t_cat(t, u);
            app_say(t, NSLOTS > 1 ? "" : "4 SLOTS COME IN V2");
            fu.pre_pending = 0;
            settings_touch();
            fu.redraw |= RD_ALL;
        } else if (k == EN_PRESET) {
            preset_turn(d, now);
        } else {
            int i = (int)(k - EN_K1);
            turn(i, d, mult);
            fu.turned_at[i] = now;
            if (PG[fu.page].ctl[i] != C_SOON) {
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
    uint32_t b = 1u << PG[fu.page].button, dim = 0, keys = fu.keys, mid = 0, k;
    int s;
    if (fu.rec_armed)                    /* PLAY: red while record is armed, green while the transport runs */
        b |= 1u << B_PLAY;
    else if (syn_st[ed_slot].seq_playing)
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
    const fr_view_t *w = &ES->view[v];
    const int32_t mw = 64, mh = 40, x0 = 240 - 64 - 3, y0 = 3;
    float re0, re1, it, ib, wr0, wr1, wim;
    int32_t x, y, sx0, sx1, sy;
    if (fu.mini_func != w->func || fu.mini_morph != w->morph) {
        fr_overview(w->func, w->morph, fu.mini, mw, mh);
        fu.mini_func = w->func;
        fu.mini_morph = w->morph;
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

static void draw_steps_arp(int32_t mid, int32_t amp, int dim)
{
    int steps = pv(ES, P_ASTEPS), held = syn_st[ed_slot].arp_held, pool = (held ? held : 3) * pv(ES, P_AOCT), j;
    int cur = syn_st[ed_slot].arp_step;
    for (j = 1; j < pool; j++)           /* the pool's notes as levels */
        hline_dotted(mid + amp - (2 * amp * j) / pool, 6, C_LINE);
    for (j = 0; j < steps; j++) {
        int32_t xa = j * 240 / steps, xb = (j + 1) * 240 / steps;
        int idx = mus_arp_index(ES->arp_v[j], pool);
        int32_t y = mid + amp - (2 * amp * (2 * idx + 1)) / (2 * pool);
        uint16_t c = j == cur ? C_WHITE : dim ? C_GRAY : C_AMB;
        if (j)
            vline_dotted(xa, mid - amp, mid + amp, 4, C_LINE);
        cv_rect(xa + 2, y - 1, xb - xa - 3, 3, c);
        cv_rect((xa + xb) / 2 - 1, wy((int32_t)(ES->arp_v[j] * 127.0f), mid, amp) - 1, 3, 3, c);
    }
}

static void draw_steps_seq(int32_t mid, int32_t amp, int dim)
{
    int steps = pv(ES, P_SSTEPS), half = pv(ES, P_SRANGE) * scale_len(scale_eff(ES)) / 2, j;
    int cur = syn_st[ed_slot].seq_step;
    if (half < 1)
        half = 1;
    for (j = 0; j < steps; j++) {
        int32_t xa = j * 240 / steps, xb = (j + 1) * 240 / steps;
        int32_t y = mid - (syn_pat[ed_slot].seq_deg[j] * amp) / half;
        uint16_t c = j == cur ? C_WHITE : dim ? C_GRAY : C_AMB;
        if (j)
            vline_dotted(xa, mid - amp, mid + amp, 4, C_LINE);
        if (syn_pat[ed_slot].seq_gate[j]) {       /* a note: a bar, its height the velocity */
            int32_t vh = 2 + syn_pat[ed_slot].seq_vel[j] / 32;
            cv_rect(xa + 2, y - vh / 2, xb - xa - 3, vh, c);
        } else {                         /* a rest: an outline */
            cv_rect(xa + 2, y, xb - xa - 3, 1, j == cur ? C_WHITE : C_DIM);
        }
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

static void draw_view_area(int v, int dim)
{
    const int32_t h = MAIN_H, mid = h / 2, amp = h / 2 - 6;
    const fr_view_t *w = &ES->view[v];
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
    draw_cols(&ES->cols[v], !is2d && !dim, dim || steps ? C_GRAY : C_HI, mid, amp);
    if (v == V_ARP)
        draw_steps_arp(mid, amp, dim);
    if (v == V_SEQ) {
        draw_steps_seq(mid, amp, dim);
        if (syn_st[ed_slot].seq_step >= 0 && syn_pat[ed_slot].seq_gate[syn_st[ed_slot].seq_step]) {
            char t[8];
            note_text(syn_st[ed_slot].last_note, t);
            cv_text(4, 2, &FONT_B, t, C_WHITE);
        }
    }
    if (v == V_LFO) {                    /* the LFO's position on its curve */
        int32_t x = (int32_t)(syn_st[ed_slot].lfo_phase * 240.0f), y = wy((int32_t)(syn_st[ed_slot].lfo_val * 127.0f), mid, amp);
        vline_dotted(x, mid - amp, mid + amp, 2, C_GRAY);
        cv_rect(x - 2, y - 2, 5, 5, C_WHITE);
    }
    if (is2d)
        draw_minimap(v);
    if (v == V_OSC && job.busy)          /* evaluating: how far */
        cv_rect(0, h - 2, (int32_t)(job.pos * 240u / SYN_TABLE), 2, C_AMB);
}

static void draw_env(void)
{
    const int32_t top = 14, bot = MAIN_H - 14, h = bot - top;
    float a = time_of(pv(ES, P_ATK)), d = time_of(pv(ES, P_DEC)), r = time_of(pv(ES, P_REL));
    float s = (float)pv(ES, P_SUS) * 0.01f;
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
    t_cat(t, BTN_NAME[PG[fu.page].button]);
    cv_rect(0, MAIN_H - 17, text_w(&FONT_XS, t) + 10, 17, C_BLACK);
    cv_text(5, MAIN_H - 16, &FONT_XS, t, C_GRAY);
}

static void draw_soon(void)              /* a page a later phase builds */
{
    char t[32], u[8];
    const page_t *pg = &PG[fu.page];
    t[0] = 0;
    t_cat(t, pg->title);
    t_cat(t, " ");
    t_cat(t, pg->sub);
    text_centre(46, &FONT_S, t, C_GRAY);
    text_centre(68, &FONT_M, "COMING IN V2", C_HI);
    t[0] = 0;
    t_cat(t, "PHASE ");
    t_int(u, pg->phase);
    t_cat(t, u);
    t_cat(t, " OF THE PLAN");
    text_centre(100, &FONT_XS, t, C_DIM);
}

static void draw_home(void)              /* the preset, large; the oscillator's waveform below (phase 6: a scope) */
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
    cv_text(10, 44, &FONT_XS, FR_NAME[ES->view[V_OSC].func], C_GRAY);
    hline_dotted(118, 3, C_DIM);
    draw_cols(&ES->cols[V_OSC], 0, C_HI, 118, 40);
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
    cv_rect(4, 28, 232, 36, C_LINE);
    cv_rect(5, 29, 230, 34, C_BLACK);
    for (i = 0; i < PRE_NAME; i++) {
        char c[2] = {fu.sv_name[i], 0};
        int on = i == fu.sv_cur;
        x = 12 + i * 12;
        if (on)
            cv_rect(x - 1, 32, 12, 28, C_HI);
        if (c[0] == ' ')                 /* a space: a dot, so the cells can be counted */
            cv_rect(x + 4, 52, 2, 2, on ? C_BLACK : C_DIM);
        else
            cv_text(x + (11 - text_w(&FONT_B, c)) / 2, 38, &FONT_B, c, on ? C_BLACK : C_WHITE);
    }
    t[0] = 0;
    t_cat(t, "NOW IN ");
    t_cat(t, u);
    t_cat(t, ": ");
    name_of(fu.sv_slot, u);
    t_cat(t, u);
    cv_text(10, 74, &FONT_XS, t, fu.sv_slot == ES->preset ? C_GRAY : C_AMB);
    text_centre(104, &FONT_S, "PRESS SAVE TO WRITE", C_WHITE);
    text_centre(126, &FONT_XS, "ANY PAGE BUTTON LEAVES WITHOUT SAVING", C_DIM);
}

static void draw_filter(void)            /* FX1: the low-pass response, 20 Hz .. 20 kHz, +12 .. -36 dB */
{
    const int32_t top = 8, h = 110;
    float fc = cut_of(pv(ES, P_CUT)), k = 2.0f - 1.9f * (float)pv(ES, P_RES) * 0.01f;
    int32_t x, py = 0, xc, on = pv(ES, P_FLT_ON);
    char t[40], u[16];
    for (x = 0; x < 240; x++) {
        float f = 20.0f * f_exp2((float)x * (10.0f / 240.0f)), wv = f / fc;
        float den = (1.0f - wv * wv) * (1.0f - wv * wv) + (wv * k) * (wv * k);
        float db = on ? -10.0f * 0.30103f * f_log2(den > 1e-9f ? den : 1e-9f) : 0.0f;
        int32_t y = top + (int32_t)((12.0f - db) * (float)h / 48.0f);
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
    t_cat(t, "DRIVE ");
    par_fmt(P_DRIVE, pv(ES, P_DRIVE), u);
    t_cat(t, u);
    t_cat(t, "   FLT ENV ");
    par_fmt(P_FENV, pv(ES, P_FENV), u);
    t_cat(t, u);
    cv_text(6, top + h + 12, &FONT_XS, t, C_GRAY);
}

static void draw_delay(void)             /* FX2: the repeats over two seconds, each bar its level */
{
    const int32_t base = 120, h = 96;
    float tm = dms_of(pv(ES, P_DTIME)) * 0.001f, fb = (float)pv(ES, P_DFB) * 0.01f;
    float mix = (float)pv(ES, P_DMIX) * 0.01f, a = mix;
    int on = pv(ES, P_DLY_ON), k;
    uint16_t c = on ? C_HI : C_DIM;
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
        uint16_t c = fu.sounding >> s & 1u ? PALETTES[slot_theme(s) % NTHEME].c[4] : C_DIM;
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
    cv_text(xr - w, 6, &FONT_XS, t, pv(ES, P_SCALE_ON) ? C_GRAY : C_DIM);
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
            name_of(n, t);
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
        x = cv_text(6, 20, &FONT_B, PG[fu.page].title, C_HI);
        if (is_edit(fu.page)) {
            x = cv_text(x + 8, 21, &FONT_S, VIEW_NAME[v], C_WHITE);
            cv_text(x + 8, 21, &FONT_S, FR_NAME[ES->view[v].func], C_GRAY);
        } else if (PG[fu.page].sub) {
            cv_text(x + 8, 21, &FONT_S, PG[fu.page].sub, C_WHITE);
        } else if (v >= 0) {
            cv_text(x + 8, 21, &FONT_S, FR_NAME[ES->view[v].func], C_WHITE);
        }
        if (fu.page == PG_GLO2) {        /* the CPU meter, while GLO2 is open */
            cpu_text(t);
            cv_text(236 - text_w(&FONT_XS, t), 22, &FONT_XS, t, C_AMB);
        }
    }
    cv_rect(0, TOP_H - 1, 240, 1, C_LINE);
    cv_blit(0, 0);
}

static void draw_main(void)
{
    int p = fu.page, v = page_view(p);
    cv_begin(240, MAIN_H, C_BLACK);
    switch (p) {
    case PG_HOME: draw_home(); break;
    case PG_SAVE: draw_save(); break;
    case PG_REC:
        draw_view_area(V_SEQ, 1);
        cv_rect(30, 60, 180, 30, C_BLACK);
        text_centre(66, &FONT_S, "RECORDING COMES IN V2", C_HI);
        break;
    case PG_FX1: draw_filter(); break;
    case PG_FX2: draw_delay(); break;
    case PG_ENV1: draw_env(); break;
    case PG_GLO1: draw_glo(); break;
    case PG_GLO2: draw_glo2(); break;
    default:
        if (PG[p].phase || v < 0)
            draw_soon();
        else
            draw_view_area(v, p == PG_ARP_SET || p == PG_SEQ_SET || p == PG_LFO1_SET);
        break;
    }
    draw_off_tag();
    cv_blit(0, MAIN_Y);
}

static void draw_foot(void)
{
    char u[16];
    int i;
    uint32_t now = plat_ms();
    cv_begin(240, FOOT_H, C_BLACK);
    cv_rect(0, 0, 240, 1, C_LINE);
    for (i = 0; i < 4; i++) {
        int soon = PG[fu.page].ctl[i] == C_SOON, lit = fu.turned_at[i] && now - fu.turned_at[i] < LIT_MS;
        int32_t x = i * 60;
        char k[4] = {'K', (char)('1' + i), 0, 0};
        if (i)
            cv_rect(x, 4, 1, FOOT_H - 8, C_LINE);
        cv_text(x + 5, 3, &FONT_T, k, C_DIM);
        cv_text(x + 19, 3, &FONT_T, ctl_name(i), soon ? C_DIM : C_GRAY);
        ctl_value(i, u);                 /* (a long value in the small font: the cell is 60 wide) */
        cv_text(x + 5, text_w(&FONT_S, u) > 53 ? 20 : 17, text_w(&FONT_S, u) > 53 ? &FONT_XS : &FONT_S, u,
                soon ? C_DIM : lit ? C_WHITE : C_HI);
    }
    cv_blit(0, FOOT_Y);
}

/* ================================================================ contract */
#define DELAY_N 16384u                   /* a slot's delay line: 371 ms */
static float fz_delay[NSLOTS * DELAY_N] PLAT_POOL;

static void midi_out_cb(int s, int on, int note, int vel)   /* the render's notes, to USB: slot s on channel s + 1 */
{
    if (on)
        plat_midi_send(0x09u | (0x90u | (uint32_t)s) << 8 | (uint32_t)note << 16 | (uint32_t)vel << 24, TO_USB);
    else
        plat_midi_send(0x08u | (0x80u | (uint32_t)s) << 8 | (uint32_t)note << 16, TO_USB);
}

static void midi_in(void)                /* in the render: the packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu, ch = st & 0x0Fu;
        int s = ch < (uint32_t)NSLOTS ? (int)ch : ed_slot;   /* channel n: slot n; the others: the edited slot */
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

static void load_all(void)               /* the settings, the names and the slots' presets, as at power-on */
{
    int s, found;
    settings_load();
    found = names_load();
    first_run = !found;                  /* no bank at all: make them (app_ui_init). Never over banks that exist */
    if (first_run) {                     /* the slots start on presets 1..4, drawn now as app_ui_init will draw them */
        rng_seed = rng_state = seed_make();
        factory_bank(0, &rng_state);
        for (s = 0; s < NSLOTS; s++)
            if (!(s == 0 && migrated)) {
                pre_to_slot(&BK->p[s % PRE_PER_BANK], &slot[s]);
                slot[s].preset = (uint8_t)(s + 1);
                slot[s].dirty = 0;
            }
        for (s = 0; s < PRE_FACTORY; s++) {   /* (the rest read as INIT already: no bank) */
            int i;
            for (i = 0; i < PRE_NAME; i++)
                pre_names[s][i] = 0;
            for (i = 0; i < PRE_NAME && PUN[s][i]; i++)
                pre_names[s][i] = PUN[s][i];
        }
    } else {
        for (s = 0; s < NSLOTS; s++)
            if (!(s == 0 && migrated))
                slot_from_preset(s, slot[s].preset);
    }
    themes_init();
    fu.pre_pending = 0;
    fu.rnd_at = 0;
}

void app_init(void)
{
    int v, s;
    load_all();
    synth_init(fz_delay, DELAY_N);
    for (s = 0; s < NSLOTS; s++) {
        synth_defaults(&syn_par[s]);
        slot_apply(&slot[s]);
        for (v = 0; v < NVIEW; v++)
            slot[s].vdirty[v] = 1;
    }
    syn_midi_out = midi_out_cb;
    themes_init();
    job.busy = 0;
    while (jobs_pending())
        jobs_run(0);                     /* every window ready before the first note */
    fu.mini_func = -1;
}

static void first_run_make(void)         /* the 16 banks (section 5.3): about a second, with the sound running */
{
    int b;
    cv_begin(240, MAIN_H, C_BLACK);
    text_centre(50, &FONT_M, "MAKING PRESETS", C_HI);
    text_centre(84, &FONT_XS, "32 FACTORY SOUNDS AND 32 INITS", C_GRAY);
    cv_blit(0, MAIN_Y);
    rng_state = rng_seed;
    for (b = 0; b < NBANKS; b++) {
        factory_bank(b, &rng_state);
        bank_write(b);
        names_from_bank(b);
    }
    banks_made = 1;
    first_run = 0;
    settings_save();
}

void app_ui_init(void)
{
    touch_on(1);
    palette_set((uint32_t)slot_theme(ed_slot));
    lcd_fill(0, 0, 240, 240, C_BLACK);
    if (first_run)
        first_run_make();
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
    if (jobs_run(4u))
        fu.redraw |= RD_MAIN;
    if (job.busy && job.slot == ed_slot && v == V_OSC)   /* the progress bar */
        fu.redraw |= RD_MAIN;
    if (syn_st[ed_slot].arp_step != fu.last_arp || syn_st[ed_slot].seq_step != fu.last_seq ||
        syn_st[ed_slot].seq_playing != fu.last_play) {
        fu.last_arp = syn_st[ed_slot].arp_step;
        fu.last_seq = syn_st[ed_slot].seq_step;
        fu.last_play = syn_st[ed_slot].seq_playing;
        if (v == V_ARP || v == V_SEQ)
            fu.redraw |= RD_MAIN;
        fu.redraw |= RD_TOP;
    }
    for (s = 0; s < NSLOTS; s++)         /* the header's dots: which slots sound */
        if (syn_st[s].notes[0] | syn_st[s].notes[1] | syn_st[s].notes[2] | syn_st[s].notes[3])
            snd |= (uint8_t)(1u << s);
    if (snd != fu.sounding) {
        fu.sounding = snd;
        fu.redraw |= RD_TOP;
    }
    if (v == V_LFO && now - fu.last_anim >= 33u) {   /* the LFO's dot, 30 times a second */
        fu.last_anim = now;
        fu.redraw |= RD_MAIN;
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
    else if (!strcmp(what, "theme"))
        *got = slot_theme(ed_slot);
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
        *got = name_is(ES->name, PUN[0]);
    else if (!strcmp(what, "name_len"))
        for (*got = 0; ES->name[*got]; ++*got)
            ;
    else if (!strncmp(what, "name_", 5) && what[5] >= '0' && what[5] <= '9')   /* name_I: the name's letter I */
        *got = atoi(what + 5) < PRE_NAME ? (int)(unsigned char)ES->name[atoi(what + 5)] : -1;
    else if (!strncmp(what, "pname_", 6))    /* pname_N: preset N's name table entry, its first letter */
        *got = (int)(unsigned char)pre_names[(atoi(what + 6) - 1) & (NPRESETS - 1)][0];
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
    else if (what[0] == 'p' && what[1] >= '0' && what[1] <= '9' && atoi(what + 1) < NPARAM)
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
    for (i = 0; i < NVIEW; i++)
        st.view[i] = tmp.view[i];
    for (i = 0; i < V1_NPARAM; i++)
        st.p[i] = REG[i].def;
    st.p[P_AMODE] = ARP_LATCH;
    st.p[P_THEME] = 3;
    plat_store_save(OBJ_SETTINGS, &st, st.size);
}
#endif
