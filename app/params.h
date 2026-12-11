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
    /* phase 7a: the engine a preset is for (ENG_*; slot n always runs one engine, synth.h SYN_ENGINE: since Appendix F
     * ENG_FRACTAL in slots 1-3, ENG_DRUMS in slot 4; ENG_STRING and ENG_CHAOS are no slot's) */
    P_ENGINE,
    /* phase 7b: STRING (docs/PLAN-V2.md section 8.4; Appendix F: the string layer, plucked by an oscillator's window) */
    P_SDECAY, P_SDAMP, P_SPOS, P_SSTIFF,   /* EDIT8 STRING */
    P_SNOISE,                            /* EDIT7 TUNE: noise in the pluck */
    P_SBOW, P_SBODY, P_SSIZE, P_SSPREAD, /* EDIT9 BODY */
    P_STRUM, P_STROKE, P_SCHORD, P_SRING,   /* EDIT10 STRUM: the time between strings, the stroke, the SEQ's chord,
                                               RING */
    /* phase 7c: CHAOS (docs/PLAN-V2.md section 8.5; Appendix F: the attractor layer). Appendix H gives these eight
     * IDs to DIST and COMP (P_XTYPE .. P_KMIX below): a version-5 preset's values here are reset as it loads, and
     * Appendix F's conversion reads the old names from the stored bytes only */
    P_CSYS, P_CCHAOS, P_CSHAPE, P_CVIEW, /* EDIT11 ATTRACTOR */
    P_CLOCK, P_CSYNC, P_CFOLD, P_CDRIFT, /* EDIT12 ORBIT */
    /* phase 7d: DRUMS (section 8.6): each kind a value per track, KICK .. FRACTAL (synth.h TR_*) */
    P_DTUNE0, P_DDEC0 = P_DTUNE0 + 8, P_DTONE0 = P_DDEC0 + 8,   /* EDIT1 KIT */
    P_DLEV0 = P_DTONE0 + 8, P_DPAN0 = P_DLEV0 + 8, P_DDRV0 = P_DPAN0 + 8,   /* EDIT2 MIX */
    P_DFUNC0 = P_DDRV0 + 8, P_DDENS0 = P_DFUNC0 + 8, P_DROT0 = P_DDENS0 + 8,   /* the sequencer: FUNCTION, DENSITY
                                                    (a fractal's ZOOM -48..100, EUCLID's HITS 0..100), ROTATE (0..31;
                                                    Appendix V: a fractal's Y, -32..31 thirty-seconds of its height) */
    P_DLAST = P_DROT0 + 7,
    /* Appendix F: slots 1-3 one engine, FRACTAL with STRING and CHAOS as layers of every voice (EDIT6 LAYERS, EDIT7
     * TUNE). (Below 256: the matrix's destination list keeps IDs in a byte) */
    P_LFRAC, P_LSTR, P_LCHA, P_FEED,     /* LAYERS: each layer's level; the fractal and chaos sound into the string */
    P_STRSEMI, P_CHASEMI, P_SEXC,        /* TUNE: the string's and the attractor's pitch, which oscillator plucks
                                            the string (and P_SNOISE, the pluck's noise) */
    /* Appendix F: DRUMS, each track's sound, KICK .. FRACTAL: EDIT3 SHAPE and EDIT4 COLOR */
    P_DSWP0, P_DBEND0 = P_DSWP0 + 8, P_DSNAP0 = P_DBEND0 + 8,   /* SHAPE: the pitch's (or filter's) fall, its time,
                                                                   the attack's click */
    P_DNOIS0 = P_DSNAP0 + 8, P_DATK0 = P_DNOIS0 + 8, P_DVEL0 = P_DATK0 + 8,   /* COLOR: the noise in it, a softer
                                                                                attack, velocity's share */
    P_DLAST2 = P_DVEL0 + 7,
    /* Appendix G: four identical oscillators. OSC2's values are the MIX page's of before (P_OMIX: its LEVEL, P_OMODE,
     * P_O2SEMI, P_O2DET); OSC1 has no MODE (it is always heard). Phase 7b-7c's STRING and CHAOS values and
     * Appendix F's layers (P_SDECAY .. P_CDRIFT but the strum, P_LFRAC .. P_SEXC) are not used: STRING and CHAOS are
     * oscillator functions now (an old preset's become oscillators when it loads) */
    P_W3_0, P_W3_LAST = P_W3_0 + 7,      /* OSC3's window values (P_WIN(PW_OSC3, f)) */
    P_W4_0, P_W4_LAST = P_W4_0 + 7,      /* OSC4's */
    P_OLEV1, P_OPIT1, P_ODET1,           /* OSC1's LEVEL, PITCH, DETUNE */
    P_OLEV3, P_OPIT3, P_ODET3, P_OMODE3, /* OSC3's, and its MODE */
    P_OLEV4, P_OPIT4, P_ODET4, P_OMODE4,
    /* Appendix H */
    P_SPEAKER,                           /* GLO3 SPEAKER: the speaker's output (synth.h SPK_*), global */
    /* Appendix J: GLO4 MIDI, the channel each FRACTAL slot listens on (0 off, 1..16; globals). (These three IDs
     * were Appendix I's OUT TEST, never released; the settings' generation resets them: SET_GEN) */
    P_MCH1, P_MCH2, P_MCH3,
    /* Appendix N: ENV4 (312-315), and LFO3 (316-320: SHAPE, RATE, SYNC, DIV, RETRIG) and LFO4 (321-325), basic
     * shapes with no window. ENV3 is in v1's four retired IDs (P_E3A ..). N.6 took ENV4 and LFO4 away; Appendix O
     * makes LFO3 a window like LFO1's: its window's values in ENV4's IDs, LFO3's SHAPE and LFO4's first three
     * (P_WIN(PW_LFO3, f)), its PHASE in LFO4's last. A preset keeps LFO3's window in its val[] there (SC_VIEW values
     * hold nothing else: presets.c pre_view_put) */
    P_W5_0, P_W5_4 = P_W5_0 + 4,         /* LFO3's ZOOM, X, Y, DETAIL, MORPH (312-316) */
    P_L3RATE, P_L3SYNC, P_L3DIV, P_L3RETRIG,   /* LFO3 SETTINGS: RATE, SYNC, its division, RETRIG (317-320) */
    P_W5_5, P_W5_7 = P_W5_5 + 2,         /* LFO3's MORPH2, EDGE, FUNCTION (321-323) */
    P_W5_X,                              /* (324) a preset's LFO3 window: its last 4 bytes */
    P_L3PHASE,                           /* LFO3 SETTINGS PHASE (325) */
    NPARAM
};
/* Appendix N: ENV3 in v1's FLT ENV, LFO DEPTH, LFO DEST and ARP MODE IDs (6, 12, 13, 16). v1's sound (settings_load)
 * and version-1 presets read v1's values there before they are reset (pre_v1_rows); older presets' are reset as they
 * load (pre_n_ids, PRE_VERSION 10) */
