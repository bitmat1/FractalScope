/* SPDX-License-Identifier: MPL-2.0 */
/* The sound engine: NSLOTS running instruments ("slots"), each with its fractal LFOs, clock-stepped arpeggiator and
 * sequencer, matrix, drive, chorus and delay. Slots 1-3 run one engine (docs/PLAN-V2.md Appendix G): FRACTAL, whose
 * voices have four identical oscillators, each a mip-mapped fractal wavetable or one of two live functions, STRING (a
 * Karplus-Strong string) and CHAOS (a Rossler attractor); then an ADSR and a state-variable filter. Slot 4 runs
 * DRUMS. The voices are a pool that plays for any slot. One clock (tempo, swing) for every slot.
 *
 * Threading: synth_render runs in the audio interrupt. The main loop writes syn_par[slot] and syn_clk (whole 32-bit
 * fields), publishes tables by swapping a pointer (syn_set_osc, syn_set_lfo), writes the patterns (syn_pat[slot]), and
 * sends note events, each naming a slot, through a single-producer ring (synth_event). The render writes syn_st[slot]
 * and syn_info for the screen. No locks. */
#pragma once
#include <stdint.h>

#define SYN_SR 44100.0f
#define NSLOTS 4                       /* running slots, one engine each; everything per slot is indexed [NSLOTS] */
/* the engines (section 8.1), and the slot each one is: fixed (Q15). Stored in presets (P_ENGINE): never renumber.
 * Since Appendix F slots 1-3 all run FRACTAL (Appendix G: STRING and CHAOS are its oscillators' functions); STRING
 * and CHAOS remain only as numbers that old presets carry */
enum { ENG_FRACTAL, ENG_STRING, ENG_CHAOS, ENG_DRUMS, ENG_N };
extern const uint8_t SYN_ENGINE[NSLOTS];  /* slot -> ENG_* */
extern const char *const SYN_ENGINE_NAME[ENG_N];
int syn_engine_live(int engine);          /* its voices are built (all four since phase 7d) */
#define SYN_VOICES 8
#define SYN_OSC 3                      /* each voice's oscillators (Appendix G: 4; v3: 3) */
/* An oscillator's table (Appendix G: 512 points for every oscillator, int16 for the pool): its mip levels, then the
 * fundamental's cos and sin parts, then its phase tag (Q16 turns, see syn_set_osc). Values x SYN_TQ (+-4 fits) */
typedef int16_t syn_tab_t;
#define SYN_TQ 8192.0f
#define SYN_TABLE 512                  /* the top level */
#define SYN_LEVELS 7                   /* 512, 256 .. 8; then the fundamental alone, as a sine */
#define SYN_MIP_SIZE 1018              /* the levels (1016 values), then the fundamental's cos and sin parts */
#define SYN_MIP_TAG SYN_MIP_SIZE       /* then the tag: uint16, turns x 65536 */
#define SYN_MIP_ALLOC (SYN_MIP_SIZE + 2)   /* a table buffer's values (even: 4-byte aligned buffers) */
#define SYN_LFO_N 256                  /* an LFO's table: int16, x SYN_LQ (Appendix O: floats before) */
#define SYN_LQ 32767.0f
#define SYN_NLFO 3                     /* (Appendix O) LFO1 .. LFO3, each a window (LFO3 had basic shapes alone) */
/* (Appendix N.6) the extra envelopes (ENV3): one (N.4 had two: ENV4 gone, the CPU meter past 100 %) */
#define SYN_EX 1
#define SYN_CHUNK 32                   /* control rate: modulation, clock and envelopes' coefficients */
#define SYN_MAX_STEPS 32
#define SYN_NDIV 11
#define SYN_NLDIV 15                     /* (Appendix S) the LFOs' SYNC divisions: 32 BAR .. 1/64 */
#define SYN_LDIV_OLD 3                   /* SYN_LDIV_NAME[i + 3] is SYN_DIV_NAME[i] (presets before version 12) */

