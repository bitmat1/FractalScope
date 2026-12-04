/* SPDX-License-Identifier: MPL-2.0 */
/* The sound engine: 8 voices reading a mip-mapped fractal wavetable, an ADSR and a state-variable low-pass each, a
 * fractal LFO, the clock that steps the fractal arpeggiator and sequencer, drive and a delay.
 *
 * Threading: synth_render runs in the audio interrupt. The main loop writes syn_par (whole 32-bit fields), publishes
 * tables by swapping a pointer (syn_set_osc, syn_set_lfo), writes the pattern (syn_pat), and sends note events through
 * a single-producer ring (syn_event). The render writes syn_st for the screen. No locks. */
#pragma once
#include <stdint.h>

#define SYN_SR 44100.0f
#define SYN_VOICES 8
#define SYN_TABLE 1024                 /* the oscillator table's top level */
#define SYN_LEVELS 8                   /* 1024, 512 .. 8; then the fundamental alone, as a sine */
#define SYN_MIP_SIZE 2042              /* the levels (2040 floats), then the fundamental's cos and sin parts */
#define SYN_LFO_N 256
#define SYN_CHUNK 32                   /* control rate: modulation, clock and envelopes' coefficients */
#define SYN_MAX_STEPS 32
#define SYN_NDIV 11

enum { EV_NOTE_ON = 1, EV_NOTE_OFF, EV_ALL_OFF, EV_SEQ_PLAY, EV_SEQ_STOP, EV_BEND, EV_ARP_CLEAR };
enum { LFO_PITCH, LFO_FILTER, LFO_AMP, LFO_WARP, LFO_NDEST };
enum { ARP_OFF, ARP_ON, ARP_LATCH, ARP_NMODE };
enum { KEYS_TRANSPOSE, KEYS_PLAY, KEYS_NMODE };

extern const char *const SYN_DIV_NAME[SYN_NDIV];
extern const float SYN_DIV_BEATS[SYN_NDIV];
extern const char *const SYN_LFO_DEST_NAME[LFO_NDEST];
extern const char *const SYN_ARP_MODE_NAME[ARP_NMODE];
extern const char *const SYN_KEYS_NAME[KEYS_NMODE];

typedef struct {                       /* written by the main loop, read once per chunk by the render */
    float atk, dec, sus, rel;          /* seconds, seconds, level 0..1, seconds */
    float cutoff, reso, fenv, keytrack;   /* Hz, 0..1, octaves at full envelope, 0..1 */
    float drive;                       /* 1..8 */
    float dly_time, dly_fb, dly_mix;   /* seconds, 0..0.95, 0..1 */
    float lfo_hz, lfo_depth;           /* free rate, 0..1 */
    int32_t lfo_sync, lfo_div, lfo_dest;
    float bpm, swing;                  /* 30..300, 0..0.5 (0.5: the long step is 75 %) */
    int32_t arp_mode, arp_div, arp_oct, arp_steps;
    float arp_gate;                    /* 0.05..1 of a step */
    int32_t seq_steps, seq_div, seq_keys;
    float seq_gate;
    int32_t scale, root;               /* root 0..11 (C..B) */
    int32_t voices;                    /* 1..SYN_VOICES */
    float bend_range;                  /* semitones */
} syn_params_t;

typedef struct {                       /* the generated parts' patterns (main loop -> render) */
    float arp_v[SYN_MAX_STEPS];        /* the ARP window at each step, -1..1 */
    int8_t seq_deg[SYN_MAX_STEPS];     /* scale degrees from the root */
    uint8_t seq_gate[SYN_MAX_STEPS], seq_vel[SYN_MAX_STEPS];
} syn_pattern_t;

typedef struct {                       /* render -> screen */
    int32_t arp_step, seq_step;        /* -1: not stepping */
    float lfo_phase, lfo_val;
    int32_t seq_playing, arp_held, transpose;
    int32_t last_note;
    uint32_t notes[4];                 /* the sounding notes, one bit per MIDI note */
    uint32_t voices_on, overloads;
} syn_status_t;

extern syn_params_t syn_par;
extern syn_pattern_t syn_pat;
extern volatile syn_status_t syn_st;

void synth_init(float *delay_buf, uint32_t delay_len);
void synth_defaults(syn_params_t *p);
void synth_render(int32_t *lr, uint32_t n, float gain);   /* gain: full scale of the 24-bit output */
int synth_event(uint32_t type, int32_t a, int32_t b);     /* main loop only; 0 = the ring was full */
void synth_event_now(uint32_t type, int32_t a, int32_t b);   /* from the render's own context (MIDI in) */
#define SYN_NO_ECHO 0x80                                   /* in b of a note on: not sent to MIDI out (it came in) */
void synth_panic(void);
void synth_shed(void);                                    /* the render ran late: one voice goes, fast */
void syn_set_osc(const float *mip);                       /* a finished table set (SYN_MIP_SIZE floats), or 0 */
void syn_set_lfo(const float *tab);                       /* SYN_LFO_N floats, or 0 */
/* the mip-map: src (SYN_TABLE samples, any DC) into dst (SYN_MIP_SIZE), the DC taken off */
void syn_build_mip(float *dst, const float *src, float dc);
extern void (*syn_midi_out)(int on, int note, int vel);   /* called from the render for every note it plays */
