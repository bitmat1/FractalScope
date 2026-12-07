/* SPDX-License-Identifier: MPL-2.0 */
/* The sound engine: NSLOTS running instruments ("slots"), each its own engine (docs/PLAN-V2.md section 8: FRACTAL,
 * STRING, CHAOS, DRUMS), with its fractal LFOs, clock-stepped arpeggiator and sequencer, matrix, drive, chorus and
 * delay. FRACTAL's voices (each a mip-mapped fractal wavetable, an ADSR and a state-variable filter) are a pool that
 * plays for the FRACTAL slot. One clock (tempo, swing) for every slot.
 *
 * Threading: synth_render runs in the audio interrupt. The main loop writes syn_par[slot] and syn_clk (whole 32-bit
 * fields), publishes tables by swapping a pointer (syn_set_osc, syn_set_lfo), writes the patterns (syn_pat[slot]), and
 * sends note events, each naming a slot, through a single-producer ring (synth_event). The render writes syn_st[slot]
 * and syn_info for the screen. No locks. */
#pragma once
#include <stdint.h>

#define SYN_SR 44100.0f
#define NSLOTS 4                       /* running slots, one engine each; everything per slot is indexed [NSLOTS] */
/* the engines (section 8.1), and the slot each one is: fixed (Q15). Stored in presets (P_ENGINE): never renumber */
enum { ENG_FRACTAL, ENG_STRING, ENG_CHAOS, ENG_DRUMS, ENG_N };
extern const uint8_t SYN_ENGINE[NSLOTS];  /* slot -> ENG_* */
extern const char *const SYN_ENGINE_NAME[ENG_N];
int syn_engine_live(int engine);          /* its voices are built (phase 7a: FRACTAL; the others are silent stubs) */
#define SYN_VOICES 8
#define SYN_TABLE 1024                 /* the oscillator table's top level */
#define SYN_LEVELS 8                   /* 1024, 512 .. 8; then the fundamental alone, as a sine */
#define SYN_MIP_SIZE 2042              /* the levels (2040 floats), then the fundamental's cos and sin parts */
#define SYN_MIP_TAG SYN_MIP_SIZE       /* then the table's phase tag: turns, 0..1 (see syn_set_osc) */
#define SYN_MIP_ALLOC (SYN_MIP_SIZE + 2)   /* a table buffer's floats */
#define SYN_LFO_N 256
#define SYN_CHUNK 32                   /* control rate: modulation, clock and envelopes' coefficients */
#define SYN_MAX_STEPS 32
#define SYN_NDIV 11

enum { EV_NOTE_ON = 1, EV_NOTE_OFF, EV_ALL_OFF, EV_SEQ_PLAY, EV_SEQ_STOP, EV_BEND, EV_ARP_CLEAR, EV_PRESS,
       EV_REC_SKIP };                    /* EV_REC_SKIP a: a step the sequencer passes once in silence (just recorded) */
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
enum { RT_FREE, RT_NOTE, RT_FIRST };
enum { OM_MIX, OM_RING, OM_PM, OM_N };   /* OSC2 with OSC1: crossfaded, ring (OSC1 x OSC2), OSC2 bends OSC1's phase */
/* the matrix's sources (docs/PLAN-V2.md section 7.2; the same numbers as presets.h MS_*) */
enum { SM_OFF, SM_ENV1, SM_ENV2, SM_LFO1, SM_LFO2, SM_ARP, SM_SEQ1, SM_SEQ2, SM_VEL, SM_KEY, SM_PRESS, SM_RAND,
       SYN_NSRC };
/* the destinations the render works out (the main loop does the rest: lists, steps, the windows). V: each voice,
 * every chunk; S: each slot, every chunk (a per-voice source: the slot's newest voice) */
enum { MD_NONE,
       MD_PITCH, MD_AMP, MD_WARP, MD_CUT, MD_RES, MD_ATK, MD_DEC, MD_SUS, MD_REL,   /* V */
       MD_E2A, MD_E2D, MD_E2S, MD_E2R, MD_GLIDE, MD_MIX, MD_PITCH2,
       MD_S0,                                                                    /* S from here */
       MD_LEVEL = MD_S0, MD_PAN, MD_DRIVE, MD_DTIME, MD_DFB, MD_DMIX, MD_CRATE, MD_CDEPTH, MD_CMIX,
       MD_L1RATE, MD_L2RATE, MD_L1PH, MD_L2PH, MD_AGATE, MD_SGATE,
       MD_DEPTH0,                                                                /* a row's depth: + its row */
       MD_N = MD_DEPTH0 + 8 };
#define SYN_ROWS 8

extern const char *const SYN_DIV_NAME[SYN_NDIV];
extern const float SYN_DIV_BEATS[SYN_NDIV];
extern const char *const SYN_LFO_DEST_NAME[LFO_NDEST];
extern const char *const SYN_ARP_MODE_NAME[ARP_NMODE];
extern const char *const SYN_KEYS_NAME[KEYS_NMODE];
extern const char *const SYN_ARP_ORDER_NAME[AM_N];
extern const char *const SYN_OM_NAME[OM_N];

