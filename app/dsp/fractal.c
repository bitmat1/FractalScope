/* SPDX-License-Identifier: MPL-2.0 */
/* The fractal library: see fractal.h. Float and 32-bit integer only (felucca-bsp docs/CPU.md). */
#include "fractal.h"
#include "fmath.h"

const char *const FR_NAME[FR_NFUNC] = {"WEIERSTRASS", "TAKAGI", "CANTOR", "RIEMANN", "FBM", "MANDELBROT", "JULIA",
                                       "BURNING SHIP"};
const char *const FR_SHORT[FR_NFUNC] = {"WEIER", "TAKAGI", "CANTOR", "RIEMANN", "FBM", "MANDEL", "JULIA", "SHIP"};
const char *const FR_EDGE_NAME[FR_NEDGE] = {"FOLD", "CLIP", "WRAP"};

/* the starting window of each function: x, y, zoom, morph */
static const struct { uint32_t x; float y; int16_t zoom; uint8_t morph; } DEF[FR_NFUNC] = {
    {0x00000000u, 0.0f, 0, 50},        /* WEIER: a = 0.6 */
    {0x00000000u, 0.0f, 0, 20},        /* TAKAGI: w = 0.5, the blancmange */
    {0x00000000u, 0.0f, 0, 22},        /* CANTOR: gap 1/3, the classic staircase */
    {0x00000000u, 0.0f, 0, 33},        /* RIEMANN: p = 2 */
    {0x00000000u, 0.0f, 0, 45},        /* FBM */
    {0x00000000u, 0.15f, 0, 0},        /* MANDEL: through the cardioid and the period-2 bulb */
    {0x00000000u, 0.0f, 0, 47},        /* JULIA: c = -0.79 + 0.15i */
    {0x00000000u, -0.5f, 0, 50},       /* SHIP */
};
static const float RE_OFF[FR_NFUNC] = {0, 0, 0, 0, 0, -0.75f, 0.0f, -0.5f};

int fr_is2d(int func) { return func >= FR_MANDEL; }

int fr_zoom_max(int func)
{
    /* how deep a window still holds detail: the phase sums are exact, but the sum of the terms is a float, so the
     * depth ends where the window's height (width^H) nears the float resolution of the function's value */
    static const uint8_t OCT[FR_NFUNC] = {24, 16, 12, 16, 20, 12, 12, 12};
    return (int)OCT[func < FR_NFUNC ? func : 0] * FR_ZOOM_PER_OCT;
}

