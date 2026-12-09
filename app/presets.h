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
#define PRE_MAGIC 0x31505246u            /* "FRP1" (little-endian, as stored) */
#define PRE_VERSION 8u                   /* 8 (Appendix M.5): as 7, FX6's SEND at ID 230 (an older preset's value there,
                                            Appendix F's STRING PITCH, is reset to 0: pre_v7, pre_to_v7).
                                            7 (Appendix K): as 6, DRUMS' track FUNCTIONs a fractal each (synth.h DF_*;
                                            a version-6 preset's converted: pre_v6, pre_drums_k).
                                            6 (Appendix H): as 5, phase 7c's CHAOS IDs DIST's and COMP's (a version-5
                                            preset's values there are reset: pre_v5). 5 (Appendix G): room for 312
                                            values and 8 windows (OSC1, LFO1, LFO2, ARP, SEQ, OSC2, OSC3, OSC4). 4 (Appendix F): 296 values, 5 windows, OSC2's in
                                            val[286..] (its banks, "FRB2", are converted as they load: pre_from_v4).
                                            3: OSC2's window too; 2: phase 3's 20-byte fr_view_t; 1 (phase 2): v1's
                                            16-byte one. 1-3 had room for 256 values (their banks, "FRB1", are not
                                            read) */
#define PRE_MAXVALS 312                  /* registry values a preset has room for (NPARAM <= this) */
#define PRE_VIEW_B 20                    /* bytes kept for each window (phase 3's fr_view_t is 20 bytes) */
#define PRE_NVIEW 8                      /* windows in view[]: PW_* order */
#define PRE_ROWS 8                       /* matrix rows */
#define PRE_STEPS 32                     /* recorded steps */
#define PRE_PER_BANK 4
#define NBANKS 8                         /* each slot's banks */
#define NPRESETS (NBANKS * PRE_PER_BANK) /* each slot's presets */
#define PRE_FACTORY 16                   /* presets 1..16: the factory's (each slot its own); 17..32: INIT */
#define BANK_MAGIC 0x33425246u           /* "FRB3" (Appendix G) */
#define BANK4_MAGIC 0x32425246u          /* "FRB2": Appendix F's (converted); "FRB1": the 256-value layout, not read */
#define PRE4_SIZE 820u                   /* a version-4 preset's bytes, and its bank's */
#define BANK4_SIZE (8u + PRE_PER_BANK * PRE4_SIZE)

/* the matrix's sources (section 7.2): stored, never renumber */
enum { MS_OFF, MS_ENV1, MS_ENV2, MS_LFO1, MS_LFO2, MS_ARP, MS_SEQ1, MS_SEQ2, MS_VEL, MS_KEY, MS_PRESS, MS_RAND,
       MS_WHEEL,                         /* (Appendix M) the mod wheel, MIDI CC 1 */
       NMS };
typedef struct { uint8_t src, dst_lo, dst_hi; int8_t depth; } pre_row_t;   /* dst: a registry ID; depth -100..100 % */
enum { REC_GEN, REC_REST, REC_TIE, REC_NOTE0 };   /* a recorded step: the fractal's note, a rest, SUSTAIN (the note
                                                   before held on a step longer), else a MIDI note (>= REC_NOTE0) */
typedef struct { uint8_t note, vel; } pre_step_t;

typedef struct {                         /* the stored form: 912 bytes, little-endian */
    uint32_t magic;
    uint16_t version, nvals;             /* nvals: registry values stored (a newer firmware's others: defaults) */
    char name[PRE_NAME];                 /* padded with 0 */
    int16_t val[PRE_MAXVALS];            /* by registry ID; SC_GLOBAL, SC_VIEW and SC_VIRT entries hold defaults */
    uint8_t view[PRE_NVIEW][PRE_VIEW_B]; /* the windows, PW_* order */
    pre_row_t mtx[PRE_ROWS];
    pre_step_t rec[PRE_STEPS];
    uint32_t crc;                        /* FNV-1a of everything before it */
} preset_t;

typedef struct {                         /* a bank object: 3,656 bytes of PLAT_STORE_MAX's 3,840 */
    uint32_t magic;
    uint16_t size, count;                /* bytes stored; presets (PRE_PER_BANK) */
    preset_t p[PRE_PER_BANK];
} bank_t;

void pre_view_default(fr_view_t *w, int pw);     /* a window's INIT view (pw: PW_*) */
void pre_view_get(const preset_t *p, int pw, fr_view_t *w);
void pre_view_v1(const uint8_t *b, fr_view_t *w);   /* v1's 16-byte window (zoom x4, MORPH x10, DETAIL x10) */
void pre_v1_rows(pre_row_t *mtx, int16_t *val, int init);   /* v1's LFO and FLT ENV as matrix rows (section 7.5) */
void pre_upgrade(preset_t *p);           /* a version-1 preset to version 2, in place */
void pre_view_put(preset_t *p, int pw, const fr_view_t *w);
void pre_init(preset_t *p);              /* INIT: the registry's defaults, the default windows, no rows */
/* a version-4 preset (PRE4_SIZE bytes, as stored) into p, its layers made oscillators; 0: not one (bad CRC) */
int pre_from_v4(const uint8_t *b, preset_t *p);
void pre_name(preset_t *p, const char *n);   /* (cut to PRE_NAME_MAX) */
void pre_name_fix(char *n);              /* a stored name: an old factory name longer than 16 renamed, then cut */
void pre_seal(preset_t *p);              /* magic, version, count and CRC, before it is stored */
int pre_ok(const preset_t *p);           /* 1: a preset this firmware can read */
int pre_v5(preset_t *p);                 /* a version-5 preset made version 8 in place (1), or not one (0) */
int pre_v6(preset_t *p);                 /* a version-6 preset made version 8 in place (1), or not one (0) */
int pre_v7(preset_t *p);                 /* a version-7 preset made version 8 in place (1), or not one (0) */
#define DF_OLD_GROOVE 1                  /* a DRUMS track's FUNCTION before Appendix K: GROOVE (the SEQ window's) */
#define DF_OLD_EUCLID 2
void pre_drums_k(preset_t *p);           /* a DRUMS preset's tracks from before Appendix K, in place (not sealed) */
/* the factory draw (section 5.3), in one fixed order: the registry values with a random range, the on/off states,
 * the windows, then 1-2 matrix rows. Name, LEVEL, VOICES, the recorded steps and values without a range are kept.
 * sound: RANDOMIZE's draw, the sound alone: the ARP, SEQ and REC values, their windows and on/off states, the scale
 * and root are kept too */
void pre_randomize(preset_t *p, uint32_t *rng, int sound);
void pre_random_func(preset_t *p, int pw, int func, uint32_t *rng);   /* window pw as func, its values drawn */
void pre_random_name(preset_t *p, uint32_t *rng, int drums);          /* a factory name (Appendix H) */
