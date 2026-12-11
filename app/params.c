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
static const char *const XTYPE_NAME[XT_N] = {"FUZZ", "FOLD", "CRUSH"};
static const char *const SPK_NAME[SPK_N] = {"STEREO", "MONO", "MONO INV"};
static const char *const CLK_NAME[CLK_N] = {"INTERNAL", "SEND", "FOLLOW"};   /* (Appendix M) GLO5 CLOCK */
static const char *const CC_NAME[CC_NMODE] = {"OFF", "IN", "IN + OUT"};    /* GLO5 CC */
static const char *const PC_NAME[PC_NMODE] = {"OFF", "128", "SLOT"};      /* GLO5 PROGRAM (Appendix Q) */
static const char *const CH_NAME[17] = {"OFF", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13",
                                        "14", "15", "16"};   /* GLO4 MIDI: a slot's channel */

/* An entry: R(id, name, page, lo, hi, def, rlo, rhi, coarse, fmt, cls, scope, list). The random ranges are a first
 * guess, for phase 2 (factory presets) to tune; NR = no random range (always the default). */
#define R(id, ...) [id] = {id, __VA_ARGS__}
#define NR 1, 0
const uint8_t PW_OSCN[NOSC] = {PW_OSC, PW_OSC2, PW_OSC3};
const int16_t P_OLEV[NOSC] = {P_OLEV1, P_OMIX, P_OLEV3};
const int16_t P_OPIT[NOSC] = {P_OPIT1, P_O2SEMI, P_OPIT3};
const int16_t P_ODET[NOSC] = {P_ODET1, P_O2DET, P_ODET3};
const int16_t P_OMOD[NOSC] = {-1, P_OMODE, P_OMODE3};
static const char *const FX_NAME[FX_N] = {"--", "DIST", "COMP", "CHORUS", "DELAY", "FILTER", "REVERB"};   /* (v3) FX CHAIN */
const param_t REG[NPARAM] = {
    R(P_ATK, "ATTACK", "ENV1", 0, 127, 24, 0, 60, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_DEC, "DECAY", "ENV1", 0, 127, 85, 30, 110, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_SUS, "SUSTAIN", "ENV1", 0, 100, 60, 30, 100, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_REL, "RELEASE", "ENV1", 0, 127, 82, 20, 100, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_CUT, "CUTOFF", "FILTER", 0, 127, 100, 55, 127, 8, F_CUT, MOD_V, SC_PRESET, 0),
    R(P_RES, "RESO", "FILTER", 0, 100, 20, 0, 70, 8, F_PCT, MOD_V, SC_PRESET, 0),
    /* (Appendix N) ENV3 in v1's FLT ENV (its random range drawn, as FLT ENV's was: the factory draw unchanged), LFO
     * DEPTH, LFO DEST and ARP MODE (none drawn, as before) */
    R(P_E3A, "ATTACK", "ENV3", 0, 127, 24, 0, 60, 8, F_TIME, MOD_NONE, SC_PRESET, 0),
    R(P_DRIVE, "DRIVE", "FILTER", 0, 100, 10, 0, 40, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_DTIME, "TIME", "DELAY", 0, 202, 60, 0, 100, 8, F_MS, MOD_S, SC_PRESET, 0),   /* 10 .. 737 ms */
    R(P_DFB, "REPEAT", "DELAY", 0, 95, 35, 0, 70, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DMIX, "MIX", "DELAY", 0, 100, 20, 0, 35, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_LRATE, "RATE", "LFO1", 0, LRATE_HI, 121, 85, 150, 8, F_LRATE, MOD_S, SC_PRESET, 0),   /* (Appendix N) */
    R(P_E3D, "DECAY", "ENV3", 0, 127, 85, NR, 8, F_TIME, MOD_NONE, SC_PRESET, 0),
    R(P_E3S, "SUSTAIN", "ENV3", 0, 100, 60, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_LSYNC, "SYNC", "LFO1", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_LDIV, "RATE", "LFO1", 0, SYN_NLDIV - 1, 7, NR, 1, F_LDIV, MOD_S, SC_PRESET, 0),
    /* v1's ARP mode: read only when a v1 sound loads (it becomes ARP_ON and LATCH) */
    R(P_E3R, "RELEASE", "ENV3", 0, 127, 82, NR, 8, F_TIME, MOD_NONE, SC_PRESET, 0),
    R(P_ADIV, "RATE", "ARP", 2, SYN_NDIV - 1, 8, 4, 9, 1, F_DIV, MOD_S, SC_PRESET, 0),
    R(P_AOCT, "OCTAVES", "ARP", 1, 4, 2, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),   /* v2 phase 5: unused (TRIGGER) */
    R(P_AGATE, "GATE", "ARP", 5, 100, 60, 20, 90, 4, F_PCT, MOD_S, SC_PRESET, 0),
    /* (Appendix R) the steps drawn by pre_randomize: 4, 8, 16 or 32 */
    R(P_ASTEPS, "STEPS", "ARP", 2, SYN_MAX_STEPS, 8, NR, 4, F_NUM, MOD_S, SC_PRESET, 0),
    R(P_SSTEPS, "STEPS", "SEQ", 2, SYN_MAX_STEPS, 16, NR, 4, F_NUM, MOD_S, SC_PRESET, 0),
    R(P_SDIV, "RATE", "SEQ", 2, SYN_NDIV - 1, 8, 4, 9, 1, F_DIV, MOD_S, SC_PRESET, 0),
    R(P_SRANGE, "RANGE", "SEQ", 1, 4, 2, 1, 3, 1, F_OCT, MOD_S, SC_PRESET, 0),
    R(P_SDENS, "DENSITY", "SEQ", 0, 100, 75, 40, 100, 4, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_SGATE, "GATE", "REC", 5, 100, 50, 20, 90, 4, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_SKEYS, "KEYS", "REC", 0, KEYS_NMODE - 1, KEYS_TRANSPOSE, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_KEYS_NAME),
    R(P_SCALE, "SCALE", "GLO1", 0, NSCALES - 1, 1, NR, 1, F_LIST, MOD_S, SC_PRESET, SCALE_NAME),
    R(P_ROOT, "ROOT", "GLO1", 0, 11, 0, 0, 11, 1, F_LIST, MOD_S, SC_PRESET, NOTE_NAME),
    R(P_TEMPO, "TEMPO", "GLO1", 30, 300, 120, NR, 16, F_BPM, MOD_NONE, SC_GLOBAL, 0),
    R(P_KLOCK, "KEY LOCK", "ARP", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_SWING, "SWING", "GLO2", 0, 100, 0, NR, 4, F_PCT, MOD_NONE, SC_GLOBAL, 0),
    R(P_GSCALE, "SCALE", "GLO1", 0, NSCALES - 1, 1, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, SCALE_NAME),   /* (Appendix K:
                                                                                         v1's VOICES; slots 1-3) */
    R(P_THEME, "THEME", "GLO2", 0, NTHEME - 1, 2, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, THEME_NAME),
    R(P_OCT, "OCTAVE", "HOME", -3, 3, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    /* the on/off states (section 4.1). Defaults: INIT's (ARP, SEQ, delay, chorus off); a v1 sound turns SEQ and
     * the delay on when it loads, as v1 had them */
    R(P_ARP_ON, "ARP", "ARP", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_SEQ_ON, "SEQ", "SEQ", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_FLT_ON, "FILTER", "FILTER", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_DLY_ON, "DELAY", "DELAY", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_CHO_ON, "CHORUS", "CHORUS", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_MTX_ON, "MATRIX", "MATRIX", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_ENV2_ON, "ENV2", "ENV2", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_LFO1_ON, "LFO1", "LFO1", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_LFO2_ON, "LFO2", "LFO2", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_SCALE_ON, "SCALE", "GLO1", 0, 1, 1, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_LATCH, "LATCH", "ARP", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    /* phase 2: HOME's values (effect in phase 3; LEVEL stays 80 in factory presets and RANDOMIZE) and the matrix's
     * virtual destinations (phase 4: PITCH in semitones, AMP a gain, WARP v1's phase distortion) */
    R(P_LEVEL, "LEVEL", "HOME", 0, 100, 80, NR, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_PAN, "PAN", "HOME", -50, 50, 0, NR, 8, F_PAN, MOD_V, SC_PRESET, 0),
    R(P_GLIDE, "GLIDE", "HOME", 0, 127, 0, NR, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_PITCH, "PITCH", "VOICE", -24, 24, 0, NR, 1, F_NUM, MOD_V, SC_VIRT, 0),
    R(P_AMP, "AMP", "VOICE", 0, 200, 100, NR, 1, F_PCT, MOD_V, SC_VIRT, 0),
    R(P_WARP, "WARP", "VOICE", -100, 100, 0, NR, 1, F_PCT, MOD_V, SC_VIRT, 0),
    /* the windows' values, for the matrix (phase 4) and the footer: the ranges are the editing steps phase 3 sets */
#define WIN(w, pg, nf) \
    R(P_WIN(w, WF_ZOOM), "ZOOM", pg, 0, 384, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_X), "X", pg, -512, 512, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_Y), "Y", pg, -256, 256, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_DETAIL), "DETAIL", pg, 0, FR_DETAIL_MAX, FR_DETAIL_DEFAULT, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_MORPH), "MORPH", pg, 0, FR_MORPH_MAX, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_MORPH2), "MORPH2", pg, 0, FR_MORPH_MAX, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_EDGE), "EDGE", pg, 0, FR_NEDGE - 1, FR_FOLD, NR, 1, F_LIST, MOD_T, SC_VIEW, FR_EDGE_NAME), \
    R(P_WIN(w, WF_FUNC), "FUNCTION", pg, 0, (nf) - 1, FR_WEIER, NR, 1, F_LIST, MOD_T, SC_VIEW, FR_SHORT)
    /* (an oscillator's FUNCTION: every function; an LFO's, ARP's or SEQ's: not the live ones) */
    WIN(PW_OSC, "OSC1", FR_NFUNC), WIN(PW_LFO1, "LFO1", FR_NWIN), WIN(PW_LFO2, "LFO2", FR_NWIN),
    WIN(PW_ARP, "ARP", FR_NWIN), WIN(PW_SEQ, "SEQ", FR_NWIN),
    /* phase 3 */
    R(P_FTYPE, "TYPE", "FILTER", 0, 5, 0, NR, 1, F_LIST, MOD_S, SC_PRESET, FTYPE_NAME),
    R(P_DSYNC, "SYNC", "DELAY", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_DDIV, "TIME", "DELAY", 3, SYN_NDIV - 1, 6, NR, 1, F_DIV, MOD_S, SC_PRESET, 0),
    R(P_CTYPE, "TYPE", "CHORUS", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, CTYPE_NAME),
    R(P_CRATE, "RATE", "CHORUS", 0, 107, 30, 10, 80, 8, F_LFOHZ, MOD_S, SC_PRESET, 0),    /* 0.05 .. 8 Hz */
    R(P_CDEPTH, "DEPTH", "CHORUS", 0, 100, 40, 10, 70, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_CMIX, "MIX", "CHORUS", 0, 100, 30, 0, 40, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_E2A, "ATTACK", "ENV2", 0, 127, 24, 0, 60, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_E2D, "DECAY", "ENV2", 0, 127, 85, 30, 110, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_E2S, "SUSTAIN", "ENV2", 0, 100, 60, 0, 100, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_E2R, "RELEASE", "ENV2", 0, 127, 82, 20, 100, 8, F_TIME, MOD_V, SC_PRESET, 0),
    R(P_LRETRIG, "RETRIG", "LFO1", 0, 2, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, RETRIG_NAME),
    R(P_LPHASE, "PHASE", "LFO1", 0, 71, 0, NR, 4, F_DEG, MOD_S, SC_PRESET, 0),
    R(P_L2RATE, "RATE", "LFO2", 0, LRATE_HI, 109, 85, 150, 8, F_LRATE, MOD_S, SC_PRESET, 0),
    R(P_L2SYNC, "SYNC", "LFO2", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_L2DIV, "RATE", "LFO2", 0, SYN_NLDIV - 1, 5, NR, 1, F_LDIV, MOD_S, SC_PRESET, 0),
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
    WIN(PW_OSC2, "OSC2", FR_NFUNC),
    /* (Appendix G: OSC2's LEVEL, MODE, PITCH, DETUNE) */
    R(P_OMIX, "LEVEL", "OSC2", 0, 100, 0, 0, 70, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_OMODE, "MODE", "OSC2", 0, OM_N - 1, OM_MIX, 0, OM_N - 1, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_OM_NAME),
    R(P_O2SEMI, "PITCH", "OSC2", -24, 24, 0, NR, 4, F_SEMI, MOD_V, SC_PRESET, 0),
    R(P_O2DET, "DETUNE", "OSC2", -50, 50, 0, 0, 12, 4, F_CENT, MOD_NONE, SC_PRESET, 0),
    R(P_SSRC, "SOURCE", "SEQ", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SSRC_NAME),
    R(P_ENGINE, "ENGINE", "HOME", 0, ENG_N - 1, ENG_FRACTAL, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_ENGINE_NAME),
    /* phase 7b: STRING (Appendix G: "OLD", not used but by an old preset's loading; the strum is ARP STRUM's) */
    R(P_DX0 + 0, "X", "SEQ", 0, 127, 0, 0, 127, 4, F_NUM, MOD_NONE, SC_PRESET, 0),   /* (Appendix K: phase 7b's STRING) */
    R(P_DX0 + 1, "X", "SEQ", 0, 127, 16, 0, 127, 4, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DX0 + 2, "X", "SEQ", 0, 127, 32, 0, 127, 4, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DX0 + 3, "X", "SEQ", 0, 127, 48, 0, 127, 4, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DX0 + 4, "X", "SEQ", 0, 127, 64, 0, 127, 4, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DX0 + 5, "X", "SEQ", 0, 127, 80, 0, 127, 4, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DX0 + 6, "X", "SEQ", 0, 127, 96, 0, 127, 4, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DX0 + 7, "X", "SEQ", 0, 127, 112, 0, 127, 4, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_GROOT, "ROOT", "GLO1", 0, 11, 0, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, NOTE_NAME),   /* (Appendix K) */
    R(P_STRUM, "STRUM", "ARP", 0, 100, 0, NR, 8, F_STRUM, MOD_NONE, SC_PRESET, 0),
    R(P_STROKE, "STROKE", "ARP", 0, STK_N - 1, STK_DOWN, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_STROKE_NAME),
    R(P_SCHORD, "CHORD", "ARP", 0, CHD_N - 1, CHD_NOTE, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_CHORD_NAME),
    R(P_SRING, "RING", "ARP", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    /* phase 7c: CHAOS ("OLD") */
    /* Appendix H: DIST and COMP (phase 7c's CHAOS IDs). Their draws: pre_randomize */
    R(P_XTYPE, "TYPE", "DIST", 0, XT_N - 1, XT_FUZZ, NR, 1, F_LIST, MOD_NONE, SC_PRESET, XTYPE_NAME),
    R(P_XAMT, "AMOUNT", "DIST", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_XTONE, "TONE", "DIST", 0, 100, 70, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_XMIX, "MIX", "DIST", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_KAMT, "AMOUNT", "COMP", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_KATK, "ATTACK", "COMP", 0, 100, 41, NR, 8, F_CATK, MOD_NONE, SC_PRESET, 0),
    R(P_KREL, "RELEASE", "COMP", 0, 100, 51, NR, 8, F_CREL, MOD_NONE, SC_PRESET, 0),
    R(P_KMIX, "MIX", "COMP", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    /* phase 7d: DRUMS, each track (the page: the track's name, for the matrix's DEST) */
    R(P_DTUNE0 + 0, "TUNE", "KICK", -24, 24, 0, -6, 6, 4, F_SEMI, MOD_S, SC_PRESET, 0),
    R(P_DTUNE0 + 1, "TUNE", "SNARE", -24, 24, 0, -6, 6, 4, F_SEMI, MOD_S, SC_PRESET, 0),
    R(P_DTUNE0 + 2, "TUNE", "CLAP", -24, 24, 0, -6, 6, 4, F_SEMI, MOD_S, SC_PRESET, 0),
    R(P_DTUNE0 + 3, "TUNE", "C-HAT", -24, 24, 0, -6, 6, 4, F_SEMI, MOD_S, SC_PRESET, 0),
    R(P_DTUNE0 + 4, "TUNE", "O-HAT", -24, 24, 0, -6, 6, 4, F_SEMI, MOD_S, SC_PRESET, 0),
    R(P_DTUNE0 + 5, "TUNE", "TOM", -24, 24, 0, -6, 6, 4, F_SEMI, MOD_S, SC_PRESET, 0),
    R(P_DTUNE0 + 6, "TUNE", "PERC", -24, 24, 0, -6, 6, 4, F_SEMI, MOD_S, SC_PRESET, 0),
    R(P_DTUNE0 + 7, "TUNE", "FRACTAL", -24, 24, 0, -6, 6, 4, F_SEMI, MOD_S, SC_PRESET, 0),
    R(P_DDEC0 + 0, "DECAY", "KICK", 0, 100, 50, 20, 80, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DDEC0 + 1, "DECAY", "SNARE", 0, 100, 40, 20, 80, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DDEC0 + 2, "DECAY", "CLAP", 0, 100, 40, 20, 80, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DDEC0 + 3, "DECAY", "C-HAT", 0, 100, 30, 20, 80, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DDEC0 + 4, "DECAY", "O-HAT", 0, 100, 40, 20, 80, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DDEC0 + 5, "DECAY", "TOM", 0, 100, 50, 20, 80, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DDEC0 + 6, "DECAY", "PERC", 0, 100, 40, 20, 80, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DDEC0 + 7, "DECAY", "FRACTAL", 0, 100, 40, 20, 80, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DTONE0 + 0, "TONE", "KICK", 0, 100, 40, 10, 90, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DTONE0 + 1, "TONE", "SNARE", 0, 100, 50, 10, 90, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DTONE0 + 2, "TONE", "CLAP", 0, 100, 50, 10, 90, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DTONE0 + 3, "TONE", "C-HAT", 0, 100, 60, 10, 90, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DTONE0 + 4, "TONE", "O-HAT", 0, 100, 60, 10, 90, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DTONE0 + 5, "TONE", "TOM", 0, 100, 30, 10, 90, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DTONE0 + 6, "TONE", "PERC", 0, 100, 30, 10, 90, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DTONE0 + 7, "TONE", "FRACTAL", 0, 100, 60, 10, 90, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DLEV0 + 0, "LEVEL", "KICK", 0, 100, 90, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DLEV0 + 1, "LEVEL", "SNARE", 0, 100, 75, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DLEV0 + 2, "LEVEL", "CLAP", 0, 100, 70, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DLEV0 + 3, "LEVEL", "C-HAT", 0, 100, 55, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DLEV0 + 4, "LEVEL", "O-HAT", 0, 100, 50, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DLEV0 + 5, "LEVEL", "TOM", 0, 100, 70, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DLEV0 + 6, "LEVEL", "PERC", 0, 100, 55, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DLEV0 + 7, "LEVEL", "FRACTAL", 0, 100, 60, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),
    R(P_DPAN0 + 0, "PAN", "KICK", -50, 50, 0, NR, 4, F_PAN, MOD_NONE, SC_PRESET, 0),
    R(P_DPAN0 + 1, "PAN", "SNARE", -50, 50, 0, NR, 4, F_PAN, MOD_NONE, SC_PRESET, 0),
    R(P_DPAN0 + 2, "PAN", "CLAP", -50, 50, 0, NR, 4, F_PAN, MOD_NONE, SC_PRESET, 0),
    R(P_DPAN0 + 3, "PAN", "C-HAT", -50, 50, 0, NR, 4, F_PAN, MOD_NONE, SC_PRESET, 0),
    R(P_DPAN0 + 4, "PAN", "O-HAT", -50, 50, 0, NR, 4, F_PAN, MOD_NONE, SC_PRESET, 0),
    R(P_DPAN0 + 5, "PAN", "TOM", -50, 50, 0, NR, 4, F_PAN, MOD_NONE, SC_PRESET, 0),
    R(P_DPAN0 + 6, "PAN", "PERC", -50, 50, 0, NR, 4, F_PAN, MOD_NONE, SC_PRESET, 0),
    R(P_DPAN0 + 7, "PAN", "FRACTAL", -50, 50, 0, NR, 4, F_PAN, MOD_NONE, SC_PRESET, 0),
    R(P_DDRV0 + 0, "DRIVE", "KICK", 0, 100, 0, 0, 30, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DDRV0 + 1, "DRIVE", "SNARE", 0, 100, 0, 0, 30, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DDRV0 + 2, "DRIVE", "CLAP", 0, 100, 0, 0, 30, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DDRV0 + 3, "DRIVE", "C-HAT", 0, 100, 0, 0, 30, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DDRV0 + 4, "DRIVE", "O-HAT", 0, 100, 0, 0, 30, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DDRV0 + 5, "DRIVE", "TOM", 0, 100, 0, 0, 30, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DDRV0 + 6, "DRIVE", "PERC", 0, 100, 0, 0, 30, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DDRV0 + 7, "DRIVE", "FRACTAL", 0, 100, 0, 0, 30, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DFUNC0 + 0, "FUNCTION", "SEQ", 0, DF_N - 1, DF_RECORD, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_DFUNC_NAME),
    R(P_DFUNC0 + 1, "FUNCTION", "SEQ", 0, DF_N - 1, DF_RECORD, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_DFUNC_NAME),
    R(P_DFUNC0 + 2, "FUNCTION", "SEQ", 0, DF_N - 1, DF_RECORD, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_DFUNC_NAME),
    R(P_DFUNC0 + 3, "FUNCTION", "SEQ", 0, DF_N - 1, DF_RECORD, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_DFUNC_NAME),
    R(P_DFUNC0 + 4, "FUNCTION", "SEQ", 0, DF_N - 1, DF_RECORD, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_DFUNC_NAME),
    R(P_DFUNC0 + 5, "FUNCTION", "SEQ", 0, DF_N - 1, DF_RECORD, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_DFUNC_NAME),
    R(P_DFUNC0 + 6, "FUNCTION", "SEQ", 0, DF_N - 1, DF_RECORD, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_DFUNC_NAME),
    R(P_DFUNC0 + 7, "FUNCTION", "SEQ", 0, DF_N - 1, DF_RECORD, NR, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_DFUNC_NAME),
    R(P_DDENS0 + 0, "ZOOM", "SEQ", -48, 100, 50, NR, 8, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DDENS0 + 1, "ZOOM", "SEQ", -48, 100, 50, NR, 8, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DDENS0 + 2, "ZOOM", "SEQ", -48, 100, 50, NR, 8, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DDENS0 + 3, "ZOOM", "SEQ", -48, 100, 50, NR, 8, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DDENS0 + 4, "ZOOM", "SEQ", -48, 100, 50, NR, 8, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DDENS0 + 5, "ZOOM", "SEQ", -48, 100, 50, NR, 8, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DDENS0 + 6, "ZOOM", "SEQ", -48, 100, 50, NR, 8, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DDENS0 + 7, "ZOOM", "SEQ", -48, 100, 50, NR, 8, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DROT0 + 0, "ROTATE", "SEQ", -32, 31, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DROT0 + 1, "ROTATE", "SEQ", -32, 31, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DROT0 + 2, "ROTATE", "SEQ", -32, 31, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DROT0 + 3, "ROTATE", "SEQ", -32, 31, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DROT0 + 4, "ROTATE", "SEQ", -32, 31, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DROT0 + 5, "ROTATE", "SEQ", -32, 31, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DROT0 + 6, "ROTATE", "SEQ", -32, 31, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_DROT0 + 7, "ROTATE", "SEQ", -32, 31, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    /* Appendix F: the layers of slots 1-3's voices ("OLD") */
    /* (Appendix M: Appendix F's FRACTAL, STRING and CHAOS layer levels before; GLO5 SYNC now) */
    R(P_MCLK, "CLOCK", "GLO5", 0, CLK_N - 1, CLK_INT, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, CLK_NAME),
    R(P_MCC, "CC", "GLO5", 0, CC_NMODE - 1, CC_IN, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, CC_NAME),
    R(P_MPC, "PROGRAM", "GLO5", 0, PC_NMODE - 1, PC_128, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, PC_NAME),
    R(P_MCHD, "DRUMS", "GLO4", 0, 16, 10, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, CH_NAME),   /* (Appendix J: was FEED) */
    /* Appendix M.5: REVERB (Appendix F's TUNE IDs); v3.1: the slot's own, in its FX CHAIN. MIX's draw: pre_randomize */
    R(P_RVSEND, "MIX", "REVERB", 0, 100, 0, NR, 8, F_PCT, MOD_S, SC_PRESET, 0),   /* (v3.1: its DRY/WET) */
    R(P_RVSIZE, "SIZE", "REVERB", 3, 60, 15, 8, 35, 4, F_TENTHS, MOD_NONE, SC_PRESET, 0),   /* (v3.1: the slot's) */
    R(P_RVTONE, "TONE", "REVERB", 0, 100, 50, 20, 80, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    /* Appendix F: DRUMS, each track's SHAPE and COLOR (bipolar ones: 0 is the sound as phase 7d made it) */
    R(P_DSWP0 + 0, "SWEEP", "KICK", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSWP0 + 1, "SWEEP", "SNARE", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSWP0 + 2, "SWEEP", "CLAP", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSWP0 + 3, "SWEEP", "C-HAT", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSWP0 + 4, "SWEEP", "O-HAT", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSWP0 + 5, "SWEEP", "TOM", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSWP0 + 6, "SWEEP", "PERC", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSWP0 + 7, "SWEEP", "FRACTAL", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DBEND0 + 0, "BEND", "KICK", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DBEND0 + 1, "BEND", "SNARE", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DBEND0 + 2, "BEND", "CLAP", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DBEND0 + 3, "BEND", "C-HAT", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DBEND0 + 4, "BEND", "O-HAT", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DBEND0 + 5, "BEND", "TOM", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DBEND0 + 6, "BEND", "PERC", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DBEND0 + 7, "BEND", "FRACTAL", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSNAP0 + 0, "SNAP", "KICK", 0, 100, 0, 0, 40, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSNAP0 + 1, "SNAP", "SNARE", 0, 100, 0, 0, 40, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSNAP0 + 2, "SNAP", "CLAP", 0, 100, 0, 0, 40, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSNAP0 + 3, "SNAP", "C-HAT", 0, 100, 0, 0, 40, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSNAP0 + 4, "SNAP", "O-HAT", 0, 100, 0, 0, 40, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSNAP0 + 5, "SNAP", "TOM", 0, 100, 0, 0, 40, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSNAP0 + 6, "SNAP", "PERC", 0, 100, 0, 0, 40, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DSNAP0 + 7, "SNAP", "FRACTAL", 0, 100, 0, 0, 40, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DNOIS0 + 0, "NOISE", "KICK", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DNOIS0 + 1, "NOISE", "SNARE", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DNOIS0 + 2, "NOISE", "CLAP", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DNOIS0 + 3, "NOISE", "C-HAT", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DNOIS0 + 4, "NOISE", "O-HAT", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DNOIS0 + 5, "NOISE", "TOM", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DNOIS0 + 6, "NOISE", "PERC", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DNOIS0 + 7, "NOISE", "FRACTAL", -50, 50, 0, -20, 20, 4, F_SPCT, MOD_NONE, SC_PRESET, 0),
    R(P_DATK0 + 0, "ATTACK", "KICK", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DATK0 + 1, "ATTACK", "SNARE", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DATK0 + 2, "ATTACK", "CLAP", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DATK0 + 3, "ATTACK", "C-HAT", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DATK0 + 4, "ATTACK", "O-HAT", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DATK0 + 5, "ATTACK", "TOM", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DATK0 + 6, "ATTACK", "PERC", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DATK0 + 7, "ATTACK", "FRACTAL", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DVEL0 + 0, "VELO", "KICK", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DVEL0 + 1, "VELO", "SNARE", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DVEL0 + 2, "VELO", "CLAP", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DVEL0 + 3, "VELO", "C-HAT", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DVEL0 + 4, "VELO", "O-HAT", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DVEL0 + 5, "VELO", "TOM", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DVEL0 + 6, "VELO", "PERC", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_DVEL0 + 7, "VELO", "FRACTAL", 0, 100, 100, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    /* Appendix G: OSC3's window and each oscillator's LEVEL, PITCH, DETUNE and MODE; (v3) LFO3's window */
#undef WIN
#define WIN(w, pg) \
    R(P_WIN(w, WF_ZOOM), "ZOOM", pg, 0, 384, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_X), "X", pg, -512, 512, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_Y), "Y", pg, -256, 256, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_DETAIL), "DETAIL", pg, 0, FR_DETAIL_MAX, FR_DETAIL_DEFAULT, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_MORPH), "MORPH", pg, 0, FR_MORPH_MAX, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_MORPH2), "MORPH2", pg, 0, FR_MORPH_MAX, 0, NR, 16, F_NUM, MOD_T, SC_VIEW, 0), \
    R(P_WIN(w, WF_EDGE), "EDGE", pg, 0, FR_NEDGE - 1, FR_FOLD, NR, 1, F_LIST, MOD_T, SC_VIEW, FR_EDGE_NAME), \
    R(P_WIN(w, WF_FUNC), "FUNCTION", pg, 0, FR_NFUNC - 1, FR_WEIER, NR, 1, F_LIST, MOD_T, SC_VIEW, FR_SHORT)
    WIN(PW_OSC3, "OSC3"),
