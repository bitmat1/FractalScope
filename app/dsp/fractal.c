/* SPDX-License-Identifier: MPL-2.0 */
/* The fractal library: see fractal.h. Float and 32-bit integer only (felucca-bsp docs/CPU.md). */
#include "fractal.h"
#include "fmath.h"

const char *const FR_NAME[FR_NFUNC] = {"WEIERSTRASS", "TAKAGI", "CANTOR", "RIEMANN", "FBM", "MANDELBROT", "JULIA",
                                       "BURNING SHIP", "SINE", "TRIANGLE", "SAW", "SQUARE", "STAIRS", "NOISE", "ETCHSKETCH",
                                       "STRING", "CHAOS"};
const char *const FR_SHORT[FR_NFUNC] = {"WEIER", "TAKAGI", "CANTOR", "RIEMANN", "FBM", "MANDEL", "JULIA", "SHIP",
                                        "SINE", "TRI", "SAW", "SQUARE", "STAIRS", "NOISE", "SKETCH", "STRING",
                                        "CHAOS"};
const char *const FR_EDGE_NAME[FR_NEDGE] = {"FOLD", "CLIP", "WRAP"};

/* the starting window of each function: x, y, zoom, morph, morph2 */
static const struct { uint32_t x; float y; int16_t zoom; uint16_t morph, morph2; } DEF[FR_NFUNC] = {
    {0x00000000u, 0.0f, 0, 500, 200},  /* WEIER: a = 0.6, base 3 */
    {0x00000000u, 0.0f, 0, 200, 500},  /* TAKAGI: w = 0.5, the blancmange, a symmetric tent */
    {0x00000000u, 0.0f, 0, 220, 500},  /* CANTOR: gap 1/3, the classic staircase, both parts alike */
    {0x00000000u, 0.0f, 0, 330, 0},    /* RIEMANN: p = 2, n^2 */
    {0x00000000u, 0.0f, 0, 450, 0},    /* FBM: the first noise */
    {0x00000000u, 0.15f, 0, 0, 500},   /* MANDEL: through the cardioid and the period-2 bulb, level */
    {0x00000000u, 0.0f, 0, 470, 754},  /* JULIA: c = -0.79 + 0.15i (|c| 0.7885) */
    {0x00000000u, -0.5f, 0, 500, 500}, /* SHIP: level */
    {0x00000000u, 0.0f, 0, 0, 0},      /* SINE: pure */
    {0x00000000u, 0.0f, 0, 500, 0},    /* TRI: symmetric */
    {0x00000000u, 0.0f, 0, 0, 0},      /* SAW: no sync */
    {0x00000000u, 0.0f, 0, 0, 0},      /* SQUARE: 50 % */
    {0x00000000u, 0.0f, 0, 150, 0},    /* STAIRS: 4 steps */
    {0x00000000u, 0.0f, 0, 500, 0},    /* NOISE: 67 values a period */
    {0x00000000u, 0.0f, 0, 0, 0},      /* SKETCH: (fr_defaults draws a sine) */
    {0x40000000u, 0.0f, 0, 600, 400},  /* STRING: plucked a quarter along, 2.4 s, a little damped */
    {0x20000000u, 0.0f, 0, 250, 200},  /* CHAOS: period 2, mostly x */
};
static const float RE_OFF[FR_NFUNC] = {0, 0, 0, 0, 0, -0.75f, 0.0f, -0.5f, 0, 0, 0, 0, 0, 0, 0, 0, 0};

int fr_is2d(int func) { return func >= FR_MANDEL && func <= FR_SHIP; }
int fr_is_basic(int func) { return func >= FR_SINE && func <= FR_SKETCH; }
int fr_is_live(int func) { return func == FR_STRING || func == FR_CHAOS; }

const char *fr_morph_name(int func, int second)
{
    static const char *const M1[] = {"BEND", "SKEW", "SYNC", "PWM", "STEPS", "RATE", "DECAY", "CHAOS"};
    if (fr_is_live(func))
        return second ? (func == FR_STRING ? "DAMP" : "SHAPE") : M1[func - FR_STRING + 6];
    if (func == FR_SKETCH)               /* (Appendix J: EDIT2's K1 and K2 draw a new one or start again) */
        return second ? "RESET" : "RANDOM";
    if (!fr_is_basic(func))
        return 0;
    if (second)
        return func == FR_NOISE ? "SEED" : "FOLD";
    return M1[func - FR_SINE];
}

const char *fr_ctl_name(int func, int wf)
{
    static const char *const S[4] = {"-", "POSITION", "DRIVE", "PLUCK"}, *const C[4] = {"-", "SEED", "DRIVE",
                                                                                       "TEXTURE"};
    static const char *const K[4] = {"PEN X", "PEN Y", "SMOOTH", "SHAKE"};
    if (func == FR_SKETCH)
        return wf >= 0 && wf <= 3 ? K[wf] : "-";   /* (MORPH, MORPH2, EDGE: nothing) */
    if (wf < 0 || wf > 3)
        return 0;
    return func == FR_STRING ? S[wf] : func == FR_CHAOS ? C[wf] : 0;
}

