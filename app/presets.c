/* SPDX-License-Identifier: MPL-2.0 */
/* Presets (presets.h): INIT, the factory set, the random draw. Included by app.c (the unity build). */
#include "presets.h"
#include "dsp/fmath.h"

_Static_assert(sizeof(preset_t) == 956u, "the stored preset's layout (FRB4)");
_Static_assert(NMS <= 32, "a stored row keeps its source in 5 bits");
_Static_assert(sizeof(bank_t) <= 3840u, "a bank fits a store object (PLAT_STORE_MAX)");
_Static_assert(NPARAM <= PRE_MAXVALS, "a preset has room for every registry value");
_Static_assert(PRE_NVIEW + 1 == NPW, "a preset has room for every window (LFO3's in val[]: pre_view_put)");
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
    static const uint8_t FUNC[NPW] = {FR_WEIER, FR_TAKAGI, FR_TAKAGI, FR_FBM, FR_WEIER, FR_SAW, FR_SINE, FR_SQUARE,
                                      FR_SINE};
    int osc = pw == PW_OSC || (pw >= PW_OSC2 && pw <= PW_OSC4);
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

/* (Appendix O) LFO3's window, kept in val[] at its own 8 IDs and P_W5_X (SC_VIEW: they hold nothing else), each
 * value 2 bytes of the window: bytes 0-13 (x, y, zoom, morph, morph2), then 16-19 (func, edge, detail, rsv); rsv2
 * (14-15) is always 0 */
static const uint16_t W5_ID[9] = {P_W5_0, P_W5_0 + 1, P_W5_0 + 2, P_W5_0 + 3, P_W5_0 + 4, P_W5_5, P_W5_5 + 1,
                                  P_W5_5 + 2, P_W5_X};
static void w5_get(const preset_t *p, fr_view_t *w)
{
    uint8_t b[PRE_VIEW_B];
    int i;
    __builtin_memset(b, 0, sizeof b);
    for (i = 0; i < 9; i++)
        __builtin_memcpy(b + (i < 7 ? 2 * i : 2 * i + 2), &p->val[W5_ID[i]], 2);
    __builtin_memcpy(w, b, sizeof *w);
}
static void w5_put(preset_t *p, const fr_view_t *w)
{
    uint8_t b[PRE_VIEW_B];
    int i;
    __builtin_memcpy(b, w, sizeof *w);
    for (i = 0; i < 9; i++)
        __builtin_memcpy(&p->val[W5_ID[i]], b + (i < 7 ? 2 * i : 2 * i + 2), 2);
}