enum { EV_NOTE_ON = 1, EV_NOTE_OFF, EV_ALL_OFF, EV_SEQ_PLAY, EV_SEQ_STOP, EV_BEND, EV_ARP_CLEAR, EV_PRESS,
       EV_REC_SKIP, EV_SEQ_ALL,          /* EV_REC_SKIP a: a step the sequencer passes once in silence (just recorded);
                                            EV_SEQ_ALL a: a mask of slots whose sequences restart together (long PLAY) */
       EV_SUS, EV_WHEEL,                 /* (Appendix M) a: the sustain pedal down (1) or up (0); the mod wheel, 0..127 */
       EV_SEQ_AT };                      /* (Appendix T) a: the bar, counted from the sequence's start, at which it
                                            plays step 1 again (a song's next entry); its steps until then are silent.
                                            EV_SEQ_PLAY b 1: a song's start: with another slot on the clock, from step
                                            1 at the clock's next bar line */
enum { LFO_PITCH, LFO_FILTER, LFO_AMP, LFO_WARP, LFO_NDEST };   /* (v1's LFO destinations: migration only) */
enum { ARP_OFF, ARP_ON, ARP_LATCH, ARP_NMODE };
/* the ARP's MODE (ARP SET K4; 0 and 1 were phase 5's TRIGGER STEP / CHANGE): the fractal picks the nearest held note
 * every step, or only when it changes; or the held notes in the usual orders */
enum { AM_FRACTAL, AM_FRACCHG, AM_UP, AM_DOWN, AM_UPDOWN, AM_CONVERGE, AM_DIVERGE, AM_RANDOM, AM_N };
enum { RS_GEN, RS_REST, RS_TIE, RS_NOTE0 };   /* a recorded step (rec_note): the fractal's note, a rest, SUSTAIN (the
                                                note before held a step longer), else a MIDI note (>= RS_NOTE0) */
#define SYN_HELD 16                    /* the ARP's pool: notes held at once */
enum { KEYS_TRANSPOSE, KEYS_PLAY, KEYS_NMODE };
enum { FT_LOW, FT_HIGH, FT_BAND, FT_NOTCH, FT_PEAK, FT_LOW24, FT_N };
enum { CHO_CHORUS, CHO_FLANGER };
/* (v3) FX CHAIN's effects (params.h P_FX1 ..; stored by number, so new ones go at the end). FILTER is the voices' own
 * (per note) and runs first; REVERB (v3.1) is the slot's own */
enum { FX_NONE, FX_DIST, FX_COMP, FX_CHORUS, FX_DELAY, FX_FILTER, FX_REVERB, FX_N };
enum { XT_FUZZ, XT_FOLD, XT_CRUSH, XT_N };   /* DIST's TYPE (Appendix H) */
/* the speaker's output (GLO3 SPEAKER, Appendix H): both channels as they are, their mix on both, or the mix on L and
 * its inverse on R (a speaker wired across L and R hears L - R) */
enum { SPK_STEREO, SPK_MONO, SPK_MONO_INV, SPK_N };
enum { RT_FREE, RT_NOTE, RT_FIRST };
/* LFO3's and LFO4's SHAPE (Appendix N): stored, never renumber (Appendix O: an older preset's LFO3 SHAPE, read
 * once as it is converted to LFO3's window) */
enum { LS_SINE, LS_TRI, LS_SAW, LS_RAMP, LS_SQUARE, LS_SH, LS_CHAOS, LS_N };
/* an oscillator's MODE (Appendix G): MIX into the voice, or act on the oscillator before it (OSC n on OSC n-1, its
 * LEVEL the depth): RING it, bend its phase (PM), or FEED into it (a table: its frequency; STRING: into the loop;
 * CHAOS: forcing the orbit). OSC1's is always MIX */
enum { OM_MIX, OM_RING, OM_PM, OM_FEED, OM_N };
/* what an oscillator plays (the render's: from its window's function) */
enum { OK_TABLE, OK_STRING, OK_CHAOS };
/* the strum (ARP STRUM): the stroke's direction (DOWN: low note first), and the SEQ's chord on each note */
enum { STK_DOWN, STK_UP, STK_ALT, STK_FRACTAL, STK_N };
enum { CHD_NOTE, CHD_TRIAD, CHD_SEVENTH, CHD_POWER, CHD_N };
/* DRUMS (docs/PLAN-V2.md section 8.6): its 8 tracks, a voice each. Stored by number in presets: never renumber */
#define SYN_TRACKS 8
enum { TR_KICK, TR_SNARE, TR_CLAP, TR_CHAT, TR_OHAT, TR_TOM, TR_PERC, TR_FRACT };
extern const char *const SYN_TRACK_NAME[SYN_TRACKS];
extern const uint8_t SYN_TRACK_GM[SYN_TRACKS];   /* each track's General MIDI drum note (MIDI in and out) */
/* a track's FUNCTION (Appendix K): its steps, even hits, or a fractal function's (DF_FRAC0 + WEIERSTRASS .. NOISE,
 * fractal.h's order) with the track's own ZOOM and X. (Before Appendix K: 1 GROOVE, the SEQ window's; 2 EUCLID) */