static float x_turns(const fr_view_t *v) { return (float)(v->x >> 8) * (1.0f / 16777216.0f); }
float fr_str_decay(const fr_view_t *v)   /* MORPH: 0.1 .. 20 s */
{
    return 0.1f * f_exp2(7.644f * (float)(v->morph > FR_MORPH_MAX ? FR_MORPH_MAX : v->morph) * 0.001f);
}
float fr_str_pos(const fr_view_t *v)     /* X: 0 .. 0.5 .. 0 turns along, as a triangle (X wraps) */
{
    float t = x_turns(v);
    return f_clamp(t <= 0.5f ? t : 1.0f - t, 0.02f, 0.5f);
}
float fr_seed(const fr_view_t *v) { return x_turns(v); }
float fr_drive(const fr_view_t *v) { return 1.0f + 0.5f * f_min(f_abs(v->y), 8.0f); }

static uint32_t noise_segs(float m) { return 4u + (uint32_t)(m * m * 252.0f); }   /* MORPH 0..1: 4 .. 256 */
uint32_t fr_noise_segs(const fr_view_t *v)
{
    return v->func == FR_NOISE ? noise_segs((float)(v->morph > FR_MORPH_MAX ? FR_MORPH_MAX : v->morph) * 0.001f) : 0u;
}

int fr_zoom_max(int func)
{
    /* how deep a window still holds detail: the phase sums are exact, but the sum of the terms is a float, so the
     * depth ends where the window's height (width^H) nears the float resolution of the function's value */
    static const uint8_t OCT[FR_NFUNC] = {24, 16, 12, 16, 20, 12, 12, 12, 6, 6, 6, 6, 6, 6, 0, 0, 0};
    return (int)OCT[func < FR_NFUNC ? func : 0] * FR_ZOOM_PER_OCT;
}

int fr_zoom_min(int func) { return func >= FR_SINE && func <= FR_NOISE ? FR_ZOOM_LO : 0; }