#undef WIN
#define W5(f, n, lo, hi, def, co, fm, list) R(P_WIN(PW_LFO3, f), n, "LFO3", lo, hi, def, NR, co, fm, MOD_T, SC_VIEW, list)
    W5(WF_ZOOM, "ZOOM", 0, 384, 0, 16, F_NUM, 0),
    W5(WF_X, "X", -512, 512, 0, 16, F_NUM, 0),
    W5(WF_Y, "Y", -256, 256, 0, 16, F_NUM, 0),
    W5(WF_DETAIL, "DETAIL", 0, FR_DETAIL_MAX, FR_DETAIL_DEFAULT, 16, F_NUM, 0),
    W5(WF_MORPH, "MORPH", 0, FR_MORPH_MAX, 0, 16, F_NUM, 0),
    W5(WF_MORPH2, "MORPH2", 0, FR_MORPH_MAX, 0, 16, F_NUM, 0),
    W5(WF_EDGE, "EDGE", 0, FR_NEDGE - 1, FR_FOLD, 1, F_LIST, FR_EDGE_NAME),
    W5(WF_FUNC, "FUNCTION", 0, FR_NWIN - 1, FR_WEIER, 1, F_LIST, FR_SHORT),
#undef W5
    R(P_OLEV1, "LEVEL", "OSC1", 0, 100, 100, 60, 100, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_OPIT1, "PITCH", "OSC1", -24, 24, 0, NR, 4, F_SEMI, MOD_V, SC_PRESET, 0),
    R(P_ODET1, "DETUNE", "OSC1", -50, 50, 0, NR, 4, F_CENT, MOD_NONE, SC_PRESET, 0),
    R(P_OLEV3, "LEVEL", "OSC3", 0, 100, 0, 0, 50, 8, F_PCT, MOD_V, SC_PRESET, 0),
    R(P_OPIT3, "PITCH", "OSC3", -24, 24, 0, NR, 4, F_SEMI, MOD_V, SC_PRESET, 0),
    R(P_ODET3, "DETUNE", "OSC3", -50, 50, 0, 0, 12, 4, F_CENT, MOD_NONE, SC_PRESET, 0),
    R(P_OMODE3, "MODE", "OSC3", 0, OM_N - 1, OM_MIX, 0, OM_N - 1, 1, F_LIST, MOD_NONE, SC_PRESET, SYN_OM_NAME),
    /* (v3) HOME4 MACROS: the matrix's MOD1-MOD4 sources, each knob 0..100 % */
    R(P_MOD1, "MOD1", "HOME4", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_MOD2, "MOD2", "HOME4", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_MOD3, "MOD3", "HOME4", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_MOD4, "MOD4", "HOME4", 0, 100, 0, NR, 8, F_PCT, MOD_NONE, SC_PRESET, 0),
    R(P_SPEAKER, "SPEAKER", "GLO3", 0, SPK_N - 1, SPK_STEREO, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, SPK_NAME),
    R(P_MCH1, "SLOT 1", "GLO4", 0, 16, 1, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, CH_NAME),
    R(P_MCH2, "SLOT 2", "GLO4", 0, 16, 2, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, CH_NAME),
    R(P_MCH3, "SLOT 3", "GLO4", 0, 16, 3, NR, 1, F_LIST, MOD_NONE, SC_GLOBAL, CH_NAME),
    /* (v3) FX CHAIN: each place's effect (the default: all four, in v2's order), DIST's and COMP's ON */
    R(P_FX1, "FX 1", "FXCH", 0, FX_N - 1, FX_FILTER, NR, 1, F_LIST, MOD_NONE, SC_PRESET, FX_NAME),
    R(P_FX1 + 1, "FX 2", "FXCH", 0, FX_N - 1, FX_NONE, NR, 1, F_LIST, MOD_NONE, SC_PRESET, FX_NAME),
    R(P_FX1 + 2, "FX 3", "FXCH", 0, FX_N - 1, FX_NONE, NR, 1, F_LIST, MOD_NONE, SC_PRESET, FX_NAME),
    R(P_FX1 + 3, "FX 4", "FXCH", 0, FX_N - 1, FX_NONE, NR, 1, F_LIST, MOD_NONE, SC_PRESET, FX_NAME),
    R(P_XON, "DIST", "DIST", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_L3RATE, "RATE", "LFO3", 0, LRATE_HI, 121, 85, 150, 8, F_LRATE, MOD_S, SC_PRESET, 0),
    R(P_L3SYNC, "SYNC", "LFO3", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_L3DIV, "RATE", "LFO3", 0, SYN_NLDIV - 1, 7, NR, 1, F_LDIV, MOD_S, SC_PRESET, 0),
    R(P_L3RETRIG, "RETRIG", "LFO3", 0, 2, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, RETRIG_NAME),
    R(P_KON, "COMP", "COMP", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),
    R(P_RVON, "REVERB", "REVERB", 0, 1, 0, NR, 1, F_LIST, MOD_NONE, SC_PRESET, OFF_ON),   /* (v3.1) */
    R(P_SPARE2, "SPARE", "OLD", 0, 0, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_SPARE3, "SPARE", "OLD", 0, 0, 0, NR, 1, F_NUM, MOD_NONE, SC_PRESET, 0),
    R(P_L3PHASE, "PHASE", "LFO3", 0, 71, 0, NR, 4, F_DEG, MOD_S, SC_PRESET, 0),
};
#undef R
#undef NR

