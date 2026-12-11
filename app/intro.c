/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the intro: a zoom into the Mandelbrot set (Appendix J, K).
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ============================================================ the intro */
/* (Appendix J, K) At the start: a zoom into the Mandelbrot set, coloured by escape time with the colours turning, for
 * INTRO_ZOOM_MS, then FRACTAL SCOPE over it until INTRO_MS. A frame is worked out whole first (the escape colour of
 * each 2 x 2 point, a byte, in the canvas's tail: IB_OFF), then sent in five bands of 48 rows one after another, so
 * the screen never shows two frames' bands for longer than a transfer (Appendix K: the tearing). The zoom follows the
 * clock, so a slower frame shows less of it, never a longer intro. Any button or key ends it (that press does nothing
 * else). Turning K1..K4 takes the zoom over (Appendix K): K1 ZOOM, K2 X, K3 Y, K4 JULIA (the set morphs into the
 * Julia set of the point in the middle); it then stays, the colours turning, until a button or a key. */
#define INTRO_ZOOM_MS 3600u
#define INTRO_MS 5200u
#define INTRO_OCT 10.5f                  /* the zoom, octaves: 3.2 wide at the start, 3.2 / 2^10.5 at the end */
#define INTRO_OCT_MAX 16.0f              /* the deepest a hand can take it (float's precision) */
#define INTRO_BAND 48                    /* rows a transfer: 240 x 48 in the canvas's head */
#define IB_OFF (CV_MAX - 120u * 120u / 2u)   /* the escape bytes: the canvas's tail, in pixels (14,400 bytes) */
#define INTRO_CX (-0.743643887f)         /* the Seahorse Valley */
#define INTRO_CY 0.131825904f
static uint8_t intro_on, intro_hand;     /* the intro has the screen; a knob has taken it over */
static uint8_t intro_dirty;              /* (hand) the view moved: work the frame out again */
static uint32_t intro_t0, intro_said;    /* its start; (hand) the last turn, for the caption */
static float intro_cx, intro_cy, intro_oct, intro_jul;   /* (hand) the view: its middle, zoom, Julia morph 0..1 */
static uint16_t intro_pal[64];           /* the colours by escape time: a hue circle */

static uint8_t *intro_ib(void) { return (uint8_t *)(void *)(cv_px + IB_OFF); }

static void intro_palette(void)
{
    int i;
    for (i = 0; i < 64; i++) {           /* a smooth hue circle: three sines a third of a turn apart */
        float t = (float)i / 64.0f;
        float r = 0.5f + 0.5f * f_sin_turn(t), g = 0.5f + 0.5f * f_sin_turn(t + 0.3333f),
              b = 0.5f + 0.5f * f_sin_turn(t + 0.6667f);
        intro_pal[i] = RGB((uint32_t)(r * 255.0f), (uint32_t)(g * 255.0f), (uint32_t)(b * 255.0f));
    }
}

static void intro_start(void)
{
    intro_palette();
    intro_on = 1;
    intro_hand = 0;
    intro_t0 = plat_ms();
}

/* a point's escape byte: 0 inside, else 1 + the colour (the smooth escape time: the iterations less how far past the
 * radius it went) */
static uint8_t esc_byte(float zr, float zi, float cr, float ci, int maxit)
{
    float r2 = zr * zr, i2 = zi * zi;
    int it = 0;
    while (it < maxit && r2 + i2 < 4.0f) {
        zi = 2.0f * zr * zi + ci;
        zr = r2 - i2 + cr;
        r2 = zr * zr;
        i2 = zi * zi;
        it++;
    }
    if (it < maxit)
        return (uint8_t)(1 + (((int)(((float)it + 1.0f - f_log2(0.5f * f_log2(r2 + i2))) * 2.5f)) & 63));
    return 0;
}

/* the frame's escape bytes (0: inside; else 1 + the colour), 120 x 120 points across 3.2 / 2^oct, Julia morph jul */
static void intro_work(float cx, float cy, float oct, float jul)
{
    uint8_t *ib = intro_ib();
    float step = 3.2f * f_exp2(-oct) / 120.0f, jr = jul * cx, ji = jul * cy, mj = 1.0f - jul;
    int maxit = 48 + (int)(16.0f * oct), py, px;
    cv_begin(240, INTRO_BAND, C_BLACK);  /* (waits for the last transfer, which may have read the tail) */
    for (py = 0; py < 120; py++) {
        float pi = cy + ((float)py - 60.0f) * step;
        for (px = 0; px < 120; px++) {
            float pr = cx + ((float)px - 60.0f) * step;
            float cr = mj * pr + jr, ci = mj * pi + ji;   /* (jul 0: Mandelbrot) */
            ib[py * 120 + px] = esc_byte(jul * pr, jul * pi, cr, ci, maxit);
        }
    }
}

static void intro_text_c(int32_t y, const felucca_font_t *f, const char *s, uint16_t c, int shadow)
{
    int32_t x = (240 - text_w(f, s)) / 2;
    if (shadow)
        cv_text(x + 2, y + 2, f, s, C_BLACK);
    cv_text(x, y, f, s, c);
}

/* the worked-out frame onto the screen, the colours turned by shift; dim: darkened, for text over it */
static const char *intro_top;           /* a line at the top (the screensaver's), or 0 */
static void (*intro_band_cb)(void);     /* after each band sent (the screensaver: the buttons read meanwhile) */

