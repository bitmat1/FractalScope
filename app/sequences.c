/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: a slot's sequence as stored, the library's store objects (Appendix T.2), the drums' steps, the
 * matrix's destinations, the FX CHAIN and slot_apply (a slot's values into the engine).
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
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
        {P_OPIT1, MD_OPIT0, 24.0f}, {P_O2SEMI, MD_OPIT0 + 1, 24.0f}, {P_OPIT3, MD_OPIT0 + 2, 24.0f},   /* semitones */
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

/* (v3) FX CHAIN: effect e's ON (FX_NONE: never) */
static const int16_t FX_ON_ID[FX_N] = {-1, P_XON, P_KON, P_CHO_ON, P_DLY_ON, P_FLT_ON, P_RVON};
static const int16_t FX_MIX_ID[FX_N] = {-1, P_XMIX, P_KMIX, P_CMIX, P_DMIX, -1, P_RVSEND};   /* ... its DRY/WET (-1:
                                                                                                 none, the filter) */
static int fx_on(const slot_t *sl, int e) { return e > FX_NONE && e < FX_N && pv(sl, FX_ON_ID[e]); }
static int fx_in_chain(const slot_t *sl, int e)   /* 1: effect e is in the slot's list */
{
    int k;
    for (k = 0; k < 4; k++)
        if (pv(sl, P_FX1 + k) == e)
            return 1;
    return 0;
}
static int fx_live(const slot_t *sl, int e) { return fx_on(sl, e) && fx_in_chain(sl, e); }   /* (it runs) */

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
    s->rv_mix = (float)P(P_RVSEND) * 0.01f;   /* (v3.1) the slot's REVERB: DRY/WET, SIZE, TONE */
    s->rv_size = (float)P(P_RVSIZE) * 0.1f;
    s->rv_damp = 0.6f - 0.0055f * (float)P(P_RVTONE);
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
    {                                    /* (v3) FX CHAIN: an effect runs only when it is in the list and on */
        int k, on[FX_N] = {0};
        for (k = 0; k < 4; k++) {
            int e = fx_on(sl, P(P_FX1 + k)) ? P(P_FX1 + k) : FX_NONE;
            s->fx_order[k] = (uint8_t)e;
            on[e] = 1;
        }
        s->dly_on = on[FX_DELAY];
        s->cho_on = on[FX_CHORUS];
        s->flt_on = on[FX_FILTER];       /* (v3.1: the voices' filter, first wherever it is listed) */
        s->rv_on = on[FX_REVERB];
        if (!on[FX_DIST])
            s->dist_amt = 0.0f;
        if (!on[FX_COMP])
            s->comp_amt = 0.0f;
    }
    for (i = 0; i < 4; i++)              /* (v3) HOME4 MACROS */
        s->macro[i] = (float)P(P_MOD1 + i) * 0.01f;
    s->env2_on = row_uses(sl, MS_ENV2);   /* (Appendix N.5: always on, worked out only when a row reads it) */
    s->latch = P(P_LATCH);
    s->scale = scale_eff(sl);
    s->root = pd(sl, P_ROOT);
    s->voices = SYN_VOICES;              /* (Appendix H: always the whole pool) */
    s->bend_range = 2.0f;
    s->level = slot_muted(slot_of(sl)) ? 0.0f : (float)P(P_LEVEL) * (1.0f / 80.0f);   /* 80: unity, v1's level;
                                                                                      (v3) MUTE, SOLO */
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
