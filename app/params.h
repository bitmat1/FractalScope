/* SPDX-License-Identifier: MPL-2.0 */
/* The parameter registry: every control value, in one table in ID order (docs/PLAN-V2.md section 9.1).
 *
 * IDs are stable forever: a stored sound keeps its values by ID, never by position in some enum. A new value is
 * appended; a value that goes leaves a RESERVED entry in its place. IDs 0..34 are v1's values in v1's order, so v1's
 * settings object ("FRC1", an array by v1's enum) loads unchanged.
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
    NPARAM
};

/* how a value is shown */
enum { F_NUM, F_PCT, F_TIME, F_CUT, F_LFOHZ, F_DIV, F_LIST, F_MS, F_BPM, F_OCT };
/* whether and how often the matrix may modulate it (section 7.4): not at all, per voice each chunk, per slot each
 * chunk, or a fractal window's value rebuilt in the main loop */
enum { MOD_NONE, MOD_V, MOD_S, MOD_T };
/* where it lives: in each slot's preset, or once for the whole instrument (the clock, the screen) */
enum { SC_PRESET, SC_GLOBAL };

typedef struct {
    uint16_t id;                         /* stable: == the entry's index (host test 5_foundations checks) */
    const char *name;                    /* footer label, <= 9 characters */
    const char *page;                    /* v2's page, for the matrix's DEST label ("FX1", "LFO1", ...) */
    int16_t lo, hi, def;                 /* integer range and the INIT default */
    int16_t rlo, rhi;                    /* the factory presets' random range (rlo > rhi: always def) */
    uint8_t coarse;                      /* the step of a normal turn (1 with SEL held) */
    uint8_t fmt;                         /* F_* */
    uint8_t cls;                         /* MOD_* */
    uint8_t scope;                       /* SC_* */
    const char *const *list;             /* F_LIST: the names */
} param_t;

extern const param_t REG[NPARAM];

int par_clamp(int id, int v);            /* v inside the entry's range */
int par_step(int id, int v, int d, int fine);   /* v turned by d detents, clamped */
void par_fmt(int id, int v, char *o);    /* the value as the screen shows it (o: 16 characters) */
int par_registry_ok(void);               /* 1: IDs dense, defaults and random ranges inside the ranges */