#define P_E3A P_FENV
#define P_E3D P_LDEPTH
#define P_E3S P_LDEST
#define P_E3R P_AMODE
#define P_OLD_L3SHAPE P_W5_4            /* (Appendix N's LFO3 SHAPE: a version-10 preset's, read as it converts) */
#define SET_NG 312                       /* (Appendix N) the settings' g[]: the IDs before Appendix N (every global is
                                            one of them: par_registry_ok) */

/* Appendix K: GLO1's SCALE and ROOT, shared by slots 1-3 (globals; the slots' own are not read: pv), in v1's VOICES
 * and phase 7b's SPREAD; each DRUMS track's X (its fractal's place), in phase 7b's DECAY .. SIZE. Appendix F's
 * conversion reads those from an old preset's bytes, never from the registry */
#define P_GSCALE P_VOICES
#define P_GROOT P_SSPREAD
#define P_DX0 P_SDECAY                   /* P_DX0 .. P_DX0 + 7: KICK .. FRACTAL */
/* Appendix J: GLO4 MIDI's DRUMS channel, in Appendix F's unused FEED ID (a preset's value there is not read; global
 * now, and the settings' generation resets it: SET_GEN) */
#define P_MCHD P_FEED
/* Appendix H: FX4 DIST and FX5 COMP, in phase 7c's CHAOS IDs */
#define P_XTYPE P_CSYS                   /* DIST TYPE: FUZZ, FOLD, CRUSH (synth.h XT_*) */
#define P_XAMT P_CCHAOS                  /* AMOUNT 0..100 (0: off) */
#define P_XTONE P_CSHAPE                 /* TONE 0..100: 500 Hz .. 20 kHz after it */
#define P_XMIX P_CVIEW                   /* MIX 0..100 */
#define P_KAMT P_CLOCK                   /* COMP AMOUNT 0..100 (0: off): threshold 0 .. -30 dB, ratio 1 .. 8 */
#define P_KATK P_CSYNC                   /* ATTACK 0..100: 0.1 .. 50 ms */
#define P_KREL P_CFOLD                   /* RELEASE 0..100: 20 ms .. 1 s */
#define P_KMIX P_CDRIFT                  /* MIX 0..100 (parallel) */
#define P_REUSED_LO P_CSYS               /* the reused IDs (reset in a version-5 preset) */
/* Appendix M: GLO5 SYNC (globals), in Appendix F's layer IDs (226-228; an old preset's values there are read from
 * its bytes only, by pre_from_v4; the settings' generation resets them: SET_GEN 3) */
