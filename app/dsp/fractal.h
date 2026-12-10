/* SPDX-License-Identifier: MPL-2.0 */
/* Fractal functions and the "view": a window onto a function, one waveform period wide.
 *
 * 1-D functions (WEIERSTRASS .. FBM) are periodic in x. x is Q32 fixed point (a full period is 2^32), so panning wraps
 * forever, and the integer-base sums (3^n, 2^n, n^2) are exact 32-bit multiplies at any zoom. The window's height
 * is measured from what it holds (its RMS about its mean): for a self-affine function that is width^H (H the Hoelder
 * exponent), so zooming in shows the same roughness at every depth, and a function that runs smooth (a sum cut short)
 * is shown as it is. y moves the window up or down, in window heights from the window's mean. Values that leave the window fold,
 * clip or wrap (the edge mode): what is on the screen is what is played.
 *
 * 2-D functions (MANDEL, JULIA, SHIP) are sampled along a horizontal scanline of the complex plane: x pans the real
 * axis, y moves the scanline up and down (the imaginary coordinate), and the value is the smooth escape time.
 *
 * The basic shapes (SINE .. NOISE, after the fractals so stored function numbers keep their meaning) are 1-D and
 * periodic like the fractals, but placed as they are: the window's height is the shape's own -1..1, so y offsets it.
 * MORPH is each shape's own parameter (fr_morph_name); MORPH2 folds it (NOISE: picks one of 16 noises). DETAIL does
 * nothing for them. NOISE holds random values for (4..256) segments a period; the oscillator plays it as fresh noise
 * at that rate (fr_noise_segs), the LFO, ARP and SEQ windows as stepped random values.
 *
 * The live functions (Appendix G: STRING, CHAOS, after the shapes) are an oscillator's only: the voice plays them
 * (synth.c), so the window shows a picture of each (the pluck's shape; two turns of the orbit) and its values are the
 * function's own: STRING MORPH DECAY, MORPH2 DAMP, X POSITION, DETAIL PLUCK; CHAOS MORPH CHAOS, MORPH2 SHAPE, X SEED,
 * DETAIL TEXTURE; for both Y is the DRIVE into the EDGE and ZOOM does nothing (fr_ctl_name).
 *
 * ETCHSKETCH (Appendix G) is a waveform drawn with two knobs, as on an Etch A Sketch: 32 points of 16 levels across
 * the period, a pen at one of them. It is kept in the window's own bytes (its first 16: the points, 4 bits each;
 * detail: the pen's column; rsv: SMOOTH), so a drawing is stored, copied and recalled as any window is; its X, Y,
 * ZOOM, MORPH and MORPH2 are not numbers then (fr_sk_*: never read them as such). */
#pragma once
#include <stdint.h>

enum { FR_WEIER, FR_TAKAGI, FR_CANTOR, FR_RIEMANN, FR_FBM, FR_MANDEL, FR_JULIA, FR_SHIP,
       FR_SINE, FR_TRI, FR_SAW, FR_SQUARE, FR_STAIRS, FR_NOISE, FR_SKETCH, FR_STRING, FR_CHAOS,
       FR_NFUNC };
#define FR_NFRACTAL FR_SINE            /* the fractals: 0 .. FR_NFRACTAL - 1 */
#define FR_NWIN FR_STRING              /* the functions an LFO, ARP or SEQ window may have (not the live ones) */
enum { FR_FOLD, FR_CLIP, FR_WRAP, FR_NEDGE };

#define FR_ZOOM_PER_OCT 16             /* zoom steps per octave (v1: 4) */
#define FR_DETAIL_MAX 100              /* tenths of an octave (1-D) or about 2.4 iterations a step (2-D); v1: 0..10 */
#define FR_DETAIL_DEFAULT 60
#define FR_MORPH_MAX 1000              /* MORPH and MORPH2: 0.1 % steps (v1 MORPH: 0..100) */
#define FR_COLS 240                    /* screen columns of the view */
#define FR_MAX_OCT 32
#define FR_RIEMANN_MAX 160

typedef struct {                       /* v2's window (docs/PLAN-V2.md section 6.11): 20 bytes, stored in presets */
    uint32_t x;                        /* window centre: Q32 of the period (1-D); of 4.0 on the real axis (2-D) */
    float y;                           /* 1-D: window heights from the mean; 2-D: the scanline's imaginary part */
    int16_t zoom;                      /* fr_zoom_min(func) .. fr_zoom_max(func): window width = 2^(-zoom/16) */
    uint16_t morph;                    /* 0..1000: the function's own shape parameter */
    uint16_t morph2;                   /* 0..1000: its second (section 6.6) */
    uint16_t rsv2;
    uint8_t func, edge;
    uint8_t detail;                    /* 0..100: tenths of an octave (1-D) or iterations (2-D); 60 = full */
    uint8_t rsv;
} fr_view_t;

typedef struct {                       /* a view, prepared for evaluation */
    fr_view_t v;
    int is2d, basic, live;             /* a 2-D function; a basic shape; a live one (STRING, CHAOS) */
    float width;                       /* window width, in periods (1-D) */
    float hexp;                        /* the Hoelder exponent (shown; the height is measured) */
    int oct;                           /* terms / octaves / levels */
    float amp[FR_MAX_OCT + 1];
    uint32_t mul[FR_MAX_OCT + 1];
    float amp2[FR_MAX_OCT + 1];        /* MORPH2's second series (Weierstrass: the next base), weighted w2 */
    uint32_t mul2[FR_MAX_OCT + 1];
    int oct2;
    float w2, norm2;
    float k1, k2;                      /* Takagi: the tent's slopes (MORPH2's skew); Cantor: the left and right scales */
    float cR;                          /* Cantor: where the right part starts */
    int rpow;                          /* Riemann: n^rpow, and n^(rpow+1) weighted w2 */
    uint32_t seed0, seed1;             /* FBM: the two noises MORPH2 blends */
    float tc, ts;                      /* 2-D: the scanline's tilt (cos, sin) */
    float norm, scale;
    float cL, cinvL;                   /* Cantor: the side interval and its inverse */
    int rn;                            /* Riemann: terms */
    float ramp[FR_RIEMANN_MAX];        /* Riemann: n^-p */
    float rexp;                        /* Riemann: the exponent p */
    float re_c, re_w, im, cr, ci;      /* 2-D: the scanline */
    int maxit, power;
    float gamma, inv_lmax, inv_lpow;
} fr_ctx_t;