void fr_defaults(fr_view_t *v, int func)
{
    if (func < 0 || func >= FR_NFUNC)
        func = 0;
    v->func = (uint8_t)func;
    v->x = DEF[func].x;
    v->y = DEF[func].y;
    v->zoom = DEF[func].zoom;
    v->morph = DEF[func].morph;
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

void fr_prep(fr_ctx_t *c, const fr_view_t *v)
{
    float m, zo, a, sum;
    int n, need, d;
    c->v = *v;
    if (c->v.func >= FR_NFUNC)
        c->v.func = 0;
    if (c->v.zoom < 0)
        c->v.zoom = 0;
    if (c->v.zoom > fr_zoom_max(c->v.func))
        c->v.zoom = (int16_t)fr_zoom_max(c->v.func);
    if (c->v.detail > FR_DETAIL_MAX)
        c->v.detail = FR_DETAIL_MAX;
    if (c->v.morph > 100)
        c->v.morph = 100;
    m = (float)c->v.morph * 0.01f;
    zo = (float)c->v.zoom / (float)FR_ZOOM_PER_OCT;   /* octaves of zoom */
    d = (int)c->v.detail - FR_DETAIL_DEFAULT;          /* octaves of detail past (or short of) the sample spacing */
    c->width = f_exp2(-zo);
    c->is2d = fr_is2d(c->v.func);
    c->hexp = 1.0f;
    c->oct = 1;
    c->norm = 1.0f;
    c->scale = 1.0f;
    switch (c->v.func) {
    case FR_WEIER:
        a = 0.35f + 0.5f * m;
        c->hexp = -f_log2(a) / 1.5849625f;
        need = ceil_pos((10.0f + zo) / 1.5849625f);
        c->oct = clampi(need + d, 1, FR_MAX_OCT);
        sum = 0.0f;
        for (n = 0; n < c->oct; n++) {
            c->amp[n] = n ? c->amp[n - 1] * a : 1.0f;
            c->mul[n] = n ? c->mul[n - 1] * 3u : 1u;   /* 3^n mod 2^32: exact */
            sum += c->amp[n];
        }
        c->norm = 1.0f / sum;
        break;
    case FR_TAKAGI:
        a = 0.4f + 0.5f * m;
        c->hexp = -f_log2(a);
        c->oct = clampi((int)(10.0f + zo) + 1 + d, 1, 31);
        sum = 0.0f;
        for (n = 0; n < c->oct; n++) {
            c->amp[n] = n ? c->amp[n - 1] * a : 1.0f;
            sum += c->amp[n];
        }
        c->norm = 6.0f / sum;          /* the classic curve's peak (2/3 of the sum's bound) near +1 */
        break;
    case FR_CANTOR: {
        float r = 0.2f + 0.6f * m;     /* the middle gap's share */
        c->cL = 0.5f * (1.0f - r);
        c->cinvL = 1.0f / c->cL;
        c->hexp = -1.0f / f_log2(c->cL);
        need = ceil_pos((11.0f + zo) / -f_log2(c->cL));   /* (11: the mirror doubles the rate) */
        c->oct = clampi(need + d, 1, 24);
        break;
    }
    case FR_RIEMANN:
        c->rexp = 1.5f + 1.5f * m;
        c->hexp = f_clamp((c->rexp - 1.0f) * 0.5f, 0.2f, 1.0f);
        c->rn = clampi((int)(16.0f * f_exp2(zo * 0.5f + (float)d * 0.5f)), 2, FR_RIEMANN_MAX);
        sum = 0.0f;
        for (n = 0; n < c->rn; n++)
            sum += c->ramp[n] = f_pow((float)(n + 1), -c->rexp);
        c->norm = 1.5f / sum;
        break;
    case FR_FBM:
        a = 0.35f + 0.5f * m;
        c->hexp = -f_log2(a);
        c->oct = clampi((int)(8.0f + zo) + 1 + d, 1, 30);
        sum = 0.0f;
        for (n = 0; n < c->oct; n++) {
            c->amp[n] = n ? c->amp[n - 1] * a : 1.0f;
            sum += c->amp[n];
        }
        c->norm = 1.7f / sum;
        break;
    default:                           /* 2-D */
        c->re_w = 4.0f * c->width;
        c->re_c = fr_re_centre(&c->v);
        c->im = c->v.y;
        c->maxit = clampi(16 + (int)c->v.detail * 24 + (int)(zo * 8.0f), 8, 600);
        c->power = 2;
        c->gamma = 0.7f;
        if (c->v.func == FR_MANDEL)
            c->power = 2 + (int)(m * 3.999f);
        if (c->v.func == FR_JULIA) {
            c->cr = 0.7885f * f_cos_turn(m);
            c->ci = 0.7885f * f_sin_turn(m);
        }
        if (c->v.func == FR_SHIP)
            c->gamma = 0.35f + 1.3f * m;
        c->inv_lmax = 1.0f / f_log2(1.0f + (float)c->maxit);
        c->inv_lpow = 1.0f / f_log2((float)c->power);
        break;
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

static float value2d(const fr_ctx_t *c, float re)
{
    float mu, t;
    if (c->v.func == FR_JULIA)
        mu = escape(FR_JULIA, 2, re, c->im, c->cr, c->ci, c->maxit, c->inv_lpow);
    else
        mu = escape(c->v.func, c->power, 0.0f, 0.0f, re, c->im, c->maxit, c->inv_lpow);
    if (mu < 0.0f)
        return -1.0f;
    t = f_clamp(f_log2(1.0f + mu) * c->inv_lmax, 0.0f, 1.0f);
    if (c->gamma != 1.0f)
        t = f_pow(t, c->gamma);
    return 1.0f - 2.0f * t;
}

float fr_raw(const fr_ctx_t *c, float u)
{
    uint32_t xq;
    float s = 0.0f;
    int n;
    if (c->is2d)
        return value2d(c, c->re_c + u * c->re_w);
    xq = c->v.x + (uint32_t)(int32_t)(u * c->width * F_Q32);
    switch (c->v.func) {
    case FR_WEIER:
        for (n = 0; n < c->oct; n++)
            s += c->amp[n] * f_cos_q32(xq * c->mul[n]);
        return s * c->norm;
    case FR_TAKAGI:
        for (n = 0; n < c->oct; n++) {
            uint32_t p = xq << n;                       /* 2^n x mod 1 */
            uint32_t d = (p & 0x80000000u) ? 0u - p : p;   /* distance to the nearest integer, Q32 */
            s += c->amp[n] * (float)(d >> 8) * (1.0f / 16777216.0f);
        }
        return s * c->norm - 1.0f;
    case FR_CANTOR: {
        uint32_t tq = (xq & 0x80000000u) ? (~xq) << 1 : xq << 1;   /* mirrored: a closed loop */
        float t = (float)(tq >> 8) * (1.0f / 16777216.0f), v = 0.0f, h = 0.5f, L = c->cL, R = 1.0f - c->cL;
        for (n = 0; n < c->oct; n++) {
            if (t < L) {
                t *= c->cinvL;
            } else if (t >= R) {
                v += h;
                t = (t - R) * c->cinvL;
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
        for (n = 1; n <= c->rn; n++)
            s += f_sin_q32(xq * (uint32_t)(n * n)) * c->ramp[n - 1];
        return s * c->norm;
    case FR_FBM:
        for (n = 0; n < c->oct; n++) {
            uint32_t sh = (uint32_t)n + 2u, cell = xq >> (32u - sh), mask = (1u << sh) - 1u;
            uint32_t seed = (uint32_t)n * 0x9E3779B9u;
            float fr = (float)((xq << sh) >> 8) * (1.0f / 16777216.0f);
            float h0 = (float)(int32_t)f_hash(cell ^ seed) * (1.0f / 2147483648.0f);
            float h1 = (float)(int32_t)f_hash(((cell + 1u) & mask) ^ seed) * (1.0f / 2147483648.0f);
            s += c->amp[n] * (h0 + (h1 - h0) * fr * fr * (3.0f - 2.0f * fr));
        }
        return s * c->norm;
    }
    return 0.0f;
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
    if (c->is2d || !n)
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

void fr_overview(int func, int morph, uint8_t *out, int w, int h)
{
    fr_view_t v = {0};
    fr_ctx_t c;
    float re0, re1, it, ib;
    int x, y;
    if (!fr_is2d(func)) {
        for (x = 0; x < w * h; x++)
            out[x] = 0;
        return;
    }
    v.func = (uint8_t)func;
    v.morph = (uint8_t)morph;
    v.detail = 1;                      /* 40 iterations: an overview */
    fr_prep(&c, &v);
    fr_overview_box(func, &re0, &re1, &it, &ib);
    for (y = 0; y < h; y++) {
        c.im = it + (ib - it) * ((float)y + 0.5f) / (float)h;
        for (x = 0; x < w; x++) {
            float re = re0 + (re1 - re0) * ((float)x + 0.5f) / (float)w;
            float val = value2d(&c, re);   /* -1 inside .. +1 far outside */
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
