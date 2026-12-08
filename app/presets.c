/* SPDX-License-Identifier: MPL-2.0 */
/* Presets (presets.h): INIT, the factory set, the random draw. Included by app.c (the unity build). */
#include "presets.h"
#include "dsp/fmath.h"

_Static_assert(sizeof(preset_t) == 740u, "the stored preset's layout");
_Static_assert(sizeof(preset_t) <= 900u, "a preset fits its budget (section 5.1)");
_Static_assert(sizeof(bank_t) <= 3840u, "a bank fits a store object (PLAT_STORE_MAX)");
_Static_assert(NPARAM <= PRE_V2, "a preset has room for every registry value, and OSC2's window after them");
_Static_assert(PRE_V2 * 2 + PRE_VIEW_B <= PRE_MAXVALS * 2, "OSC2's window fits in val[]");
_Static_assert(sizeof(fr_view_t) == PRE_VIEW_B, "a window fills its place in the preset");

/* the 32 factory names (section 5.3), in order */
static const char *const PUN[PRE_FACTORY] = {
    "MANDEL MADNESS", "FRACTAL FUN", "JULIA JAMS", "JULIA SET MATCH", "BURNIN' SHIP", "STAIRS TO CANTOR",
    "CANTOR SING", "TAKAGI ME HOME", "BLANCMANGE TRIO", "RIEMANN IN BLACK", "RIEMANN SUMTHING", "WEIERD SCIENCE",
    "STRASSE PARTY", "SELF SIMILARITEA", "ITERATE & GREAT", "TIME TO ESCAPE", "INFINITE ZOOMBA", "ZOOM WITH A VIEW",
    "BROWNIAN DOWN", "FRACTALICIOUS", "ATTRACTOR FACTOR", "HAUSDORFF & AWAY", "SIERPINSKI SKI", "FRACTALLY YOURS",
    "MULTIBROT MOB", "COASTLINE CRUISE", "FERN-TASTIC", "RECURSIVE RAVE", "1.26 DIMENSIONS", "PEANO BUTTER",
    "NOWHERE SMOOTH", "KOCH ON ROCKS",
};
/* the factory names before names were cut to 16 (banks made then still hold them), and what they became */
static const struct { const char *old; uint8_t now; } PUN_OLD[] = {
    {"MANDELBROT MADNESS", 0}, {"JULIA SET & MATCH", 3}, {"BURNING SHIP AHOY", 4}, {"STAIRWAY TO CANTOR", 5},
    {"BLANCMANGE A TROIS", 8}, {"RIEMANN SUM-THING", 10}, {"ESCAPE TIME TRAVEL", 15}, {"STRANGE ATTRACTIVE", 20},
    {"SIERPINSKI SLOPES", 22}, {"FRACTALLY SPEAKING", 23}, {"KOCH ON THE ROCKS", 31},
};

/* the curated matrix rows (section 5.3): a source, a destination, the depth's range in %, and whether its sign is
 * drawn too (+-) or always positive */
static const struct { uint8_t src; uint16_t dst; int8_t lo, hi; uint8_t either; } CURATED[] = {
    {MS_LFO1, P_PITCH, 1, 4, 1},
    {MS_ENV2, P_CUT, 20, 60, 0},
    {MS_LFO2, P_WIN(PW_OSC, WF_X), 5, 30, 1},
    {MS_LFO1, P_WIN(PW_OSC, WF_MORPH), 10, 40, 1},
    {MS_ENV2, P_WIN(PW_OSC, WF_ZOOM), 5, 20, 1},
    {MS_VEL, P_AMP, 20, 50, 0},
    {MS_LFO2, P_PAN, 20, 60, 1},
    {MS_SEQ1, P_CUT, 10, 30, 1},
    {MS_ARP, P_WIN(PW_OSC, WF_Y), 10, 30, 1},
    {MS_RAND, P_WIN(PW_OSC, WF_MORPH2), 10, 40, 1},
    {MS_KEY, P_CUT, 30, 30, 0},
    {MS_LFO1, P_DTIME, 2, 8, 1},
    {MS_LFO2, P_OMIX, 20, 50, 1},        /* the oscillators morphing */
    {MS_ENV2, P_OMIX, 20, 60, 1},
};
#define NCURATED ((int)(sizeof CURATED / sizeof CURATED[0]))

/* the scales a factory preset may get: MAJOR, MINOR, DORIAN, MAJ PENTA, MIN PENTA, LYDIAN, HARM MINOR */
static const uint8_t PRE_SCALES[] = {1, 2, 3, 10, 11, 5, 8};