enum { DF_RECORD, DF_EUCLID, DF_FRAC0, DF_N = DF_FRAC0 + 14 };
extern const char *const SYN_DFUNC_NAME[DF_N];
extern const char *const SYN_CSYS_NAME[4];        /* (phase 7c's CHAOS SYSTEM: old presets' values only) */
/* the matrix's sources (docs/PLAN-V2.md section 7.2; the same numbers as presets.h MS_*) */
enum { SM_OFF, SM_ENV1, SM_ENV2, SM_LFO1, SM_LFO2, SM_ARP, SM_SEQ1, SM_SEQ2, SM_VEL, SM_KEY, SM_PRESS, SM_RAND,
       SM_WHEEL,                         /* (Appendix M: the mod wheel) */
       SM_LFO3, SM_MOD1, SM_ENV3, SM_MOD2,   /* (Appendix N; v3: the macros MOD1 and MOD2 where LFO4 and ENV4 were) */
       SM_MOD3, SM_MOD4,                 /* (v3) HOME4 MACROS' knobs, 0..1 (syn_par_t macro) */
       SYN_NSRC };
/* the destinations the render works out (the main loop does the rest: lists, steps, the windows). V: each voice,
 * every chunk; S: each slot, every chunk (a per-voice source: the slot's newest voice) */
enum { MD_NONE,
       MD_PITCH, MD_AMP, MD_WARP, MD_CUT, MD_RES, MD_ATK, MD_DEC, MD_SUS, MD_REL,   /* V */
       MD_E2A, MD_E2D, MD_E2S, MD_E2R, MD_GLIDE,
       MD_OLEV0, MD_OPIT0 = MD_OLEV0 + SYN_OSC,                                  /* each oscillator's LEVEL, PITCH */
       MD_S0 = MD_OPIT0 + SYN_OSC,                                               /* S from here */
       MD_LEVEL = MD_S0, MD_PAN, MD_DRIVE, MD_DTIME, MD_DFB, MD_DMIX, MD_CRATE, MD_CDEPTH, MD_CMIX,
       MD_L1RATE, MD_L2RATE, MD_L1PH, MD_L2PH, MD_AGATE, MD_SGATE,
       MD_RVSEND,                                                                /* (Appendix M.5) */
       MD_L3RATE, MD_L3PH,                                                       /* (Appendix O) */
       MD_DTUNE0, MD_DDEC0 = MD_DTUNE0 + SYN_TRACKS, MD_DTONE0 = MD_DDEC0 + SYN_TRACKS,   /* DRUMS' tracks (S) */
       MD_DLEV0 = MD_DTONE0 + SYN_TRACKS, MD_DLAST = MD_DLEV0 + SYN_TRACKS - 1,
       MD_DEPTH0,                                                                /* a row's depth: + its row */
       MD_N = MD_DEPTH0 + 8 };
#define SYN_ROWS 16                     /* (Appendix N: 8 before) */
#define SYN_DROWS 8                     /* the rows whose depth is a destination (MD_DEPTH0 ..): the first 8 */

extern const char *const SYN_DIV_NAME[SYN_NDIV];
extern const float SYN_DIV_BEATS[SYN_NDIV];
extern const char *const SYN_LDIV_NAME[SYN_NLDIV];
extern const float SYN_LDIV_BEATS[SYN_NLDIV];
extern const char *const SYN_LFO_DEST_NAME[LFO_NDEST];
extern const char *const SYN_ARP_MODE_NAME[ARP_NMODE];
extern const char *const SYN_KEYS_NAME[KEYS_NMODE];
extern const char *const SYN_ARP_ORDER_NAME[AM_N];
extern const char *const SYN_OM_NAME[OM_N];
extern const char *const SYN_STROKE_NAME[STK_N];
extern const char *const SYN_CHORD_NAME[CHD_N];