static void intro_show(int shift, int dim, int title, const char *cap)
{
    const uint8_t *ib = intro_ib();
    int band;
    for (band = 0; band < 240 / INTRO_BAND; band++) {
        int32_t y0 = band * INTRO_BAND, py, px;
        cv_begin(240, INTRO_BAND, C_BLACK);
        for (py = 0; py < INTRO_BAND / 2; py++)
            for (px = 0; px < 120; px++) {
                uint8_t b = ib[(y0 / 2 + py) * 120 + px];
                if (b) {
                    uint16_t c = intro_pal[(b - 1 + shift) & 63];
                    if (dim)
                        c = (uint16_t)((c >> 1) & 0x7BEFu);
                    cv_rect(px * 2, py * 2, 2, 2, c);
                }
            }
        cv_oy = -y0;                     /* (the text at screen rows, clipped to the band) */
        if (title) {
            intro_text_c(84, &FONT_L, "FRACTAL", C_WHITE, 1);
            intro_text_c(120, &FONT_L, "SCOPE", C_WHITE, 1);
            intro_text_c(220, &FONT_XS, "FOR THE M-VAVE FM-1", C_GRAY, 0);
        }
        if (cap) {
            cv_rect(0, 222, 240, 18, C_BLACK);
            intro_text_c(224, &FONT_XS, cap, C_WHITE, 0);
        }
        if (intro_top) {                 /* (the screensaver's: the sound's state) */
            cv_rect(0, 0, 240, 18, C_BLACK);
            intro_text_c(3, &FONT_XS, intro_top, sv_mute ? C_GRAY : C_WHITE, 0);
        }
        cv_oy = 0;
        cv_blit(0, (uint32_t)y0);
        if (intro_band_cb)
            intro_band_cb();
    }
}

static void intro_frame(uint32_t now)
{
    uint32_t t = now - intro_t0;
    int shift = (int)(t / 40u);
    if (intro_hand) {                    /* the knobs' view: worked out again only when it moved */
        char cap[48] = "", u[12];
        if (intro_dirty) {
            intro_work(intro_cx, intro_cy, intro_oct, intro_jul);
            intro_dirty = 0;
        }
        if (now - intro_said < 2500u) {  /* what the knobs did, for a while after a turn */
            t_cat(cap, "ZOOM ");
            t_int(u, (int)(intro_oct * 10.0f + 0.5f) / 10);
            t_cat(cap, u);
            t_cat(cap, ".");
            t_int(u, (int)(intro_oct * 10.0f + 0.5f) % 10);
            t_cat(cap, u);
            t_cat(cap, "   JULIA ");
            t_int(u, (int)(intro_jul * 100.0f + 0.5f));
            t_cat(cap, u);
            t_cat(cap, " %   ANY BUTTON: PLAY");
        }
        intro_show(shift, 0, 0, cap[0] ? cap : 0);
        return;
    }
    {
        float z = (float)(t < INTRO_ZOOM_MS ? t : INTRO_ZOOM_MS) / (float)INTRO_ZOOM_MS;
        z = z * z * (3.0f - 2.0f * z);   /* (eased: slow, fast, slow) */
        intro_work(INTRO_CX, INTRO_CY, INTRO_OCT * z, 0.0f);
        intro_show(shift, t >= INTRO_ZOOM_MS, t >= INTRO_ZOOM_MS, 0);
    }
}

/* the knobs while the intro has the screen: K1..K4 take the zoom over; the others are read and dropped */
static void intro_knobs(uint32_t now)
{
    int k;
    for (k = 0; k < NE; k++) {
        int32_t d = plat_enc(k);
        float sc;
        if (!d || k < EN_K1)
            continue;
        if (!intro_hand) {               /* where the zoom is now */
            uint32_t t = now - intro_t0;
            float z = (float)(t < INTRO_ZOOM_MS ? t : INTRO_ZOOM_MS) / (float)INTRO_ZOOM_MS;
            intro_hand = 1;
            intro_cx = INTRO_CX;
            intro_cy = INTRO_CY;
            intro_oct = INTRO_OCT * z * z * (3.0f - 2.0f * z);
            intro_jul = 0.0f;
        }
        sc = 3.2f * f_exp2(-intro_oct);  /* the view's width */
        if (d > 4 || d < -4)             /* (a fast turn goes further) */
            d *= 3;
        if (k == EN_K1)
            intro_oct = f_clamp(intro_oct + 0.125f * (float)d, 0.0f, INTRO_OCT_MAX);
        else if (k == EN_K2)
            intro_cx = f_clamp(intro_cx + (float)d * sc / 48.0f, -2.5f, 1.5f);
        else if (k == EN_K3)
            intro_cy = f_clamp(intro_cy - (float)d * sc / 48.0f, -1.6f, 1.6f);
        else
            intro_jul = f_clamp(intro_jul + 0.02f * (float)d, 0.0f, 1.0f);
        intro_dirty = 1;
        intro_said = now;
    }
}

static int intro_run(uint32_t now)       /* app_frame's: 1 while the intro has the screen */
{
    uint32_t btn = plat_buttons(), keys, k;
    if (!intro_on)
        return 0;
    touch_poll();
    keys = touch_keys();
    intro_knobs(now);
    if ((btn & ~fu.btn) || (keys & ~fu.keys) || (!intro_hand && now - intro_t0 >= INTRO_MS)) {
        intro_on = 0;                    /* over: what is held now does nothing at its release */
        fu.btn = btn;
        for (k = 0; k < NB; k++)
            fu.long_done[k] = (uint8_t)(btn >> k & 1u);
        fu.keys = keys;
        fu.shown = -1;
        fu.redraw = RD_ALL;
        lcd_fill(0, 0, 240, 240, C_BLACK);
        return 0;
    }
    fu.btn = btn;
    fu.keys = keys;
    jobs_run(2u);                        /* (the windows' tables meanwhile) */
    intro_frame(now);
    return 1;
}