void pre_view_default(fr_view_t *w, int pw)
{
    static const uint8_t FUNC[NPW] = {FR_WEIER, FR_TAKAGI, FR_TAKAGI, FR_FBM, FR_WEIER, FR_SAW};
    w->edge = FR_FOLD;
    w->detail = pw == PW_OSC || pw == PW_OSC2 ? FR_DETAIL_DEFAULT : 40;   /* smoother windows for the slow parts */
    w->rsv = 0;
    w->rsv2 = 0;
    fr_defaults(w, FUNC[pw]);
    if (pw == PW_SEQ)
        w->morph = 700;                  /* a rougher curve: more varied melodies */
}

void pre_view_v1(const uint8_t *b, fr_view_t *w)
{
    int16_t z;
    __builtin_memset(w, 0, sizeof *w);
    __builtin_memcpy(&w->x, b, 4);
    __builtin_memcpy(&w->y, b + 4, 4);
    __builtin_memcpy(&z, b + 8, 2);
    w->func = b[10] < FR_NFUNC ? b[10] : 0;
    w->edge = b[11];
    w->zoom = (int16_t)(z * 4);
    w->morph = (uint16_t)(b[12] * 10);
    w->detail = (uint8_t)(b[13] > 10 ? FR_DETAIL_DEFAULT : b[13] * 10);
    w->morph2 = (uint16_t)fr_morph2_default(w->func);
}

void pre_view_get(const preset_t *p, int pw, fr_view_t *w)
{
    if (pw == PW_OSC2) {                 /* (before version 3: INIT's) */
        if (p->version >= 3u)
            __builtin_memcpy(w, &p->val[PRE_V2], sizeof *w);
        else
            pre_view_default(w, PW_OSC2);
        return;
    }
    if (p->version >= 2u)
        __builtin_memcpy(w, p->view[pw], sizeof *w);
    else
        pre_view_v1(p->view[pw], w);
}

static void row_add(pre_row_t *mtx, int src, int dst, int depth)
{
    int i;
    depth = depth < -100 ? -100 : depth > 100 ? 100 : depth;
    for (i = 0; i < PRE_ROWS; i++)
        if (mtx[i].src == MS_OFF) {
            mtx[i].src = (uint8_t)src;
            mtx[i].dst_lo = (uint8_t)(dst & 0xFF);
            mtx[i].dst_hi = (uint8_t)(dst >> 8);
            mtx[i].depth = (int8_t)depth;
            return;
        }
}

void pre_v1_rows(pre_row_t *mtx, int16_t *val, int init)
{
    float d = (float)val[P_LDEPTH] * 0.01f;
    if (init)                            /* a stored INIT stays INIT: no rows */
        return;
    if (val[P_LFO1_ON] && val[P_LDEPTH] > 0) {   /* v1's LFO: pitch depth^2 x 12 semitones (PITCH: 24 at 100 %),
                                                  * cutoff depth x 4 octaves (CUTOFF: 10), amp 1 +- depth/2 (AMP: 1),
                                                  * warp 0.45 x depth (WARP: 0.45 at 100 %) */
        static const uint16_t DST[LFO_NDEST] = {P_PITCH, P_CUT, P_AMP, P_WARP};
        static const float K[LFO_NDEST] = {0.0f, 40.0f, 50.0f, 100.0f};
        int dep = val[P_LDEST] == LFO_PITCH ? (int)(50.0f * d * d + 0.5f) : (int)(K[val[P_LDEST] % LFO_NDEST] * d + 0.5f);
        row_add(mtx, MS_LFO1, DST[val[P_LDEST] % LFO_NDEST], dep ? dep : 1);
    }
    if (val[P_FENV] > 0) {               /* v1's FLT ENV (FENV x 0.05 octaves): ENV2 -> CUTOFF, ENV2 as ENV1 */
        val[P_E2A] = val[P_ATK];
        val[P_E2D] = val[P_DEC];
        val[P_E2S] = val[P_SUS];
        val[P_E2R] = val[P_REL];
        row_add(mtx, MS_ENV2, P_CUT, (val[P_FENV] + 1) / 2);
    }
}

void pre_upgrade(preset_t *p)
{
    fr_view_t w[NPW];
    int i, init = 1;
    if (p->version >= 2u)
        return;
    for (i = 0; i < NPW; i++)
        pre_view_get(p, i, &w[i]);
    for (i = p->nvals; i < NPARAM; i++)  /* (values phase 2 didn't have: their defaults) */
        p->val[i] = REG[i].def;
    for (i = 0; i < PRE_NAME; i++)
        init &= p->name[i] == "INIT"[i < 4 ? i : 4];
    pre_v1_rows(p->mtx, p->val, init);
    p->version = 2u;
    for (i = 0; i < NPW; i++)
        pre_view_put(p, i, &w[i]);
    pre_seal(p);
}