static int clampi_s(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* ETCHSKETCH: the points in the window's first 16 bytes, two to a byte */
static uint8_t *sk_bytes(fr_view_t *v) { return (uint8_t *)v; }
int fr_sk_get(const fr_view_t *v, int i)
{
    uint8_t b = ((const uint8_t *)v)[(i & (FR_SK_N - 1)) >> 1];
    return i & 1 ? b >> 4 : b & 15;
}
void fr_sk_set(fr_view_t *v, int i, int lv)
{
    uint8_t *b = &sk_bytes(v)[(i & (FR_SK_N - 1)) >> 1];
    lv = lv < 0 ? 0 : lv >= FR_SK_LV ? FR_SK_LV - 1 : lv;
    *b = (uint8_t)(i & 1 ? (*b & 15) | lv << 4 : (*b & 0xF0) | lv);
}
void fr_sk_pen(fr_view_t *v, int dx, int dy)
{
    int c = v->detail % FR_SK_N, lv = fr_sk_get(v, c);
    while (dx) {                         /* across: each column passed takes the pen's level (the period wraps) */
        c = (c + (dx > 0 ? 1 : FR_SK_N - 1)) % FR_SK_N;
        fr_sk_set(v, c, lv);
        dx += dx > 0 ? -1 : 1;
    }
    fr_sk_set(v, c, lv + dy);
    v->detail = (uint8_t)c;
}
void fr_sk_shake(fr_view_t *v)
{
    int i;
    for (i = 0; i < FR_SK_N; i++) {
        int lv = fr_sk_get(v, i), d = 2 * lv - (FR_SK_LV - 1);   /* (2 x from the middle, 7.5) */
        d -= d > 0 ? (d + 3) / 4 : d < 0 ? -((-d + 3) / 4) : 0;
        fr_sk_set(v, i, (d + FR_SK_LV - 1 + (d > 0)) / 2);
    }
}
void fr_sk_smooth(fr_view_t *v, int d) { v->rsv = (uint8_t)clampi_s((int)v->rsv + d, 0, 2); }
void fr_sk_draw(fr_view_t *v, int shape)
{
    int i;
    for (i = 0; i < FR_SK_N; i++)
        fr_sk_set(v, i, shape ? FR_SK_LV / 2 : (int)(7.5f + 7.49f * f_sin_turn((float)i / (float)FR_SK_N) + 0.5f));
    v->detail = 0;
    v->rsv = 2;
}

void fr_sk_random(fr_view_t *v, uint32_t *rng)
{
    /* 3 to 8 random levels spaced around the period, joined by cosine curves (it wraps), then the pen's levels */
    float lv[8];
    int n, i;
    *rng = *rng * 1664525u + 1013904223u;
    n = 3 + (int)((*rng >> 24) % 6u);
    for (i = 0; i < n; i++) {
        *rng = *rng * 1664525u + 1013904223u;
        lv[i] = (float)(*rng >> 8) * (1.0f / 16777216.0f);
    }
    for (i = 0; i < FR_SK_N; i++) {
        float t = (float)i * (float)n / (float)FR_SK_N, f = t - f_floor(t);
        int a = (int)t % n, b = (a + 1) % n;
        float w = 0.5f - 0.5f * f_cos_turn(0.5f * f), y = lv[a] + (lv[b] - lv[a]) * w;
        fr_sk_set(v, i, (int)(y * (float)(FR_SK_LV - 1) + 0.5f));
    }
}

void fr_defaults(fr_view_t *v, int func)
{
    if (func < 0 || func >= FR_NFUNC)
        func = 0;
    if (func == FR_SKETCH) {             /* (its bytes are the drawing: none of the others) */
        uint8_t e = v->edge < FR_NEDGE ? v->edge : FR_FOLD;
        v->func = FR_SKETCH;
        fr_sk_draw(v, 0);
        v->edge = e;
        return;
    }
    if (v->func == FR_SKETCH) {          /* from a drawing: its bytes were no detail */
        v->detail = FR_DETAIL_DEFAULT;
        v->rsv = 0;
        v->rsv2 = 0;
    }
    v->func = (uint8_t)func;
    v->x = DEF[func].x;
    v->y = DEF[func].y;
    v->zoom = DEF[func].zoom;
    v->morph = DEF[func].morph;
    v->morph2 = DEF[func].morph2;
    if (v->edge >= FR_NEDGE)
        v->edge = FR_FOLD;
    if (v->detail > FR_DETAIL_MAX)
        v->detail = FR_DETAIL_DEFAULT;
}

static int ceil_pos(float x)
{
    int i = (int)x;
    return (float)i < x ? i + 1 : i;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int fr_morph2_default(int func) { return DEF[func >= 0 && func < FR_NFUNC ? func : 0].morph2; }

/* tot octaves, fractional: the whole count, and the last one's weight (0 < w <= 1): DETAIL fades an octave in */
static float frac_oct(float tot, int maxo, int *oct)
{
    int o;
    tot = f_clamp(tot, 1.0f, (float)maxo);
    o = ceil_pos(tot);
    *oct = o;
    return tot - (float)(o - 1);
}

/* a Weierstrass series a^n cos(b^n x): its terms (b^n mod 2^32: exact), the last weighted by DETAIL; 1 / the sum */
static float weier_series(float *amp, uint32_t *mul, int *oct, float a, uint32_t b, float zo, float dd)
{
    float lb = f_log2((float)b), sum = 0.0f, w = frac_oct((float)ceil_pos((10.0f + zo) / lb) + dd, FR_MAX_OCT, oct);
    int n;
    for (n = 0; n < *oct; n++) {
        amp[n] = n ? amp[n - 1] * a : 1.0f;
        mul[n] = n ? mul[n - 1] * b : 1u;
    }
    amp[*oct - 1] *= w;
    for (n = 0; n < *oct; n++)
        sum += amp[n];
    return 1.0f / sum;
}

void fr_prep(fr_ctx_t *c, const fr_view_t *v)
{
    float m, m2, zo, dd, a, sum, w;
    int n, need;
    c->v = *v;
    if (c->v.func >= FR_NFUNC)
        c->v.func = 0;
    if (c->v.func == FR_SKETCH) {        /* the drawing: its points as -1..1 (none of the clamps below: its bytes) */
        c->is2d = c->live = 0;
        c->basic = 1;
        c->width = 1.0f;
        c->hexp = 1.0f;
        c->oct = (int)(c->v.rsv > 2 ? 2 : c->v.rsv);   /* SMOOTH */
        for (n = 0; n < FR_SK_N; n++)
            c->ramp[n] = (float)(2 * fr_sk_get(&c->v, n) - (FR_SK_LV - 1)) * (1.0f / (float)(FR_SK_LV - 1));
        return;
    }
    if (c->v.zoom < fr_zoom_min(c->v.func))
        c->v.zoom = (int16_t)fr_zoom_min(c->v.func);
    if (c->v.zoom > fr_zoom_max(c->v.func))
        c->v.zoom = (int16_t)fr_zoom_max(c->v.func);
    if (c->v.detail > FR_DETAIL_MAX)
        c->v.detail = FR_DETAIL_MAX;
    if (c->v.morph > FR_MORPH_MAX)
        c->v.morph = FR_MORPH_MAX;
    if (c->v.morph2 > FR_MORPH_MAX)
        c->v.morph2 = FR_MORPH_MAX;
    m = (float)c->v.morph * 0.001f;
    m2 = (float)c->v.morph2 * 0.001f;
    zo = (float)c->v.zoom / (float)FR_ZOOM_PER_OCT;     /* octaves of zoom */
    dd = (float)c->v.detail * 0.1f - 6.0f;              /* octaves of detail past (or short of) the sample spacing */
    c->width = f_exp2(-zo);
    c->is2d = fr_is2d(c->v.func);
    c->basic = fr_is_basic(c->v.func);
    c->live = fr_is_live(c->v.func);
    c->hexp = 1.0f;
    c->oct = 1;
    c->oct2 = 0;
    c->w2 = 0.0f;
    c->norm = c->norm2 = 1.0f;
    c->scale = 1.0f;
    c->tc = 1.0f;
    c->ts = 0.0f;
    switch (c->v.func) {
    case FR_WEIER: {                   /* MORPH2: the base 2..7, between two bases both series, weighted */
        int q = 2000 + 5 * (int)c->v.morph2, b0 = clampi(q / 1000, 2, 7);   /* (whole numbers: base 3 exactly) */
        float bf = (float)q * 0.001f;
        a = 0.35f + 0.5f * m;
        c->w2 = b0 < 7 ? (float)(q % 1000) * 0.001f : 0.0f;
        c->hexp = -f_log2(a) / f_log2(bf);
        c->norm = weier_series(c->amp, c->mul, &c->oct, a, (uint32_t)b0, zo, dd);
        if (c->w2 > 0.0f)
            c->norm2 = weier_series(c->amp2, c->mul2, &c->oct2, a, (uint32_t)b0 + 1u, zo, dd);
        break;
    }
    case FR_TAKAGI: {                  /* MORPH2: where the tent peaks, 0.1 .. 0.9 */
        float k = 0.1f + 0.8f * m2;
        a = 0.4f + 0.5f * m;
        c->hexp = -f_log2(a);
        w = frac_oct((float)((int)(10.0f + zo) + 1) + dd, 31, &c->oct);
        sum = 0.0f;
        for (n = 0; n < c->oct; n++)
            c->amp[n] = n ? c->amp[n - 1] * a : 1.0f;
        c->amp[c->oct - 1] *= w;
        for (n = 0; n < c->oct; n++)
            sum += c->amp[n];
        c->norm = 6.0f / sum;          /* the classic curve's peak (2/3 of the sum's bound) near +1 */
        c->cR = k;
        c->k1 = 0.5f / k;
        c->k2 = 0.5f / (1.0f - k);
        break;
    }
    case FR_CANTOR: {                  /* MORPH: the middle gap; MORPH2: the left part's share of what is kept */
        float r = 0.2f + 0.6f * m, kept = 1.0f - r, q = 0.2f + 0.6f * m2, L = kept * q, Rl = kept - L;
        c->cL = L;
        c->cinvL = 1.0f / L;
        c->cR = 1.0f - Rl;
        c->k2 = 1.0f / Rl;
        c->hexp = -1.0f / f_log2(0.5f * kept);
        need = ceil_pos((11.0f + zo) / -f_log2(L > Rl ? L : Rl));   /* (11: the mirror doubles the rate) */
        c->oct = clampi(need + (int)(dd + (dd < 0.0f ? -0.5f : 0.5f)), 1, 24);
        break;
    }
    case FR_RIEMANN: {                 /* MORPH2: n^2 .. n^4, between two powers both, weighted */
        int q = 2000 + 2 * (int)c->v.morph2;
        float rnf;
        c->rpow = clampi(q / 1000, 2, 4);
        c->w2 = c->rpow < 4 ? (float)(q % 1000) * 0.001f : 0.0f;
        c->rexp = 1.5f + 1.5f * m;
        c->hexp = f_clamp((c->rexp - 1.0f) * 0.5f, 0.2f, 1.0f);
        rnf = f_clamp(16.0f * f_exp2(zo * 0.5f + dd * 0.5f), 2.0f, (float)FR_RIEMANN_MAX);
        c->rn = ceil_pos(rnf);
        sum = 0.0f;
        for (n = 0; n < c->rn; n++)
            c->ramp[n] = f_pow((float)(n + 1), -c->rexp);
        c->ramp[c->rn - 1] *= rnf - (float)(c->rn - 1);
        for (n = 0; n < c->rn; n++)
            sum += c->ramp[n];
        c->norm = 1.5f / sum;
        break;
    }
    case FR_FBM: {                     /* MORPH2: 16 noises, blended between neighbours */
        uint32_t q = 15u * c->v.morph2, s0 = q / 1000u;
        a = 0.35f + 0.5f * m;
        c->hexp = -f_log2(a);
        w = frac_oct((float)((int)(8.0f + zo) + 1) + dd, 30, &c->oct);
        sum = 0.0f;
        for (n = 0; n < c->oct; n++)
            c->amp[n] = n ? c->amp[n - 1] * a : 1.0f;
        c->amp[c->oct - 1] *= w;
        for (n = 0; n < c->oct; n++)
            sum += c->amp[n];
        c->norm = 1.7f / sum;
        c->w2 = s0 < 15u ? (float)(q % 1000u) * 0.001f : 0.0f;
        c->seed0 = s0 * 0x632BE5ABu;
        c->seed1 = (s0 + 1u) * 0x632BE5ABu;
        break;
    }
    case FR_SINE:                      /* MORPH: the cycle's middle moved (phase distortion) */
        c->cR = 0.5f - 0.48f * m;
        break;
    case FR_TRI:                       /* MORPH: where the peak is (0: a falling saw, 1: a rising one) */
        c->cR = 0.02f + 0.96f * m;
        break;
    case FR_SAW:                       /* MORPH: hard sync, 1 .. 8 cycles a period */
        c->k1 = 1.0f + 7.0f * m;
        break;
    case FR_SQUARE:                    /* MORPH: the pulse's width, 50 % .. 3 % */
        c->cR = 0.5f - 0.47f * m;
        break;
    case FR_STAIRS:                    /* MORPH: 2 .. 16 steps */
        c->oct = 2 + (int)(m * 14.0f + 0.5f);
        break;
    case FR_NOISE:                     /* MORPH: values a period; MORPH2: one of 16 noises */
        c->oct = (int)noise_segs(m);
        c->seed0 = (uint32_t)(m2 * 15.0f + 0.5f) * 0x632BE5ABu + 0x1234567u;
        break;
    case FR_STRING:                    /* the picture: the string's shape as plucked, at POSITION */
        c->cR = fr_str_pos(&c->v);
        break;
    case FR_CHAOS: {                   /* the picture: about two turns of the orbit (synth.c's flow, after 8 to
                                          settle), 160 points from a turn's start */
        float cc = 2.0f + 4.5f * m, a2 = 0.1f + 0.2f * (float)c->v.detail * 0.01f, x = -1.0f - 6.0f * fr_seed(&c->v);
        float y = 0.0f, z = 0.05f, h = 0.02f, yl = 0.0f, pk = 1e-6f, mean = 0.0f;
        int turns = 0, i = 0, k, steps = 0;
        while (i < FR_RIEMANN_MAX && steps < 40000) {   /* (40000: a bound, should the orbit not turn) */
            float e;
            x += h * (-y - z);
            y += h * (x + a2 * y);
            e = h * (x - cc);
            z = e < 0.0f ? (z + h * 0.2f) / (1.0f - e) : z + h * 0.2f + z * e;
            steps++;
            if (yl < 0.0f && y >= 0.0f)
                turns++;
            yl = y;
            if (turns >= 8 && !(steps & 3))   /* (about 314 steps a turn: 2 turns in 160) */
                c->ramp[i++] = x + m2 * (0.6f * z - x);
        }
        for (k = i; k < FR_RIEMANN_MAX; k++)
            c->ramp[k] = i ? c->ramp[i - 1] : 0.0f;
        for (k = 0; k < FR_RIEMANN_MAX; k++)
            mean += c->ramp[k] * (1.0f / FR_RIEMANN_MAX);
        for (k = 0; k < FR_RIEMANN_MAX; k++) {
            c->ramp[k] -= mean;
            pk = f_max(pk, f_abs(c->ramp[k]));
        }
        for (k = 0; k < FR_RIEMANN_MAX; k++)
            c->ramp[k] /= pk;
        break;
    }
    default: {                         /* 2-D */
        float tilt = 0.0f;
        c->re_w = 4.0f * c->width;
        c->re_c = fr_re_centre(&c->v);
        c->im = c->v.y;
        c->maxit = clampi(16 + (int)((float)c->v.detail * 2.4f) + (int)(zo * 8.0f), 8, 600);
        c->power = 2;
        c->gamma = 0.7f;
        if (c->v.func == FR_MANDEL) {
            c->power = 2 + (int)(m * 3.999f);
            tilt = m2 - 0.5f;
        }
        if (c->v.func == FR_JULIA) {   /* MORPH: the angle of c; MORPH2: its radius 0.60 .. 0.85 */
            float rad = 0.6f + 0.25f * m2;
            c->cr = rad * f_cos_turn(m);
            c->ci = rad * f_sin_turn(m);
        }
        if (c->v.func == FR_SHIP) {
            c->gamma = 0.35f + 1.3f * m;
            tilt = m2 - 0.5f;
        }
        c->tc = f_cos_turn(tilt * 0.25f);   /* MORPH2: the scanline tilted about the window's centre, +-45 degrees */
        c->ts = f_sin_turn(tilt * 0.25f);
        c->inv_lmax = 1.0f / f_log2(1.0f + (float)c->maxit);
        c->inv_lpow = 1.0f / f_log2((float)c->power);
        break;
    }
    }
    c->hexp = f_clamp(c->hexp, 0.1f, 1.0f);
}

/* the smooth escape time from z0 under z^power + k (ship: |Re|, |Im| first); -1 = inside */
static float escape(int func, int power, float zr, float zi, float kr, float ki, int maxit, float inv_lpow)
{
    int n;
    float r2 = zr * zr, i2 = zi * zi;
    for (n = 0; n < maxit; n++) {
        float m2 = r2 + i2;
        if (m2 > 256.0f) {
            float mu = (float)n + 1.0f - f_log2(0.5f * f_log2(m2)) * inv_lpow;
            return mu < 0.0f ? 0.0f : mu;
        }
        if (func == FR_SHIP) {
            float t = 2.0f * f_abs(zr * zi) + ki;
            zr = r2 - i2 + kr;
            zi = t;
        } else if (power == 2) {
            float t = 2.0f * zr * zi + ki;
            zr = r2 - i2 + kr;
            zi = t;
        } else if (power == 3) {
            float t = (3.0f * r2 - i2) * zi + ki;
            zr = (r2 - 3.0f * i2) * zr + kr;
            zi = t;
        } else {                       /* 4 and 5: z^2 squared (times z) */
            float ar = r2 - i2, ai = 2.0f * zr * zi;
            float br = ar * ar - ai * ai, bi = 2.0f * ar * ai;
            if (power == 5) {
                float t = br * zr - bi * zi;
                bi = br * zi + bi * zr;
                br = t;
            }
            zr = br + kr;
            zi = bi + ki;
        }
        r2 = zr * zr;
        i2 = zi * zi;
    }
    return -1.0f;
}

static float value_at(const fr_ctx_t *c, float re, float im)
{
    float mu, t;
    if (c->v.func == FR_JULIA)
        mu = escape(FR_JULIA, 2, re, im, c->cr, c->ci, c->maxit, c->inv_lpow);
    else
        mu = escape(c->v.func, c->power, 0.0f, 0.0f, re, im, c->maxit, c->inv_lpow);
    if (mu < 0.0f)
        return -1.0f;
    t = f_clamp(f_log2(1.0f + mu) * c->inv_lmax, 0.0f, 1.0f);
    if (c->gamma != 1.0f)
        t = f_pow(t, c->gamma);
    return 1.0f - 2.0f * t;
}

static float fbm_noise(const fr_ctx_t *c, uint32_t xq, uint32_t seed0)
{
    float s = 0.0f;
    int n;
    for (n = 0; n < c->oct; n++) {
        uint32_t sh = (uint32_t)n + 2u, cell = xq >> (32u - sh), mask = (1u << sh) - 1u;
        uint32_t seed = (uint32_t)n * 0x9E3779B9u + seed0;
        float fr = (float)((xq << sh) >> 8) * (1.0f / 16777216.0f);
        float h0 = (float)(int32_t)f_hash(cell ^ seed) * (1.0f / 2147483648.0f);
        float h1 = (float)(int32_t)f_hash(((cell + 1u) & mask) ^ seed) * (1.0f / 2147483648.0f);
        s += c->amp[n] * (h0 + (h1 - h0) * fr * fr * (3.0f - 2.0f * fr));
    }
    return s;
}

static float riemann_sum(const fr_ctx_t *c, uint32_t xq, int pw)
{
    float s = 0.0f;
    uint32_t n;
    for (n = 1; n <= (uint32_t)c->rn; n++) {
        uint32_t k = n * n;            /* n^2 .. n^4 (160^4 < 2^32: exact) */
        if (pw >= 3)
            k *= pw == 3 ? n : n * n;
        s += f_sin_q32(xq * k) * c->ramp[n - 1];
    }
    return s;
}

/* a basic shape at phase xq (Q32 of the period), MORPH2's fold after it */
static float basic_shape(const fr_ctx_t *c, uint32_t xq)
{
    float p = (float)(xq >> 8) * (1.0f / 16777216.0f), s, k = c->cR, m2 = (float)c->v.morph2 * 0.001f;
    switch (c->v.func) {
    case FR_SINE:
        p = p < k ? 0.5f * p / k : 0.5f + 0.5f * (p - k) / (1.0f - k);
        s = f_sin_turn(p);
        break;
    case FR_TRI:
        s = p < k ? -1.0f + 2.0f * p / k : 1.0f - 2.0f * (p - k) / (1.0f - k);
        break;
    case FR_SAW:
        p *= c->k1;
        s = 2.0f * (p - f_floor(p)) - 1.0f;
        break;
    case FR_SQUARE:
        s = p < k ? 1.0f : -1.0f;
        break;
    case FR_STAIRS:
        s = 2.0f * (float)(int)(p * (float)c->oct) / (float)(c->oct - 1) - 1.0f;
        break;
    default: {                         /* NOISE: a value a segment */
        uint32_t seg = (uint32_t)(p * (float)c->oct);
        return (float)(int32_t)f_hash(seg ^ c->seed0) * (1.0f / 2147483648.0f);
    }
    }
    return m2 > 0.0f ? fr_edge(FR_FOLD, s * (1.0f + 4.0f * m2)) : s;
}

float fr_raw(const fr_ctx_t *c, float u)
{
    uint32_t xq;
    float s = 0.0f;
    int n;
    if (c->v.func == FR_SKETCH) {      /* the drawing, point i at i/32 of the period: steps, lines or curves */
        float q = f_clamp(u + 0.5f, 0.0f, 0.99999f) * (float)FR_SK_N, t, a, b;
        n = (int)q;
        t = q - (float)n;
        a = c->ramp[n];
        b = c->ramp[(n + 1) & (FR_SK_N - 1)];
        if (c->oct == 0)
            return a;
        if (c->oct == 2)
            t = t * t * (3.0f - 2.0f * t);
        return a + (b - a) * t;
    }
    if (c->live) {                     /* a picture across the window (X and ZOOM are the function's own) */
        float p = f_clamp(u + 0.5f, 0.0f, 0.99999f);
        if (c->v.func == FR_STRING)
            return p < c->cR ? 2.0f * p / c->cR - 1.0f : 2.0f * (1.0f - p) / (1.0f - c->cR) - 1.0f;
        p *= (float)(FR_RIEMANN_MAX - 1);
        n = (int)p;
        return c->ramp[n] + (c->ramp[n + 1 < FR_RIEMANN_MAX ? n + 1 : n] - c->ramp[n]) * (p - (float)n);
    }
    if (c->is2d) {
        float d = u * c->re_w;
        return value_at(c, c->re_c + d * c->tc, c->im + d * c->ts);
    }
    if (c->width > 1.0f) {             /* (Appendix N.5) several cycles: only the phase within one matters */
        float t = u * c->width;
        t -= f_floor(t + 0.5f);
        xq = c->v.x + (uint32_t)(int32_t)(t * F_Q32);
    } else {
        xq = c->v.x + (uint32_t)(int32_t)(u * c->width * F_Q32);
    }
    switch (c->v.func) {
    case FR_WEIER:
        for (n = 0; n < c->oct; n++)
            s += c->amp[n] * f_cos_q32(xq * c->mul[n]);
        s *= c->norm;
        if (c->w2 > 0.0f) {
            float s2 = 0.0f;
            for (n = 0; n < c->oct2; n++)
                s2 += c->amp2[n] * f_cos_q32(xq * c->mul2[n]);
            s += (s2 * c->norm2 - s) * c->w2;
        }
        return s;
    case FR_TAKAGI:
        for (n = 0; n < c->oct; n++) {
            float p = (float)((xq << n) >> 8) * (1.0f / 16777216.0f);   /* 2^n x mod 1 */
            s += c->amp[n] * (p < c->cR ? p * c->k1 : (1.0f - p) * c->k2);   /* the tent, peak at cR */
        }
        return s * c->norm - 1.0f;
    case FR_CANTOR: {
        uint32_t tq = (xq & 0x80000000u) ? (~xq) << 1 : xq << 1;   /* mirrored: a closed loop */
        float t = (float)(tq >> 8) * (1.0f / 16777216.0f), v = 0.0f, h = 0.5f;
        for (n = 0; n < c->oct; n++) {
            if (t < c->cL) {
                t *= c->cinvL;
            } else if (t >= c->cR) {
                v += h;
                t = (t - c->cR) * c->k2;
            } else {                   /* in a gap: flat */
                v += h;
                h = 0.0f;
                break;
            }
            h *= 0.5f;
        }
        v += h * t;
        return 2.0f * v - 1.0f;
    }
    case FR_RIEMANN:
        s = riemann_sum(c, xq, c->rpow);
        if (c->w2 > 0.0f)
            s += (riemann_sum(c, xq, c->rpow + 1) - s) * c->w2;
        return s * c->norm;
    case FR_FBM:
        s = fbm_noise(c, xq, c->seed0);
        if (c->w2 > 0.0f)
            s += (fbm_noise(c, xq, c->seed1) - s) * c->w2;
        return s * c->norm;
    }
    return basic_shape(c, xq);
}

void fr_raw_block(const fr_ctx_t *c, float *out, uint32_t i0, uint32_t i1, uint32_t n)
{
    uint32_t i;
    float inv = 1.0f / (float)n;
    for (i = i0; i < i1; i++)
        out[i] = fr_raw(c, (float)i * inv - 0.5f);
}

fr_norm_t fr_measure(const fr_ctx_t *c, const float *raw, uint32_t n)
{
    fr_norm_t nm = {0.0f, 1.0f};
    uint32_t i;
    float s = 0.0f, s2 = 0.0f;
    if (c->is2d || c->basic || c->live || !n)   /* (a basic shape, a live one: its own -1..1) */
        return nm;
    for (i = 0; i < n; i++)
        s += raw[i];
    nm.mean = s / (float)n;
    for (i = 0; i < n; i++) {
        float d = raw[i] - nm.mean;
        s2 += d * d;
    }
    nm.height = f_max(FR_HEIGHT_RMS * f_sqrt(s2 / (float)n), 1e-6f);
    return nm;
}

float fr_window(const fr_ctx_t *c, float raw, const fr_norm_t *nm)
{
    if (c->is2d)
        return raw;
    if (c->v.func == FR_SKETCH)        /* (its Y bytes are the drawing) */
        return raw;
    if (c->live)                       /* Y: the DRIVE into EDGE */
        return raw * fr_drive(&c->v);
    return (raw - nm->mean) / nm->height - c->v.y;
}

float fr_edge(int edge, float w)
{
    float t;
    switch (edge) {
    case FR_CLIP:
        return f_clamp(w, -1.0f, 1.0f);
    case FR_WRAP:
        t = (w + 1.0f) * 0.5f;
        t -= f_floor(t);
        return 2.0f * t - 1.0f;
    default:                           /* fold: a triangle through the window, continuous at every edge */
        t = (w + 1.0f) * 0.25f;
        t -= f_floor(t);
        return t < 0.5f ? 4.0f * t - 1.0f : 3.0f - 4.0f * t;
    }
}

static int8_t q8(float v)
{
    int32_t q = (int32_t)(v * 127.0f + (v < 0.0f ? -0.5f : 0.5f));
    return (int8_t)(q < -127 ? -127 : q > 127 ? 127 : q);
}

float fr_finish(const fr_ctx_t *c, float *buf, uint32_t n, const fr_norm_t *nm, fr_cols_t *cols)
{
    uint32_t i;
    float sum = 0.0f;
    if (cols)
        for (i = 0; i < FR_COLS; i++) {
            cols->lo[i] = cols->glo[i] = 127;
            cols->hi[i] = cols->ghi[i] = -127;
        }
    for (i = 0; i < n; i++) {
        float w = fr_window(c, buf[i], nm), o = fr_edge(c->v.edge, w);
        buf[i] = o;
        sum += o;
        if (cols) {
            uint32_t col = i * FR_COLS / n;
            int8_t qo = q8(o), qg = q8(f_clamp(w, -1.0f, 1.0f));
            if (qo < cols->lo[col])
                cols->lo[col] = qo;
            if (qo > cols->hi[col])
                cols->hi[col] = qo;
            if (qg < cols->glo[col])
                cols->glo[col] = qg;
            if (qg > cols->ghi[col])
                cols->ghi[col] = qg;
        }
    }
    if (cols && n < FR_COLS)           /* fewer samples than columns: fill the gaps from the left */
        for (i = 1; i < FR_COLS; i++)
            if (cols->lo[i] > cols->hi[i]) {
                cols->lo[i] = cols->lo[i - 1];
                cols->hi[i] = cols->hi[i - 1];
                cols->glo[i] = cols->glo[i - 1];
                cols->ghi[i] = cols->ghi[i - 1];
            }
    return n ? sum / (float)n : 0.0f;
}

float fr_value(const fr_ctx_t *c, float u, const fr_norm_t *nm) { return fr_edge(c->v.edge, fr_window(c, fr_raw(c, u), nm)); }

void fr_overview_box(int func, float *re0, float *re1, float *im_top, float *im_bot)
{
    float off = func == FR_JULIA ? 0.0f : RE_OFF[func < FR_NFUNC ? func : 0];
    *re0 = off - 2.0f;
    *re1 = off + 2.0f;
    *im_top = 1.5f;
    *im_bot = -1.5f;
}

void fr_overview(const fr_view_t *vw, uint8_t *out, int w, int h)
{
    fr_view_t v = {0};
    fr_ctx_t c;
    float re0, re1, it, ib;
    int x, y, func = vw->func;
    if (!fr_is2d(func)) {
        for (x = 0; x < w * h; x++)
            out[x] = 0;
        return;
    }
    v.func = (uint8_t)func;
    v.morph = vw->morph;
    v.morph2 = vw->morph2;
    v.detail = 10;                     /* 40 iterations: an overview */
    fr_prep(&c, &v);
    fr_overview_box(func, &re0, &re1, &it, &ib);
    for (y = 0; y < h; y++) {
        float im = it + (ib - it) * ((float)y + 0.5f) / (float)h;
        for (x = 0; x < w; x++) {
            float re = re0 + (re1 - re0) * ((float)x + 0.5f) / (float)w;
            float val = value_at(&c, re, im);   /* -1 inside .. +1 far outside */
            out[y * w + x] = val <= -0.999f ? 0u : (uint8_t)(40.0f + 215.0f * (1.0f - val) * 0.5f);
        }
    }
}

float fr_re_centre(const fr_view_t *v)
{
    return RE_OFF[v->func < FR_NFUNC ? v->func : 0] + (float)(int32_t)v->x * (4.0f * F_INV_Q32);
}

void fr_view_span(const fr_view_t *v, float *re0, float *re1, float *im)
{
    float c = fr_re_centre(v), w = 4.0f * f_exp2(-(float)v->zoom / (float)FR_ZOOM_PER_OCT);
    *re0 = c - 0.5f * w;
    *re1 = c + 0.5f * w;
    *im = v->y;
}
