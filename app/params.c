/* SPDX-License-Identifier: MPL-2.0 */
/* The parameter registry (params.h): the table, the values in the engine's units, and their text on the screen.
 * Included by app.c (the unity build). */
#include "params.h"
#include "dsp/fmath.h"
#include "dsp/fractal.h"
#include "dsp/music.h"
#include "dsp/synth.h"

static const char *const OFF_ON[] = {"OFF", "ON"};
static const char *const FTYPE_NAME[] = {"LOW", "HIGH", "BAND", "NOTCH", "PEAK", "LOW24"};
static const char *const CTYPE_NAME[] = {"CHORUS", "FLANGER"};
static const char *const RETRIG_NAME[] = {"FREE", "NOTE", "FIRST"};
static const char *const SSRC_NAME[] = {"WINDOW", "RECORD"};   /* P_SSRC: shown as the SEQ window's FUNCTION */
#define NTHEME 5                         /* the colour themes (fm1-base gfx.c PALETTES, in this order) */
static const char *const THEME_NAME[NTHEME] = {"GREEN", "AMBER", "CYAN", "RED", "MONO"};

/* An entry: R(id, name, page, lo, hi, def, rlo, rhi, coarse, fmt, cls, scope, list). The random ranges are a first
 * guess, for phase 2 (factory presets) to tune; NR = no random range (always the default). */