void pre_view_put(preset_t *p, int pw, const fr_view_t *w)
{
    if (pw == PW_OSC2) {
        __builtin_memcpy(&p->val[PRE_V2], w, sizeof *w);
        return;
    }
    __builtin_memset(p->view[pw], 0, PRE_VIEW_B);
    __builtin_memcpy(p->view[pw], w, sizeof *w);
}

void pre_name(preset_t *p, const char *n)
{
    int i;
    for (i = 0; i < PRE_NAME; i++)
        p->name[i] = 0;
    for (i = 0; i < PRE_NAME_MAX && n[i]; i++)
        p->name[i] = n[i];
}

void pre_name_fix(char *n)
{
    int i, k;
    for (k = 0; k < (int)(sizeof PUN_OLD / sizeof PUN_OLD[0]); k++) {
        for (i = 0; PUN_OLD[k].old[i] && n[i] == PUN_OLD[k].old[i]; i++)
            ;
        if (!PUN_OLD[k].old[i] && !n[i]) {
            for (i = 0; PUN[PUN_OLD[k].now][i]; i++)
                n[i] = PUN[PUN_OLD[k].now][i];
            n[i] = 0;
            return;
        }
    }
    for (i = 0; i < PRE_NAME_MAX && n[i]; i++)
        ;
    n[i] = 0;
    while (i > 0 && n[i - 1] == ' ')     /* (cut mid-name: no trailing space) */
        n[--i] = 0;
}

void pre_init(preset_t *p)
{
    int i;
    fr_view_t w;
    __builtin_memset(p, 0, sizeof *p);
    for (i = 0; i < NPARAM; i++)
        p->val[i] = REG[i].def;
    for (i = 0; i < NPW; i++) {
        pre_view_default(&w, i);
        pre_view_put(p, i, &w);
    }
    pre_name(p, "INIT");
    pre_seal(p);
}

static uint32_t pre_crc(const preset_t *p)
{
    const uint8_t *b = (const uint8_t *)p;
    uint32_t h = 2166136261u, i, n = (uint32_t)__builtin_offsetof(preset_t, crc);
    for (i = 0; i < n; i++)
        h = (h ^ b[i]) * 16777619u;      /* (a 32-bit multiply) */
    return h;
}

void pre_seal(preset_t *p)
{
    p->magic = PRE_MAGIC;
    p->version = PRE_VERSION;
    p->nvals = NPARAM;
    p->crc = pre_crc(p);
}

int pre_ok(const preset_t *p)
{
    return p->magic == PRE_MAGIC && p->version >= 1u && p->version <= PRE_VERSION && p->nvals >= 1u &&
           p->nvals <= PRE_MAXVALS && p->crc == pre_crc(p);
}

static void random_view(fr_view_t *w, int pw, uint32_t *rng)
{
    /* OSC1: a fractal; OSC2: a fractal or a basic shape (no NOISE); the LFOs: the 1-D fractals and the smooth shapes;
     * ARP and SEQ: the 1-D fractals (smooth curves) */
    static const uint8_t LFO_F[] = {FR_WEIER, FR_TAKAGI, FR_CANTOR, FR_RIEMANN, FR_FBM, FR_SINE, FR_TRI, FR_SAW,
                                    FR_SQUARE, FR_STAIRS};
    int func, zm;
    if (pw == PW_OSC)
        func = rng_range(rng, 0, FR_NFRACTAL - 1);
    else if (pw == PW_OSC2)
        func = rng_range(rng, 0, FR_NOISE - 1);
    else if (pw == PW_LFO1 || pw == PW_LFO2)
        func = LFO_F[rng_range(rng, 0, (int)sizeof LFO_F - 1)];
    else
        func = rng_range(rng, 0, FR_FBM);
    fr_defaults(w, func);
    zm = fr_zoom_max(func);
    if (fr_is2d(func)) {                 /* near the set's own window: up to an octave in, a 16th of it aside */
        float width = f_exp2(-(float)(w->zoom = (int16_t)rng_range(rng, 0, zm < 16 ? zm : 16)) /
                             (float)FR_ZOOM_PER_OCT);
        w->x += (uint32_t)(int32_t)((float)rng_range(rng, -64, 64) * (1.0f / 1024.0f) * width * F_Q32);
    } else {                             /* anywhere in the period, up to half the deepest zoom, Y +-0.5 */
        w->zoom = (int16_t)rng_range(rng, 0, zm / 2);
        w->x = rng_next(rng);
        w->y = (float)rng_range(rng, -64, 64) * (1.0f / 128.0f);
    }
    w->detail = (uint8_t)(pw == PW_OSC || pw == PW_OSC2 ? rng_range(rng, 40, 80) : rng_range(rng, 20, 60));
    w->morph = (uint16_t)rng_range(rng, 0, FR_MORPH_MAX);
    w->morph2 = (uint16_t)(fr_is2d(func) ? rng_range(rng, 300, 700) : rng_range(rng, 0, FR_MORPH_MAX));
    if (fr_is_basic(func)) {             /* a shape: where it starts, a little folding at most */
        w->zoom = 0;
        w->y = 0.0f;
        w->morph2 = (uint16_t)rng_range(rng, 0, 250);
    }
    w->edge = (uint8_t)(rng_range(rng, 0, 99) < 60 ? FR_FOLD : rng_range(rng, FR_CLIP, FR_WRAP));
}

