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

/* =================================================================== slots */
enum { V_OSC, V_LFO, V_ARP, V_SEQ, NVIEW };

typedef struct {
    int16_t val[NPARAM];                 /* the preset's values by registry ID (SC_GLOBAL ones: glob[] instead) */
    fr_view_t view[NVIEW];               /* its fractal windows */
    uint8_t dirty;                       /* changed since the last save: SAVE is lit */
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

/* The CPU meter (docs/PLAN-V2.md section 11): app_render's time as a share of the block's own length (256 frames =
 * 5.8 ms), from plat_ticks24 (24 ticks a microsecond). Written by the render, read by the screen: single words. */
static volatile float cpu_avg;           /* 0..1+, smoothed over about 0.2 s */
static volatile float cpu_peak;          /* the most of the last whole second */
static float cpu_win;                    /* (the render's: the most so far this second, and its frames) */
static uint32_t cpu_win_n;

/* ================================================================ settings */
/* v1's stored form, kept as it is so the sound saved on the FM-1 still loads: the edited slot's values and windows,
 * and the globals, in one object. Phase 2 replaces it with the preset banks and a "FRC2" settings object. */
#define SET_MAGIC 0x31435246u            /* "FRC1" */
typedef struct {
    uint32_t magic;
    uint16_t size, nparam;
    fr_view_t view[NVIEW];
    int16_t p[NPARAM];                   /* by registry ID: IDs 0..34 are v1's enum */
} fz_settings_t;

static void view_default(slot_t *s, int v)
{
    static const uint8_t FUNC[NVIEW] = {FR_WEIER, FR_TAKAGI, FR_FBM, FR_WEIER};
    fr_view_t *w = &s->view[v];
    w->edge = FR_FOLD;
    w->detail = v == V_OSC ? FR_DETAIL_DEFAULT : 4;   /* smoother windows for the slow parts */
    fr_defaults(w, FUNC[v]);
    if (v == V_SEQ)
        w->morph = 70;                   /* a rougher curve: more varied melodies */
}

static void slot_defaults(slot_t *s)
{
    int i;
    for (i = 0; i < NVIEW; i++)
        view_default(s, i);
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_PRESET)
            s->val[i] = REG[i].def;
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
    for (i = 0; i < NVIEW; i++) {
        fr_view_t *w = &s->view[i];
        if (w->func >= FR_NFUNC || w->edge >= FR_NEDGE || w->detail > FR_DETAIL_MAX || w->morph > 100 ||
            w->zoom < 0 || w->zoom > fr_zoom_max(w->func) || !(w->y == w->y) || w->y > 8.0f || w->y < -8.0f)
            view_default(s, i);
    }
    for (i = 0; i < NPARAM; i++)
        if (pv(s, i) < REG[i].lo || pv(s, i) > REG[i].hi)
            pset(s, i, REG[i].def);
}

static void settings_load(void)
{
    static fz_settings_t st;
    int i, s;
    glob_defaults();
    for (s = 0; s < NSLOTS; s++)
        slot_defaults(&slot[s]);
    if (plat_store_load(OBJ_SETTINGS, &st, sizeof st) == (int)sizeof st && st.magic == SET_MAGIC &&
        st.size == sizeof st && st.nparam == NPARAM) {
        for (i = 0; i < NVIEW; i++)
            slot[0].view[i] = st.view[i];
        for (i = 0; i < NPARAM; i++)
            pset(&slot[0], i, st.p[i]);
    }
    for (s = 0; s < NSLOTS; s++)
        slot_sanitise(&slot[s]);
}

