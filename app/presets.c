/* SPDX-License-Identifier: MPL-2.0 */
/* Presets (presets.h): INIT, the factory set, the random draw. Included by app.c (the unity build). */
#include "presets.h"
#include "dsp/fmath.h"

_Static_assert(sizeof(preset_t) == 912u, "the stored preset's layout");
_Static_assert(sizeof(bank_t) <= 3840u, "a bank fits a store object (PLAT_STORE_MAX)");
_Static_assert(NPARAM <= PRE_MAXVALS, "a preset has room for every registry value");
_Static_assert(PRE_NVIEW == NPW, "a preset has room for every window");
_Static_assert(sizeof(fr_view_t) == PRE_VIEW_B, "a window fills its place in the preset");

/* the 32 factory names (section 5.3), in order */
static const char *const PUN[32] = {   /* v2 phase 2..7 FRACTAL factory names (pre_name_fix) */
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
    {MS_LFO1, P_OLEV3, 20, 50, 1},
    {MS_ENV2, P_OPIT3, 5, 20, 1},
};
#define NCURATED ((int)(sizeof CURATED / sizeof CURATED[0]))

/* the scales a factory preset may get: MAJOR, MINOR, DORIAN, MAJ PENTA, MIN PENTA, LYDIAN, HARM MINOR */
static const uint8_t PRE_SCALES[] = {1, 2, 3, 10, 11, 5, 8};