static int seq_part(int id)             /* a value of the ARP, SEQ or REC (RANDOMIZE leaves them) */
{
    const char *g = REG[id].page;
    return (g[0] == 'A' && g[1] == 'R' && g[2] == 'P') || (g[0] == 'S' && g[1] == 'E' && g[2] == 'Q') ||
           (g[0] == 'R' && g[1] == 'E' && g[2] == 'C');
}

/* value id is drawn for a preset of engine e: STRING's pages (and STRUM) only for STRING, OSC2's and MIX's only for FRACTAL (so
 * FRACTAL's draw is as it was before STRING) */
static int pre_drawn(int id, int e)
{
    const char *g = REG[id].page;
    if (P_IS_DRUM(id))
        return e == ENG_DRUMS;
    if (t_eq(g, "ATTRACTOR") || t_eq(g, "ORBIT"))
        return e == ENG_CHAOS;
    if (t_eq(g, "EXCITE") || t_eq(g, "STRING") || t_eq(g, "BODY") || t_eq(g, "STRUM"))
        return e == ENG_STRING;
    if (t_eq(g, "OSC2") || t_eq(g, "MIX") || id == P_WARP)
        return e == ENG_FRACTAL;
    return 1;
}

void pre_randomize(preset_t *p, uint32_t *rng, int sound)
{
    int i, n, e = p->nvals > P_ENGINE ? p->val[P_ENGINE] : ENG_FRACTAL;
    uint32_t used = 0;
    fr_view_t w;
    for (i = 0; i < NPARAM; i++)         /* registry order: each value with a random range */
        if (REG[i].scope == SC_PRESET && REG[i].rlo <= REG[i].rhi && !(sound && seq_part(i)) && pre_drawn(i, e))
            p->val[i] = (int16_t)par_random(i, rng);
    if (!sound) {
        p->val[P_ARP_ON] = rng_range(rng, 0, 99) < 25;
        p->val[P_SEQ_ON] = rng_range(rng, 0, 99) < 20;
    }
    p->val[P_DLY_ON] = rng_range(rng, 0, 99) < 50;
    p->val[P_CHO_ON] = rng_range(rng, 0, 99) < 30;
    if (!sound) {
        p->val[P_SCALE] = PRE_SCALES[rng_range(rng, 0, (int)sizeof PRE_SCALES - 1)];
        p->val[P_SCALE_ON] = 1;
        p->val[P_LATCH] = 0;
    }
    p->val[P_FLT_ON] = 1;
    p->val[P_MTX_ON] = 1;
    for (i = 0; i < NPW; i++) {          /* the windows */
        if (sound && (i == PW_ARP || i == PW_SEQ))
            continue;
        pre_view_get(p, i, &w);
        random_view(&w, i, rng);
        pre_view_put(p, i, &w);
    }
    for (i = 0; i < PRE_ROWS; i++) {     /* 1-2 rows from the curated list, none twice */
        p->mtx[i].src = MS_OFF;
        p->mtx[i].dst_lo = p->mtx[i].dst_hi = 0;
        p->mtx[i].depth = 0;
    }
    n = rng_range(rng, 1, 2);
    for (i = 0; i < n; i++) {
        int k = rng_range(rng, 0, NCURATED - 1), d, tries = 0;
        while (((used >> k) & 1u || !pre_drawn(CURATED[k].dst, e)) && tries++ < NCURATED)
            k = (k + 1) % NCURATED;  /* (none twice; none the engine hasn't) */
        used |= 1u << k;
        d = rng_range(rng, CURATED[k].lo, CURATED[k].hi);
        if (CURATED[k].either && (rng_next(rng) & 1u))
            d = -d;
        p->mtx[i].src = CURATED[k].src;
        p->mtx[i].dst_lo = (uint8_t)(CURATED[k].dst & 0xFFu);
        p->mtx[i].dst_hi = (uint8_t)(CURATED[k].dst >> 8);
        p->mtx[i].depth = (int8_t)d;
    }
    pre_seal(p);
}

void pre_factory(preset_t *p, int n, uint32_t *rng)
{
    pre_init(p);
    if (n < PRE_FACTORY) {
        pre_name(p, PUN[n]);
        pre_randomize(p, rng, 0);
    }
    pre_seal(p);
}