static int settings_save(const slot_t *s)
{
    static fz_settings_t st;
    int i;
    st.magic = SET_MAGIC;
    st.size = (uint16_t)sizeof st;
    st.nparam = NPARAM;
    for (i = 0; i < NVIEW; i++)
        st.view[i] = s->view[i];
    for (i = 0; i < NPARAM; i++)
        st.p[i] = (int16_t)pv(s, i);
    return plat_store_save(OBJ_SETTINGS, &st, sizeof st);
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
    s->lfo_depth = (float)P(P_LDEPTH) * 0.01f;
    s->lfo_dest = P(P_LDEST);
    s->lfo_sync = P(P_LSYNC);
    s->lfo_div = P(P_LDIV);
    s->arp_mode = P(P_AMODE);
    s->arp_div = P(P_ADIV);
    s->arp_oct = P(P_AOCT);
    s->arp_steps = P(P_ASTEPS);
    s->arp_gate = (float)P(P_AGATE) * 0.01f;
    s->seq_steps = P(P_SSTEPS);
    s->seq_div = P(P_SDIV);
    s->seq_keys = P(P_SKEYS);
    s->seq_gate = (float)P(P_SGATE) * 0.01f;
    s->scale = P(P_SCALE);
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
        mus_seq_build(vals, rough, steps, pv(s, P_SRANGE), pv(s, P_SCALE), pv(s, P_SDENS), pat->seq_deg,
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
enum { PG_OSC, PG_LFO, PG_ARP, PG_SEQ, PG_LFO_SET, PG_ARP_SET, PG_SEQ_SET, PG_ENV, PG_FX, PG_GLO, NPAGE };
/* a page's seven controls: K1..K4, SELECT, ALGO, PRESET. >= 0: a parameter; < 0: a window control */
enum { S_NONE = -1, S_ZOOM = -2, S_X = -3, S_Y = -4, S_FUNC = -5, S_MORPH = -6, S_DETAIL = -7, S_EDGE = -8 };
#define WAVE_CTLS {S_ZOOM, S_X, S_Y, S_FUNC, S_MORPH, S_DETAIL, S_EDGE}
static const struct {
    const char *title, *sub;
    int8_t view;                         /* the window it shows (-1: none) */
    int8_t ctl[7];
} PG[NPAGE] = {
    [PG_OSC] = {"OSC", 0, V_OSC, WAVE_CTLS},
    [PG_LFO] = {"LFO", 0, V_LFO, WAVE_CTLS},
    [PG_ARP] = {"ARP", 0, V_ARP, WAVE_CTLS},
    [PG_SEQ] = {"SEQ", 0, V_SEQ, WAVE_CTLS},
    [PG_LFO_SET] = {"LFO", "SETTINGS", V_LFO, {P_LRATE, P_LDEPTH, P_LDEST, P_LSYNC, S_NONE, S_NONE, S_NONE}},
    [PG_ARP_SET] = {"ARP", "SETTINGS", V_ARP, {P_AMODE, P_ADIV, P_AOCT, P_AGATE, P_ASTEPS, S_NONE, S_NONE}},
    [PG_SEQ_SET] = {"SEQ", "SETTINGS", V_SEQ, {P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS, P_SGATE, P_SKEYS, S_NONE}},
    [PG_ENV] = {"ENV", "AMP ENVELOPE", -1, {P_ATK, P_DEC, P_SUS, P_REL, S_NONE, S_NONE, S_NONE}},
    [PG_FX] = {"FX", "FILTER  DELAY", -1, {P_CUT, P_RES, P_FENV, P_DRIVE, P_DTIME, P_DFB, P_DMIX}},
    [PG_GLO] = {"GLO", "GLOBAL", -1, {P_SCALE, P_ROOT, P_TEMPO, P_KLOCK, P_SWING, P_VOICES, P_THEME}},
};
static const uint8_t PAGE_BUTTON[NPAGE] = {B_HOME, B_LFO, B_ARP, B_SEQ, B_LFO, B_ARP, B_SEQ, B_ENV, B_FX, B_GLO};

static struct {
    uint8_t page;
    uint8_t redraw;                      /* bits: 1 top, 2 main, 4 footer */
    char msg[2][24];
    uint32_t msg_until;
    uint32_t keys, btn;
    uint8_t key_note[NKEYS];             /* the note each held key sent (its release sends the same) */
    uint32_t turned_at[7];
    uint32_t last_anim;
    int32_t last_arp, last_seq, last_play;
    uint8_t mini[64 * 40];               /* a 2-D function's overview, for the minimap */
    int16_t mini_func, mini_morph;
} fu;
#define RD_TOP 1u
#define RD_MAIN 2u
#define RD_FOOT 4u
#define RD_ALL 7u

static int ctl_param(int s)             /* the parameter a slot edits now (LFO RATE follows SYNC) */
{
    if (s == P_LRATE && pv(ES, P_LSYNC))
        return P_LDIV;
    return s;
}

static const char *ctl_name(int s)
{
    switch (s) {
    case S_ZOOM: return "ZOOM";
    case S_X: return "X";
    case S_Y: return "Y";
    case S_FUNC: return "FUNCTION";
    case S_MORPH: return "MORPH";
    case S_DETAIL: return "DETAIL";
    case S_EDGE: return "EDGE";
    case S_NONE: return "";
    }
    return REG[ctl_param(s)].name;
}

static void ctl_value(int s, char *o)
{
    const fr_view_t *w = PG[fu.page].view >= 0 ? &ES->view[PG[fu.page].view] : 0;
    int is2d = w ? fr_is2d(w->func) : 0;
    o[0] = 0;
    switch (s) {
    case S_ZOOM: {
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
    case S_X:
        if (is2d)                        /* the window's centre on the real axis */
            t_fix(o, fr_re_centre(w), w->zoom > 24 ? 4 : 3, 0);
        else                             /* the centre's place in the period */
            t_fix(o, (float)(w->x >> 8) * (1.0f / 16777216.0f), 3, 0);
        break;
    case S_Y:
        if (is2d) {
            t_fix(o, w->y, w->zoom > 24 ? 4 : 3, 0);
            t_cat(o, "I");
        } else {
            t_fix(o, w->y, 2, 1);
        }
        break;
    case S_FUNC:
        t_cat(o, FR_SHORT[w->func]);
        break;
    case S_MORPH:
        t_int(o, w->morph);
        break;
    case S_DETAIL:
        t_int(o, w->detail);
        break;
    case S_EDGE:
        t_cat(o, is2d ? "--" : FR_EDGE_NAME[w->edge]);
        break;
    case S_NONE:
        break;
    default:
        par_fmt(ctl_param(s), pv(ES, ctl_param(s)), o);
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
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
    if (id == P_ASTEPS)
        ES->vdirty[V_ARP] = 1;
    if (id == P_SSTEPS || id == P_SRANGE || id == P_SDENS || id == P_SCALE)
        ES->vdirty[V_SEQ] = 1;
    if (id == P_THEME)
        palette_set((uint32_t)pv(ES, P_THEME));
    if (id == P_AMODE && pv(ES, P_AMODE) == ARP_OFF)
        synth_event(ed_slot, EV_ARP_CLEAR, 0, 0);
}

static void turn(int s, int32_t d, int fine)
{
    int v = PG[fu.page].view;
    fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    if (s == S_NONE)
        return;
    if (s >= 0) {                        /* a parameter */
        int id = ctl_param(s), x = par_step(id, pv(ES, id), d, fine);
        if (x != pv(ES, id)) {
            pset(ES, id, x);
            param_changed(id);
        }
        return;
    }
    if (!w)
        return;
    switch (s) {
    case S_ZOOM: {
        int z = w->zoom + d * (fine ? 1 : 2), zm = fr_zoom_max(w->func);
        w->zoom = (int16_t)(z < 0 ? 0 : z > zm ? zm : z);
        break;
    }
    case S_X: {                          /* a 32nd of the window (fine: a 256th) */
        float width = f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT);
        w->x += (uint32_t)(int32_t)((float)d * width * (fine ? 1.0f / 256.0f : 1.0f / 32.0f) * F_Q32);
        break;
    }
    case S_Y:
        if (fr_is2d(w->func)) {          /* the scanline: a 32nd of the window's width */
            float width = 4.0f * f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT);
            w->y = f_clamp(w->y + (float)d * width * (fine ? 1.0f / 256.0f : 1.0f / 32.0f), -2.0f, 2.0f);
        } else {                         /* a 16th of the window's height (fine: a 64th) */
            w->y = f_clamp(w->y + (float)d * (fine ? 1.0f / 64.0f : 1.0f / 16.0f), -8.0f, 8.0f);
        }
        break;
    case S_FUNC:
        fr_defaults(w, (int)((w->func + (uint32_t)(d % FR_NFUNC + FR_NFUNC)) % FR_NFUNC));
        break;
    case S_MORPH: {
        int m = w->morph + d * (fine ? 1 : 2);
        w->morph = (uint8_t)(m < 0 ? 0 : m > 100 ? 100 : m);
        break;
    }
    case S_DETAIL: {
        int m = w->detail + d;
        w->detail = (uint8_t)(m < 0 ? 0 : m > FR_DETAIL_MAX ? FR_DETAIL_MAX : m);
        break;
    }
    case S_EDGE:
        w->edge = (uint8_t)((w->edge + (uint32_t)(d % FR_NEDGE + FR_NEDGE)) % FR_NEDGE);
        break;
    }
    view_changed(v);
}

static void go_page(int p)
{
    fu.page = (uint8_t)p;
    fu.redraw |= RD_ALL;
}

static void page_button(int wave, int set)   /* a section's button: its window, then its settings */
{
    go_page(fu.page == wave ? set : wave);
}

static void octave_step(int d)
{
    int o = pv(ES, P_OCT) + d;
    char t[8];
    if (o < -3 || o > 3)
        return;
    pset(ES, P_OCT, o);
    ES->dirty = 1;
    t_int(t, o);
    if (o > 0) {
        char u[8] = "+";
        t_cat(u, t);
        app_say("OCTAVE", u);
    } else {
        app_say("OCTAVE", t);
    }
}

static void save(void)
{
    synth_event(ed_slot, EV_ALL_OFF, 0, 0);
    if (settings_save(ES) == 0) {
        ES->dirty = 0;
        app_say("SAVED", "");
    } else {
        app_say("SAVE", "FAILED");
    }
}

static void button(int b)
{
    switch (b) {
    case B_HOME: go_page(PG_OSC); break;
    case B_LFO: page_button(PG_LFO, PG_LFO_SET); break;
    case B_ARP: page_button(PG_ARP, PG_ARP_SET); break;
    case B_SEQ: page_button(PG_SEQ, PG_SEQ_SET); break;
    case B_ENV: go_page(PG_ENV); break;
    case B_FX: go_page(PG_FX); break;
    case B_GLO: go_page(PG_GLO); break;
    case B_EDIT:                         /* the section's other page */
        if (fu.page >= PG_LFO && fu.page <= PG_SEQ)
            go_page(fu.page + 3);
        else if (fu.page >= PG_LFO_SET && fu.page <= PG_SEQ_SET)
            go_page(fu.page - 3);
        break;
    case B_PLAY:
        if (syn_st[ed_slot].seq_playing) {
            synth_event(ed_slot, EV_SEQ_STOP, 0, 0);
            app_say("SEQ", "STOP");
        } else {
            synth_event(ed_slot, EV_SEQ_PLAY, 0, 0);
            app_say("SEQ", "PLAY");
        }
        break;
    case B_REC:                          /* the arpeggiator on and off */
        pset(ES, P_AMODE, pv(ES, P_AMODE) == ARP_OFF ? ARP_ON : ARP_OFF);
        param_changed(P_AMODE);
        app_say("ARP", SYN_ARP_MODE_NAME[pv(ES, P_AMODE)]);
        break;
    case B_OCTDN: octave_step(-1); break;
    case B_OCTUP: octave_step(1); break;
    case B_SAVE: save(); break;
    }
}

static void input(void)
{
    static const uint8_t ENC_CTL[NE] = {4, 5, 6, 0, 1, 2, 3};   /* SELECT ALGO PRESET K1..K4 -> the page's slots */
    uint32_t btn = plat_buttons(), keys, k;
    int fine = (int)((btn >> B_SEL) & 1u);
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(fu.keys & bit)) {
            int note = 53 + (int)k + 12 * pv(ES, P_OCT);
            if (pv(ES, P_KLOCK))
                note = scale_quantize(pv(ES, P_SCALE), pv(ES, P_ROOT), note);
            note = note < 0 ? 0 : note > 127 ? 127 : note;
            fu.key_note[k] = (uint8_t)note;
            synth_event(ed_slot, EV_NOTE_ON, note, touch_vel(k));
        } else if (!(keys & bit) && (fu.keys & bit)) {
            synth_event(ed_slot, EV_NOTE_OFF, fu.key_note[k], 0);
        }
    }
    for (k = 0; k < NB; k++)
        if ((btn >> k & 1u) && !(fu.btn >> k & 1u))
            button((int)k);
    for (k = 0; k < NE; k++) {
        int32_t d = plat_enc((int)k);
        if (d) {
            turn(PG[fu.page].ctl[ENC_CTL[k]], d, fine);
            fu.turned_at[ENC_CTL[k]] = plat_ms();
        }
    }
    fu.keys = keys;
    fu.btn = btn;
}