typedef struct {                       /* the clock every slot shares (main loop -> render) */
    float bpm, swing;                  /* 30..300, 0..0.5 (0.5: the long step is 75 %) */
} syn_clock_t;

typedef struct {                       /* a matrix row: src x depth x unit, added to dst (in the destination's units:
                                          semitones, octaves, a level...) */
    int32_t src, dst;                  /* SM_*, MD_* */
    float depth, unit;                 /* -1..1; the destination's change at depth 1 */
} syn_row_t;

typedef struct {                       /* one slot's sound: written by the main loop, read once per chunk by the render */
    float atk, dec, sus, rel;          /* ENV1: seconds, seconds, level 0..1, seconds */
    float e2atk, e2dec, e2sus, e2rel;  /* ENV2 (a matrix source) */
    float cutoff, reso, keytrack;      /* Hz, 0..1, 0..1 */
    int32_t ftype;                     /* FT_* */
    float drive;                       /* 0..1 (1 + 7 d^2 times) */
    float dly_time, dly_fb, dly_mix;   /* seconds, 0..0.95, 0..1 */
    int32_t cho_type;
    float cho_rate, cho_depth, cho_mix;   /* Hz, 0..1, 0..1 */
    float lfo_hz[2], lfo_phase[2];     /* free rate; the start phase (turns) */
    int32_t lfo_sync[2], lfo_div[2], lfo_retrig[2], lfo_on[2];
    int32_t arp_mode, arp_div, arp_order, arp_steps;   /* arp_order: AM_* */
    float arp_gate;                    /* 0.05..1 of a step */
    int32_t seq_steps, seq_div, seq_keys;
    float seq_gate;
    int32_t seq_on;                    /* the sequencer plays while the transport runs (off: it steps silently) */
    int32_t rec_live;                  /* recording in real time: keys play (never transpose) */
    int32_t flt_on, dly_on, cho_on, env2_on, latch;
    int32_t scale, root;               /* root 0..11 (C..B) */
    int32_t voices;                    /* 1..SYN_VOICES */
    float bend_range;                  /* semitones */
    float level, pan, glide;           /* gain (1 = unity), -1..1, seconds (0: off) */
    uint32_t osc_noise[2];             /* each oscillator: NOISE's random values a period (0: its table) */
    float osc_mix;                     /* OSC2's share, 0..1 (0: OSC1 alone, OSC2 not run) */
    int32_t osc_mode;                  /* OM_* */
    float osc2_semi;                   /* OSC2's pitch from OSC1's, semitones (PITCH + DETUNE) */
    int32_t mtx_on;
    syn_row_t row[SYN_ROWS];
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
    float lfo_phase[2], lfo_val[2];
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
} syn_status_t;

typedef struct {                       /* the whole engine, render -> screen */
    uint32_t voices_on, overloads;
} syn_info_t;

extern syn_clock_t syn_clk;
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
#define SYN_CHO_N 1024u                /* a slot's chorus line: float at 44.1 kHz, 23 ms */
/* delay_buf: SYN_DLY_TOTAL int16 (slot 1's line, then the others'); cho_buf: NSLOTS lines of SYN_CHO_N floats */
void synth_init(int16_t *delay_buf, float *cho_buf);
void synth_defaults(syn_params_t *p);
void synth_render(int32_t *lr, uint32_t n, float gain);   /* gain: full scale of the 24-bit output */
/* main loop only; 0 = the ring was full. type < 64, slot < NSLOTS, a 16 bits, b 8 bits */
int synth_event(int slot, uint32_t type, int32_t a, int32_t b);
void synth_event_now(int slot, uint32_t type, int32_t a, int32_t b);   /* from the render's own context (MIDI in) */
#define SYN_NO_ECHO 0x80                                   /* in b of a note on: not sent to MIDI out (it came in) */
void synth_panic(void);
void synth_shed(void);                                    /* the render ran late: one voice goes, fast */
/* a finished table set (SYN_MIP_ALLOC floats), or 0. A swap is crossfaded in every voice over most of the time
 * between swaps (2.9 to 46 ms). The tag at mip[SYN_MIP_TAG] says how the table lies against the last: a table whose
 * content is the last one's moved by s turns (new(p) = old(p + s), the window slid) carries the last tag + s, and
 * the fade then glides the reading phase across s, so a moving window moves smoothly. A table the render may still
 * read (syn_osc_uses) is never written */
void syn_set_osc(int slot, int osc, const float *mip);    /* osc: 0 OSC1, 1 OSC2 */
int syn_osc_uses(int slot, int osc, const float *mip);    /* 1: published, playing, or fading out */
void syn_set_lfo(int slot, int which, const float *tab);  /* LFO1 (0) or LFO2 (1): SYN_LFO_N floats, or 0 */
/* the mip-map: src (SYN_TABLE samples, any DC) into dst (SYN_MIP_SIZE), the DC taken off */
void syn_build_mip(float *dst, const float *src, float dc);
extern void (*syn_midi_out)(int slot, int on, int note, int vel);   /* called from the render for every note it plays */