typedef struct {                       /* the clock every slot shares (main loop -> render) */
    float bpm, swing;                  /* 30..300, 0..0.5 (0.5: the long step is 75 %) */
    int32_t mode;                      /* (Appendix M) CLK_*: GLO5 CLOCK */
} syn_clock_t;
/* (Appendix M) GLO5 CLOCK: as now; MIDI clock sent (syn_clock_out); another device's followed (synth_clock_in) */
enum { CLK_INT, CLK_SEND, CLK_FOLLOW, CLK_N };
enum { CI_TICK, CI_START, CI_CONT, CI_STOP, CI_SPP };   /* synth_clock_in: what came in */
enum { CO_TICK, CO_START, CO_STOP };   /* syn_clock_out: what to send */
typedef struct {                       /* the followed clock (render -> screen) */
    float bpm;                         /* measured from the ticks (0: none yet) */
    int32_t alive, running;            /* ticks came in the last 0.5 s; Start (or Continue) without Stop since */
} syn_ext_t;

typedef struct {                       /* a matrix row: src x depth x unit, added to dst (in the destination's units:
                                          semitones, octaves, a level...) */
    int32_t src, dst;                  /* SM_*, MD_* */
    float depth, unit;                 /* -1..1; the destination's change at depth 1 */
} syn_row_t;

typedef struct {                       /* an oscillator (Appendix G): main loop -> render */
    int32_t kind;                      /* OK_*: its window's function, a table or a live one */
    uint32_t noise;                    /* a table: NOISE's random values a period (0: the table) */
    float level;                       /* 0..1: in the mix, or (MODE not MIX) the depth on the oscillator before */
    float semi;                        /* its pitch from the note's, semitones (PITCH + DETUNE) */
    int32_t mode;                      /* OM_* (OSC1: MIX) */
    float p[4];                        /* STRING: DECAY s, DAMP 0..1, POSITION 0.02..0.5 turns, PLUCK 0..1 (bright);
                                          CHAOS: CHAOS 0..1, SHAPE 0..1 (x .. z), SEED 0..1, TEXTURE 0..1 */
    float drive;                       /* a live function: its gain into EDGE (1: none) */
    int32_t edge;                      /* fractal.h FR_FOLD, FR_CLIP, FR_WRAP */
} syn_osc_t;