#define R(id, ...) [id] = {id, __VA_ARGS__}
#define NR 1, 0
const param_t REG[NPARAM] = {
    R(P_ATK, "ATTACK", "ENV1", 0, 127, 24, 0, 60, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_DEC, "DECAY", "ENV1", 0, 127, 85, 30, 110, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_SUS, "SUSTAIN", "ENV1", 0, 100, 60, 30, 100, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_REL, "RELEASE", "ENV1", 0, 127, 82, 20, 100, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_CUT, "CUTOFF", "FX1", 0, 127, 100, 55, 127, 8, F_CUT, MOD_V, SC_PRESET, 0),
    R(P_RES, "RESO", "FX1", 0, 100, 20, 0, 70, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_FENV, "FLT ENV", "V1", 0, 100, 30, 0, 60, 8, F_PCT, MOD_NONE, SC_PRESET, 0), /* v1's: now a matrix row */
    R(P_DRIVE, "DRIVE", "FX1", 0, 100, 10, 0, 40, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_DTIME, "TIME", "FX2", 0, 202, 60, 0, 100, 8, F_MS, MOD_S, SC_PRESET, 0),   /* 10 .. 737 ms */
    R(P_DFB, "REPEAT", "FX2", 0, 95, 35, 0, 70, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DMIX, "MIX", "FX2", 0, 100, 20, 0, 35, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_LRATE, "RATE", "LFO1", 0, 127, 64, 20, 100, 8, F_LFOHZ, MOD_S, SC_PRESET, 0),
    R(P_LDEPTH, "DEPTH", "V1", 0, 100, 25, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),   /* v1's: now a matrix row */
    R(P_LDEST, "DEST", "V1", 0, LFO_NDEST - 1, LFO_FILTER, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_LFO_DEST_NAME),
    R(P_LSYNC, "SYNC", "LFO1", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_LDIV, "RATE", "LFO1", 0, SYN_NDIV - 1, 4, NR, 1, F_DIV, MOD_S, SC_PRESET, 0),
    /* v1's ARP mode: read only when a v1 sound loads (it becomes ARP_ON and LATCH) */
    R(P_AMODE, "ARP MODE", "V1", 0, ARP_NMODE - 1, ARP_OFF, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_ARP_MODE_NAME),
    R(P_ADIV, "RATE", "ARP", 2, SYN_NDIV - 1, 8, 4, 9, 1, F_DIV, MOD_S, SC_PRESET, 0),
    R(P_AOCT, "OCTAVES", "ARP", 1, 4, 2, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),   /* v2 phase 5: unused (TRIGGER) */
    R(P_AGATE, "GATE", "ARP", 5, 100, 60, 20, 90, 4, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_ASTEPS, "STEPS", "ARP", 2, SYN_MAX_STEPS, 8, 4, 16, 4, F_NUM, MOD_S, SC_PRESET, 0),
    R(P_SSTEPS, "STEPS", "SEQ", 2, SYN_MAX_STEPS, 16, 8, 16, 4, F_NUM, MOD_S, SC_PRESET, 0),
    R(P_SDIV, "RATE", "SEQ", 2, SYN_NDIV - 1, 8, 4, 9, 1, F_DIV, MOD_S, SC_PRESET, 0),
    R(P_SRANGE, "RANGE", "SEQ", 1, 4, 2, 1, 3, 1, F_OCT, MOD_S, SC_PRESET, 0),
    R(P_SDENS, "DENSITY", "SEQ", 0, 100, 75, 40, 100, 4, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_SGATE, "GATE", "REC", 5, 100, 50, 20, 90, 4, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_SKEYS, "KEYS", "REC", 0, KEYS_NMODE - 1, KEYS_TRANSPOSE, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_KEYS_NAME),
    R(P_SCALE, "SCALE", "GLO1", 0, NSCALES - 1, 1, NR, 1, F_LIST, MOD_S, SC_PRESET, SCALE_NAME),
    R(P_ROOT, "ROOT", "GLO1", 0, 11, 0, 0, 11, 1, F_LIST, MOD_S, SC_PRESET, NOTE_NAME),
    R(P_TEMPO, "TEMPO", "GLO1", 30, 300, 120, NR, 16, F_BPM, MOD_NONE, SC_GLOBAL, 0),
    R(P_KLOCK, "KEY LOCK", "GLO2", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_SWING, "SWING", "GLO2", 0, 100, 0, NR, 4, F_PCT, MOD_NONE, SC_GLOBAL, 0),
    R(P_VOICES, "VOICES", "GLO2", 1, SYN_VOICES, SYN_VOICES, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_THEME, "THEME", "GLO2", 0, NTHEME - 1, 2, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, THEME_NAME),
    R(P_OCT, "OCTAVE", "HOME", -3, 3, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    /* the on/off states (section 4.1). Defaults: INIT's (ARP, SEQ, delay, chorus off); a v1 sound turns SEQ and
     * the delay on when it loads, as v1 had them */
    R(P_ARP_ON, "ARP", "ARP", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_SEQ_ON, "SEQ", "SEQ", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_FLT_ON, "FILTER", "FX1", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_DLY_ON, "DELAY", "FX2", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_CHO_ON, "CHORUS", "FX3", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_MTX_ON, "MATRIX", "MATRIX", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_ENV2_ON, "ENV2", "ENV2", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_LFO1_ON, "LFO1", "LFO1", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_LFO2_ON, "LFO2", "LFO2", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_SCALE_ON, "SCALE", "GLO1", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_LATCH, "LATCH", "GLO1", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    /* phase 2: HOME's values (effect in phase 3; LEVEL stays 80 in factory presets and RANDOMIZE) and the matrix's
     * virtual destinations (phase 4: PITCH in semitones, AMP a gain, WARP v1's phase distortion) */
    R(P_LEVEL, "LEVEL", "HOME", 0, 100, 80, NR, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_PAN, "PAN", "HOME", -50, 50, 0, NR, 8, F_PAN, MOD_V, SC_PRESET, 0),
    R(P_GLIDE, "GLIDE", "HOME", 0, 127, 0, NR, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_PITCH, "PITCH", "VOICE", -24, 24, 0, NR, 1, F_NUM, MOD_V, SC_VIRT, 0),
    R(P_AMP, "AMP", "VOICE", 0, 200, 100, NR, 1, F_PCT, MOD_V, SC_VIRT, 0),
    R(P_WARP, "WARP", "VOICE", -100, 100, 0, NR, 1, F_PCT, MOD_V, SC_VIRT, 0),
    /* the windows' values, for the matrix (phase 4) and the footer: the ranges are the editing steps phase 3 sets */
#define WIN(w, pg) \
    R(P_WIN(w, WF_ZOOM), "ZOOM", pg, 0, 384, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_X), "X", pg, -512, 512, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_Y), "Y", pg, -256, 256, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_DETAIL), "DETAIL", pg, 0, FR_DETAIL_MAX, FR_DETAIL_DEFAULT, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_MORPH), "MORPH", pg, 0, FR_MORPH_MAX, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_MORPH2), "MORPH2", pg, 0, FR_MORPH_MAX, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_EDGE), "EDGE", pg, 0, FR_NEDGE - 1, FR_FOLD, NR, 1, F_LIST, MOD_T, SC_VIEW, FR_EDGE_NAME), \
    R(P_WIN(w, WF_FUNC), "FUNCTION", pg, 0, FR_NFUNC - 1, FR_WEIER, NR, 1, F_LIST, MOD_T, SC_VIEW, FR_SHORT)
    WIN(PW_OSC, "OSC"), WIN(PW_LFO1, "LFO1"), WIN(PW_LFO2, "LFO2"), WIN(PW_ARP, "ARP"), WIN(PW_SEQ, "SEQ"),
    /* phase 3 */
    R(P_FTYPE, "TYPE", "FX1", 0, 5, 0, NR, 1, F_LIST, MOD_S, SC_PRESET, FTYPE_NAME),
    R(P_DSYNC, "SYNC", "FX2", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_DDIV, "TIME", "FX2", 3, SYN_NDIV - 1, 6, NR, 1, F_DIV, MOD_S, SC_PRESET, 0),
    R(P_CTYPE, "TYPE", "FX3", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, CTYPE_NAME),
    R(P_CRATE, "RATE", "FX3", 0, 107, 30, 10, 80, 8, F_LFOHZ, MOD_S, SC_PRESET, 0),    /* 0.05 .. 8 Hz */
    R(P_CDEPTH, "DEPTH", "FX3", 0, 100, 40, 10, 70, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_CMIX, "MIX", "FX3", 0, 100, 30, 0, 40, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_E2A, "ATTACK", "ENV2", 0, 127, 24, 0, 60, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_E2D, "DECAY", "ENV2", 0, 127, 85, 30, 110, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_E2S, "SUSTAIN", "ENV2", 0, 100, 60, 0, 100, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_E2R, "RELEASE", "ENV2", 0, 127, 82, 20, 100, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_LRETRIG, "RETRIG", "LFO1", 0, 2, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, RETRIG_NAME),
    R(P_LPHASE, "PHASE", "LFO1", 0, 71, 0, NR, 4, F_DEG, MOD_S, SC_PRESET, 0),
    R(P_L2RATE, "RATE", "LFO2", 0, 127, 50, 20, 100, 8, F_LFOHZ, MOD_S, SC_PRESET, 0),
    R(P_L2SYNC, "SYNC", "LFO2", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_L2DIV, "RATE", "LFO2", 0, SYN_NDIV - 1, 2, NR, 1, F_DIV, MOD_S, SC_PRESET, 0),
    R(P_L2RETRIG, "RETRIG", "LFO2", 0, 2, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, RETRIG_NAME),
    R(P_L2PHASE, "PHASE", "LFO2", 0, 71, 0, NR, 4, F_DEG, MOD_S, SC_PRESET, 0),
    /* phase 4: the rows' depths */
