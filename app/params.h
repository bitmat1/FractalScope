/* SPDX-License-Identifier: MPL-2.0 */
/* The parameter registry: every control value, in one table in ID order (docs/PLAN-V2.md section 9.1).
 *
 * IDs are stable forever: a stored sound keeps its values by ID, never by position in some enum. A new value is
 * appended; a value that goes leaves a RESERVED entry in its place. IDs 0..34 are v1's values in v1's order, so v1's
 * settings object ("FRC1", an array by v1's enum) loads unchanged. V1_NPARAM is that count.
 *
 * Part of the unity build: app.c includes params.h and params.c (fm1-base compiles app.c alone, plus the o2 units). */
#pragma once
#include <stdint.h>

enum {                                   /* the registry IDs: never renumber */
    P_ATK, P_DEC, P_SUS, P_REL,
    P_CUT, P_RES, P_FENV, P_DRIVE, P_DTIME, P_DFB, P_DMIX,
    P_LRATE, P_LDEPTH, P_LDEST, P_LSYNC, P_LDIV,
    P_AMODE, P_ADIV, P_AOCT, P_AGATE, P_ASTEPS,
    P_SSTEPS, P_SDIV, P_SRANGE, P_SDENS, P_SGATE, P_SKEYS,
    P_SCALE, P_ROOT, P_TEMPO, P_KLOCK, P_SWING, P_VOICES, P_THEME,
    P_OCT,
    /* v2 phase 1: the on/off states (a long press of their button) and LATCH */
    P_ARP_ON, P_SEQ_ON, P_FLT_ON, P_DLY_ON, P_CHO_ON, P_MTX_ON, P_ENV2_ON, P_LFO1_ON, P_LFO2_ON, P_SCALE_ON,
    P_LATCH,
    /* v2 phase 2: values the factory presets and the matrix need named now (their effect comes in phases 3 and 4) */
    P_LEVEL, P_PAN, P_GLIDE,             /* HOME (stored; no effect until phase 3) */
    P_PITCH, P_AMP, P_WARP,              /* the matrix's virtual destinations (section 7.3): no knob, nothing stored */
    P_W0,                                /* the windows' values (section 9.1): NWF per window, NPW windows */
    P_WLAST = P_W0 + 5 * 8 - 1,
    /* v2 phase 3: the sound pages */
    P_FTYPE,                             /* FX1 TYPE */
    P_DSYNC, P_DDIV,                     /* FX2 SYNC and its division */
    P_CTYPE, P_CRATE, P_CDEPTH, P_CMIX,  /* FX3 */
    P_E2A, P_E2D, P_E2S, P_E2R,          /* ENV2 */
    P_LRETRIG, P_LPHASE,                 /* LFO1 SET */
    P_L2RATE, P_L2SYNC, P_L2DIV, P_L2RETRIG, P_L2PHASE,   /* LFO2 SET */
    /* v2 phase 4: the matrix rows' depths, as destinations (the depths themselves live in the rows) */
    P_MD0, P_MDLAST = P_MD0 + 7,
    /* v2 phase 5 */
    P_AORDER,                            /* ARP SET MODE: FRACTAL, FRAC CHG (phase 5's TRIGGER), UP .. RANDOM (AM_*);
                                            OCTAVES (P_AOCT) is no longer used */
    /* after phase 5: the second oscillator */
    P_W2_0, P_W2_LAST = P_W2_0 + 7,      /* OSC2's window values (P_WIN(PW_OSC2, f)) */
    P_OMIX, P_OMODE, P_O2SEMI, P_O2DET,  /* the MIX page: how much OSC2, how (OM_*), its pitch and detune */
    /* before phase 7: the SEQ's FUNCTION is RECORD (the recorded steps play) or the window's function (all GEN) */
    P_SSRC,
    /* phase 7a: the engine a preset is for (ENG_*; slot n always runs one engine, synth.h SYN_ENGINE) */
    P_ENGINE,
    NPARAM
};

/* the windows' values: entries for the matrix and the footer; the values themselves live in the windows (fr_view_t) */
enum { PW_OSC, PW_LFO1, PW_LFO2, PW_ARP, PW_SEQ, PW_OSC2, NPW };
enum { WF_ZOOM, WF_X, WF_Y, WF_DETAIL, WF_MORPH, WF_MORPH2, WF_EDGE, WF_FUNC, NWF };
#define P_WIN(w, f) ((w) == PW_OSC2 ? P_W2_0 + (f) : P_W0 + (w) * NWF + (f))

/* how a value is shown */
enum { F_NUM, F_PCT, F_TIME, F_CUT, F_LFOHZ, F_DIV, F_LIST, F_MS, F_BPM, F_OCT, F_PAN, F_DEG, F_SPCT, F_SEMI, F_CENT };
/* whether and how often the matrix may modulate it (section 7.4): not at all, per voice each chunk, per slot each
 * chunk, or a fractal window's value rebuilt in the main loop */
enum { MOD_NONE, MOD_V, MOD_S, MOD_T };
/* where it lives: in each slot's preset, once for the whole instrument (the clock, the screen), in a window (fr_view_t:
 * the entry names it for the matrix), or nowhere (a virtual matrix destination) */
enum { SC_PRESET, SC_GLOBAL, SC_VIEW, SC_VIRT, SC_ROW };   /* SC_ROW: a matrix row's depth (the row holds it) */

typedef struct {
    uint16_t id;                         /* stable: == the entry's index (host test 5_foundations checks) */
    const char *name;                    /* footer label, <= 9 characters */
    const char *page;                    /* v2's page, for the matrix's DEST label ("FX1", "LFO1", ...) */
    int16_t lo, hi, def;                 /* integer range and the INIT default */
    int16_t rlo, rhi;                    /* the factory presets' random range (rlo > rhi: always def) */
    uint8_t coarse;                      /* the most a fast turn multiplies a detent's step by (1: never accelerates) */
    uint8_t fmt;                         /* F_* */
    uint8_t cls;                         /* MOD_* */
    uint8_t scope;                       /* SC_* */
    const char *const *list;             /* F_LIST: the names */
} param_t;

#define V1_NPARAM 35                     /* the values v1 stored */

extern const param_t REG[NPARAM];

int par_clamp(int id, int v);            /* v inside the entry's range */
int par_step(int id, int v, int d, int mult);   /* v turned by d detents at speed mult (1, 4, 16), clamped */
void par_fmt(int id, int v, char *o);    /* the value as the screen shows it (o: 16 characters) */
int par_registry_ok(void);               /* 1: IDs dense, defaults and random ranges inside the ranges */
int par_random(int id, uint32_t *rng);   /* a value drawn from the entry's random range (rlo..rhi), or its default */
uint32_t rng_next(uint32_t *rng);        /* xorshift32: 32-bit only, never 0 if the seed isn't */
int rng_range(uint32_t *rng, int lo, int hi);   /* lo..hi inclusive */