void pre_view_default(fr_view_t *w, int pw)
{
    static const uint8_t FUNC[NPW] = {FR_WEIER, FR_TAKAGI, FR_TAKAGI, FR_FBM, FR_WEIER, FR_SAW, FR_SINE, FR_SQUARE};
    int osc = pw == PW_OSC || pw >= PW_OSC2;
    __builtin_memset(w, 0, sizeof *w);
    w->edge = FR_FOLD;
    w->detail = osc ? FR_DETAIL_DEFAULT : 40;   /* smoother windows for the slow parts */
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
    if (pw >= PW_OSC2 && p->version < 5u) {   /* (v1's sound, upgraded: INIT's) */
        pre_view_default(w, pw);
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

static uint32_t crc_of(const uint8_t *b, uint32_t n)   /* FNV-1a */
{
    uint32_t h = 2166136261u, i;
    for (i = 0; i < n; i++)
        h = (h ^ b[i]) * 16777619u;      /* (a 32-bit multiply) */
    return h;
}
static uint32_t pre_crc(const preset_t *p)
{
    return crc_of((const uint8_t *)p, (uint32_t)__builtin_offsetof(preset_t, crc));
}

/* version 4 (Appendix F): magic 0, version 4, nvals 6, name 8, val[296] 26, view[5][20] 618, mtx 718, rec 750,
 * crc 816. Its layers become oscillators: FRACTAL (OSC1 and OSC2, as mixed) times its level, the string on OSC3, the
 * attractor on OSC4 (Appendix G.6) */
static void pre_to_v7(preset_t *p);
static int16_t v4_val(const uint8_t *b, int id) { int16_t v; __builtin_memcpy(&v, b + 26 + 2 * id, 2); return v; }
int pre_from_v4(const uint8_t *b, preset_t *p)
{
    uint32_t crc;
    uint16_t ver, nv;
    int i;
    fr_view_t w;
    __builtin_memcpy(&crc, b + 816, 4);
    __builtin_memcpy(&ver, b + 4, 2);
    __builtin_memcpy(&nv, b + 6, 2);
    if (ver != 4u || nv > 296u || crc != crc_of(b, 816u))
        return 0;
    pre_init(p);
    for (i = 0; i < (int)nv && i < P_DLAST2 + 1; i++)
        p->val[i] = v4_val(b, i);
    __builtin_memcpy(p->name, b + 8, PRE_NAME);
    for (i = 0; i < 5; i++)
        __builtin_memcpy(p->view[i], b + 618 + 20 * i, 20);
    __builtin_memcpy(p->view[PW_OSC2], b + 26 + 2 * 286, 20);
    __builtin_memcpy(p->mtx, b + 718, sizeof p->mtx);
    __builtin_memcpy(p->rec, b + 750, sizeof p->rec);
    for (i = P_REUSED_LO; i <= P_REUSED_HI; i++)   /* (Appendix H's DIST and COMP: off) */
        p->val[i] = REG[i].def;
    if (nv > P_SEXC && p->val[P_ENGINE] == ENG_FRACTAL) {
        int lf = v4_val(b, P_LFRAC), m = v4_val(b, P_OMIX), ls = v4_val(b, P_LSTR), lc = v4_val(b, P_LCHA);
        p->val[P_OLEV1] = (int16_t)((v4_val(b, P_OMODE) == OM_MIX ? 100 - m : 100) * lf / 100);
        p->val[P_OMIX] = (int16_t)(v4_val(b, P_OMODE) == OM_MIX ? m * lf / 100 : m);
        if (ls > 0) {                    /* the string: OSC3 */
            pre_view_default(&w, PW_OSC3);
            fr_defaults(&w, FR_STRING);
            w.morph = (uint16_t)(v4_val(b, P_SDECAY) * 1000 / 127);   /* (both 0.1 .. 20 s) */
            w.morph2 = (uint16_t)(v4_val(b, P_SDAMP) * 10);
            w.x = (uint32_t)((0.02f + 0.0048f * (float)v4_val(b, P_SPOS)) * 4294967040.0f);
            w.detail = (uint8_t)(80 - v4_val(b, P_SNOISE) / 2);
            pre_view_put(p, PW_OSC3, &w);
            p->val[P_OLEV3] = (int16_t)ls;
            p->val[P_OPIT3] = v4_val(b, P_STRSEMI);
        }
        if (lc > 0) {                    /* the attractor: OSC4 */
            pre_view_default(&w, PW_OSC4);
            fr_defaults(&w, FR_CHAOS);
            w.morph = (uint16_t)v4_val(b, P_CCHAOS);
            w.morph2 = (uint16_t)(v4_val(b, P_CSHAPE) * 10);
            w.y = (float)v4_val(b, P_CFOLD) * 0.08f;
            pre_view_put(p, PW_OSC4, &w);
            p->val[P_OLEV4] = (int16_t)lc;
            p->val[P_OPIT4] = v4_val(b, P_CHASEMI);
        }
    }
    for (i = 0; i < PRE_ROWS; i++) {     /* rows to a layer's value: gone */
        int d = p->mtx[i].dst_lo | p->mtx[i].dst_hi << 8;
        if (d < NPARAM && REG[d].page[0] == 'O' && REG[d].page[1] == 'L' && REG[d].page[2] == 'D') {
            p->mtx[i].src = MS_OFF;
            p->mtx[i].depth = 0;
        }
    }
    pre_to_v7(p);
    pre_seal(p);
    return 1;
}

void pre_seal(preset_t *p)
{
    p->magic = PRE_MAGIC;
    p->version = PRE_VERSION;
    p->nvals = NPARAM;
    p->crc = pre_crc(p);
}

/* (Appendix K) GROOVE (the SEQ window above each track's DENSITY, each track an eighth further on) becomes the window's
 * function on the track itself, its X an eighth further on, the window's ZOOM; EUCLID keeps its hits; the GROOVE
 * tracks' densities become the sequence's DENSITY (P_SDENS, which EUCLID's HITS are then measured from) */
void pre_drums_k(preset_t *p)
{
    fr_view_t w;
    int tr, n = 0, sum = 0, d;
    pre_view_get(p, PW_SEQ, &w);
    for (tr = 0; tr < SYN_TRACKS; tr++)
        if (p->val[P_DFUNC0 + tr] == DF_OLD_GROOVE) {
            sum += p->val[P_DDENS0 + tr];
            n++;
        }
    d = n ? (sum + n / 2) / n : 50;
    p->val[P_SDENS] = (int16_t)d;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int f = p->val[P_DFUNC0 + tr], g = p->val[P_DDENS0 + tr];
        p->val[P_DX0 + tr] = (int16_t)(16 * tr);
        if (f == DF_OLD_GROOVE) {
            p->val[P_DFUNC0 + tr] = (int16_t)(DF_FRAC0 + (w.func < DF_N - DF_FRAC0 ? w.func : FR_WEIER));
            p->val[P_DDENS0 + tr] = (int16_t)(w.zoom < 0 ? 0 : w.zoom > 100 ? 100 : w.zoom);
        } else if (f == DF_OLD_EUCLID) {
            g -= d - 50;
            p->val[P_DFUNC0 + tr] = DF_EUCLID;
            p->val[P_DDENS0 + tr] = (int16_t)(g < 0 ? 0 : g > 100 ? 100 : g);
        } else {
            p->val[P_DFUNC0 + tr] = DF_RECORD;
        }
    }
}

static void pre_to_v7(preset_t *p)       /* a version-6 preset's values as version 7 has them, then 8's */
{
    int i;
    if (p->val[P_ENGINE] == ENG_DRUMS)
        pre_drums_k(p);
    p->val[P_RVSEND] = 0;                /* (version 8: FX6's SEND; it held Appendix F's STRING PITCH) */
    for (i = 0; i < PRE_ROWS; i++) {     /* (rows to the IDs Appendix K reuses: there were none to make) */
        int d = p->mtx[i].dst_lo | p->mtx[i].dst_hi << 8;
        if (d == P_GSCALE || d == P_GROOT || (d >= P_DX0 && d < P_DX0 + SYN_TRACKS)) {
            p->mtx[i].src = MS_OFF;
            p->mtx[i].depth = 0;
        }
    }
}

int pre_v5(preset_t *p)
{
    int i;
    if (p->magic != PRE_MAGIC || p->version != 5u || p->nvals < 1u || p->nvals > PRE_MAXVALS || p->crc != pre_crc(p))
        return 0;
    for (i = P_REUSED_LO; i <= P_REUSED_HI; i++)   /* (phase 7c's values: DIST and COMP off) */
        p->val[i] = REG[i].def;
    pre_to_v7(p);
    pre_seal(p);
    return 1;
}

int pre_v6(preset_t *p)
{
    if (p->magic != PRE_MAGIC || p->version != 6u || p->nvals < 1u || p->nvals > PRE_MAXVALS || p->crc != pre_crc(p))
        return 0;
    pre_to_v7(p);
    pre_seal(p);
    return 1;
}

int pre_v7(preset_t *p)
{
    if (p->magic != PRE_MAGIC || p->version != 7u || p->nvals < 1u || p->nvals > PRE_MAXVALS || p->crc != pre_crc(p))
        return 0;
    p->val[P_RVSEND] = 0;
    pre_seal(p);
    return 1;
}

int pre_ok(const preset_t *p)
{
    return p->magic == PRE_MAGIC && p->version == PRE_VERSION && p->nvals >= 1u &&   /* (1-4: another layout) */
           p->nvals <= PRE_MAXVALS && p->crc == pre_crc(p);
}

static void random_view_f(fr_view_t *w, int pw, int func, uint32_t *rng);
static void random_view(fr_view_t *w, int pw, uint32_t *rng)
{
    /* OSC1: a fractal; OSC2: a fractal or a basic shape (no NOISE); OSC3 and OSC4: a fractal, a shape, STRING or
     * CHAOS; the LFOs: the 1-D fractals and the smooth shapes; ARP and SEQ: the 1-D fractals (smooth curves) */
    static const uint8_t LFO_F[] = {FR_WEIER, FR_TAKAGI, FR_CANTOR, FR_RIEMANN, FR_FBM, FR_SINE, FR_TRI, FR_SAW,
                                    FR_SQUARE, FR_STAIRS};
    int func;
    if (pw == PW_OSC)
        func = rng_range(rng, 0, FR_NFRACTAL - 1);
    else if (pw == PW_OSC2)
        func = rng_range(rng, 0, FR_NOISE - 1);
    else if (pw == PW_OSC3 || pw == PW_OSC4) {
        func = rng_range(rng, 0, FR_NOISE + 2);   /* (the last two: STRING, CHAOS) */
        func = func == FR_NOISE ? FR_SINE : func > FR_NOISE ? func + 1 : func;
    }
    else if (pw == PW_LFO1 || pw == PW_LFO2)
        func = LFO_F[rng_range(rng, 0, (int)sizeof LFO_F - 1)];
    else
        func = rng_range(rng, 0, FR_FBM);
    random_view_f(w, pw, func, rng);
}

void pre_random_func(preset_t *p, int pw, int func, uint32_t *rng)
{
    fr_view_t w;
    pre_view_get(p, pw, &w);
    random_view_f(&w, pw, func, rng);
    pre_view_put(p, pw, &w);
}

static void random_view_f(fr_view_t *w, int pw, int func, uint32_t *rng)   /* window pw as function func, drawn */
{
    int zm;
    fr_defaults(w, func);
    if (fr_is_live(func)) {              /* STRING, CHAOS: their own values */
        w->morph = (uint16_t)rng_range(rng, func == FR_STRING ? 300 : 0, func == FR_STRING ? 850 : 700);
        w->morph2 = (uint16_t)rng_range(rng, 0, 700);
        w->x = rng_next(rng);
        w->y = 0.0f;
        w->detail = (uint8_t)rng_range(rng, 30, 90);
        return;
    }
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
    w->detail = (uint8_t)(pw == PW_OSC || pw >= PW_OSC2 ? rng_range(rng, 40, 80) : rng_range(rng, 20, 60));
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

/* value id is drawn for a preset of engine e: the drums' values for DRUMS, the layers' (oscillators, string,
 * attractor: par_layer_page) for FRACTAL (Appendix F) */
static int pre_drawn(int id, int e)
{
    if (P_IS_DRUM(id))
        return e == ENG_DRUMS;
    if (par_layer_page(REG[id].page) || id == P_WARP)
        return e == ENG_FRACTAL;
    return 1;
}

/* (Appendix H) a factory name: two words, 16 characters at most; drums: a kit's word second */
void pre_random_name(preset_t *p, uint32_t *rng, int drums)
{
    static const char *const ADJ[] = {"GLASS", "DUSTY", "HOLLOW", "VELVET", "COPPER", "FROZEN", "AMBER", "SILENT",
                                      "BROKEN", "GOLDEN", "MISTY", "RUSTY", "SOLAR", "LUNAR", "PRISM", "NEON",
                                      "DEEP", "WARM", "COLD", "WILD", "SOFT", "DARK", "BRIGHT", "ROUGH",
                                      "SILK", "IRON", "PAPER", "STORM", "OCEAN", "FERAL", "CRYSTAL", "ASHEN"};
    static const char *const NOUN[] = {"BELLS", "DRIFT", "PULSE", "GARDEN", "ENGINE", "SPIRAL", "CHOIR", "ORBIT",
                                       "TIDE", "FRACTAL", "SIGNAL", "CLOUD", "STRINGS", "LATTICE", "EMBER", "MIRROR",
                                       "COMET", "RIVER", "FOREST", "MACHINE", "PAD", "LEAD", "BASS", "KEYS",
                                       "HARP", "DUST", "WAVES", "STEPS", "GLOW", "SWARM", "HALO", "FLUX"};
    static const char *const KIT[] = {"KIT", "BEAT", "GROOVE", "BREAK", "RHYTHM", "DRUMS", "STOMP", "SHUFFLE"};
    char n[PRE_NAME];
    const char *a = ADJ[rng_range(rng, 0, (int)(sizeof ADJ / sizeof ADJ[0]) - 1)];
    const char *b = drums ? KIT[rng_range(rng, 0, (int)(sizeof KIT / sizeof KIT[0]) - 1)]
                          : NOUN[rng_range(rng, 0, (int)(sizeof NOUN / sizeof NOUN[0]) - 1)];
    int i = 0;
    while (*a && i < PRE_NAME_MAX)
        n[i++] = *a++;
    if (i < PRE_NAME_MAX)
        n[i++] = ' ';
    while (*b && i < PRE_NAME_MAX)
        n[i++] = *b++;
    n[i] = 0;
    pre_name(p, n);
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
    if (e == ENG_FRACTAL) {              /* (Appendix H) 1 to 4 oscillators heard, mostly 2: the CPU's sake */
        int k, r = rng_range(rng, 0, 99), on = r < 25 ? 1 : r < 65 ? 2 : r < 90 ? 3 : 4;
        for (k = on; k < 4; k++) {
            p->val[P_OLEV[k]] = 0;
            p->val[P_OMOD[k]] = OM_MIX;
        }
        if (on > 1 && p->val[P_OLEV[1]] < 20)
            p->val[P_OLEV[1]] = (int16_t)rng_range(rng, 20, 70);
    }
    p->val[P_XAMT] = 0;                  /* DIST one sound in five, COMP one in three (Appendix H) */
    if (rng_range(rng, 0, 99) < 20) {
        p->val[P_XTYPE] = (int16_t)rng_range(rng, 0, XT_N - 1);
        p->val[P_XAMT] = (int16_t)rng_range(rng, 15, 60);
        p->val[P_XTONE] = (int16_t)rng_range(rng, 40, 90);
        p->val[P_XMIX] = (int16_t)rng_range(rng, 50, 100);
    }
    {                                    /* (Appendix M.5) a reverb SEND one sound in three, 0-40 (from the
                                            generator's state, not a draw: the draws after it are as they were) */
        uint32_t h = (*rng ^ 0x9E3779B9u) * 2654435761u;
        h ^= h >> 15;
        p->val[P_RVSEND] = (int16_t)(h % 3u ? 0 : 5 + (int)(h >> 8) % 36);
    }
    p->val[P_KAMT] = 0;
    if (rng_range(rng, 0, 99) < 33) {
        p->val[P_KAMT] = (int16_t)rng_range(rng, 20, 70);
        p->val[P_KATK] = (int16_t)rng_range(rng, 20, 60);
        p->val[P_KREL] = (int16_t)rng_range(rng, 30, 70);
        p->val[P_KMIX] = 100;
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