#define MD(i, n) R(P_MD0 + i, n, "MATRIX", -100, 100, 0, NR, 8, F_SPCT, MOD_S, SC_ROW, 0)
    MD(0, "DEPTH1"), MD(1, "DEPTH2"), MD(2, "DEPTH3"), MD(3, "DEPTH4"),
    MD(4, "DEPTH5"), MD(5, "DEPTH6"), MD(6, "DEPTH7"), MD(7, "DEPTH8"),
#undef MD
    /* phase 5 */
    R(P_AORDER, "MODE", "ARP", 0, AM_N - 1, AM_FRACTAL, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_ARP_ORDER_NAME),
    /* the second oscillator */
    WIN(PW_OSC2, "OSC2"),
#undef WIN
    R(P_OMIX, "MIX", "MIX", 0, 100, 0, 0, 70, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_OMODE, "MODE", "MIX", 0, OM_N - 1, OM_MIX, 0, OM_N - 1, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_OM_NAME),
    R(P_O2SEMI, "PITCH", "MIX", -24, 24, 0, NR, 4, F_SEMI, MOD_V, SC_PRESET, 0),
    R(P_O2DET, "DETUNE", "MIX", -50, 50, 0, 0, 12, 4, F_CENT, MOD_NONE, SC_PRESET, 0),
    R(P_SSRC, "SOURCE", "SEQ", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SSRC_NAME),
    R(P_ENGINE, "ENGINE", "HOME", 0, ENG_N - 1, ENG_FRACTAL, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_ENGINE_NAME),
};
#undef R
#undef NR

/* ------------------------------------------------------- engine units */
static float time_of(int p) { return 0.001f * f_exp2((float)p / 10.5f); }   /* 1 ms .. 4.4 s */
static float cut_of(int p) { return 20.0f * f_exp2((float)p / 12.7f); }     /* 20 Hz .. 20 kHz */
static float lfohz_of(int p) { return 0.05f * f_exp2((float)p / 14.6f); }   /* 0.05 .. 21 Hz */
static float dms_of(int p) { return 10.0f + 3.6f * (float)p; }              /* 10 .. 737 ms (0..202) */

/* --------------------------------------------------------------- text */
static void t_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void t_int(char *b, int32_t v)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