/* ------------------------------------------------------- engine units */
static float time_of(int p) { return 0.001f * f_exp2((float)p / 10.5f); }   /* 1 ms .. 4.4 s */
static float cut_of(int p) { return 20.0f * f_exp2((float)p / 12.7f); }     /* 20 Hz .. 20 kHz */
static float lfohz_of(int p) { return 0.05f * f_exp2((float)p / 14.6f); }   /* 0.05 .. 21 Hz (the chorus; the LFOs'
                                                                                  before Appendix N) */
static float lrate_hz(int p) { return 0.001f * f_exp2((float)p * (16.609640f / (float)LRATE_HI)); }
static float dms_of(int p) { return 10.0f + 3.6f * (float)p; }              /* 10 .. 737 ms (0..202) */
static float ring_of(int p) { return 0.1f * f_exp2((float)p / 16.6f); }     /* STRING's DECAY: 0.1 .. 20 s */
/* STRING's STRUM: 0 off, 1..100 -> 2 .. 60 ms from one string to the next (seconds) */
static float catk_of(int p) { return 0.0001f * f_exp2((float)p * 0.08966f); }   /* 0.1 .. 50 ms (0..100) */
static float crel_of(int p) { return 0.02f * f_exp2((float)p * 0.05644f); }     /* 20 ms .. 1 s (0..100) */
static float strum_of(int p) { return p > 0 ? 0.002f * f_exp2((float)(p - 1) * (4.907f / 99.0f)) : 0.0f; }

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