typedef struct {                       /* one slot's sound: written by the main loop, read once per chunk by the render */
    float atk, dec, sus, rel;          /* ENV1: seconds, seconds, level 0..1, seconds */
    float e2atk, e2dec, e2sus, e2rel;  /* ENV2 (a matrix source) */
    float cutoff, reso, keytrack;      /* Hz, 0..1, 0..1 */
    int32_t ftype;                     /* FT_* */
    float drive;                       /* 0..1 (1 + 7 d^2 times; 0: none) */
    int32_t dist_type;                 /* DIST (Appendix H): XT_* */
    float dist_amt, dist_tone, dist_mix;   /* 0..1 (0: off), 0..1 (500 Hz .. 20 kHz after it), 0..1 */
    float comp_amt, comp_atk, comp_rel, comp_mix;   /* COMP: 0..1 (0: off), seconds, seconds, 0..1 */
    float dly_time, dly_fb, dly_mix;   /* seconds, 0..0.95, 0..1 */
    int32_t cho_type;
    float cho_rate, cho_depth, cho_mix;   /* Hz, 0..1, 0..1 */
    /* LFO1 .. LFO3 (Appendix O: LFO3 a window too) */
    float lfo_hz[SYN_NLFO], lfo_phase[SYN_NLFO];   /* free rate; the start phase (turns) */
    float macro[4];                    /* (v3) HOME4 MACROS: MOD1-MOD4, 0..1 */
    int32_t lfo_sync[SYN_NLFO], lfo_div[SYN_NLFO], lfo_retrig[SYN_NLFO];
    int32_t lfo_on[SYN_NLFO];          /* (Appendix N.7) a matrix row reads it (else off) */
    int32_t lfo_cha[SYN_NLFO];         /* (Appendix J) the LFO's window is CHAOS: a Lorenz attractor, not the table */
    float lfo_rho[SYN_NLFO], lfo_shape[SYN_NLFO], lfo_seed[SYN_NLFO];   /* its rho (25..55: MORPH), x to z (0..1:
                                                                           MORPH2), SEED (X) */
    float lfo_drive[SYN_NLFO];         /* DRIVE (Y): its gain, 1..5, clipped to -1..1 after */
    /* (Appendix N) ENV3, per voice like ENV2 */
    float ex_atk[SYN_EX], ex_dec[SYN_EX], ex_sus[SYN_EX], ex_rel[SYN_EX];   /* seconds, seconds, 0..1, seconds */
    int32_t ex_on[SYN_EX];             /* a matrix row reads it (else not worked out: the CPU) */
    int32_t arp_mode, arp_div, arp_order, arp_steps;   /* arp_order: AM_* */
    float arp_gate;                    /* 0.05..1 of a step */
    int32_t seq_steps, seq_div, seq_keys;
    float seq_gate;
    int32_t seq_on;                    /* the sequencer plays while the transport runs (off: it steps silently) */
    int32_t rec_live;                  /* recording in real time: keys play (never transpose) */
    int32_t flt_on, dly_on, cho_on, env2_on, latch;
    uint8_t fx_order[4];               /* (v3) FX CHAIN: the effects that run, in order (params.h FX_*; FX_NONE: none) */
    int32_t scale, root;               /* root 0..11 (C..B) */
    int32_t voices;                    /* 1..SYN_VOICES */
    float bend_range;                  /* semitones */
    float level, pan, glide;           /* gain (1 = unity), -1..1, seconds (0: off) */
    float rv_mix;                      /* (v3.1) the slot's REVERB: its DRY/WET, 0..1 */
    float rv_size, rv_damp;            /* ... its tail's T60 (seconds, 0.2 .. 6) and its combs' damping (0.05 bright
                                          .. 0.6 dark) */
    int32_t rv_on;                     /* ... in the FX CHAIN and on */
    syn_osc_t osc[SYN_OSC];
    int32_t mtx_on;
    syn_row_t row[SYN_ROWS];
    /* the strum (phase 7b; ARP STRUM since Appendix G) */
    float str_strum;                   /* seconds from one note to the next (0: off): each ARP step strums the held
                                          notes, each SEQ note its chord */
    int32_t str_stroke, str_chord;     /* STK_*: which way; CHD_*: the SEQ's chord on its note */
    int32_t str_ring;                  /* 1: strummed notes ring on until the next stroke (no gate) */
    /* DRUMS (docs/PLAN-V2.md section 8.6), each track */
    float dr_tune[SYN_TRACKS];         /* semitones from the track's own pitch */
    float dr_dec[SYN_TRACKS], dr_tone[SYN_TRACKS];   /* 0..1: the decay (each track its own span), its character */
    float dr_lev[SYN_TRACKS], dr_pan[SYN_TRACKS], dr_drive[SYN_TRACKS];   /* 0..1; -1..1; 0..1 */
    /* (Appendix F) SHAPE and COLOR, as the knobs have them (bytes: RAM): SWEEP, BEND -50..50 (0: as before), SNAP
     * 0..100, NOISE -50..50, ATTACK 0..100 (0..50 ms), VELO 0..100 (velocity's share of the level) */
    int8_t dr_swp[SYN_TRACKS], dr_bend[SYN_TRACKS], dr_snap[SYN_TRACKS];
    int8_t dr_nois[SYN_TRACKS], dr_atk[SYN_TRACKS], dr_vel[SYN_TRACKS];
} syn_params_t;

typedef struct {                       /* the generated parts' patterns (main loop -> render) */
    float arp_v[SYN_MAX_STEPS];        /* the ARP window at each step, -1..1 */
    float seq_v[SYN_MAX_STEPS];        /* the SEQ window at each step, -1..1 (the matrix's SEQ1) */
    int8_t seq_deg[SYN_MAX_STEPS];     /* scale degrees from the root */
    uint8_t seq_gate[SYN_MAX_STEPS], seq_vel[SYN_MAX_STEPS];
    uint8_t rec_note[SYN_MAX_STEPS];   /* the recorded overlay: RS_GEN, RS_REST, else the MIDI note that plays */
    uint8_t rec_vel[SYN_MAX_STEPS];
} syn_pattern_t;

