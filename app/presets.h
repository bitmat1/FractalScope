/* SPDX-License-Identifier: MPL-2.0 */
/* Presets (docs/PLAN-V2.md section 5): the stored form, the banks in the store, the factory set and the random draw
 * that both the first run and RANDOMIZE use.
 *
 * Each slot 32 presets (Appendix F: 1-16 the factory's, 17-32 INIT for the user), 4 to a bank object (app.h, app.c
 * bank_obj). A preset keeps its values by registry ID (never by enum position), its windows, its matrix rows and its
 * recorded steps. Part of the unity build: app.c includes
 * presets.h and presets.c. */
#pragma once
#include <stdint.h>
#include "dsp/fractal.h"
#include "params.h"

#define PRE_NAME 18                      /* room for a name in the stored preset (padded with 0) */
#define PRE_NAME_MAX 16                  /* a name's characters at most: uppercase A-Z 0-9 space - ! ? . ' & + */
#define PRE_MAGIC 0x33505246u            /* "FRP3" (little-endian, as stored): v3's presets. v3 reads no older layout
                                            (v2's FRP1 presets in FRB1-FRB4 banks are ignored: the factory set is made
                                            anew) */
#define PRE_VERSION 2u                   /* 2 (v3.1): FILTER and REVERB in the FX CHAIN (pre_upgrade converts 1) */
#define PRE_MAXVALS 326                  /* registry values a preset has room for (NPARAM <= this) */
#define PRE_VIEW_B 20                    /* bytes kept for each window (fr_view_t) */
#define PRE_NVIEW 8                      /* windows in view[]: PW_* order */
#define PRE_ROWS 16                      /* matrix rows (8 before Appendix N) */
#define PRE_STEPS 32                     /* recorded steps */
#define PRE_PER_BANK 4
#define NBANKS 8                         /* each slot's banks */
#define NPRESETS (NBANKS * PRE_PER_BANK) /* each slot's presets */
#define PRE_FACTORY 16                   /* presets 1..16: the factory's (each slot its own); 17..32: INIT */
#define BANK_MAGIC 0x35425246u           /* "FRB5" (v3) */

/* the matrix's sources (section 7.2): stored, never renumber */
enum { MS_OFF, MS_ENV1, MS_ENV2, MS_LFO1, MS_LFO2, MS_ARP, MS_SEQ1, MS_SEQ2, MS_VEL, MS_KEY, MS_PRESS, MS_RAND,
       MS_WHEEL,                         /* (Appendix M) the mod wheel, MIDI CC 1 */
       MS_LFO3, MS_MOD1, MS_ENV3, MS_MOD2,   /* (Appendix N; v3: MOD1 and MOD2 in LFO4's and ENV4's places) */
       MS_MOD3, MS_MOD4,                 /* (v3) HOME4 MACROS' knobs */
       NMS };
typedef struct { uint8_t src, dst_lo, dst_hi; int8_t depth; } pre_row_t;   /* dst: a registry ID; depth -100..100 % */
typedef struct { uint8_t b[3]; } pre_prow_t;   /* (Appendix N) a row as stored: b[0] the source (bits 0-4) and the
                                                  destination's bits 8-10 (bits 5-7), b[1] its bits 0-7, b[2] the
                                                  depth (int8) */
enum { REC_GEN, REC_REST, REC_TIE, REC_NOTE0 };   /* a recorded step: the fractal's note, a rest, SUSTAIN (the note
                                                   before held on a step longer), else a MIDI note (>= REC_NOTE0) */
typedef struct { uint8_t note, vel; } pre_step_t;

typedef struct {                         /* the stored form: 956 bytes, little-endian */
    uint32_t magic;
    uint16_t version, nvals;             /* nvals: registry values stored (a newer firmware's others: defaults) */
    char name[PRE_NAME];                 /* padded with 0 */
    int16_t val[PRE_MAXVALS];            /* by registry ID; SC_GLOBAL, SC_VIEW and SC_VIRT entries hold defaults */
    uint8_t view[PRE_NVIEW][PRE_VIEW_B]; /* the windows, PW_* order */
    pre_prow_t mtx[PRE_ROWS];            /* (pre_row_get, pre_row_put) */
    pre_step_t rec[PRE_STEPS];
    uint32_t crc;                        /* FNV-1a of everything before it */
} preset_t;

typedef struct {                         /* a bank object: 3,832 bytes of PLAT_STORE_MAX's 3,840 */
    uint32_t magic;
    uint16_t size, count;                /* bytes stored; presets (PRE_PER_BANK) */
    preset_t p[PRE_PER_BANK];
} bank_t;

void pre_view_default(fr_view_t *w, int pw);     /* a window's INIT view (pw: PW_*) */
void pre_view_get(const preset_t *p, int pw, fr_view_t *w);
void pre_view_put(preset_t *p, int pw, const fr_view_t *w);
void pre_init(preset_t *p);              /* INIT: the registry's defaults, the default windows, no rows */
void pre_row_get(const preset_t *p, int i, pre_row_t *r);   /* row i unpacked */
void pre_row_put(preset_t *p, int i, const pre_row_t *r);   /* row i packed */
void pre_name(preset_t *p, const char *n);   /* (cut to PRE_NAME_MAX) */
void pre_fx_on(preset_t *p);             /* (v3) the FX CHAIN from the effects a drawn sound uses */
void pre_upgrade(preset_t *p);           /* (v3.1) a version-1 preset (v3's first) to this one; others untouched */
void pre_seal(preset_t *p);              /* magic, version, count and CRC, before it is stored */
int pre_ok(const preset_t *p);           /* 1: a preset this firmware can read */
/* the factory draw (section 5.3), in one fixed order: the registry values with a random range, the on/off states,
 * the windows, then 1-2 matrix rows. Name, LEVEL, VOICES, the recorded steps and values without a range are kept.
 * sound: RANDOMIZE's draw, the sound alone: the ARP, SEQ and REC values, their windows and on/off states, the scale
 * and root are kept too */
/* weird 0..100 (Appendix N.7): how strange; a factory preset's grows with its number. Row 1 is VEL -> AMP +50 % (a
 * FRACTAL sound), then 1-2 curated rows, then more from random sources to random destinations, more and deeper as
 * weird grows (none below about 25) */
void pre_randomize(preset_t *p, uint32_t *rng, int sound, int weird);
/* rows from..from+n-1: random sources to random destinations, depths lo..hi % (either sign); engine e's */
void pre_wild_rows(preset_t *p, uint32_t *rng, int from, int n, int lo, int hi, int e);
void pre_random_func(preset_t *p, int pw, int func, uint32_t *rng);   /* window pw as func, its values drawn */
void pre_random_name(preset_t *p, uint32_t *rng, int drums);          /* a factory name (Appendix H) */
void pre_random_seq(preset_t *p, uint32_t *rng);   /* (T.3) the SEQ's window, STEPS, RATE, RANGE, DENSITY, GATE drawn */