static int t_eq(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static void t_fix(char *b, float v, int dec, int sign)   /* fixed point, dec decimals */
{
    int32_t scale = 1, ip, fp, i;
    char t[12];
    for (i = 0; i < dec; i++)
        scale *= 10;
    if (v < 0.0f) {
        *b++ = '-';
        v = -v;
    } else if (sign) {
        *b++ = '+';
    }
    fp = (int32_t)(v * (float)scale + 0.5f);
    ip = fp / scale;
    fp -= ip * scale;
    t_int(b, ip);
    if (dec) {
        while (*b)
            b++;
        *b++ = '.';
        *b = 0;
        t_int(t, fp + scale);            /* leading zeros: 1xxx, the 1 dropped */
        t_cat(b, t + 1);
    }
}

/* ---------------------------------------------------------- the values */
int par_clamp(int id, int v)
{
    const param_t *d = &REG[id];
    return v < d->lo ? d->lo : v > d->hi ? d->hi : v;
}

int par_step(int id, int v, int d, int mult)
{
    return par_clamp(id, v + d * (mult < REG[id].coarse ? mult : REG[id].coarse));
}

void par_fmt(int id, int v, char *o)
{
    const param_t *d = &REG[id];
    o[0] = 0;
    switch (d->fmt) {
    case F_PCT:
        t_int(o, v);
        t_cat(o, "%");
        break;
    case F_TIME: {
        float s = time_of(v);
        if (id == P_GLIDE && !v) {       /* GLIDE 0: none */
            t_cat(o, "OFF");
            break;
        }
        if (s < 1.0f) {
            t_int(o, (int32_t)(s * 1000.0f + 0.5f));
            t_cat(o, " MS");
        } else {
            t_fix(o, s, 2, 0);
            t_cat(o, " S");
        }
        break;
    }
    case F_CUT: {
        float hz = cut_of(v);
        if (hz < 1000.0f) {
            t_int(o, (int32_t)(hz + 0.5f));
            t_cat(o, " HZ");
        } else {
            t_fix(o, hz * 0.001f, hz < 10000.0f ? 1 : 0, 0);
            t_cat(o, "K");
        }
        break;
    }
    case F_LFOHZ:
        t_fix(o, lfohz_of(v), lfohz_of(v) < 10.0f ? 2 : 1, 0);
        t_cat(o, " HZ");
        break;
    case F_DIV:
        t_cat(o, SYN_DIV_NAME[v]);
        break;
    case F_LIST:
        t_cat(o, d->list[v]);
        break;
    case F_MS:
        t_int(o, (int32_t)(dms_of(v) + 0.5f));
        t_cat(o, " MS");
        break;
    case F_BPM:
        t_int(o, v);
        break;
    case F_OCT:
        t_int(o, v);
        t_cat(o, v == 1 ? " OCT" : " OCTS");
        break;
    case F_PAN:                          /* L50 .. C .. R50 */
        if (v) {
            t_cat(o, v < 0 ? "L" : "R");
            t_int(o + 1, v < 0 ? -v : v);
        } else {
            t_cat(o, "C");
        }
        break;
    case F_DEG:                          /* 5-degree steps */
        t_int(o, v * 5);
        t_cat(o, " DEG");
        break;
    case F_SPCT:                         /* a signed percentage */
    case F_SEMI:                         /* signed semitones: +7 ST */
    case F_CENT:                         /* signed cents: -12 CT */
        if (v > 0)
            t_cat(o, "+");
        t_int(o + (v > 0), v);
        t_cat(o, d->fmt == F_SPCT ? "%" : d->fmt == F_SEMI ? " ST" : " CT");
        break;
    default:
        t_int(o, v);
        break;
    }
}

uint32_t rng_next(uint32_t *rng)
{
    uint32_t x = *rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *rng = x;
}

int rng_range(uint32_t *rng, int lo, int hi)
{
    return hi <= lo ? lo : lo + (int)(rng_next(rng) % (uint32_t)(hi - lo + 1));
}

int par_random(int id, uint32_t *rng)
{
    const param_t *d = &REG[id];
    return d->rlo > d->rhi ? d->def : rng_range(rng, d->rlo, d->rhi);
}

int par_registry_ok(void)
{
    int i;
    for (i = 0; i < NPARAM; i++) {
        const param_t *d = &REG[i];
        if (d->id != i || !d->name || !d->page || d->lo > d->hi || d->def < d->lo || d->def > d->hi || !d->coarse)
            return 0;
        if (d->rlo <= d->rhi && (d->rlo < d->lo || d->rhi > d->hi))
            return 0;
        if (d->fmt == F_LIST && !d->list)
            return 0;
    }
    return 1;
}