typedef struct {                       /* one slot, render -> screen */
    int32_t arp_step, seq_step;        /* -1: not stepping */
    float lfo_phase[SYN_NLFO], lfo_val[SYN_NLFO];
    int32_t seq_playing, arp_held, transpose;
    uint8_t held[SYN_HELD];            /* the ARP's pool, low to high (arp_held of them) */
    int32_t arp_note;                  /* the note the ARP played last (-1: none) */
    uint32_t arp_pos;                  /* the order modes: notes played since the ARP started */
    float seq_held;                    /* the SEQ note last started: its gate in steps (SUSTAIN lengthens it) */
    float seq_pos;                     /* how far into its step the sequencer is, 0..1 */
    int32_t last_note;
    uint32_t notes[4];                 /* the slot's sounding notes, one bit per MIDI note */
    float src[SYN_NSRC];               /* the matrix's sources now (per-voice ones: the newest voice) */
    float depth[SYN_ROWS];             /* each row's depth now (rows modulate rows) */
    float comp_gain;                   /* COMP's gain now (1: none; the FX5 page's meter) */
    float out_pk;                      /* (Appendix O) the slot's output peak since the screen took it (after LEVEL
                                          and PAN, about full scale at 1: GLO2's meters); the screen sets it to 0 */
    int32_t song_tk;                   /* (Appendix T) the clock's 1/24 beats since the sequence started from step 1
                                          (below 0: it waits for a bar line); 0 when it isn't playing */
    uint32_t song_gen;                 /* counts the sequence's starts from step 1 (PLAY, long PLAY, a MIDI Start or
                                          Continue): a song begins again from where song_tk says */
} syn_status_t;

/* DRUMS: the pattern (main loop -> render; single bytes): 0 off, 1 a hit, 2 an accent */
extern uint8_t syn_drum[SYN_TRACKS][SYN_MAX_STEPS];
typedef struct {                       /* render -> screen */
    float lvl[SYN_TRACKS];             /* each track's level now (its envelope) */
    uint32_t hits[SYN_TRACKS];         /* hits since the start */
} syn_dstat_t;
extern volatile syn_dstat_t syn_dst;

typedef struct {                       /* the whole engine, render -> screen */
    uint32_t voices_on, overloads;
} syn_info_t;

/* (Appendix W) what the last block did, counted by synth_render (zeroed as it starts) and read by app_render right
 * after it (the same interrupt): the worst block's readout on GLO3. Oscillator counts are chunks; a block has
 * APP_BLOCK / SYN_CHUNK of them, so count / 8 is how many oscillators of that kind ran */
typedef struct {
    uint16_t notes;                    /* note-ons and drum hits handled */
    uint16_t voices;                   /* voices sounding at its end */
    uint16_t tab, fade, slow;          /* table oscillators: tab_chunk, tab_chunk fading from the last table, the
                                          per-sample path (PM, FEED, WARP, NOISE, the top mip levels) */
    uint16_t str, cha, drum;           /* STRING and CHAOS oscillators, drum tracks */
    uint16_t slots, rev;               /* slots through slot_out (their effects), reverb chunks */
} syn_blk_t;
extern syn_blk_t syn_blk;
/* (Appendix W) where the block's time went: plat_ticks24's ticks of each part of synth_render, summed over the
 * block's chunks (zeroed as it starts; app_render reads them after it) */
enum { SYN_PR_START, SYN_PR_CTRL, SYN_PR_VOICES, SYN_PR_DRUMS, SYN_PR_FX1, SYN_PR_FX2, SYN_PR_FX3, SYN_PR_FX4,
       SYN_PR_REV, SYN_PR_OUT, SYN_PR_N };
extern uint32_t syn_prof[SYN_PR_N];

extern syn_clock_t syn_clk;
extern volatile syn_ext_t syn_ext;
extern volatile int32_t syn_speaker;   /* SPK_*: the main loop's (SPK_STEREO while headphones are in) */
extern syn_params_t syn_par[NSLOTS];
extern syn_pattern_t syn_pat[NSLOTS];
extern volatile syn_status_t syn_st[NSLOTS];
extern volatile syn_info_t syn_info;

#define SYN_DLY_N 16384u               /* slot 1's delay line: int16 at 22.05 kHz, 743 ms */
#define SYN_DLY_MAX 0.737f             /* seconds */
#define SYN_DLY_N2 8192u               /* slots 2..4's lines: 371 ms (section 10: the pool) */
#define SYN_DLY_MAX2 0.368f
#define SYN_DLY_TOTAL (SYN_DLY_N + (NSLOTS - 1u) * SYN_DLY_N2)
float syn_dly_max(int slot);           /* the slot's longest delay, seconds */
/* (v3.1) REVERB, a slot's own (in its FX CHAIN): Freeverb's network (four damped combs, two allpasses a side) at
 * 22.05 kHz on the slot's sound, half the shared one's lines (v3) */
#define SYN_RV_SLOT 1900u              /* a slot's lines: 16-bit floats (synth.c rv_q; 401 + 389 + 373 + 353 combs;
                                          139 + 83, 109 + 53) */