typedef struct {                       /* a rendered view, summarised for the screen: -127..127 per column */
    int8_t lo[FR_COLS], hi[FR_COLS];   /* the waveform (after the edge mode) */
    int8_t glo[FR_COLS], ghi[FR_COLS]; /* the "ghost": the function before folding, clipped to the window */
} fr_cols_t;

extern const char *const FR_NAME[FR_NFUNC];
extern const char *const FR_SHORT[FR_NFUNC];
extern const char *const FR_EDGE_NAME[FR_NEDGE];

int fr_is2d(int func);
int fr_is_basic(int func);             /* SINE .. NOISE */
int fr_is_live(int func);              /* STRING, CHAOS: an oscillator's, played by the voice */
#define FR_SK_N 32                     /* ETCHSKETCH: its points */
#define FR_SK_LV 16                    /* ... and each one's levels */
int fr_sk_get(const fr_view_t *v, int i);         /* point i's level, 0 .. FR_SK_LV - 1 */
void fr_sk_set(fr_view_t *v, int i, int lv);
void fr_sk_pen(fr_view_t *v, int dx, int dy);     /* the pen moved: dx columns (drawing at its level), dy levels */
void fr_sk_shake(fr_view_t *v);        /* each point a quarter of the way to the middle (the drawing fades) */
void fr_sk_smooth(fr_view_t *v, int d);           /* SMOOTH: 0 steps, 1 lines, 2 curves */
void fr_sk_draw(fr_view_t *v, int shape);         /* a starting drawing: 0 a sine, 1 flat (pen at column 0) */
void fr_sk_random(fr_view_t *v, uint32_t *rng);   /* a random drawing: a few levels joined by curves (Appendix J) */
/* a window value's name for the function (wf: params.h WF_ZOOM 0, WF_X 1, WF_Y 2, WF_DETAIL 3), 0: the usual, "-":
 * it does nothing */
const char *fr_ctl_name(int func, int wf);
/* a live function's values, as the voice takes them: STRING's DECAY (seconds), POSITION (turns, 0.02..0.5); CHAOS's
 * SEED (0..1); both: DRIVE (the gain into EDGE, 1..5) */
float fr_str_decay(const fr_view_t *v);
float fr_str_pos(const fr_view_t *v);
float fr_seed(const fr_view_t *v);
float fr_drive(const fr_view_t *v);
const char *fr_morph_name(int func, int second);   /* MORPH's (second: MORPH2's) name for the function, 0: the usual */
uint32_t fr_noise_segs(const fr_view_t *v);        /* NOISE: random values a period (0: not NOISE) */
int fr_zoom_max(int func);
/* (Appendix N.5) the least ZOOM: a basic shape's window may hold up to 8 cycles (-3 octaves; the app keeps the
 * oscillators' at 0), the others 0 */
int fr_zoom_min(int func);
#define FR_ZOOM_LO (-3 * FR_ZOOM_PER_OCT)
void fr_defaults(fr_view_t *v, int func);      /* the function's starting window (edge and detail kept) */
void fr_prep(fr_ctx_t *c, const fr_view_t *v);
float fr_raw(const fr_ctx_t *c, float u);       /* the function at window position u in [-0.5, 0.5) */
void fr_raw_block(const fr_ctx_t *c, float *out, uint32_t i0, uint32_t i1, uint32_t n);   /* u = i/n - 0.5 */
typedef struct { float mean, height; } fr_norm_t;   /* the window's vertical placement */
#define FR_HEIGHT_RMS 2.0f             /* the window's half-height in RMS of what it holds */
fr_norm_t fr_measure(const fr_ctx_t *c, const float *raw, uint32_t n);
float fr_window(const fr_ctx_t *c, float raw, const fr_norm_t *nm);   /* raw -> window units (1 = the top edge) */
float fr_edge(int edge, float w);              /* fold / clip / wrap into [-1, 1] */
/* raw[0..n) -> the played waveform in place; cols (may be 0) gets the screen summary; returns the result's mean */
float fr_finish(const fr_ctx_t *c, float *buf, uint32_t n, const fr_norm_t *nm, fr_cols_t *cols);
/* one value of the played waveform at u (for step sampling), given the window's placement */
float fr_value(const fr_ctx_t *c, float u, const fr_norm_t *nm);
/* the 2-D set's overview (re -2.5..1.5 by im -1.5..1.5, w x h): escape values 0..255 into out, for a minimap */
void fr_overview(const fr_view_t *v, uint8_t *out, int w, int h);   /* (v's function, MORPH and MORPH2) */
int fr_morph2_default(int func);       /* MORPH2 where it gives v1's sound (Weierstrass base 3, Julia |c| 0.7885) */
void fr_overview_box(int func, float *re0, float *re1, float *im_top, float *im_bot);
/* a 2-D window's place in the plane: its real span [re0, re1] and the scanline im; its centre */
void fr_view_span(const fr_view_t *v, float *re0, float *re1, float *im);
float fr_re_centre(const fr_view_t *v);