void pre_view_get(const preset_t *p, int pw, fr_view_t *w)
{
    if (pw == PW_LFO3) {
        if (p->version < 11u)            /* (before Appendix O: pre_v10 made it as the preset converted) */
            pre_view_default(w, pw);
        else
            w5_get(p, w);
        return;
    }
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

static void v1_ids_reset(int16_t *val)   /* (Appendix N) v1's retired IDs, ENV3's now: its defaults */
{
    val[P_E3A] = REG[P_E3A].def;
    val[P_E3D] = REG[P_E3D].def;
    val[P_E3S] = REG[P_E3S].def;
    val[P_E3R] = REG[P_E3R].def;
}

void pre_v1_rows(pre_row_t *mtx, int16_t *val, int init)
{
    float d = (float)val[P_LDEPTH] * 0.01f;
    if (init) {                          /* a stored INIT stays INIT: no rows */
        v1_ids_reset(val);
        return;
    }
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
    v1_ids_reset(val);                   /* (read: ENV3's from now on) */
}

void pre_row_get(const preset_t *p, int i, pre_row_t *r)
{
    const uint8_t *b = p->mtx[i].b;
    int d = b[1] | (b[0] >> 5) << 8;
    r->src = (uint8_t)(b[0] & 31u);
    r->dst_lo = (uint8_t)(d & 0xFF);
    r->dst_hi = (uint8_t)(d >> 8);
    r->depth = (int8_t)b[2];
}

void pre_row_put(preset_t *p, int i, const pre_row_t *r)
{
    uint8_t *b = p->mtx[i].b;
    b[0] = (uint8_t)((r->src & 31u) | (r->dst_hi & 7u) << 5);
    b[1] = r->dst_lo;
    b[2] = (uint8_t)r->depth;
}

static void row_clear(preset_t *p, int i) { p->mtx[i].b[0] = p->mtx[i].b[1] = p->mtx[i].b[2] = 0; }
static int row_dst_of(const preset_t *p, int i) { return p->mtx[i].b[1] | (p->mtx[i].b[0] >> 5) << 8; }

/* (Appendix N, version 10) the values an older preset hasn't: ENV3 (in v1's IDs), and LFO3 (Appendix O: its window
 * and SETTINGS) at defaults */
static void pre_n_ids(preset_t *p)
{
    int i;
    fr_view_t w;
    v1_ids_reset(p->val);
    for (i = P_W5_0; i < NPARAM; i++)
        p->val[i] = REG[i].def;
    pre_view_default(&w, PW_LFO3);
    w5_put(p, &w);
}

/* (Appendix S) the first n LFOs' SYNC RATEs, SYN_DIV's indexes before version 12, as SYN_LDIV's (3 longer before) */
static void pre_ldiv(preset_t *p, int n)
{
    static const uint16_t DIV[3] = {P_LDIV, P_L2DIV, P_L3DIV};
    int k;
    for (k = 0; k < n; k++)
        p->val[DIV[k]] = (int16_t)(p->val[DIV[k]] < 0 ? 0 : p->val[DIV[k]] + SYN_LDIV_OLD > SYN_NLDIV - 1
                                                                        ? SYN_NLDIV - 1 : p->val[DIV[k]] + SYN_LDIV_OLD);
}

void pre_view_put(preset_t *p, int pw, const fr_view_t *w)
{
    if (pw == PW_LFO3) {
        w5_put(p, w);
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
    for (i = 0; i < 8; i++) {            /* (its 8 rows of 4 bytes) */
        pre_row_t r;
        __builtin_memcpy(&r, b + 718 + 4 * i, 4);
        pre_row_put(p, i, &r);
    }
    __builtin_memcpy(p->rec, b + 750, sizeof p->rec);
    pre_n_ids(p);                        /* (Appendix N: v1's IDs ENV3's) */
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
        int d = row_dst_of(p, i);
        if (d < NPARAM && REG[d].page[0] == 'O' && REG[d].page[1] == 'L' && REG[d].page[2] == 'D')
            row_clear(p, i);
    }
    pre_to_v7(p);
    pre_ldiv(p, 2);                      /* (Appendix S; LFO3's: pre_n_ids' defaults) */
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

static void pre_lfo_n(preset_t *p)       /* (version 9, Appendix N) the LFOs' RATEs on the new scale */
{
    p->val[P_LRATE] = (int16_t)lrate_from_old(p->val[P_LRATE]);
    p->val[P_L2RATE] = (int16_t)lrate_from_old(p->val[P_L2RATE]);
}

static void pre_to_v7(preset_t *p)       /* a version-6 preset's values as version 7 has them, then 8's and 9's */
{
    int i;
    pre_lfo_n(p);
    if (p->val[P_ENGINE] == ENG_DRUMS)
        pre_drums_k(p);
    p->val[P_RVSEND] = 0;                /* (version 8: FX6's SEND; it held Appendix F's STRING PITCH) */
    for (i = 0; i < PRE_ROWS; i++) {     /* (rows to the IDs Appendix K reuses: there were none to make) */
        int d = row_dst_of(p, i);
        if (d == P_GSCALE || d == P_GROOT || (d >= P_DX0 && d < P_DX0 + SYN_TRACKS))
            row_clear(p, i);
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
    pre_lfo_n(p);
    pre_seal(p);
    return 1;
}

int pre_v8(preset_t *p)
{
    if (p->magic != PRE_MAGIC || p->version != 8u || p->nvals < 1u || p->nvals > PRE_MAXVALS || p->crc != pre_crc(p))
        return 0;
    pre_lfo_n(p);
    pre_seal(p);
    return 1;
}

/* (Appendix O) a version-10 preset made version 11 in place: LFO3's SHAPE becomes its window's FUNCTION (S&H a
 * STAIRS, RAMP a SAW turned over), RATE, SYNC and RETRIG kept, PHASE 0; ENV4's and LFO4's values (gone since N.6)
 * make room for its window */
int pre_v10(preset_t *p)
{
    static const uint8_t F[LS_N] = {FR_SINE, FR_TRI, FR_SAW, FR_SAW, FR_SQUARE, FR_STAIRS, FR_CHAOS};
    int sh;
    fr_view_t w;
    if (p->magic != PRE_MAGIC || p->version != 10u || p->nvals < 1u || p->nvals > PRE_MAXVALS || p->crc != pre_crc(p))
        return 0;
    sh = p->val[P_OLD_L3SHAPE];
    pre_view_default(&w, PW_LFO3);
    fr_defaults(&w, F[sh >= 0 && sh < LS_N ? sh : LS_SINE]);
    if (sh == LS_RAMP)
        w.y = 0.0f, w.x += 0x80000000u;  /* (half a turn on: a SAW falls where it rose) */
    p->val[P_L3PHASE] = REG[P_L3PHASE].def;
    w5_put(p, &w);
    pre_ldiv(p, 3);                      /* (Appendix S) */
    pre_seal(p);
    return 1;
}

int pre_v11(preset_t *p)
{
    if (p->magic != PRE_MAGIC || p->version != 11u || p->nvals < 1u || p->nvals > PRE_MAXVALS || p->crc != pre_crc(p))
        return 0;
    pre_ldiv(p, 3);
    pre_seal(p);
    return 1;
}

/* FRB3 (Appendix G .. M): magic 0, version 4, nvals 6, name 8, val[312] 26, view[8][20] 650, mtx[8] (4 bytes each)
 * 810, rec 842, crc 908 */
int pre_from_frb3(const uint8_t *b, preset_t *p)
{
    uint32_t magic, crc;
    uint16_t ver, nv;
    int i;
    __builtin_memcpy(&magic, b, 4);
    __builtin_memcpy(&ver, b + 4, 2);
    __builtin_memcpy(&nv, b + 6, 2);
    __builtin_memcpy(&crc, b + 908, 4);
    if (magic != PRE_MAGIC || ver < 5u || ver > 9u || nv < 1u || nv > 312u || crc != crc_of(b, 908u))
        return 0;
    __builtin_memset(p, 0, sizeof *p);
    p->magic = PRE_MAGIC;
    p->version = ver;
    p->nvals = nv;
    __builtin_memcpy(p->name, b + 8, PRE_NAME);
    __builtin_memcpy(p->val, b + 26, 2u * nv);
    for (i = nv; i < NPARAM; i++)
        p->val[i] = REG[i].def;
    __builtin_memcpy(p->view, b + 650, sizeof p->view);
    for (i = 0; i < 8; i++) {
        pre_row_t r;
        __builtin_memcpy(&r, b + 810 + 4 * i, 4);
        pre_row_put(p, i, &r);
    }
    __builtin_memcpy(p->rec, b + 842, sizeof p->rec);
    pre_n_ids(p);
    p->crc = pre_crc(p);                 /* (its own version's steps, then version 10) */
    pre_v5(p);
    pre_v6(p);
    pre_v7(p);
    pre_v8(p);
    pre_ldiv(p, 2);                      /* (Appendix S; LFO3's: pre_n_ids' defaults) */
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
    else if (pw == PW_LFO1 || pw == PW_LFO2 || pw == PW_LFO3)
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
    w->detail = (uint8_t)(pw == PW_OSC || (pw >= PW_OSC2 && pw <= PW_OSC4) ? rng_range(rng, 40, 80)
                                                                          : rng_range(rng, 20, 60));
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

/* (Appendix T.3) a FRACTAL preset's sequence drawn, its sound kept: the SEQ window, STEPS (4, 8, 16 or 32), RATE,
 * RANGE, DENSITY and GATE in their random ranges; SOURCE the window (no steps recorded), KEYS and SEQ on/off kept */
void pre_random_seq(preset_t *p, uint32_t *rng)
{
    static const uint8_t ST_SEQ[10] = {4, 8, 8, 16, 16, 16, 16, 32, 32, 32};   /* (pre_randomize's) */
    static const int16_t ID[] = {P_SDIV, P_SRANGE, P_SDENS, P_SGATE};
    fr_view_t w;
    unsigned i;
    for (i = 0; i < sizeof ID / sizeof ID[0]; i++)
        p->val[ID[i]] = (int16_t)par_random(ID[i], rng);
    p->val[P_SSTEPS] = ST_SEQ[rng_range(rng, 0, 9)];
    p->val[P_SSRC] = 0;
    pre_view_get(p, PW_SEQ, &w);
    random_view(&w, PW_SEQ, rng);
    pre_view_put(p, PW_SEQ, &w);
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

static void row_set(preset_t *p, int i, int src, int dst, int depth)
{
    pre_row_t r;
    r.src = (uint8_t)src;
    r.dst_lo = (uint8_t)(dst & 0xFF);
    r.dst_hi = (uint8_t)(dst >> 8);
    r.depth = (int8_t)(depth < -100 ? -100 : depth > 100 ? 100 : depth);
    pre_row_put(p, i, &r);
}

void pre_wild_rows(preset_t *p, uint32_t *rng, int from, int n, int lo, int hi, int e)
{
    static const uint8_t SRC[] = {MS_ENV1, MS_ENV2, MS_ENV3, MS_LFO1, MS_LFO2, MS_LFO3, MS_LFO1, MS_LFO2, MS_LFO3,
                                  MS_RAND, MS_KEY, MS_VEL, MS_ARP, MS_SEQ1};
    static const uint8_t DSRC[] = {MS_LFO1, MS_LFO2, MS_LFO3, MS_RAND, MS_VEL};   /* (DRUMS: no envelopes, no ARP) */
    static const int16_t DST[] = {P_PITCH, P_CUT, P_CUT, P_RES, P_AMP, P_PAN, P_WARP, P_DTIME, P_DFB, P_DMIX, P_LRATE,
                                  P_L2RATE, P_L3RATE, P_OMIX, P_OLEV3, P_OPIT3, P_WIN(PW_OSC, WF_ZOOM), P_WIN(PW_OSC, WF_X),
                                  P_WIN(PW_OSC, WF_Y), P_WIN(PW_OSC, WF_MORPH), P_WIN(PW_OSC, WF_MORPH2),
                                  P_WIN(PW_OSC, WF_DETAIL), P_WIN(PW_OSC2, WF_X), P_WIN(PW_OSC2, WF_MORPH),
                                  P_WIN(PW_OSC2, WF_ZOOM), P_WIN(PW_OSC3, WF_Y), P_WIN(PW_OSC3, WF_MORPH)};
    static const int16_t DDST[] = {P_CUT, P_RES, P_DTIME, P_DFB, P_PAN, P_LRATE, P_L2RATE, P_L3RATE};
    int i;
    for (i = from; i < from + n && i < PRE_ROWS; i++) {
        int src, dst = -1, d, tries = 0;
        if (e == ENG_DRUMS) {
            src = DSRC[rng_range(rng, 0, (int)sizeof DSRC - 1)];
            if (rng_range(rng, 0, 1))    /* a track's TUNE, DECAY, TONE or LEVEL */
                dst = (int)P_DTUNE0 + 8 * rng_range(rng, 0, 3) + rng_range(rng, 0, 7);
            else
                dst = DDST[rng_range(rng, 0, (int)(sizeof DDST / sizeof DDST[0]) - 1)];
        } else {
            src = SRC[rng_range(rng, 0, (int)sizeof SRC - 1)];
            while (tries++ < 8) {        /* (one the engine has and the matrix may move) */
                dst = DST[rng_range(rng, 0, (int)(sizeof DST / sizeof DST[0]) - 1)];
                if (REG[dst].cls != MOD_NONE && pre_drawn(dst, e))
                    break;
            }
        }
        d = rng_range(rng, lo, hi);
        if (dst == P_PITCH && hi < 100)  /* (pitch: 100 % is two octaves; a factory sound stays nearer the note) */
            d = d / 3;
        row_set(p, i, src, dst, rng_next(rng) & 1u ? -d : d);
    }
}

void pre_randomize(preset_t *p, uint32_t *rng, int sound, int weird)
{
    int i, n, k0, e = p->nvals > P_ENGINE ? p->val[P_ENGINE] : ENG_FRACTAL;
    uint32_t used = 0;
    fr_view_t w;
    for (i = 0; i < NPARAM; i++)         /* registry order: each value with a random range */
        if (REG[i].scope == SC_PRESET && REG[i].rlo <= REG[i].rhi && !(sound && seq_part(i)) && pre_drawn(i, e))
            p->val[i] = (int16_t)par_random(i, rng);
    if (!sound) {                        /* (Appendix R) the ARP's and SEQ's steps: 4, 8, 16 or 32, never between */
        static const uint8_t ST_ARP[10] = {4, 4, 8, 8, 8, 16, 16, 16, 32, 32}, ST_SEQ[10] = {4, 8, 8, 16, 16, 16, 16,
                                                                                         32, 32, 32};
        p->val[P_ASTEPS] = ST_ARP[rng_range(rng, 0, 9)];
        p->val[P_SSTEPS] = ST_SEQ[rng_range(rng, 0, 9)];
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
    for (i = 0; i < PRE_ROWS; i++)       /* 1-2 rows from the curated list, none twice */
        row_clear(p, i);
    {                                    /* (Appendix N.7) ENV3: drawn (heard only when a row reads it; Appendix O:
                                            LFO3's window and RATE are drawn as LFO1's and LFO2's) */
        /* (ENV3's ATTACK, ID 6: its own random range, drawn above) */
        p->val[P_E3D] = (int16_t)rng_range(rng, 40, 120);
        p->val[P_E3S] = (int16_t)rng_range(rng, 0, 100);
        p->val[P_E3R] = (int16_t)rng_range(rng, 40, 120);
    }
    k0 = 0;
    if (e == ENG_FRACTAL) {              /* (Appendix N.7) row 1: VEL -> AMP +50 %, every sound velocity sensitive */
        row_set(p, 0, MS_VEL, P_AMP, 50);
        k0 = 1;
        for (i = 0; i < NCURATED; i++)
            if (CURATED[i].src == MS_VEL && CURATED[i].dst == P_AMP)
                used |= 1u << i;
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
        {
            pre_row_t r;
            r.src = CURATED[k].src;
            r.dst_lo = (uint8_t)(CURATED[k].dst & 0xFFu);
            r.dst_hi = (uint8_t)(CURATED[k].dst >> 8);
            r.depth = (int8_t)d;
            pre_row_put(p, k0 + i, &r);
        }
    }
    {                                    /* (Appendix N.7) stranger with weird: 0 .. 7 rows more, random sources to
                                            random destinations, deeper; and the oscillators acting on each other */
        float q = (float)(weird < 0 ? 0 : weird > 100 ? 100 : weird) * 0.01f;
        int extra = (int)(7.0f * q * q + 0.5f);
        pre_wild_rows(p, rng, k0 + n, extra, 10 + (int)(30.0f * q), 25 + (int)(75.0f * q * q), e);
        if (e == ENG_FRACTAL && q > 0.5f)
            for (i = 1; i < 4; i++)
                if (p->val[P_OLEV[i]] > 0 && rng_range(rng, 0, 99) < (int)(80.0f * (q - 0.5f)))
                    p->val[P_OMOD[i]] = (int16_t)rng_range(rng, OM_RING, OM_N - 1);
    }
    pre_seal(p);
}