#define SYN_RV_N (NSLOTS * SYN_RV_SLOT)
void syn_set_reverb(int16_t *buf);     /* SYN_RV_N int16 (the pool), before the audio starts */
#define SYN_CHO_N 1024u                /* a slot's chorus line: float at 44.1 kHz, 23 ms */
#define SYN_STR_N 256u                 /* a string's line (int16): one period at 1, 1/2, 1/4 or 1/8 of the rate, so
                                          down to 21 Hz (a low string runs at a lower rate: section G.3) */
#define SYN_STR_LINES (SYN_VOICES * SYN_OSC)   /* a line for each voice's each oscillator */
#define SYN_STRUM_N 6                  /* a strum's notes waiting at once */
#define SYN_EXC_N 256u                 /* the EXCITE window's table (syn_set_exc) */
/* delay_buf: SYN_DLY_TOTAL int16 (slot 1's line, then the others'); cho_buf: NSLOTS lines of SYN_CHO_N floats;
 * str_buf: SYN_STR_LINES lines of SYN_STR_N int16 (voice v's oscillator k: line v x SYN_OSC + k) */
void synth_init(int16_t *delay_buf, float *cho_buf, int16_t *str_buf);
void synth_defaults(syn_params_t *p);
void synth_render(int32_t *lr, uint32_t n, float gain);   /* gain: full scale of the 24-bit output */
/* main loop only; 0 = the ring was full. type < 64, slot < NSLOTS, a 16 bits, b 8 bits */
int synth_event(int slot, uint32_t type, int32_t a, int32_t b);
void synth_event_now(int slot, uint32_t type, int32_t a, int32_t b);   /* from the render's own context (MIDI in) */
#define SYN_NO_ECHO 0x80                                   /* in b of a note on: not sent to MIDI out (it came in) */
void synth_panic(void);
void synth_shed(void);                                    /* the render ran late: one voice goes, fast */
/* a finished table set (SYN_MIP_ALLOC values), or 0. A swap is crossfaded in every voice over most of the time
 * between swaps (2.9 to 46 ms). The tag at mip[SYN_MIP_TAG] says how the table lies against the last: a table whose
 * content is the last one's moved by s turns (new(p) = old(p + s), the window slid) carries the last tag + s, and
 * the fade then glides the reading phase across s, so a moving window moves smoothly. A table the render may still
 * read (syn_osc_uses) is never written */
void syn_set_osc(int slot, int osc, const syn_tab_t *mip);   /* osc: 0 .. SYN_OSC - 1 */
void syn_osc_settle(void);             /* before the audio starts (app_init) only: each published table playing */
int syn_osc_uses(int slot, int osc, const syn_tab_t *mip);   /* 1: published, playing, or fading out */
void syn_set_lfo(int slot, int which, const int16_t *tab);   /* LFO1 .. LFO3 (0..2): SYN_LFO_N values x SYN_LQ, or 0 */
void syn_set_exc(int slot, const float *tab);  /* DRUMS' GROOVE (its FRACTAL track's tone): SYN_EXC_N floats, no DC,
                                                  or 0 */
/* the mip-map: src (SYN_TABLE samples, any DC; used as scratch) into dst (SYN_MIP_ALLOC), the DC taken off */
void syn_build_mip(syn_tab_t *dst, float *src, float dc);
static inline void syn_mip_tag_set(syn_tab_t *mip, float turns)   /* the tag (turns, 0..1) */
{
    mip[SYN_MIP_TAG] = (syn_tab_t)(int32_t)((uint32_t)(int32_t)(turns * 65536.0f) & 0xFFFFu);
}
static inline float syn_mip_tag(const syn_tab_t *mip) { return (float)(uint16_t)mip[SYN_MIP_TAG] * (1.0f / 65536.0f); }
extern void (*syn_midi_out)(int slot, int on, int note, int vel);   /* called from the render for every note it plays */
/* (Appendix M) MIDI clock. In: from the render's own context (MIDI in, before synth_render), with the message's time
 * in plat_ticks24's units (CI_SPP: v, the Song Position in 16ths). Out (CLK_SEND): called from synth_render for each
 * tick, Start and Stop, at that many samples into the block being rendered */
void synth_clock_in(int what, uint32_t t24, int32_t v);
extern void (*syn_clock_out)(int what, float at);