void app_input_only(void) { input(); }

static void lights(void)
{
    uint32_t b = 1u << PAGE_BUTTON[fu.page], keys = fu.keys, k;
    if (syn_st[ed_slot].seq_playing)
        b |= 1u << B_PLAY;
    if (pv(ES, P_AMODE) != ARP_OFF)
        b |= 1u << B_REC;
    if (ES->dirty)
        b |= 1u << B_SAVE;
    for (k = 0; k < NKEYS; k++) {        /* the keys light with the notes that sound */
        int note = 53 + (int)k + 12 * pv(ES, P_OCT);
        if (note >= 0 && note < 128 && (syn_st[ed_slot].notes[note >> 5] >> (note & 31) & 1u))
            keys |= 1u << k;
    }
    plat_glow(1);
    plat_leds(b, keys);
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
    int steps = pv(ES, P_SSTEPS), half = pv(ES, P_SRANGE) * scale_len(pv(ES, P_SCALE)) / 2, j;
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

static void draw_fx(void)
{
    const int32_t top = 8, h = 100;
    float fc = cut_of(pv(ES, P_CUT)), k = 2.0f - 1.9f * (float)pv(ES, P_RES) * 0.01f;
    int32_t x, py = 0, xc;
    char t[40], u[16];
    for (x = 0; x < 240; x++) {          /* the low-pass response, 20 Hz .. 20 kHz, +12 .. -36 dB */
        float f = 20.0f * f_exp2((float)x * (10.0f / 240.0f)), wv = f / fc;
        float den = (1.0f - wv * wv) * (1.0f - wv * wv) + (wv * k) * (wv * k);
        float db = -10.0f * 0.30103f * f_log2(den > 1e-9f ? den : 1e-9f);
        int32_t y = top + (int32_t)((12.0f - db) * (float)h / 48.0f);
        y = y < top ? top : y > top + h ? top + h : y;
        cv_rect(x, y, 1, top + h - y + 1, C_LINE);
        if (x)
            cv_line(x - 1, py, x, y, C_HI);
        py = y;
    }
    xc = (int32_t)(f_log2(fc / 20.0f) * 24.0f);
    vline_dotted(xc, top, top + h, 3, C_WHITE);
    hline_dotted(top + h / 4, 6, C_DIM);   /* 0 dB */
    t[0] = 0;
    t_cat(t, "DRIVE ");
    par_fmt(P_DRIVE, pv(ES, P_DRIVE), u);
    t_cat(t, u);
    cv_text(6, top + h + 8, &FONT_XS, t, C_GRAY);
    t[0] = 0;
    t_cat(t, "DELAY ");
    par_fmt(P_DTIME, pv(ES, P_DTIME), u);
    t_cat(t, u);
    t_cat(t, "  REPEAT ");
    par_fmt(P_DFB, pv(ES, P_DFB), u);
    t_cat(t, u);
    t_cat(t, "  MIX ");
    par_fmt(P_DMIX, pv(ES, P_DMIX), u);
    t_cat(t, u);
    cv_text(6, top + h + 26, &FONT_XS, t, C_GRAY);
}

static int32_t pct(float f) { return (int32_t)(f * 100.0f + 0.5f); }

static void draw_cpu(int32_t x, int32_t y)   /* "CPU 23% (31)": the render's load now, and the most in the last second */
{
    char t[40], u[12];
    t[0] = 0;
    t_cat(t, "CPU ");
    t_int(u, pct(cpu_avg));
    t_cat(t, u);
    t_cat(t, "% (");
    t_int(u, pct(cpu_peak));
    t_cat(t, u);
    t_cat(t, ")");
    x = cv_text(x, y, &FONT_XS, t, C_GRAY);
    t[0] = 0;
    t_cat(t, "XRUNS ");                  /* blocks the audio missed since the start; SHED: voices the render dropped */
    t_int(u, (int32_t)plat_xruns());
    t_cat(t, u);
    t_cat(t, "  SHED ");
    t_int(u, (int32_t)syn_info.overloads);
    t_cat(t, u);
    cv_text(x + 14, y, &FONT_XS, t, C_DIM);
}

static void draw_glo(void)
{
    static const uint8_t WHITE[7] = {0, 2, 4, 5, 7, 9, 11}, BLACK[5] = {1, 3, 6, 8, 10}, BX[5] = {1, 2, 4, 5, 6};
    const int32_t kx = 22, ky = 66, kw = 28, kh = 70;
    int i, sc = pv(ES, P_SCALE), root = pv(ES, P_ROOT);
    char t[24];
    cv_text(10, 6, &FONT_M, SCALE_NAME[sc], C_HI);
    t[0] = 0;
    t_cat(t, "ROOT ");
    t_cat(t, NOTE_NAME[root]);
    t_cat(t, "   ");
    {
        char u[8];
        t_int(u, pv(ES, P_TEMPO));
        t_cat(t, u);
    }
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
    draw_cpu(10, 146);
}

static void draw_top(void)
{
    char t[40], u[16];
    int32_t x;
    int v = PG[fu.page].view, i;
    uint32_t now = plat_ms();
    cv_begin(240, TOP_H, C_BLACK);
    x = cv_text(6, 3, &FONT_B, PG[fu.page].title, C_HI);
    if (PG[fu.page].sub)
        cv_text(x + 8, 3, &FONT_S, PG[fu.page].sub, C_WHITE);
    else if (v >= 0)
        cv_text(x + 8, 3, &FONT_S, FR_NAME[ES->view[v].func], C_WHITE);
    t[0] = 0;                            /* the status: key, tempo, what runs */
    t_cat(t, NOTE_NAME[pv(ES, P_ROOT)]);
    t_cat(t, " ");
    t_cat(t, SCALE_NAME[pv(ES, P_SCALE)]);
    t_cat(t, "  ");
    t_int(u, pv(ES, P_TEMPO));
    t_cat(t, u);
    x = 236 - text_w(&FONT_XS, t);
    cv_text(x, 6, &FONT_XS, t, C_GRAY);
    if (syn_st[ed_slot].seq_playing) {
        x -= text_w(&FONT_XS, "SEQ") + 8;
        cv_text(x, 6, &FONT_XS, "SEQ", C_WHITE);
    }
    if (pv(ES, P_AMODE) != ARP_OFF) {
        x -= text_w(&FONT_XS, "ARP") + 8;
        cv_text(x, 6, &FONT_XS, "ARP", C_HI);
    }
    if (now < fu.msg_until) {            /* a message, or the page's top encoders */
        x = cv_text(6, 22, &FONT_XS, fu.msg[0], C_WHITE);
        cv_text(x + 8, 22, &FONT_XS, fu.msg[1], C_HI);
    } else {
        for (i = 4; i < 7; i++) {
            int s = PG[fu.page].ctl[i];
            int lit = fu.turned_at[i] && now - fu.turned_at[i] < 400u;
            if (s == S_NONE)
                continue;
            x = cv_text(6 + (i - 4) * 78, 22, &FONT_XS, ctl_name(s), C_GRAY);
            ctl_value(s, u);
            cv_text(x + 5, 22, &FONT_XS, u, lit ? C_WHITE : C_AMB);
        }
    }
    cv_rect(0, TOP_H - 1, 240, 1, C_LINE);
    cv_blit(0, 0);
}

static void draw_main(void)
{
    int v = PG[fu.page].view;
    cv_begin(240, MAIN_H, C_BLACK);
    if (fu.page == PG_ENV)
        draw_env();
    else if (fu.page == PG_FX)
        draw_fx();
    else if (fu.page == PG_GLO)
        draw_glo();
    else if (v >= 0)
        draw_view_area(v, fu.page >= PG_LFO_SET);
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
        int s = PG[fu.page].ctl[i], lit = fu.turned_at[i] && now - fu.turned_at[i] < 400u;
        int32_t x = i * 60;
        char k[4] = {'K', (char)('1' + i), 0, 0};
        if (i)
            cv_rect(x, 4, 1, FOOT_H - 8, C_LINE);
        cv_text(x + 5, 3, &FONT_T, k, C_DIM);
        cv_text(x + 19, 3, &FONT_T, ctl_name(s), C_GRAY);
        ctl_value(s, u);                /* (a long value in the small font: the cell is 60 wide) */
        cv_text(x + 5, text_w(&FONT_S, u) > 53 ? 20 : 17, text_w(&FONT_S, u) > 53 ? &FONT_XS : &FONT_S, u,
                lit ? C_WHITE : C_HI);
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

void app_init(void)
{
    int v, s;
    settings_load();
    synth_init(fz_delay, DELAY_N);
    for (s = 0; s < NSLOTS; s++) {
        synth_defaults(&syn_par[s]);
        slot_apply(&slot[s]);
        for (v = 0; v < NVIEW; v++)
            slot[s].vdirty[v] = 1;
    }
    syn_midi_out = midi_out_cb;
    job.busy = 0;
    while (jobs_pending())
        jobs_run(0);                     /* every window ready before the first note */
    fu.mini_func = -1;
}

void app_ui_init(void)
{
    touch_on(1);
    palette_set((uint32_t)pv(ES, P_THEME));
    lcd_fill(0, 0, 240, 240, C_BLACK);
    fu.redraw = RD_ALL;
    fu.last_arp = fu.last_seq = -2;
}

void app_frame(void)
{
    uint32_t now = plat_ms(), i;
    int v = PG[fu.page].view;
    input();
    if (jobs_run(4u))
        fu.redraw |= RD_MAIN;
    if (job.busy && v == V_OSC)          /* the progress bar */
        fu.redraw |= RD_MAIN;
    if (syn_st[ed_slot].arp_step != fu.last_arp || syn_st[ed_slot].seq_step != fu.last_seq || syn_st[ed_slot].seq_playing != fu.last_play) {
        fu.last_arp = syn_st[ed_slot].arp_step;
        fu.last_seq = syn_st[ed_slot].seq_step;
        fu.last_play = syn_st[ed_slot].seq_playing;
        if (v == V_ARP || v == V_SEQ)
            fu.redraw |= RD_MAIN;
        fu.redraw |= RD_TOP;
    }
    if (v == V_LFO && now - fu.last_anim >= 33u) {   /* the LFO's dot, 30 times a second */
        fu.last_anim = now;
        fu.redraw |= RD_MAIN;
    }
    if (fu.page == PG_GLO && now - fu.last_anim >= 500u) {   /* the CPU meter, twice a second */
        fu.last_anim = now;
        fu.redraw |= RD_MAIN;
    }
    if (fu.msg_until && now >= fu.msg_until) {
        fu.msg_until = 0;
        fu.redraw |= RD_TOP;
    }
    for (i = 0; i < 7u; i++)             /* a turned control's highlight goes out */
        if (fu.turned_at[i] && now - fu.turned_at[i] >= 400u) {
            fu.turned_at[i] = 0;
            fu.redraw |= i < 4u ? RD_FOOT : RD_TOP;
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

#ifdef PLAT_HOST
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
    else if (!strcmp(what, "cpu_meter"))  /* the meter has run: a peak was published */
        *got = cpu_peak > 0.0f;
    else if (what[0] == 'p' && what[1] >= '0' && what[1] <= '9' && atoi(what + 1) < NPARAM)
        *got = pv(ES, atoi(what + 1));   /* pN: registry value N of the edited slot (or the global) */
    else
        return 0;
    return 1;
}
#endif