#define P_MCLK P_LFRAC                   /* CLOCK: CLK_INT, CLK_SEND, CLK_FOLLOW (synth.h) */
#define P_MCC P_LSTR                     /* CC: CC_OFF, CC_IN, CC_INOUT */
#define P_MPC P_LCHA                     /* PROGRAM: PC_OFF, PC_128, PC_SLOT */
enum { CC_OFF, CC_IN, CC_INOUT, CC_NMODE };
/* (Appendix Q) PROGRAM: 128 (Program Change n: slot n / 32's preset n % 32 + 1, on any channel; the old ON's value,
 * so a stored ON becomes it) or SLOT (n: preset n % 32 + 1 of the slot on that channel, as Appendix M's ON did) */
enum { PC_OFF, PC_128, PC_SLOT, PC_NMODE };
/* Appendix M.5: FX6 REVERB, in Appendix F's TUNE IDs (230-232, the last OLD ones). SEND is a preset value (an older
 * preset's is reset as it loads: PRE_VERSION 8); SIZE and TONE are globals (SET_GEN 4) */
#define P_RVSEND P_STRSEMI               /* SEND 0..100 (each slot's, after its LEVEL and PAN) */
#define P_RVSIZE P_CHASEMI               /* SIZE: the tail's T60, 3..60 tenths of a second */
#define P_RVTONE P_SEXC                  /* TONE 0..100: dark .. bright */
#define P_REUSED_HI P_CDRIFT

/* the windows' values: entries for the matrix and the footer; the values themselves live in the windows (fr_view_t) */
enum { PW_OSC, PW_LFO1, PW_LFO2, PW_ARP, PW_SEQ, PW_OSC2, PW_OSC3, PW_OSC4,
       PW_LFO3,                          /* (Appendix O; a preset keeps it in val[]: presets.c pre_view_put) */
       NPW };
enum { WF_ZOOM, WF_X, WF_Y, WF_DETAIL, WF_MORPH, WF_MORPH2, WF_EDGE, WF_FUNC, NWF };
#define P_WIN(w, f) ((w) == PW_OSC2 ? P_W2_0 + (f) : (w) == PW_OSC3 ? P_W3_0 + (f) : (w) == PW_OSC4 ? P_W4_0 + (f) \
                     : (w) == PW_LFO3 ? ((f) < 5 ? P_W5_0 + (f) : P_W5_5 + (f) - 5) : P_W0 + (w) * NWF + (f))
/* each oscillator's values (Appendix G), OSC1 .. OSC4; P_OMOD[0] is -1 (OSC1 has no MODE) */
extern const uint8_t PW_OSCN[4];         /* its window: PW_OSC, PW_OSC2, PW_OSC3, PW_OSC4 */
extern const int16_t P_OLEV[4], P_OPIT[4], P_ODET[4], P_OMOD[4];

#define LRATE_HI 200                     /* (Appendix N) an LFO's RATE: 0..200 for 0.001 .. 100 Hz, 5 decades */

/* how a value is shown */
enum { F_NUM, F_PCT, F_TIME, F_CUT, F_LFOHZ, F_DIV, F_LIST, F_MS, F_BPM, F_OCT, F_PAN, F_DEG, F_SPCT, F_SEMI, F_CENT,
       F_RING,                           /* F_RING: phase 7b STRING's DECAY, 0.1 .. 20 s (old presets' values) */
       F_STRUM,                          /* F_STRUM: OFF, else 2 .. 60 ms between strings */
       F_PERMIL,                         /* tenths of a percent: 12.3% */
       F_TURNS,                          /* CHAOS's SYNC: OFF, else every N turns */
       F_CATK, F_CREL,                   /* COMP's ATTACK, 0.1 .. 50 ms, and RELEASE, 20 ms .. 1 s (Appendix H) */
       F_TENTHS,                         /* tenths of a second: 2.5 S (Appendix M.5) */
       F_LRATE,                          /* an LFO's RATE: 0.001 .. 100 Hz, slow ones as their period (Appendix N) */
       F_LDIV };                         /* an LFO's SYNC RATE: 32 BAR .. 1/64 (Appendix S: SYN_LDIV_NAME) */
/* a DRUMS track's value (P_DTUNE0 .. P_DLAST): its kind's first, and its track */
#define P_IS_DRUM(id) (((id) >= P_DTUNE0 && (id) <= P_DLAST) || ((id) >= P_DSWP0 && (id) <= P_DLAST2))
#define P_DTRACK(id) (((id) >= P_DSWP0 ? (id) - P_DSWP0 : (id) - P_DTUNE0) % 8)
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