/* a page of FRACTAL's own values (slots 1-3, Appendix F): the oscillators, the layers, the string, the attractor */
static int par_layer_page(const char *g)   /* the FRACTAL engine's own values (its oscillators') */
{
    return t_eq(g, "OSC1") || t_eq(g, "OSC2") || t_eq(g, "OSC3") || t_eq(g, "OSC4");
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
    case F_LRATE: {                      /* (Appendix N) under 0.1 Hz its period: 10 .. 1000 S */
        float hz = lrate_hz(v);
        if (hz < 0.0995f) {
            t_int(o, (int32_t)(1.0f / hz + 0.5f));
            t_cat(o, " S");
        } else {
            t_fix(o, hz, hz < 9.995f ? 2 : hz < 99.5f ? 1 : 0, 0);
            t_cat(o, " HZ");
        }
        break;
    }
    case F_DIV:
        t_cat(o, SYN_DIV_NAME[v]);
        break;
    case F_LDIV:                         /* (Appendix S) an LFO's: 32 BAR .. 1/64 */
        t_cat(o, SYN_LDIV_NAME[v]);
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
    case F_RING: {
        float s = ring_of(v);
        t_fix(o, s, s < 10.0f ? 2 : 1, 0);
        t_cat(o, " S");
        break;
    }
    case F_STRUM:
        if (v)
            t_int(o, (int32_t)(strum_of(v) * 1000.0f + 0.5f)), t_cat(o, " MS");
        else
            t_cat(o, "OFF");
        break;
    case F_CATK:
    case F_CREL: {
        float ms = (d->fmt == F_CATK ? catk_of(v) : crel_of(v)) * 1000.0f;
        t_fix(o, ms, ms < 10.0f ? 1 : 0, 0);
        t_cat(o, " MS");
        break;
    }
    case F_PERMIL:
        t_fix(o, (float)v * 0.1f, 1, 0);
        t_cat(o, "%");
        break;
    case F_TENTHS:
        t_fix(o, (float)v * 0.1f, 1, 0);
        t_cat(o, " S");
        break;
    case F_TURNS:
        if (v) {
            t_cat(o, "EVERY ");
            t_int(o + 6, v);
        } else {
            t_cat(o, "OFF");
        }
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
