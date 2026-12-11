/* SPDX-License-Identifier: MPL-2.0 */
/* The sound engine: see synth.h. Float and 32-bit integer only (felucca-bsp docs/CPU.md). */
#define F_ALL_INLINE                     /* (fmath.h: every helper inline here, for the RAM code) */
#include "plat.h"                       /* (PLAT_RAM_CODE, PLAT_FAR: the render's inner loops run from RAM) */
#include "synth.h"
#include "fmath.h"
#include "music.h"
#include "fractal.h"

const char *const SYN_DIV_NAME[SYN_NDIV] = {"4 BAR", "2 BAR", "1 BAR", "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16",
                                           "1/16T", "1/32"};
const float SYN_DIV_BEATS[SYN_NDIV] = {16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.6666667f, 0.5f, 0.3333333f, 0.25f,
                                       0.1666667f, 0.125f};
/* (Appendix S) the LFOs' divisions: three longer than SYN_DIV's and one shorter, beats (4 a bar) */
const char *const SYN_LDIV_NAME[SYN_NLDIV] = {"32 BAR", "16 BAR", "8 BAR", "4 BAR", "2 BAR", "1 BAR", "1/2", "1/4",
                                             "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/64"};
const float SYN_LDIV_BEATS[SYN_NLDIV] = {128.0f, 64.0f, 32.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.6666667f, 0.5f,
                                         0.3333333f, 0.25f, 0.1666667f, 0.125f, 0.0625f};
const char *const SYN_LFO_DEST_NAME[LFO_NDEST] = {"PITCH", "FILTER", "AMP", "WARP"};
const char *const SYN_ARP_MODE_NAME[ARP_NMODE] = {"OFF", "ON", "LATCH"};
const char *const SYN_KEYS_NAME[KEYS_NMODE] = {"TRANSPOSE", "PLAY"};
const char *const SYN_ARP_ORDER_NAME[AM_N] = {"FRACTAL", "FRAC CHG", "UP", "DOWN", "UP-DOWN", "CONVERGE", "DIVERGE",
                                              "RANDOM"};
const char *const SYN_OM_NAME[OM_N] = {"MIX", "RING", "PM", "FEED"};
const char *const SYN_STROKE_NAME[STK_N] = {"DOWN", "UP", "ALTERNATE", "FRACTAL"};
const char *const SYN_CHORD_NAME[CHD_N] = {"NOTE", "TRIAD", "SEVENTH", "POWER"};
const char *const SYN_TRACK_NAME[SYN_TRACKS] = {"KICK", "SNARE", "CLAP", "C-HAT", "O-HAT", "TOM", "PERC", "FRACTAL"};
const uint8_t SYN_TRACK_GM[SYN_TRACKS] = {36, 38, 39, 42, 46, 45, 37, 76};
const char *const SYN_DFUNC_NAME[DF_N] = {"RECORD", "EUCLID", "WEIER", "TAKAGI", "CANTOR", "RIEMANN", "FBM", "MANDEL",
                                          "JULIA", "SHIP", "SINE", "TRI", "SAW", "SQUARE", "STAIRS", "NOISE"};
const char *const SYN_CSYS_NAME[4] = {"ROSSLER", "LORENZ", "THOMAS", "HALVORSEN"};
const uint8_t SYN_ENGINE[NSLOTS] = {ENG_FRACTAL, ENG_FRACTAL, ENG_FRACTAL, ENG_DRUMS};   /* (Appendix F) */
const char *const SYN_ENGINE_NAME[ENG_N] = {"FRACTAL", "STRING", "CHAOS", "DRUMS"};
int syn_engine_live(int engine) { return engine >= 0 && engine < ENG_N; }
float syn_dly_max(int slot) { return slot ? SYN_DLY_MAX2 : SYN_DLY_MAX; }

syn_clock_t syn_clk;
/* (Appendix L) the shared clock: whole beats and the beat's fraction since the first sequence or ARP started (none
 * running before it); every slot's sequence and ARP steps when it passes a step of their RATE, so slots of any RATE
 * and STEPS stay in step, a tempo change included. The render's own */
static int32_t clk_whole;
static float clk_frac;
static int32_t clk_on;
static const uint16_t DIV_24[SYN_NDIV] = {384, 192, 96, 48, 24, 16, 12, 8, 6, 4, 3};   /* SYN_DIV_BEATS in 1/24 beat */
/* (Appendix M) MIDI clock. FOLLOW: the ticks (1/24 beat, as DIV_24 counts) another device sends drive the clock: it
 * moves at the tempo measured from them, never more than a tick past the last one, and jumps to a tick it has fallen
 * behind. SEND: a tick each 1/24 beat the clock passes (or, stopped, at TEMPO from a phase of its own) */
volatile syn_ext_t syn_ext;
void (*syn_clock_out)(int what, float at);
#define EXT_N 25                       /* the ticks' times kept: 24 intervals, a beat */
static uint32_t ext_t[EXT_N];          /* their times (plat_ticks24's units), a ring */
static int32_t ext_n, ext_w;           /* times kept, the next one's place */
static int32_t ext_run, ext_wait;      /* Start (or Continue) and no Stop since; waiting for the first tick after it */
static int32_t ext_pos;                /* the last tick's place since Start, in ticks (1/24 beat) */
static int32_t ext_spp;                /* Song Position (ticks), for a Continue */
static uint32_t ext_quiet;             /* samples since the last tick */
static int32_t snd_on, snd_tick;       /* SEND: the clock ran last chunk; the last tick sent (in the clock's ticks) */
static float snd_free;                 /* SEND, stopped: the ticks' own phase (ticks) */
static int32_t snd_restart;            /* SEND: the clock went back to beat 0 while running (long PLAY): Start again */

static int follow(void) { return syn_clk.mode == CLK_FOLLOW; }
/* FOLLOW: the sequences wait (on, but not stepping) without another device's running clock */
static int ext_hold(void) { return follow() && (!ext_run || ext_wait); }
static float clk_ticks(void) { return (float)clk_whole * 24.0f + clk_frac * 24.0f; }   /* the clock's place, ticks */
static int32_t clk_tk(void) { return clk_whole * 24 + (int32_t)(clk_frac * 24.0f); }   /* the same, whole ticks */
static void clk_set_ticks(float tk)
{
    clk_whole = (int32_t)(tk * (1.0f / 24.0f));
    clk_frac = (tk - (float)clk_whole * 24.0f) * (1.0f / 24.0f);
    if (clk_frac < 0.0f)
        clk_frac = 0.0f;
}
volatile int32_t syn_speaker;

/* (Appendix M.5) the reverb: its lines, each one's length and place, the combs' damping filters, the sends' sum this
 * chunk, the half rate's input pair and the last two outputs (read between: one sample late) */
static const uint16_t RV_LEN[8] = {401u, 389u, 373u, 353u, 139u, 83u, 109u, 53u};   /* (v3.1) each line's length */
static const uint16_t RV_OFF[8] = {0u, 401u, 790u, 1163u, 1516u, 1655u, 1738u, 1847u};   /* ... its place in a slot's */
#define RV_IN 0.06f                    /* the sends' gain in (Freeverb's 0.015 for eight combs and one channel) */
#define RV_OUT 2.0f                    /* ... and the return's */

syn_params_t syn_par[NSLOTS];
syn_pattern_t syn_pat[NSLOTS];
volatile syn_status_t syn_st[NSLOTS];
volatile syn_info_t syn_info;
syn_blk_t syn_blk;                     /* (Appendix W) the last block's counts */
uint32_t syn_prof[SYN_PR_N];           /* (Appendix W) the last block's time by part, plat_ticks24's ticks */
/* the time since the last mark into part k (a timer read: about 64 a block) */
#define PROF(k)                                                                                                       \
    do {                                                                                                              \
        uint32_t t_ = plat_ticks24();                                                                                 \
        syn_prof[k] += t_ - prof_t;                                                                                   \
        prof_t = t_;                                                                                                  \
    } while (0)
uint8_t syn_drum[SYN_TRACKS][SYN_MAX_STEPS];
volatile syn_dstat_t syn_dst;
void (*syn_midi_out)(int slot, int on, int note, int vel);

static const uint16_t LV_OFF[SYN_LEVELS + 1] = {0, 512, 768, 896, 960, 992, 1008, 1016};

/* ---------------------------------------------------------- slot state --- */
#define HELD_MAX SYN_HELD
typedef struct {                       /* an oscillator's tables (the render's own) */
    const syn_tab_t *volatile osc_tab; /* published by the main loop */
    const syn_tab_t *volatile cur;     /* the table the voices play */
    const syn_tab_t *volatile prev;    /* the one they fade from while a swap fades (0: none) */
    uint32_t fade_pos, fade_len;       /* the fade's samples so far and in all */
    const syn_tab_t *seen;             /* the last table the main loop published, as seen here */
    uint32_t pub_since;                /* samples since it was */
    float pub_gap;                     /* the time between publications, smoothed (samples) */
    float fshift;                      /* the fade's phase shift: new(p) = old(p + fshift) (turns) */
} osc_state_t;

typedef struct {                       /* a slot's engine state (the render's own) */
    osc_state_t osc[SYN_OSC];          /* OSC1 .. OSC3 */
    float ctk[SYN_OSC];                /* CHAOS: each oscillator's last step trim (a new note starts with it) */
    const int16_t *volatile lfo_tab[SYN_NLFO];
    uint8_t held[HELD_MAX], n_held, keys_down;   /* the arpeggiator's notes, low to high; keys down now */
    int32_t arp_n, seq_n;              /* (Appendix L) the shared clock's step count of their RATE at the last step
                                          (-1: step at once) */
    int32_t arp_g, seq_g;              /* the RATE (SYN_DIV) those counts are in */
    int32_t arp_step, seq_step, seq_playing, transpose, arp_running;
    int32_t arp_last;                  /* the note the ARP played last (-1: none): FRAC CHG holds it */
    uint32_t arp_pos;                  /* the order modes: steps since the ARP started */
    int32_t rec_skip;                  /* a step to pass once in silence (-1: none): it was just played in */
    int32_t seq_t0, seq_at;            /* (Appendix T) the clock's tick (1/24 beat) at which the sequence started
                                          from step 1; the tick at which it plays step 1 again (-1: none), silent
                                          until then (a song's next entry, or a start on the next bar line) */
    uint32_t seq_gen;                  /* its starts from step 1 (syn_status_t song_gen) */
    float seq_len;                     /* the current SEQ step's length (samples) */
    float seq_held;                    /* the SEQ note last started: its gate in steps */
    float bend;                        /* semitones */
    float lfo_ph[SYN_NLFO];            /* 0..1 */
    float lz[SYN_NLFO][3];             /* (Appendix J) a CHAOS LFO's Lorenz state: x, y, z */
    float press;                       /* the keys' pressure, 0..1 (the matrix's PRESS) */
    float wheel;                       /* (Appendix M) the mod wheel, 0..1 (the matrix's WHEEL) */
    int32_t sus;                       /* (Appendix M) the sustain pedal is down */
    uint32_t sus_mask[4];              /* the keys' notes let go while it was: released when it lifts */
    float agate, sgate;                /* the ARP's and SEQ's gates now (modulated) */
    float glide_from;                  /* the last note's pitch, for the next note's glide (-1: none) */
    int16_t *dly;                      /* the delay line (dly_n at 22.05 kHz), its write place, the pair's first */
    uint32_t dly_n, dly_w, dly_odd;
    float dly_in, dly_lp;
    uint32_t dly_tail;                 /* (v3) the delay out of the chain: samples its tail still runs, unheard */
    int16_t *rv;                       /* (v3.1) the slot's REVERB: its lines (SYN_RV_SLOT), each line's place */
    uint16_t rv_pos[8];
    float rv_lp[4];                    /* ... the combs' damping states */
    float rv_acc, rv_l0, rv_l1, rv_r0, rv_r1;   /* ... the pair's first sample in; the last two outputs a side */
    uint32_t rv_odd, rv_quiet;         /* ... the pair's second sample next; samples its in and out have been silent */
    float *cho;                        /* the chorus line (SYN_CHO_N), its write place, its LFO */
    uint32_t cho_w;
    float cho_ph;
    const float *volatile exc_tab;     /* DRUMS: the GROOVE window as a tone (SYN_EXC_N, no DC; 0: a sine) */
    struct {                           /* the strum's notes still to come */
        int32_t wait, gate;            /* samples until it sounds; its gate (0: held until released) */
        uint8_t note, vel, src;
    } pq[SYN_STRUM_N];
    uint8_t npq, stk_up;               /* how many; ALTERNATE's next stroke goes up */
    float fz[2][2];                    /* DRUMS: the bus filter's states, each channel */
    float xz[2], xh[2];                /* DIST: TONE's states; CRUSH's held values (each channel) */
    uint32_t xn;                       /* CRUSH: samples since the last hold */
    float cenv, cg;                    /* COMP: the level follower; the gain the last chunk ended on */
    uint32_t quiet;                    /* samples the slot has been silent, its voices done (the tails too) */
    float dvel, drnd;                  /* DRUMS: the last hit's velocity 0..1 and a random value (VEL, RAND) */
} slot_state_t;
static slot_state_t ss[NSLOTS];

void syn_set_reverb(int16_t *buf)       /* (v3.1) each slot its own lines */
{
    uint32_t i;
    int s;
    for (i = 0; i < SYN_RV_N; i++)
        buf[i] = 0;
    for (s = 0; s < NSLOTS; s++) {
        slot_state_t *t = &ss[s];
        __builtin_memset(t->rv_pos, 0, sizeof t->rv_pos);
        __builtin_memset(t->rv_lp, 0, sizeof t->rv_lp);
        t->rv_acc = t->rv_l0 = t->rv_l1 = t->rv_r0 = t->rv_r1 = 0.0f;
        t->rv_odd = 0u;
        t->rv_quiet = (uint32_t)SYN_SR;   /* (silent: nothing to run until it is on) */
        t->rv = buf + (uint32_t)s * SYN_RV_SLOT;
    }
}
/* (Appendix O) each LFO's matrix source and its RATE's and PHASE's slot destinations */
static const uint8_t LFO_SM[SYN_NLFO] = {SM_LFO1, SM_LFO2, SM_LFO3};
static const uint8_t LFO_MDRATE[SYN_NLFO] = {MD_L1RATE, MD_L2RATE, MD_L3RATE};
static const uint8_t LFO_MDPH[SYN_NLFO] = {MD_L1PH, MD_L2PH, MD_L3PH};

static void lfo_restart(int s, int k)  /* LFO k back to its PHASE; a CHAOS one to its SEED's starting point */
{
    slot_state_t *t = &ss[s];
    float sd = syn_par[s].lfo_seed[k];
    t->lfo_ph[k] = syn_par[s].lfo_phase[k];
    t->lz[k][0] = 1.0f + 8.0f * sd;
    t->lz[k][1] = 1.0f - 4.0f * sd;
    t->lz[k][2] = 20.0f + 10.0f * sd;
}

/* --------------------------------------------------------------- events --- */
#define RING 64u
static volatile uint32_t ring[RING];
static volatile uint32_t ring_w, ring_r;

static uint32_t ev_pack(int slot, uint32_t type, int32_t a, int32_t b)
{
    return (type & 63u) << 26 | ((uint32_t)slot & 3u) << 24 | ((uint32_t)a & 0xFFFFu) << 8 | ((uint32_t)b & 0xFFu);
}

int synth_event(int slot, uint32_t type, int32_t a, int32_t b)
{
    uint32_t w = ring_w;
    if (w - ring_r >= RING)
        return 0;
    ring[w % RING] = ev_pack(slot, type, a, b);
    ring_w = w + 1u;                   /* (a 32-bit store: the render sees the entry whole) */
    return 1;
}

/* --------------------------------------------------------------- voices --- */
enum { SRC_KEY, SRC_ARP, SRC_SEQ };
enum { ST_IDLE, ST_ATK, ST_DEC, ST_REL, ST_KILL };
typedef struct {                       /* one oscillator of one voice (Appendix G) */
    float ph;                          /* a table's phase, turns */
    float nval;                        /* NOISE: its value now, and the segment it is for */
    uint32_t nseg;
    uint8_t kind;                      /* OK_*: the function its state below is for (a change starts it afresh) */
    uint8_t dead;                      /* STRING: died away (nothing computed until the next pluck) */
    uint8_t rate, rc;                  /* STRING: a loop step every rate samples; samples since the last */
    union {
        struct {                       /* STRING: the line's write place and whole samples of the loop; DAMP's tap,
                                          the fraction's allpass, the loop gain; their states; the rounding error
                                          carried; the last two steps' outputs (a slow loop is read between them) */
            uint32_t w, d;
            float a, eta, g, x1, fx, fy, err, y0, y1;
        } s;
        struct {                       /* CHAOS: the state; the step's trim (the tuning loop); y a sample ago;
                                          samples since the last turn; the DC blocker's states, the level follower */
            float x, y, z, k, yl;
            uint32_t n;
            float dx, dy, pk, gk;          /* (gk: the level's gain at the last chunk's end; 0: none yet) */
        } c;
    };
} vosc_t;

typedef struct {
    float env, env2, vel, ic1, ic2, ic3, ic4;
    float ex[SYN_EX];                  /* (Appendix N) ENV3 */
    uint8_t xst[SYN_EX];               /* its stage */
    float pitch;                       /* the note's pitch now, in semitones (gliding to note) */
    float rnd;                         /* the matrix's RAND: drawn at the note-on, -1..1 */
    uint32_t nctr;                     /* NOISE's draws */
    int32_t left;                      /* generated notes: samples until the gate closes (0: held by a key) */
    uint32_t age;
    uint8_t stage, stage2, note, src, echo, slot;
    int16_t *line;                     /* its strings: SYN_OSC lines of SYN_STR_N (fixed at init) */
    vosc_t o[SYN_OSC];
} voice_t;
static voice_t vc[SYN_VOICES];         /* the pool: any voice plays for any slot */
static uint32_t age_ctr;
static volatile uint32_t shed_req;

static int row_on(const syn_params_t *p, int md)   /* a matrix row moves md */
{
    int i;
    for (i = 0; i < SYN_ROWS && p->mtx_on; i++)
        if (p->row[i].dst == md && p->row[i].src != SM_OFF && p->row[i].depth != 0.0f)
            return 1;
    return 0;
}

/* slot s's oscillators that run (Appendix G): heard (MIX, or OSC1) with a LEVEL above 0 or a row on it, or acting on
 * the one before (its LEVEL the depth) while that one runs */
static void osc_active(int s, int *act)
{
    const syn_params_t *p = &syn_par[s];
    int n;
    for (n = 0; n < SYN_OSC; n++) {
        const syn_osc_t *q = &p->osc[n];
        int on = SYN_ENGINE[s] == ENG_FRACTAL && (q->level > 0.0005f || row_on(p, MD_OLEV0 + n));
        act[n] = !n || q->mode == OM_MIX ? on : on && act[n - 1];
    }
}

static int slot_voices(int s)          /* the slot's polyphony limit: the whole pool (Appendix H: VOICES is gone) */
{
    (void)s;
    return SYN_VOICES;
}

static void note_bit(int s, int note, int on)
{
    uint32_t m = 1u << (note & 31);
    if (on)
        syn_st[s].notes[(note >> 5) & 3] |= m;
    else
        syn_st[s].notes[(note >> 5) & 3] &= ~m;
}

static void voice_release(voice_t *v)
{
    if (v->stage == ST_IDLE || v->stage >= ST_REL)
        return;
    v->stage = ST_REL;
    v->stage2 = ST_REL;
    for (int k = 0; k < SYN_EX; k++)
        v->xst[k] = ST_REL;
    note_bit(v->slot, v->note, 0);
    if (syn_midi_out && v->echo)
        syn_midi_out(v->slot, 0, v->note, 0);
}

static void voice_kill(voice_t *v)     /* gone in about 3 ms */
{
    voice_release(v);
    v->stage = ST_KILL;
}

/* the oldest voice below lim that passes: slot s (-1: any slot), releasing only (or any sounding one); -1: none */
enum { OLD_RELEASING, OLD_SOUNDING };
static int oldest_voice(int s, int which, int lim)
{
    int i, best = -1;
    uint32_t oldest = 0xFFFFFFFFu;
    for (i = 0; i < lim; i++) {
        const voice_t *v = &vc[i];
        if (v->stage == ST_IDLE || (s >= 0 && v->slot != s))
            continue;
        if (which == OLD_RELEASING && v->stage < ST_REL)
            continue;
        if (which == OLD_SOUNDING && v->stage == ST_KILL)
            continue;
        if (v->age < oldest) {
            oldest = v->age;
            best = i;
        }
    }
    return best;
}

static int slot_used(int s)            /* the slot's voices that count against its limit */
{
    int i, n = 0;
    for (i = 0; i < SYN_VOICES; i++)
        n += vc[i].slot == s && vc[i].stage != ST_IDLE && vc[i].stage != ST_KILL;
    return n;
}

static int voice_pick(int s, int note, int src)
{
    int i, best, lim = SYN_VOICES;
    for (i = 0; i < lim; i++)          /* the same note from the same source in the slot: retrigger it */
        if (vc[i].stage != ST_IDLE && vc[i].slot == s && vc[i].note == note && vc[i].src == src)
            return i;
    if (slot_used(s) < slot_voices(s)) {   /* under the limit: a free voice, else the oldest releasing anywhere */
        for (i = 0; i < lim; i++)
            if (vc[i].stage == ST_IDLE)
                return i;
        if ((best = oldest_voice(-1, OLD_RELEASING, lim)) >= 0)
            return best;
    }
    if ((best = oldest_voice(s, OLD_RELEASING, lim)) >= 0)   /* at the limit: steal from the slot itself */
        return best;
    if ((best = oldest_voice(s, OLD_SOUNDING, lim)) >= 0)
        return best;
    best = oldest_voice(-1, OLD_SOUNDING, lim);   /* (under the limit, but every voice busy in other slots) */
    return best >= 0 ? best : 0;
}

/* ------------------------------------------------------------- STRING --- */
static inline __attribute__((always_inline)) float tab_read(const float *t, uint32_t len, float ph);   /* (the render's, below) */
/* (Appendix G) Karplus-Strong, as an oscillator's function: a line one period long, read d samples after it was
 * written, through a 2-tap low-pass (DAMP) and a first-order allpass for the fraction, times the loop gain (DECAY,
 * the same time at every pitch). A line holds 256 samples: a string below 172 Hz runs its loop at 1/2, 1/4 or 1/8 of
 * the rate and is read between its steps (a low string is a dark one: little is lost). The pluck fills one period
 * with low-passed noise (PLUCK: how bright), combed at POSITION. FEED (the oscillator after it) goes into the loop. */
#define SL_Q 16384.0f
#define SL_DEAD (4.0f / SL_Q)            /* a string below 4 LSBs has died away */
#define SMSK (SYN_STR_N - 1u)
static inline __attribute__((always_inline)) float sl_get(const int16_t *L, uint32_t i)   /* (RAM code uses it) */
{
    return (float)L[i] * (1.0f / SL_Q);
}

static float ap_delay(float c, float w)   /* (c + z^-1) / (1 + c z^-1): its phase delay at w radians, samples */
{
    float t = w * (1.0f / F_TWO_PI);
    return 1.0f - 2.0f * f_atan(c * f_sin_turn(t) / (1.0f + c * f_cos_turn(t))) / w;
}

/* the loop for pitch inc (cycles a sample), DAMP 0..1 and DECAY (seconds to -60 dB); returns the loop's period in
 * its own steps */
static float str_tune(vosc_t *o, float inc, float damp, float decay)
{
    float P = 1.0f / f_max(inc, 1e-5f), w, a, cw, sw, R, d, e, d2, G, H;
    uint32_t r = 1u;
    while (P > (float)(SYN_STR_N - 4u) && r < 8u) {   /* a low string: a slower loop */
        P *= 0.5f;
        r <<= 1;
    }
    P = f_clamp(P, 4.0f, (float)(SYN_STR_N - 4u));
    w = F_TWO_PI / P;
    cw = f_cos_turn(1.0f / P);
    sw = f_sin_turn(1.0f / P);
    a = 0.5f * f_clamp(damp, 0.0f, 1.0f) * f_min(1.0f, P * (1.0f / 48.0f));   /* (lighter where the loop is short:
                                                                                * the low-pass alone would kill it) */
    R = P - f_atan(a * sw / ((1.0f - a) + a * cw)) / w;   /* the low-pass's delay at the pitch: the rest is the line */
    o->s.d = (uint32_t)(R - 0.5f);
    d = R - (float)o->s.d;               /* 0.5 .. 1.5: the fraction's allpass (its delay at the pitch, corrected once) */
    e = ap_delay((1.0f - d) / (1.0f + d), w);
    d2 = f_clamp(d + (d - e), 0.3f, 2.0f);
    o->s.eta = (1.0f - d2) / (1.0f + d2);
    o->s.a = a;
    o->rate = (uint8_t)r;
    G = f_exp2(-9.966f * P * (float)r / (SYN_SR * f_max(decay, 0.05f)));   /* -60 dB in decay seconds */
    H = f_sqrt((1.0f - a) * (1.0f - a) + a * a + 2.0f * a * (1.0f - a) * cw);   /* the low-pass's gain there */
    o->s.g = f_min(G / H, 0.99995f);
    return P;
}

static float pbuf[SYN_STR_N];            /* a pluck being made (the render's) */

/* voice v's oscillator k plucked (q its values, inc its pitch); fresh: the line starts from silence (else the pluck
 * goes onto what still rings) */
static void str_pluck(voice_t *v, int k, const syn_osc_t *q, float inc, int fresh)
{
    vosc_t *o = &v->o[k];
    int16_t *L = v->line + (uint32_t)k * SYN_STR_N;
    float P = str_tune(o, inc, q->p[1], q->p[0]), al = 0.03f + 0.97f * q->p[3] * q->p[3], lp = 0.0f, pk = 0.0f;
    float sum = 0.0f, mean, sc, amp = 0.25f + 0.75f * v->vel;
    uint32_t n = (uint32_t)(P + 0.5f), i, D, w = o->s.w & SMSK, seed = v->age * 0x9E3779B9u + (uint32_t)k * 7919u;
    n = n < 4u ? 4u : n > SYN_STR_N - 4u ? SYN_STR_N - 4u : n;
    for (i = 0; i < 2u * n; i++) {       /* low-passed noise, one period (the second pass: periodic) */
        lp += al * ((float)(int32_t)f_hash(seed + i % n) * (1.0f / 2147483648.0f) - lp);
        if (i >= n)
            pbuf[i - n] = lp;
    }
    D = (uint32_t)(f_clamp(q->p[2], 0.02f, 0.5f) * (float)n + 0.5f);   /* POSITION: the comb */
    D = D < 1u ? 1u : D > n - 1u ? n - 1u : D;
    for (i = 0; i < n; i++) {
        float c = pbuf[i] - pbuf[(i + D) % n];
        pk = f_max(pk, f_abs(c));
        sum += c;
    }
    mean = sum / (float)n;
    sc = pk > 1e-6f ? amp / pk : 0.0f;
    for (i = 0; i < n; i++) {            /* the period, ending where the loop writes next */
        uint32_t j = (w - n + i) & SMSK;
        float x = (pbuf[i] - pbuf[(i + D) % n] - mean) * sc;
        if (!fresh && o->kind == OK_STRING)
            x += 0.5f * sl_get(L, j);
        L[j] = (int16_t)(int32_t)(f_clamp(x, -1.9999f, 1.9999f) * SL_Q);
    }
    o->s.x1 = o->s.fx = o->s.fy = o->s.err = o->s.y0 = o->s.y1 = 0.0f;
    o->s.w = w;
    o->rc = 0;
    o->dead = 0;
    o->kind = OK_STRING;
}

/* the string's next m samples into out; in: FEED into the loop (0: none). The line holds int16: each write's rounding
 * error is carried into the next (no bias: the decay is the same at every pitch) */
/* (Appendix H: from RAM, out of the way of the XIP cache's misses; it calls nothing) */
PLAT_RAM_CODE __attribute__((noinline)) static void str_run(voice_t *v, int k, const float *in, float *out,
                                                            uint32_t m)
{
    vosc_t *o = &v->o[k];
    int16_t *L = v->line + (uint32_t)k * SYN_STR_N;
    float a = o->s.a, b = 1.0f - o->s.a, eta = o->s.eta, g = o->s.g, x1 = o->s.x1, fx = o->s.fx, fy = o->s.fy;
    float er = o->s.err, y0 = o->s.y0, y1 = o->s.y1, pk = 0.0f, ir = 1.0f / (float)o->rate;
    uint32_t i, wp = o->s.w & SMSK, d = o->s.d, r = o->rate, rc = o->rc;
    if (o->dead && !in) {
        for (i = 0; i < m; i++)
            out[i] = 0.0f;
        return;
    }
    for (i = 0; i < m; i++) {
        if (++rc >= r) {                 /* a step of the loop */
            float x = sl_get(L, (wp - d) & SMSK), f = b * x + a * x1, y, qv;
            int32_t kq;
            x1 = x;
            y = eta * f + fx - eta * fy;   /* the fraction */
            fx = f;
            fy = y;
            y = y * g + (in ? in[i] : 0.0f);
            qv = f_clamp(y, -1.9999f, 1.9999f) * SL_Q + er;
            kq = (int32_t)(qv + 32768.0f) - 32768;   /* (floor: qv + 32768 is positive) */
            kq = kq < -32767 ? -32767 : kq > 32767 ? 32767 : kq;
            er = qv - (float)kq;
            L[wp] = (int16_t)kq;
            wp = (wp + 1u) & SMSK;
            pk = f_max(pk, f_abs(y));
            y0 = y1;
            y1 = y;
            rc = 0;
        }
        out[i] = y0 + (y1 - y0) * ((float)(rc + 1u) * ir);
    }
    if (pk < SL_DEAD && !in) {           /* died away: no denormals, no work until the next pluck */
        o->dead = 1;
        x1 = fx = fy = er = y0 = y1 = 0.0f;
    }
    o->s.x1 = x1;
    o->s.fx = fx;
    o->s.fy = fy;
    o->s.err = er;
    o->s.y0 = y0;
    o->s.y1 = y1;
    o->s.w = wp;
    o->rc = (uint8_t)rc;
}

/* -------------------------------------------------------------- CHAOS --- */
/* (Appendix G) A Rossler system as an oscillator's function: x' = -y - z + FEED, y' = x + a y, z' = b + z (x - c).
 * CHAOS moves c from 2 (one loop a turn) through period doubling (about 3.5 and 4.2) to 6.5 (chaos); TEXTURE moves
 * a. One semi-implicit Euler step a sample (more above about 1.3 kHz), z's decay taken implicitly so a large step
 * stays stable. A turn is y rising through 0; the step is trimmed so the turns average the note's period. SHAPE plays
 * x (round) to z (its spikes); a DC blocker and a level follower set the level. */
#define CH_B 0.2f
static void cha_start(vosc_t *o, const syn_osc_t *q, float trim)
{
    o->c.x = -1.0f - 6.0f * f_clamp(q->p[2], 0.0f, 1.0f);   /* SEED: where the orbit starts, on y = 0 */
    o->c.y = 0.0f;
    o->c.z = 0.05f;
    o->c.k = trim;
    o->c.yl = 0.0f;
    o->c.n = 0;
    o->c.dx = o->c.dy = 0.0f;
    o->c.pk = 0.3f;
    o->c.gk = 0.0f;
    o->kind = OK_CHAOS;
}

PLAT_RAM_CODE __attribute__((noinline)) static void cha_run(vosc_t *o, const syn_osc_t *q, float inc, const float *in,
                                                            float *out, uint32_t m)   /* (from RAM, as str_run) */
{
    float c = 2.0f + 4.5f * f_clamp(q->p[0], 0.0f, 1.0f), a = 0.1f + 0.2f * f_clamp(q->p[3], 0.0f, 1.0f);
    float sh = f_clamp(q->p[1], 0.0f, 1.0f), x = o->c.x, y = o->c.y, z = o->c.z, yl = o->c.yl, h, hs;
    float dx = o->c.dx, dy = o->c.dy, pk = o->c.pk;
    uint32_t i, j, ns = 1u, n = o->c.n, nmin = (uint32_t)(0.5f / inc);
    h = F_TWO_PI * inc * o->c.k;         /* a turn (about 2 pi) in one period */
    while (h > 0.2f && ns < 8u) {        /* (steps short enough to stay near the flow: high notes take more) */
        h *= 0.5f;
        ns <<= 1;
    }
    hs = h * CH_B;
    for (i = 0; i < m; i++) {
        float f = in ? 8.0f * in[i] : 0.0f, u, d;
        for (j = 0; j < ns; j++) {
            float e;
            x += h * (-y - z + f);
            y += h * (x + a * y);
            e = h * (x - c);
            if (e > -1.0f)                 /* explicit (stable to -2: no division) */
                z = z + hs + z * e;
            else                           /* a large step: z's decay taken implicitly */
                z = (z + hs) / (1.0f - e);
        }
        n++;
        if (yl < 0.0f && y >= 0.0f && n >= nmin) {   /* a turn: the step trimmed to the note */
            float meas = f_clamp((float)n * inc, 0.5f, 2.0f);
            o->c.k = f_clamp(o->c.k * (1.0f + 0.3f * (meas - 1.0f)), 0.5f, 2.0f);
            h = F_TWO_PI * inc * o->c.k / (float)ns;
            hs = h * CH_B;
            n = 0;
        }
        yl = y;
        if (!(f_abs(x) + f_abs(z) < 400.0f)) {   /* diverged (or NaN): from the start again */
            x = -1.0f;
            y = yl = 0.0f;
            z = 0.05f;
        }
        u = x + sh * (0.6f * z - x);
        d = u - dx + 0.9995f * dy;       /* the DC off (3.5 Hz) */
        dx = u;
        dy = f_abs(d) < 1e-20f ? 0.0f : d;
        pk = f_max(f_abs(d), pk * 0.99955f);   /* the level, held: its peaks at 1 (50 ms release) */
        out[i] = d;
    }
    {                                    /* the level set: the gain ramped from the chunk's start to its end */
        float g0 = o->c.gk > 0.0f ? o->c.gk : 1.0f / f_max(o->c.pk, 0.05f), g1 = 1.0f / f_max(pk, 0.05f);
        float gs = (g1 - g0) / (float)m;
        for (i = 0; i < m; i++) {
            g0 += gs;
            out[i] *= g0;
        }
        o->c.gk = g1;
    }
    o->c.x = x;
    o->c.y = y;
    o->c.z = z;
    o->c.yl = yl;
    o->c.n = n;
    o->c.dx = dx;
    o->c.dy = dy;
    o->c.pk = pk;
}

static inline __attribute__((always_inline)) float edge_of(int e, float w)   /* fractal.h's edges: fold, clip, wrap into [-1, 1] */
{
    if (e == FR_CLIP)
        return f_clamp(w, -1.0f, 1.0f);
    if (e == FR_WRAP) {
        w = (w + 1.0f) * 0.5f;
        return 2.0f * (w - f_floor(w)) - 1.0f;
    }
    w = (w + 1.0f) * 0.25f;
    return 1.0f - 4.0f * f_abs(w - f_floor(w) - 0.5f);
}

/* -------------------------------------------------------------- DRUMS --- */
/* (docs/PLAN-V2.md section 8.6) Eight voices of their own, one a track (a new hit restarts it; the closed hat chokes
 * the open), summed into the slot's bus, where FX1's filter acts. Each track's TUNE, DECAY (each its own span) and
 * TONE (its character), LEVEL, PAN and DRIVE. */
typedef struct {
    float env, env2, pe;               /* the level; the snare's tones; the pitch's fall (kick, tom) */
    float ph[6], z1, z2, z3, z4;       /* oscillators' phases (turns); filters' states */
    float semi, vel;                   /* FRACTAL: the key's semitones from C4; the hit's velocity 0..1 */
    uint32_t t, nz;                    /* samples since the hit; the noise's state */
    uint8_t on, choke;
} drum_t;
static drum_t dv[SYN_TRACKS];

static inline __attribute__((always_inline)) float dcoef(float t) { return f_exp2(-9.966f / (f_max(t, 0.002f) * SYN_SR)); }   /* -60 dB in t seconds */
static inline __attribute__((always_inline)) float pole(float fc) { return 1.0f - f_exp2(-9.0647f * fc / SYN_SR); }   /* a one-pole's step at fc Hz */
static inline __attribute__((always_inline)) float dnoise(uint32_t *z)
{
    *z = *z * 1664525u + 1013904223u;
    return (float)(int32_t)*z * (1.0f / 2147483648.0f);
}

static void drum_hit(int s, int tr, int vel, float semi, int out_note, int echo)
{
    drum_t *d = &dv[tr];
    d->on = 1;
    d->choke = 0;
    syn_blk.notes++;
    d->t = 0;
    d->vel = (float)vel * (1.0f / 127.0f);
    d->semi = semi;
    d->env = d->env2 = d->pe = 1.0f;
    d->ph[0] = d->ph[1] = 0.0f;        /* (the kick's and tom's sine from 0: no click) */
    d->z1 = d->z2 = d->z3 = d->z4 = 0.0f;
    if (!d->nz)
        d->nz = 0x9E3779B9u * (uint32_t)(tr + 1);
    if (tr == TR_CHAT)                 /* the hats: one pedal */
        dv[TR_OHAT].choke = 1;
    ss[s].dvel = d->vel;
    ss[s].drnd = (float)(int32_t)f_hash(age_ctr++ * 0x9E3779B9u + (uint32_t)tr) * (1.0f / 2147483648.0f);
    syn_dst.hits[tr]++;
    syn_st[s].last_note = out_note;
    if (syn_midi_out && echo) {        /* (a drum's note: on and off at once) */
        syn_midi_out(s, 1, out_note, vel);
        syn_midi_out(s, 0, out_note, 0);
    }
}

static void drum_note(int s, int note, int vel, int echo)   /* a track's General MIDI note; any other: FRACTAL, tuned */
{
    int tr;
    for (tr = 0; tr < SYN_TRACKS; tr++)
        if (note == SYN_TRACK_GM[tr]) {
            drum_hit(s, tr, vel, 0.0f, note, echo);
            return;
        }
    drum_hit(s, TR_FRACT, vel, (float)(note - 60), note, echo);
}

typedef struct {                       /* a track's values for one chunk (the matrix's included) */
    float tune, dec, tone, lev, pan, drive;
} drum_run_t;

/* track tr's next m samples, added into l and r. SHAPE and COLOR (Appendix F; 0: the sound as phase 7d made it):
 * SWEEP scales the kick's and tom's pitch fall (x1/4 .. x4), gives the others one (down, or up below 0) and the clap
 * and hats a falling filter; BEND scales the fall's time (x1/4 .. x4); SNAP adds a click; NOISE scales the noise in
 * it (x1/4 .. x4; the tonal drums: some noise above 0); ATTACK fades the hit in over 0..50 ms; VELO: velocity's
 * share of the level */
PLAT_RAM_CODE __attribute__((noinline)) static void drum_track(int s, int tr, const drum_run_t *q, float *restrict l,
                                                               float *restrict r, uint32_t m)   /* (from RAM) */
{
    drum_t *d = &dv[tr];
    const syn_params_t *P = &syn_par[s];
    const float *e = ss[s].exc_tab;
    float T = f_exp2(q->tune * (1.0f / 12.0f)), dec = f_clamp(q->dec, 0.0f, 1.0f), tone = f_clamp(q->tone, 0.0f, 1.0f);
    float swp = (float)P->dr_swp[tr] * (1.0f / 50.0f), smul = f_exp2((float)P->dr_swp[tr] * (1.0f / 25.0f));
    float bmul = f_exp2((float)P->dr_bend[tr] * (1.0f / 25.0f)), snap = (float)P->dr_snap[tr] * 0.01f;
    float nmul = f_exp2((float)P->dr_nois[tr] * (1.0f / 25.0f));
    float nbody = P->dr_nois[tr] > 0 ? (float)P->dr_nois[tr] * (0.4f / 50.0f) : 0.0f;
    float velo = f_clamp((float)P->dr_vel[tr] * 0.01f, 0.0f, 1.0f);
    float ainc = P->dr_atk[tr] > 0 ? 1.0f / ((float)P->dr_atk[tr] * 0.0005f * SYN_SR) : 0.0f;
    float ec, e2c = 1.0f, pc = 1.0f, f0 = 0.0f, f1 = 0.0f, k1 = 0.0f, kk = 1.0f, a1 = 0.0f, a2 = 0.0f, fs = 0.0f;
    float a3 = 0.0f, g = q->lev * (1.0f - velo + velo * d->vel) * 0.5f, dn;
    float dg = 1.0f + 6.0f * f_clamp(q->drive, 0.0f, 1.0f);
    float gl = g * (1.0f - q->pan), gr = g * (1.0f + q->pan);
    uint32_t i;
    dn = 1.0f / f_soft3(dg);
    if (tr != TR_KICK && tr != TR_TOM) /* the others' fall (pitch, or the noise drums' filter): SWEEP's own */
        pc = dcoef(0.05f * bmul);
    switch (tr) {
    case TR_KICK:                      /* 50 Hz, falling from 3.5..7.5 times; 0.08..1.2 s */
        f0 = 50.0f * T / SYN_SR;
        k1 = (2.5f + 4.0f * tone) * smul;
        pc = dcoef((0.07f - 0.04f * tone) * bmul);
        ec = dcoef(0.08f * f_exp2(3.9f * dec));
        break;
    case TR_SNARE:                     /* two tones and high-passed noise (TONE: 800 Hz .. 6.8 kHz); 0.08..0.64 s */
        f0 = 185.0f * T / SYN_SR;
        f1 = 330.0f * T / SYN_SR;
        e2c = dcoef(0.15f);
        k1 = pole(800.0f + 6000.0f * tone);
        fs = 1.5f * swp;
        ec = dcoef(0.08f * f_exp2(3.0f * dec));
        break;
    case TR_CLAP:                      /* noise through a band-pass (1.1 kHz, TONE: its Q): three bursts, a tail */
        kk = 1.3f - 1.0f * tone;
        ec = dcoef(0.1f * f_exp2(3.0f * dec));
        f0 = 1100.0f * T * (1.0f + 2.0f * f_max(swp, -0.45f) * d->pe);   /* (SWEEP: the band falls) */
        break;
    case TR_CHAT:
    case TR_OHAT:                      /* six square "metal" partials and noise, high-passed (TONE: 3..7 kHz) */
        k1 = pole(f_clamp(5000.0f * (0.6f + 0.8f * tone) * (1.0f + 2.0f * f_max(swp, -0.45f) * d->pe), 200.0f,
                          18000.0f));
        ec = d->choke ? dcoef(0.01f) : tr == TR_CHAT ? dcoef(0.02f * f_exp2(3.3f * dec))
                                                     : dcoef(0.2f * f_exp2(3.0f * dec));
        break;
    case TR_TOM:                       /* 110 Hz falling 70 %; 0.1..0.8 s; TONE: a stick's click */
        f0 = 110.0f * T / SYN_SR;
        pc = dcoef(0.1f * bmul);
        ec = dcoef(0.1f * f_exp2(3.0f * dec));
        break;
    case TR_PERC:                      /* two squares through a band-pass: TONE from cowbell to rim shot */
        f0 = 540.0f * T / SYN_SR;
        f1 = 800.0f * T / SYN_SR;
        kk = 0.6f;
        ec = dcoef(f_max(0.03f * f_exp2(4.0f * dec) * (1.0f - 0.85f * tone), 0.006f));
        a3 = (1700.0f + 2500.0f * tone) * T;
        fs = 1.5f * swp;
        break;
    default:                           /* FRACTAL: the GROOVE window as a tone at C4 (+ the key), low-passed */
        f0 = 261.63f * f_exp2((q->tune + d->semi) * (1.0f / 12.0f)) / SYN_SR;
        k1 = pole(200.0f * f_exp2(6.5f * tone));
        ec = dcoef(0.05f * f_exp2(4.9f * dec));
        fs = 1.5f * swp;
        break;
    }
    if (tr == TR_CLAP || tr == TR_PERC) {   /* the band-pass (TPT state-variable) */
        float fc = tr == TR_CLAP ? f0 : a3, gg = f_tan_pi(f_clamp(fc, 60.0f, 0.45f * SYN_SR) / SYN_SR);
        a1 = 1.0f / (1.0f + gg * (gg + kk));
        a2 = gg * a1;
        a3 = gg * a2;
    }
#define DRUM_TAIL                                                                                                     \
    if (nbody > 0.0f && (tr == TR_KICK || tr == TR_TOM || tr == TR_PERC || tr == TR_FRACT))                           \
        x += nbody * dnoise(&d->nz) * d->env;   /* NOISE above 0: some in the tonal drums */                          \
    if (snap > 0.0f && d->t < 90u)   /* SNAP: a 2 ms click */                                                         \
        x += snap * 0.9f * dnoise(&d->nz) * (1.0f - (float)d->t * (1.0f / 90.0f));                                    \
    if (ainc > 0.0f)               /* ATTACK: the hit faded in */                                                     \
        x *= f_min((float)d->t * ainc, 1.0f);                                                                         \
    d->pe *= pc;                                                                                                      \
    d->env *= ec;                                                                                                     \
    d->t++;                                                                                                           \
    if (dg > 1.0001f)                                                                                                 \
        x = f_soft3(x * dg) * dn;                                                                                     \
    l[i] += x * gl;                                                                                                   \
    r[i] += x * gr;
    switch (tr) {
    case TR_KICK:
        for (i = 0; i < m; i++) {
            float x = 0.0f, n;
            (void)n;
            d->ph[0] += f0 * (1.0f + k1 * d->pe);
            d->ph[0] -= d->ph[0] >= 1.0f ? 1.0f : 0.0f;
            x = f_sin_turn(d->ph[0]) * d->env;
            if (d->t < 200u)           /* the beater's click */
                x += dnoise(&d->nz) * tone * 0.6f * (1.0f - (float)d->t * (1.0f / 200.0f));
            DRUM_TAIL;
        }
        break;
    case TR_SNARE:
        for (i = 0; i < m; i++) {
            float x = 0.0f, n;
            (void)n;
            d->ph[0] += f0 * (1.0f + fs * d->pe);
            d->ph[0] -= d->ph[0] >= 1.0f ? 1.0f : d->ph[0] < 0.0f ? -1.0f : 0.0f;
            d->ph[1] += f1 * (1.0f + fs * d->pe);
            d->ph[1] -= d->ph[1] >= 1.0f ? 1.0f : d->ph[1] < 0.0f ? -1.0f : 0.0f;
            d->env2 *= e2c;
            n = dnoise(&d->nz);
            d->z1 += (n - d->z1) * k1;
            x = 0.45f * (f_sin_turn(d->ph[0]) + 0.6f * f_sin_turn(d->ph[1])) * d->env2 +
                0.8f * nmul * (n - d->z1) * d->env;
            DRUM_TAIL;
        }
        break;
    case TR_CLAP: {
        for (i = 0; i < m; i++) {
            float x = 0.0f, n;
            (void)n;
            float v3, v1, v2, b = 0.0f;
            uint32_t ms = d->t;
            n = dnoise(&d->nz);
            v3 = n - d->z2;
            v1 = a1 * d->z1 + a2 * v3;
            v2 = d->z2 + a2 * d->z1 + a3 * v3;
            d->z1 = 2.0f * v1 - d->z1;
            d->z2 = 2.0f * v2 - d->z2;
            if (ms < 1323u)            /* three bursts 10 ms apart */
                b = f_exp2(-(float)(ms % 441u) * (1.0f / 255.0f));
            x = v1 * (b + 0.6f * nmul * d->env) * 2.5f;
            DRUM_TAIL;
        }
        break;
    }
    case TR_CHAT:
    case TR_OHAT: {
        for (i = 0; i < m; i++) {
            float x = 0.0f, n;
            (void)n;
            static const float MET[6] = {205.3f / SYN_SR, 304.4f / SYN_SR, 369.6f / SYN_SR, 522.7f / SYN_SR,
                                         540.0f / SYN_SR, 800.0f / SYN_SR};
            float sq = 0.0f, h;
            int j;
            for (j = 0; j < 6; j++) {
                d->ph[j] += MET[j] * T;
                d->ph[j] -= d->ph[j] >= 1.0f ? 1.0f : 0.0f;
                sq += d->ph[j] < 0.5f ? 1.0f : -1.0f;
            }
            h = sq * (1.0f / 6.0f) + 0.6f * nmul * dnoise(&d->nz);
            d->z1 += (h - d->z1) * k1;   /* two high-passes */
            h -= d->z1;
            d->z2 += (h - d->z2) * k1;
            x = (h - d->z2) * d->env * 6.0f;
            DRUM_TAIL;
        }
        break;
    }
    case TR_TOM:
        for (i = 0; i < m; i++) {
            float x = 0.0f, n;
            (void)n;
            d->ph[0] += f0 * (1.0f + 0.7f * smul * d->pe);
            d->ph[0] -= d->ph[0] >= 1.0f ? 1.0f : 0.0f;
            x = f_sin_turn(d->ph[0]) * d->env;
            if (d->t < 130u)
                x += dnoise(&d->nz) * tone * 0.5f * (1.0f - (float)d->t * (1.0f / 130.0f));
            DRUM_TAIL;
        }
        break;
    case TR_PERC: {
        for (i = 0; i < m; i++) {
            float x = 0.0f, n;
            (void)n;
            float v3, v1, v2, sq;
            d->ph[0] += f0 * (1.0f + fs * d->pe);
            d->ph[0] -= d->ph[0] >= 1.0f ? 1.0f : d->ph[0] < 0.0f ? -1.0f : 0.0f;
            d->ph[1] += f1 * (1.0f + fs * d->pe);
            d->ph[1] -= d->ph[1] >= 1.0f ? 1.0f : d->ph[1] < 0.0f ? -1.0f : 0.0f;
            sq = (d->ph[0] < 0.5f ? 0.5f : -0.5f) + (d->ph[1] < 0.5f ? 0.5f : -0.5f);
            v3 = sq - d->z2;
            v1 = a1 * d->z1 + a2 * v3;
            v2 = d->z2 + a2 * d->z1 + a3 * v3;
            d->z1 = 2.0f * v1 - d->z1;
            d->z2 = 2.0f * v2 - d->z2;
            x = v1 * d->env * 1.6f;
            DRUM_TAIL;
        }
        break;
    }
    default: {
        for (i = 0; i < m; i++) {
            float x = 0.0f, n;
            (void)n;
            float w = e ? tab_read(e, SYN_EXC_N, d->ph[0]) : f_sin_turn(d->ph[0]);
            d->ph[0] += f0 * (1.0f + fs * d->pe);
            d->ph[0] -= f_floor(d->ph[0]);
            d->z1 += (w - d->z1) * k1;
            x = d->z1 * d->env * (d->t < 44u ? (float)d->t * (1.0f / 44.0f) : 1.0f) * 1.5f;
            DRUM_TAIL;
        }
        break;
    }
    }
#undef DRUM_TAIL
    if (f_max(d->env, tr == TR_SNARE ? d->env2 : 0.0f) < 1e-4f && d->t > 1400u)
        d->on = 0;
    d->z1 = f_abs(d->z1) < 1e-20f ? 0.0f : d->z1;
    d->z2 = f_abs(d->z2) < 1e-20f ? 0.0f : d->z2;
    syn_dst.lvl[tr] = d->on ? d->env : 0.0f;
}

static void voice_on(int s, int note, int vel, int src, int32_t gate_samples, int echo)
{
    voice_t *v;
    int fresh;
    if (note < 0 || note > 127)
        return;
    if (SYN_ENGINE[s] == ENG_DRUMS) {  /* (the drums' own voices) */
        drum_note(s, note, vel, echo);
        return;
    }
    v = &vc[voice_pick(s, note, src)];
    syn_blk.notes++;
    fresh = v->stage == ST_IDLE || v->slot != s;   /* (a string: a line of its own to start from) */
    if (v->stage != ST_IDLE && v->stage < ST_REL) {
        note_bit(v->slot, v->note, 0);
        if (syn_midi_out && v->echo)
            syn_midi_out(v->slot, 0, v->note, 0);
    }
    if (v->stage == ST_IDLE) {         /* a fresh voice starts from silence and a clean filter */
        v->env = v->env2 = 0.0f;
        for (int k = 0; k < SYN_EX; k++)
            v->ex[k] = 0.0f;
        v->ic1 = v->ic2 = v->ic3 = v->ic4 = 0.0f;
        for (int k = 0; k < SYN_OSC; k++) {
            v->o[k].ph = 0.0f;
            v->o[k].nseg = 0xFFFFFFFFu;
        }
    }
    {                                  /* glide: from the slot's last note */
        slot_state_t *t = &ss[s];
        v->pitch = syn_par[s].glide > 0.0f && t->glide_from >= 0.0f ? t->glide_from : (float)note;
        t->glide_from = (float)note;
        for (int k = 0; k < SYN_NLFO; k++)   /* LFO retrigger on every note */
            if (syn_par[s].lfo_retrig[k] == RT_NOTE)
                lfo_restart(s, k);
    }
    v->rnd = (float)(int32_t)f_hash(age_ctr * 0x9E3779B9u + (uint32_t)note) * (1.0f / 2147483648.0f);
    v->stage = ST_ATK;
    v->stage2 = ST_ATK;
    for (int k = 0; k < SYN_EX; k++)
        v->xst[k] = ST_ATK;
    v->slot = (uint8_t)s;
    v->note = (uint8_t)note;
    v->src = (uint8_t)src;
    v->vel = (float)vel * (1.0f / 127.0f);
    v->left = gate_samples > 0 && gate_samples < (int32_t)SYN_CHUNK ? (int32_t)SYN_CHUNK : gate_samples;
    v->age = ++age_ctr;
    v->echo = (uint8_t)echo;
    {                                  /* the live oscillators that run: each string plucked, each orbit started (a
                                          voice that sounds already: its orbit goes on) */
        int act[SYN_OSC], k;
        osc_active(s, act);
        for (k = 0; k < SYN_OSC; k++) {
            const syn_osc_t *q = &syn_par[s].osc[k];
            vosc_t *o = &v->o[k];
            if (!act[k] || q->kind == OK_TABLE) {
                o->kind = OK_TABLE;      /* (a live function turned on later starts afresh) */
                continue;
            }
            if (q->kind == OK_STRING)
                str_pluck(v, k, q, f_min(440.0f * f_exp2(((float)note - 69.0f + ss[s].bend + q->semi) *
                                                         (1.0f / 12.0f)) / SYN_SR, 0.45f),
                          fresh || o->kind != OK_STRING || o->dead);
            else if (fresh || o->kind != OK_CHAOS)
                cha_start(o, q, ss[s].ctk[k]);
        }
    }
    note_bit(s, note, 1);
    syn_st[s].last_note = note;
    if (syn_midi_out && echo)
        syn_midi_out(s, 1, note, vel);
}

static void release_src_note(int s, int src, int note)   /* note -1: every note of src in the slot (and its strum) */
{
    int i;
    if (note < 0) {                    /* the strings of a strum not yet reached: dropped */
        slot_state_t *t = &ss[s];
        int k, j = 0;
        for (k = 0; k < t->npq; k++)
            if (t->pq[k].src != src)
                t->pq[j++] = t->pq[k];
        t->npq = (uint8_t)j;
    }
    for (i = 0; i < SYN_VOICES; i++)
        if (vc[i].slot == s && vc[i].src == src && (note < 0 || vc[i].note == note))
            voice_release(&vc[i]);
}

/* ------------------------------------------------------- arp and seq --- */
static void held_add(slot_state_t *t, int note)
{
    int i, j;
    for (i = 0; i < t->n_held; i++)
        if (t->held[i] == note)
            return;
    if (t->n_held >= HELD_MAX)
        return;
    for (i = 0; i < t->n_held && t->held[i] < note; i++)
        ;
    for (j = t->n_held; j > i; j--)
        t->held[j] = t->held[j - 1];
    t->held[i] = (uint8_t)note;
    t->n_held++;
}

static void held_remove(slot_state_t *t, int note)
{
    int i, j;
    for (i = 0; i < t->n_held; i++)
        if (t->held[i] == note) {
            for (j = i; j < t->n_held - 1; j++)
                t->held[j] = t->held[j + 1];
            t->n_held--;
            return;
        }
}

static float step_len(int div, int step)   /* samples, with swing on the pairs */
{
    float beats = SYN_DIV_BEATS[div < 0 ? 0 : div >= SYN_NDIV ? SYN_NDIV - 1 : div];
    float bpm = f_clamp(syn_clk.bpm, 30.0f, 300.0f), len = beats * 60.0f / bpm * SYN_SR;
    float sw = f_clamp(syn_clk.swing, 0.0f, 0.5f) * 0.5f;
    return (step & 1) ? len * (1.0f - sw) : len * (1.0f + sw);
}

/* the steps of RATE div the shared clock has passed (swing on the pairs, as step_len); *f: how far into this one,
 * 0..1. 32-bit integers in 1/24 beats (no 64-bit maths) */
static int32_t grid_n(int div, float *f)
{
    float sw = f_clamp(syn_clk.swing, 0.0f, 0.5f) * 0.5f, u = clk_frac * 24.0f, rem, first;
    int32_t d = DIV_24[div < 0 ? 0 : div >= SYN_NDIV ? SYN_NDIV - 1 : div], pair = 2 * d;
    int32_t t = clk_whole * 24 + (int32_t)u, pn = t / pair;
    rem = (float)(t - pn * pair) + (u - (float)(int32_t)u);
    first = (float)d * (1.0f + sw);
    if (rem < first) {
        *f = rem / first;
        return 2 * pn;
    }
    *f = (rem - first) / ((float)d * (1.0f - sw));
    return 2 * pn + 1;
}

/* a sequence or ARP starts (before it is marked running): with nothing else running the clock starts again at beat
 * 0 and the first step plays at once (-1); else it waits for the clock's next step of div, and *step is set so that
 * step is the one it would have reached since the clock started */
static int32_t clk_join(int div, int steps, int32_t *step)
{
    float f;
    int o;
    int32_t n;
    for (o = 0; o < NSLOTS; o++)
        if (ss[o].seq_playing || ss[o].arp_running)
            break;
    if (o == NSLOTS && !(follow() && ext_run)) {   /* (a followed clock keeps its place: the master's) */
        clk_whole = 0;
        clk_frac = 0.0f;
        clk_on = 1;
        *step = -1;
        return -1;
    }
    n = grid_n(div, &f);
    *step = n % steps;
    return n;
}

static int clk_step(int div, int32_t *n, int32_t *g)   /* 1: the clock passed div's next step (once a chunk); a new
                                                          RATE counts on from where the clock is, without a step */
{
    float f;
    int32_t k = grid_n(div, &f);
    if (div != *g) {
        *g = div;
        if (*n >= 0) {
            *n = k;
            return 0;
        }
    }
    if (k == *n)
        return 0;
    *n = k;
    return 1;
}

static void extend_src(int s, int src, int note, int32_t add)   /* a generated note held on: its gate longer */
{
    int i;
    for (i = 0; i < SYN_VOICES; i++)
        if (vc[i].slot == s && vc[i].src == src && vc[i].note == note && vc[i].stage != ST_IDLE &&
            vc[i].stage < ST_REL && vc[i].left > 0)
            vc[i].left += add;
}

/* STRING's strum (docs/PLAN-V2.md section 8.4): notes (low to high) played one string after another, STRUM apart,
 * from the lowest (a down stroke) or the highest (up), each a little softer than the one before; RING: no gate, they
 * sound until the next stroke releases them. v: the window's value at the step (FRACTAL: below 0 strokes up) */
static void strum(int s, const uint8_t *notes, int n, int vel, int src, int32_t gate, float v)
{
    slot_state_t *t = &ss[s];
    const syn_params_t *p = &syn_par[s];
    int i, up, nv = n > SYN_STRUM_N ? SYN_STRUM_N : n;
    int32_t ds = (int32_t)(p->str_strum * SYN_SR);
    switch (p->str_stroke) {
    case STK_UP: up = 1; break;
    case STK_ALT: up = t->stk_up; t->stk_up ^= 1u; break;
    case STK_FRACTAL: up = v < 0.0f; break;
    default: up = 0; break;
    }
    if (p->str_ring)
        gate = 0;
    for (i = 0; i < nv; i++) {         /* (more notes than strings: the stroke's first six) */
        int note = notes[up ? n - 1 - i : i], vv = vel - 6 * i;
        vv = vv < 30 ? 30 : vv;
        if (i == 0 || ds < (int32_t)SYN_CHUNK) {
            voice_on(s, note, vv, src, gate, 1);
        } else if (t->npq < SYN_STRUM_N) {
            t->pq[t->npq].wait = ds * i;
            t->pq[t->npq].gate = gate;
            t->pq[t->npq].note = (uint8_t)note;
            t->pq[t->npq].vel = (uint8_t)vv;
            t->pq[t->npq].src = (uint8_t)src;
            t->npq++;
        }
    }
}

static void strum_chunk(int s)         /* the strum's strings whose time has come */
{
    slot_state_t *t = &ss[s];
    int k, j = 0;
    for (k = 0; k < t->npq; k++) {
        t->pq[k].wait -= (int32_t)SYN_CHUNK;
        if (t->pq[k].wait <= 0)
            voice_on(s, t->pq[k].note, t->pq[k].vel, t->pq[k].src, t->pq[k].gate, 1);
        else
            t->pq[j++] = t->pq[k];
    }
    t->npq = (uint8_t)j;
}

static int strumming(int s) { return SYN_ENGINE[s] == ENG_FRACTAL && syn_par[s].str_strum > 0.0f; }

/* the SEQ's chord on note (STRING's CHORD): in the key by its degrees (a note outside it, or CHROMATIC: major),
 * low to high */
static int chord_notes(const syn_params_t *p, int note, uint8_t *out)
{
    int k, n = 1, base = 60 + p->root;
    out[0] = (uint8_t)note;
    if (p->str_chord == CHD_POWER) {
        out[1] = (uint8_t)(note + 7);
        out[2] = (uint8_t)(note + 12);
        n = 3;
    } else if (p->str_chord == CHD_TRIAD || p->str_chord == CHD_SEVENTH) {
        n = p->str_chord == CHD_TRIAD ? 3 : 4;
        for (k = 1; k < n; k++) {
            static const int8_t MAJ[4] = {0, 4, 7, 11};
            int m = scale_has(p->scale, p->root, note) && scale_note(p->scale, 7) >= 12   /* (not chromatic) */
                        ? base + scale_note(p->scale, scale_degree(p->scale, p->root, base, note) + 2 * k)
                        : note + MAJ[k];
            out[k] = (uint8_t)(m > 127 ? 127 : m);
        }
    }
    return n;
}

/* the pool is the held notes, low to high, spread over the window's height; a step plays the one nearest the curve
 * (docs/PLAN-V2.md section 6.9). FRAC CHG: the same note again is held on instead of played again. The order modes
 * (UP .. RANDOM) step through the held notes instead */
static void arp_fire(int s)
{
    slot_state_t *t = &ss[s];
    const syn_params_t *p = &syn_par[s];
    int steps = p->arp_steps < 1 ? 1 : p->arp_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : p->arp_steps, note;
    float len;
    int32_t gate;
    t->arp_step = (t->arp_step + 1) % steps;
    len = step_len(p->arp_div, (int)(t->arp_n & 1));   /* (swing by the clock's step, as grid_n times it) */
    if (!t->n_held) {
        release_src_note(s, SRC_ARP, -1);
        t->arp_last = -1;
        return;
    }
    if (p->arp_order >= AM_UP)
        note = t->held[mus_arp_order(p->arp_order - AM_UP, t->arp_pos++, t->n_held)];
    else
        note = t->held[mus_arp_index(syn_pat[s].arp_v[t->arp_step], t->n_held)];
    gate = (int32_t)(len * (t->agate > 0.0f ? t->agate : p->arp_gate));
    if (strumming(s)) {                /* STRING's strum: every step strokes all the held notes */
        release_src_note(s, SRC_ARP, -1);
        strum(s, t->held, t->n_held, 100, SRC_ARP, gate, syn_pat[s].arp_v[t->arp_step]);
        t->arp_last = -1;
        return;
    }
    if (p->arp_order == AM_FRACCHG && note == t->arp_last) {   /* not played again: held on if it still sounds */
        extend_src(s, SRC_ARP, note, (int32_t)len);
        return;
    }
    release_src_note(s, SRC_ARP, -1);
    voice_on(s, note, 100, SRC_ARP, gate, 1);
    t->arp_last = note;
}

static int rec_shift(const syn_params_t *p, int note, int t)   /* a recorded note moved t scale degrees */
{
    int base = 60 + p->root;
    if (!t)
        return note;
    if (scale_has(p->scale, p->root, note))   /* in the key: by degrees, so it stays in the key */
        return base + scale_note(p->scale, scale_degree(p->scale, p->root, base, note) + t);
    return note + scale_note(p->scale, t);    /* outside it: by the semitones the root degree moves */
}

static void seq_fire(int s)
{
    slot_state_t *t = &ss[s];
    const syn_params_t *p = &syn_par[s];
    const syn_pattern_t *pt = &syn_pat[s];
    int steps = p->seq_steps < 1 ? 1 : p->seq_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : p->seq_steps;
    int i, j, k, r, note = -1, vel = 0;
    float len, held;
    i = t->seq_step = (t->seq_step + 1) % steps;
    len = t->seq_len = step_len(p->seq_div, (int)(t->seq_n & 1));   /* (the clock's step: with an odd STEPS the
                                                                          pattern's would swap long and short) */
    r = pt->rec_note[i];
    if (r == RS_TIE)                   /* SUSTAIN: the note before sounds on (its gate reached past this step) */
        return;
    if (r >= RS_NOTE0) {               /* a recorded note */
        note = rec_shift(p, r, t->transpose);
        vel = pt->rec_vel[i] ? pt->rec_vel[i] : 100;
    } else if (r == RS_GEN && pt->seq_gate[i]) {
        note = 60 + p->root + scale_note(p->scale, pt->seq_deg[i] + t->transpose);
        vel = pt->seq_vel[i];
    }
    if (i == t->rec_skip) {            /* just played in by hand: it sounds already */
        t->rec_skip = -1;
        return;
    }
    if (note < 0 || !p->seq_on)
        return;
    while (note > 108)
        note -= 12;
    while (note < 24)
        note += 12;
    held = 0.0f;                       /* the SUSTAIN steps after it: held through them, the gate in the last one */
    for (k = 1, j = (i + 1) % steps; k < steps && pt->rec_note[j] == RS_TIE; k++, j = (j + 1) % steps) {
        held += len;
        len = step_len(p->seq_div, (int)((t->seq_n + k) & 1));
    }
    release_src_note(s, SRC_SEQ, -1);
    held += len * (t->sgate > 0.0f ? t->sgate : p->seq_gate);
    t->seq_held = t->seq_len > 0.0f ? held / t->seq_len : 0.0f;
    if (SYN_ENGINE[s] == ENG_FRACTAL && (p->str_chord != CHD_NOTE || p->str_strum > 0.0f)) {   /* its chord */
        uint8_t ch[4];
        strum(s, ch, chord_notes(p, note, ch), vel, SRC_SEQ, (int32_t)held, pt->seq_v[i]);
        return;
    }
    voice_on(s, note, vel, SRC_SEQ, (int32_t)held, 1);
}

static void drum_fire(int s)           /* the drums' next step */
{
    slot_state_t *t = &ss[s];
    const syn_params_t *p = &syn_par[s];
    int steps = p->seq_steps < 1 ? 1 : p->seq_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : p->seq_steps, i, tr;
    i = t->seq_step = (t->seq_step + 1) % steps;
    t->seq_len = step_len(p->seq_div, (int)(t->seq_n & 1));
    if (!p->seq_on)
        return;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int v = syn_drum[tr][i];
        if (t->rec_skip == i + SYN_MAX_STEPS * (tr + 1)) {   /* just played in by hand: it sounds already */
            t->rec_skip = -1;
            continue;
        }
        if (v)
            drum_hit(s, tr, v >= 2 ? 127 : 90, 0.0f, SYN_TRACK_GM[tr], 1);
    }
}

/* 1: the sequence plays its next step now. (Appendix T) while it waits for seq_at its steps are silent (counted on
 * the clock); at seq_at it plays step 1 at once, then steps on the clock's grid again */
static int seq_due(slot_state_t *t, const syn_params_t *p)
{
    int due;
    if (!t->seq_playing || ext_hold())
        return 0;
    due = clk_step(p->seq_div, &t->seq_n, &t->seq_g);
    if (t->seq_at < 0)
        return due;
    if (clk_tk() < t->seq_at)
        return 0;
    t->seq_at = -1;
    t->seq_step = -1;
    return 1;
}

static void seq_begin(slot_state_t *t, int32_t t0)   /* (Appendix T) the sequence starts from step 1 at tick t0 */
{
    t->seq_t0 = t0;
    t->seq_at = -1;
    t->seq_gen++;
}

static void clock_chunk(int s)
{
    slot_state_t *t = &ss[s];
    volatile syn_status_t *st = &syn_st[s];
    const syn_params_t *p = &syn_par[s];
    float f = 0.0f;
    if (t->npq)
        strum_chunk(s);
    if (SYN_ENGINE[s] == ENG_DRUMS) {  /* the drums' sequencer: no ARP */
        if (seq_due(t, p))
            drum_fire(s);
    } else if (p->arp_mode != ARP_OFF && t->n_held) {
        if (!t->arp_running) {         /* the first key: at once, or on the clock's next step if it runs */
            int steps = p->arp_steps < 1 ? 1 : p->arp_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : p->arp_steps;
            t->arp_n = clk_join(p->arp_div, steps, &t->arp_step);
            t->arp_g = p->arp_div;
            t->arp_running = 1;
            t->arp_pos = 0;
        }
        if (clk_step(p->arp_div, &t->arp_n, &t->arp_g))
            arp_fire(s);
    } else if (t->arp_running) {
        t->arp_running = 0;
        t->arp_step = -1;
        t->arp_last = -1;
        release_src_note(s, SRC_ARP, -1);
    }
    if (SYN_ENGINE[s] != ENG_DRUMS && seq_due(t, p))
        seq_fire(s);
    if (t->seq_playing)
        grid_n(p->seq_div, &f);
    st->arp_step = t->arp_running ? t->arp_step : -1;
    st->arp_pos = t->arp_pos;
    st->seq_held = t->seq_held;
    st->seq_step = t->seq_playing ? t->seq_step : -1;
    st->seq_playing = t->seq_playing;
    st->arp_held = t->n_held;
    for (int k = 0; k < t->n_held; k++)
        st->held[k] = t->held[k];
    st->arp_note = t->arp_running ? t->arp_last : -1;
    st->seq_pos = f_clamp(f, 0.0f, 1.0f);
    st->transpose = t->transpose;
    st->song_tk = t->seq_playing ? clk_tk() - t->seq_t0 : 0;
    st->song_gen = t->seq_gen;
}

/* (Appendix L) mask's sequences from step 1, all at once, with every running ARP, the clock from beat 0 */
static void restart_all(int mask)
{
    int k, o;
    clk_whole = 0;
    clk_frac = 0.0f;
    clk_on = 1;
    for (o = 0; o < NSLOTS; o++) {
        slot_state_t *u = &ss[o];
        if (mask >> o & 1) {
            u->seq_playing = 1;
            seq_begin(u, 0);
            u->seq_step = u->seq_n = -1;
            u->seq_g = syn_par[o].seq_div;
            u->stk_up = 0;
            u->rec_skip = -1;
            for (k = 0; k < SYN_NLFO; k++)
                if (syn_par[o].lfo_sync[k])
                    lfo_restart(o, k);
        }
        if (u->arp_running) {
            u->arp_step = u->arp_n = -1;
            u->arp_g = syn_par[o].arp_div;
            u->arp_pos = 0;
        }
    }
}

/* (Appendix M) SEND: this chunk's ticks (pos0: the clock's place before it, in ticks; tps: ticks a sample), Start
 * when the transport starts (or goes back to beat 0), Stop when it stops; stopped, the ticks go on at the tempo */
static void clock_send(float pos0, uint32_t c, uint32_t m, float tps)
{
    if (clk_on) {
        int32_t t = clk_whole * 24 + (int32_t)(clk_frac * 24.0f);
        if (!snd_on || snd_restart || t < snd_tick) {   /* (the clock's tick 0 is the first after Start) */
            syn_clock_out(CO_START, (float)c);
            snd_tick = -1;
            snd_restart = 0;
            if (pos0 > (float)t)
                pos0 = 0.0f;
        }
        while (snd_tick < t) {
            float at = (float)c + ((float)(snd_tick + 1) - pos0) / tps;
            snd_tick++;
            syn_clock_out(CO_TICK, f_clamp(at, (float)c, (float)(c + m)));
        }
    } else {
        if (snd_on) {
            syn_clock_out(CO_STOP, (float)c);
            snd_free = 0.0f;
        }
        snd_free += (float)m * tps;
        while (snd_free >= 1.0f) {
            snd_free -= 1.0f;
            syn_clock_out(CO_TICK, (float)(c + m) - snd_free / tps);
        }
    }
    snd_on = clk_on;
}

void synth_clock_in(int what, uint32_t t24, int32_t v)
{
    int o, mask = 0;
    switch (what) {
    case CI_TICK:                      /* the tempo from the last beat of ticks (a gap over 0.5 s starts anew) */
        if (ext_n && t24 - ext_t[(ext_w + EXT_N - 1) % EXT_N] > 12000000u)
            ext_n = 0;
        ext_t[ext_w] = t24;
        ext_w = (ext_w + 1) % EXT_N;
        if (ext_n < EXT_N)
            ext_n++;
        if (ext_n >= 3) {
            uint32_t dt = t24 - ext_t[(ext_w + EXT_N - ext_n) % EXT_N];
            if (dt)                    /* (ext_n - 1) ticks in dt / 24e6 s: bpm = 60 x 24e6 / (24 x dt / (n - 1)) */
                syn_ext.bpm = f_clamp(6.0e7f * (float)(ext_n - 1) / (float)dt, 30.0f, 300.0f);
        }
        ext_quiet = 0;
        if (!follow() || !ext_run)
            break;
        ext_pos++;
        if (ext_wait)                  /* the first tick after Start (or Continue): the clock goes from where it is */
            ext_wait = 0;
        else if (clk_ticks() < (float)ext_pos)   /* fallen behind: to the tick */
            clk_set_ticks((float)ext_pos);
        break;
    case CI_START:                     /* every sequence that is on, from step 1 at the first tick */
        if (!follow())
            break;
        for (o = 0; o < NSLOTS; o++)
            if (ss[o].seq_playing)
                mask |= 1 << o;
        restart_all(mask);
        ext_run = ext_wait = 1;
        ext_pos = -1;
        ext_spp = 0;
        break;
    case CI_CONT:                      /* from Song Position: each sequence at the step it would have reached */
        if (!follow())
            break;
        clk_set_ticks((float)ext_spp);
        clk_on = 1;
        for (o = 0; o < NSLOTS; o++) {
            slot_state_t *u = &ss[o];
            const syn_params_t *q = &syn_par[o];
            float f;
            int32_t k;
            if (u->seq_playing) {
                int steps = q->seq_steps < 1 ? 1 : q->seq_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : q->seq_steps;
                k = grid_n(q->seq_div, &f);
                if (f < 0.02f)         /* (on a step: it plays at the first tick) */
                    k--;
                u->seq_n = k;
                u->seq_step = (k % steps + steps) % steps;
                u->seq_g = q->seq_div;
                seq_begin(u, 0);       /* (a song finds its entry from the Song Position) */
            }
            if (u->arp_running) {
                u->arp_n = grid_n(q->arp_div, &f);
                u->arp_g = q->arp_div;
            }
        }
        ext_run = ext_wait = 1;
        ext_pos = ext_spp - 1;
        break;
    case CI_STOP:                      /* the sequences stop sounding, and stay on for the next Start */
        if (!follow())
            break;
        ext_run = ext_wait = 0;
        for (o = 0; o < NSLOTS; o++)
            release_src_note(o, SRC_SEQ, -1);
        break;
    case CI_SPP:                       /* (in 16ths: 6 ticks each) */
        ext_spp = v * 6;
        break;
    }
}

static void handle(uint32_t e)
{
    uint32_t type = e >> 26;
    int s = (int)((e >> 24) & 3u), a = (int)((e >> 8) & 0xFFFFu), b = (int)(e & 0xFFu);
    slot_state_t *t;
    const syn_params_t *p;
    if (s >= NSLOTS || (type == EV_NOTE_ON && a > 127))
        return;
    t = &ss[s];
    p = &syn_par[s];
    if (SYN_ENGINE[s] == ENG_DRUMS && (type == EV_NOTE_ON || type == EV_NOTE_OFF)) {   /* one-shots: no note off */
        if (type == EV_NOTE_ON)
            drum_note(s, a, (b & 0x7F) ? (b & 0x7F) : 100, !(b & SYN_NO_ECHO));
        return;
    }
    switch (type) {
    case EV_NOTE_ON:
        t->sus_mask[(a >> 5) & 3] &= ~(1u << (a & 31));   /* (played again: its key holds it) */
        if (t->keys_down == 0) {       /* the first key: LFOs set to FIRST restart; a latched chord is replaced */
            int k;
            for (k = 0; k < SYN_NLFO; k++)
                if (p->lfo_retrig[k] == RT_FIRST)
                    lfo_restart(s, k);
            if (p->latch && p->arp_mode == ARP_OFF)
                release_src_note(s, SRC_KEY, -1);
        }
        if (p->arp_mode != ARP_OFF) {
            if (p->arp_mode == ARP_LATCH && t->keys_down == 0)
                t->n_held = 0;         /* a new chord replaces the latched one */
            held_add(t, a);
        } else if (t->seq_playing && p->seq_on && p->seq_keys == KEYS_TRANSPOSE && !p->rec_live && a >= 0) {
            t->transpose = scale_degree(p->scale, p->root, 60 + p->root, a);
        } else {
            voice_on(s, a, (b & 0x7F) ? (b & 0x7F) : 100, SRC_KEY, 0, !(b & SYN_NO_ECHO));
        }
        t->keys_down++;
        break;
    case EV_NOTE_OFF:
        if (t->keys_down)
            t->keys_down--;
        if (t->sus && a >= 0 && a < 128) {   /* (Appendix M) the pedal holds it: released when it lifts */
            t->sus_mask[a >> 5] |= 1u << (a & 31);
            break;
        }
        if (p->arp_mode != ARP_LATCH)
            held_remove(t, a);
        if (!p->latch || p->arp_mode != ARP_OFF)   /* LATCH: the keys' notes stay until the next chord */
            release_src_note(s, SRC_KEY, a);
        break;
    case EV_ALL_OFF:
        t->n_held = 0;
        t->keys_down = 0;
        t->sus_mask[0] = t->sus_mask[1] = t->sus_mask[2] = t->sus_mask[3] = 0;
        release_src_note(s, SRC_KEY, -1);
        release_src_note(s, SRC_ARP, -1);
        release_src_note(s, SRC_SEQ, -1);
        break;
    case EV_ARP_CLEAR:
        t->n_held = 0;
        break;
    case EV_REC_SKIP:
        t->rec_skip = a;
        break;
    case EV_SEQ_PLAY: {                /* (Appendix H: PLAY starts the edited slot's sequence; Appendix L: on the
                                          shared clock, so in step with any other slot's sequence or ARP) */
        int k, steps = p->seq_steps < 1 ? 1 : p->seq_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : p->seq_steps;
        if (t->seq_playing)
            break;
        t->seq_n = clk_join(p->seq_div, steps, &t->seq_step);
        t->seq_g = p->seq_div;
        t->seq_playing = 1;
        {                              /* (Appendix T) where step 1 was (or will be): a song counts its bars from it */
            int32_t now = clk_tk(), bar = now - now % 96;
            if (t->seq_n < 0)          /* (the clock started again: step 1 now) */
                seq_begin(t, 0);
            else if (b == 1) {         /* a song's start: step 1 on the next bar line */
                seq_begin(t, bar + 96);
                t->seq_at = bar + 96;
            } else                     /* joined at the step it would have reached: from the bar line before */
                seq_begin(t, bar);
        }
        t->stk_up = 0;                 /* (ALTERNATE starts down)*/
        t->rec_skip = -1;
        for (k = 0; k < SYN_NLFO; k++) /* clocked LFOs line up with the transport (at their PHASE) */
            if (p->lfo_sync[k])
                lfo_restart(s, k);
        break;
    }
    case EV_SEQ_ALL:                   /* (Appendix L, long PLAY) a: the slots whose sequences start again from step
                                          1, all at once, with every running ARP; the clock from beat 0 */
        if (!follow()) {               /* (a followed clock: the master's Start does it) */
            restart_all(a);
            snd_restart = 1;
        }
        break;
    case EV_SUS:                       /* (Appendix M) the sustain pedal: up releases the notes let go meanwhile */
        t->sus = a != 0;
        if (!t->sus) {
            int k;
            for (k = 0; k < 128; k++)
                if (t->sus_mask[k >> 5] >> (k & 31) & 1u) {
                    if (p->arp_mode != ARP_LATCH)
                        held_remove(t, k);
                    if (!p->latch || p->arp_mode != ARP_OFF)
                        release_src_note(s, SRC_KEY, k);
                }
            t->sus_mask[0] = t->sus_mask[1] = t->sus_mask[2] = t->sus_mask[3] = 0;
        }
        break;
    case EV_WHEEL:
        t->wheel = (float)a * (1.0f / 127.0f);
        break;
    case EV_PRESS:
        t->press = (float)a * (1.0f / 127.0f);
        break;
    case EV_SEQ_AT:                    /* (Appendix T) a song's next entry: step 1 again at bar a */
        if (t->seq_playing)
            t->seq_at = t->seq_t0 + a * 96;
        break;
    case EV_SEQ_STOP:
        t->seq_playing = 0;
        t->seq_at = -1;
        release_src_note(s, SRC_SEQ, -1);
        break;
    case EV_BEND:                      /* a: 14-bit, 8192 centre */
        t->bend = (float)(a - 8192) * (1.0f / 8192.0f) * p->bend_range;
        break;
    }
}

void synth_event_now(int slot, uint32_t type, int32_t a, int32_t b) { handle(ev_pack(slot, type, a, b)); }

/* --------------------------------------------------------------- set-up --- */
void synth_init(int16_t *delay_buf, float *cho_buf, int16_t *str_buf)
{
    uint32_t i;
    int s;
    for (s = 0; s < SYN_VOICES; s++) {  /* the strings' lines: each voice's SYN_OSC */
        vc[s].line = str_buf + (uint32_t)s * SYN_OSC * SYN_STR_N;
        for (i = 0; i < SYN_OSC * SYN_STR_N; i++)
            vc[s].line[i] = 0;
        for (i = 0; i < SYN_OSC; i++)
            vc[s].o[i].dead = 1;
    }
    syn_clk.bpm = 120.0f;
    syn_clk.swing = 0.0f;
    for (s = 0; s < NSLOTS; s++) {
        slot_state_t *t = &ss[s];
        for (i = 0; i < SYN_OSC; i++) {
            t->osc[i].pub_gap = 2048.0f;   /* (a first table: the longest fade) */
            t->ctk[i] = 1.0f;
        }
        t->dly_n = s ? SYN_DLY_N2 : SYN_DLY_N;
        t->dly = delay_buf ? delay_buf + (s ? SYN_DLY_N + (uint32_t)(s - 1) * SYN_DLY_N2 : 0u) : 0;
        t->cho = cho_buf ? cho_buf + (uint32_t)s * SYN_CHO_N : 0;
        for (i = 0; t->dly && i < t->dly_n; i++)
            t->dly[i] = 0;
        for (i = 0; t->cho && i < SYN_CHO_N; i++)
            t->cho[i] = 0.0f;
        t->arp_step = t->seq_step = -1;
        t->arp_last = t->rec_skip = t->seq_at = -1;
        t->glide_from = -1.0f;
        syn_st[s].arp_step = syn_st[s].seq_step = -1;
        syn_st[s].last_note = syn_st[s].arp_note = -1;
    }
}

void synth_defaults(syn_params_t *p)
{
    int i;
    p->atk = p->e2atk = 0.005f;
    p->dec = p->e2dec = 0.4f;
    p->sus = p->e2sus = 0.6f;
    p->rel = p->e2rel = 0.3f;
    p->cutoff = 6000.0f;
    p->reso = 0.2f;
    p->keytrack = 0.5f;
    p->ftype = FT_LOW;
    p->drive = 0.1f;
    p->dist_type = XT_FUZZ;
    p->dist_amt = 0.0f;
    p->dist_tone = 0.7f;
    p->dist_mix = 1.0f;
    p->comp_amt = 0.0f;
    p->comp_atk = 0.005f;
    p->comp_rel = 0.15f;
    p->comp_mix = 1.0f;
    p->dly_time = 0.25f;
    p->dly_fb = 0.35f;
    p->dly_mix = 0.2f;
    p->cho_type = CHO_CHORUS;
    p->cho_rate = 0.5f;
    p->cho_depth = 0.4f;
    p->cho_mix = 0.3f;
    for (i = 0; i < SYN_NLFO; i++) {
        p->lfo_hz[i] = 2.0f;
        p->lfo_phase[i] = 0.0f;
        p->lfo_sync[i] = 0;
        p->lfo_div[i] = 4 + SYN_LDIV_OLD;   /* (1/4) */
        p->lfo_retrig[i] = RT_FREE;
        p->lfo_on[i] = 1;
    }
    for (i = 0; i < SYN_EX; i++) {
        p->ex_atk[i] = 0.005f;
        p->ex_dec[i] = 0.4f;
        p->ex_sus[i] = 0.6f;
        p->ex_rel[i] = 0.3f;
        p->ex_on[i] = 0;
    }
    p->arp_mode = ARP_OFF;
    p->arp_div = 8;
    p->arp_order = AM_FRACTAL;
    for (i = 0; i < SYN_OSC; i++) {    /* OSC1 alone, a table */
        syn_osc_t *q = &p->osc[i];
        q->kind = OK_TABLE;
        q->noise = 0;
        q->level = i ? 0.0f : 1.0f;
        q->semi = 0.0f;
        q->mode = OM_MIX;
        q->p[0] = 2.0f;
        q->p[1] = 0.4f;
        q->p[2] = 0.25f;
        q->p[3] = 0.5f;
        q->drive = 1.0f;
        q->edge = 0;
    }
    p->arp_steps = 8;
    p->arp_gate = 0.6f;
    p->seq_steps = 16;
    p->seq_div = 8;
    p->seq_keys = KEYS_TRANSPOSE;
    p->seq_gate = 0.5f;
    p->scale = 1;
    p->root = 0;
    p->voices = SYN_VOICES;
    p->bend_range = 2.0f;
    p->seq_on = 1;
    p->flt_on = 1;
    p->dly_on = 1;
    p->cho_on = 0;
    p->env2_on = 1;
    p->latch = 0;
    p->level = 1.0f;
    p->pan = 0.0f;
    p->glide = 0.0f;
    p->mtx_on = 1;
    p->str_strum = 0.0f;
    p->str_stroke = STK_DOWN;
    p->str_chord = CHD_NOTE;
    p->str_ring = 0;
    for (i = 0; i < SYN_TRACKS; i++) {
        p->dr_tune[i] = 0.0f;
        p->dr_dec[i] = p->dr_tone[i] = 0.5f;
        p->dr_lev[i] = 0.8f;
        p->dr_pan[i] = p->dr_drive[i] = 0.0f;
        p->dr_swp[i] = p->dr_bend[i] = p->dr_snap[i] = p->dr_nois[i] = p->dr_atk[i] = 0;
        p->dr_vel[i] = 100;
    }
    for (i = 0; i < SYN_ROWS; i++) {
        p->row[i].src = SM_OFF;
        p->row[i].dst = MD_NONE;
        p->row[i].depth = p->row[i].unit = 0.0f;
    }
}

void syn_set_osc(int slot, int osc, const syn_tab_t *mip) { ss[slot].osc[(unsigned)osc % SYN_OSC].osc_tab = mip; }
int syn_osc_uses(int slot, int osc, const syn_tab_t *mip)
{
    const osc_state_t *o = &ss[slot].osc[(unsigned)osc % SYN_OSC];
    return mip == o->osc_tab || mip == o->cur || mip == o->prev;
}
void syn_osc_settle(void)
{
    int s, k;
    for (s = 0; s < NSLOTS; s++)
        for (k = 0; k < SYN_OSC; k++) {
            osc_state_t *o = &ss[s].osc[k];
            o->cur = o->seen = o->osc_tab;
            o->prev = 0;
        }
}
void syn_set_lfo(int slot, int which, const int16_t *tab) { ss[slot].lfo_tab[which < SYN_NLFO ? which : 0] = tab; }
void syn_set_exc(int slot, const float *tab) { ss[slot].exc_tab = tab; }
void synth_shed(void) { shed_req = 1u; }

void synth_panic(void)
{
    int i, s;
    for (i = 0; i < SYN_VOICES; i++)
        vc[i].stage = ST_IDLE;
    for (i = 0; i < SYN_TRACKS; i++)
        dv[i].on = 0;
    for (s = 0; s < NSLOTS; s++) {
        for (i = 0; i < 4; i++)
            syn_st[s].notes[i] = 0;
        ss[s].n_held = 0;
        ss[s].keys_down = 0;
    }
}

/* --------------------------------------------------------------- render --- */
static inline __attribute__((always_inline)) float tab_read(const float *t, uint32_t len, float ph)
{
    float x = ph * (float)len, fr;
    uint32_t i = (uint32_t)x;
    fr = x - (float)i;
    i &= len - 1u;
    return t[i] + (t[(i + 1u) & (len - 1u)] - t[i]) * fr;
}

static inline __attribute__((always_inline)) float tab16(const syn_tab_t *t, uint32_t len, float ph)   /* an oscillator table's level (x SYN_TQ) */
{
    float x = ph * (float)len, fr, a;
    uint32_t i = (uint32_t)x;
    fr = x - (float)i;
    i &= len - 1u;
    a = (float)t[i];
    return a + ((float)t[(i + 1u) & (len - 1u)] - a) * fr;
}

static inline float fund(const syn_tab_t *t, float ph)   /* the table's fundamental: past the last level (x SYN_TQ) */
{
    return (float)t[SYN_MIP_SIZE - 2] * f_cos_turn(ph) + (float)t[SYN_MIP_SIZE - 1] * f_sin_turn(ph);
}

static float att_inc(float t) { return 1.0f / (f_max(t, 0.0005f) * SYN_SR); }
static float fall_coef_n(float t, uint32_t n)   /* fall_coef over n samples */
{
    return f_exp2(-1.4427f * 4.6f * (float)n / (f_max(t, 0.001f) * SYN_SR));
}

typedef struct {                       /* an oscillator for one chunk */
    const syn_tab_t *tab, *prev;       /* its table; the one this chunk fades from (0: none) */
    int fade;
    float fw0, fwstep;                 /* the new table's weight at the chunk's start, and per sample */
    float fshift;                      /* the old table read at p + w x fshift, the new at p - (1 - w) x fshift */
    uint32_t noise;                    /* NOISE: fresh random values a period (0: the table) */
    int kind, mode;                    /* OK_*; OM_* (OSC1: MIX) */
    float level, mul;                  /* LEVEL; its pitch as a ratio to the note's */
} osc_run_t;

typedef struct {                       /* a slot's values for one block, and for one chunk (the matrix's S results) */
    osc_run_t o[SYN_OSC];
    int act[SYN_OSC];                  /* the oscillators that run (heard, or acting on one that is) */
    float atk, dec, rel, e2a, e2d, e2r;   /* the envelopes' times (a voice with modulated times: its own coefs) */
    float atk_inc, sus, e2_inc, e2_sus;
    float dcm, rcm, e2dm, e2rm;        /* the same falls over a whole chunk (the envelopes move per chunk) */
    float ex_inc[SYN_EX], ex_dm[SYN_EX], ex_rm[SYN_EX], ex_sus[SYN_EX];   /* (Appendix N) ENV3's (never modulated) */
    int ex_on[SYN_EX];
    float cut, reso, keytrack, gcoef;
    int ftype, flt_on, env2_on, vmod, tmod;
    float deff[SYN_ROWS];              /* each row's depth this chunk */
    float src[SYN_NSRC];               /* the slot's sources this chunk (per-voice ones: the newest voice) */
    float sm[MD_N];                    /* the S destinations' sums this chunk */
    float drive, drive_norm, dmix, dfb, dtime, dfeed, gl, gr;
    float rvmix, rvdamp, rvg[4];       /* (v3.1) REVERB: DRY/WET, the combs' damping and feedbacks */
    int rv_on;                         /* ... in the chain and on */
    int drv_on, dist, comp;            /* DRIVE above 0; DIST's TYPE + 1 (0: off); COMP on */
    float xg, xo, xq, xiq, xk, xmix;   /* DIST: its gain and the level after it, CRUSH's steps and their inverse,
                                          TONE's pole, MIX */
    uint32_t xhold;                    /* CRUSH: samples each value is held */
    float cka, ckr, cg1, cmixc;        /* COMP: the follower's attack and release steps, the gain to reach, MIX */
    int cho_on, cho_type;
    int dly_on;                        /* (v3) the delay in the chain */
    uint8_t fx[4];                     /* (v3) the chain's order (FX_*) */
    float cmix, cd0, cd1[3], cd0v[3];  /* the chorus's mix; its taps' delays at the chunk's start and end */
    float mixl[SYN_CHUNK], mixr[SYN_CHUNK];
    int drm;                           /* DRUMS: */
    drum_run_t dr[SYN_TRACKS];         /* each track's values this chunk */
    float fa1, fa2, fa3, fkk, dgain;   /* the bus filter (FX1); the bus gain (AMP) */
} slot_run_t;

static void slot_block(int s, slot_run_t *r)   /* the slot's values for this block */
{
    const syn_params_t *p = &syn_par[s];
    int i;
    r->atk = p->atk;
    r->dec = p->dec;
    r->rel = p->rel;
    r->e2a = p->e2atk;
    r->e2d = p->e2dec;
    r->e2r = p->e2rel;
    r->atk_inc = att_inc(p->atk);
    r->sus = f_clamp(p->sus, 0.0f, 1.0f);
    r->e2_inc = att_inc(p->e2atk);
    r->e2_sus = f_clamp(p->e2sus, 0.0f, 1.0f);
    r->dcm = fall_coef_n(p->dec, SYN_CHUNK);
    r->rcm = fall_coef_n(p->rel, SYN_CHUNK);
    r->e2dm = fall_coef_n(p->e2dec, SYN_CHUNK);
    r->e2rm = fall_coef_n(p->e2rel, SYN_CHUNK);
    for (i = 0; i < SYN_EX; i++) {     /* (Appendix N) ENV3 */
        r->ex_on[i] = p->ex_on[i] && p->mtx_on;
        r->ex_inc[i] = att_inc(p->ex_atk[i]);
        r->ex_dm[i] = fall_coef_n(p->ex_dec[i], SYN_CHUNK);
        r->ex_rm[i] = fall_coef_n(p->ex_rel[i], SYN_CHUNK);
        r->ex_sus[i] = f_clamp(p->ex_sus[i], 0.0f, 1.0f);
    }
    r->cut = p->cutoff;
    r->reso = p->reso;
    r->keytrack = p->keytrack;
    r->ftype = p->ftype;
    r->flt_on = p->flt_on;
    r->env2_on = p->env2_on;
    r->gcoef = p->glide > 0.0005f ? 1.0f - f_exp2(-1.4427f * (float)SYN_CHUNK / (p->glide * SYN_SR)) : 1.0f;
    r->vmod = r->tmod = 0;
    r->drm = SYN_ENGINE[s] == ENG_DRUMS;
    osc_active(s, r->act);
    for (i = 0; i < SYN_OSC; i++) {
        const syn_osc_t *q = &p->osc[i];
        osc_run_t *o = &r->o[i];
        o->kind = q->kind;
        o->mode = i ? q->mode : OM_MIX;
        o->level = f_clamp(q->level, 0.0f, 1.0f);
        o->mul = f_exp2(q->semi * (1.0f / 12.0f));
    }
    for (i = 0; i < SYN_ROWS && p->mtx_on; i++) {
        int d = p->row[i].dst;
        if (p->row[i].src == SM_OFF || d == MD_NONE)
            continue;
        if (d < MD_S0)
            r->vmod = 1;
        if ((d >= MD_ATK && d <= MD_REL && d != MD_SUS) || (d >= MD_E2A && d <= MD_GLIDE && d != MD_E2S))
            r->tmod = 1;
    }
}

static int newest_voice(int s)
{
    int i, best = -1;
    uint32_t age = 0;
    for (i = 0; i < SYN_VOICES; i++)
        if (vc[i].stage != ST_IDLE && vc[i].slot == s && vc[i].age >= age) {
            age = vc[i].age;
            best = i;
        }
    return best;
}

static inline __attribute__((always_inline)) float chorus_delay(int type, float ph, float depth)   /* a tap's delay in samples at LFO phase ph */
{
    float u = 0.5f + 0.5f * f_sin_turn(ph);
    return type == CHO_FLANGER ? (0.0003f + 0.0057f * u * depth) * SYN_SR : (0.007f + 0.013f * u * depth) * SYN_SR;
}

static void slot_chunk(int s, slot_run_t *r, uint32_t m)   /* the clock, the LFOs and the matrix, for one chunk */
{
    slot_state_t *t = &ss[s];
    const syn_params_t *p = &syn_par[s];
    const syn_pattern_t *pt = &syn_pat[s];
    volatile syn_status_t *st = &syn_st[s];
    float *src = r->src, *sm = r->sm, rate, dr, crate, cdepth;
    int i, k, nv;
    clock_chunk(s);
    /* A new table fades in over about the time between tables (2.9 to 46 ms): a window that moves every frame (an
     * LFO on X) then moves continuously, never in steps. A table published during a fade waits for it; the fade
     * follows how often tables are published, not taken, so a wait never makes the next fade longer. */
    for (k = 0; k < SYN_OSC; k++) {
        osc_state_t *o = &t->osc[k];
        osc_run_t *ro = &r->o[k];
        if (o->osc_tab != o->seen) {
            float g = o->pub_since > 2048u ? 2048.0f : (float)o->pub_since;
            o->seen = o->osc_tab;
            o->pub_since = 0;
            o->pub_gap += (g - o->pub_gap) * 0.3f;
        }
        o->pub_since += m;
        if (!o->prev && o->osc_tab != o->cur) {
            /* a little longer than the time between publications, so a sliding window's glide never stops (a stop
             * and go at the frame rate is the zipper this fade is for); a table published meanwhile waits for it */
            uint32_t len = (uint32_t)(o->pub_gap * 1.1f + 16.0f);
            len = len < 128u ? 128u : len > 2048u ? 2048u : len;
            o->prev = o->cur;
            o->cur = o->osc_tab;
            o->fade_len = len / SYN_CHUNK * SYN_CHUNK;
            o->fade_pos = 0;
            o->fshift = 0.0f;
            if (o->prev && o->cur) {   /* the tags: how far the window slid between them */
                float d = syn_mip_tag(o->cur) - syn_mip_tag(o->prev);
                o->fshift = d - f_floor(d + 0.5f);
            }
        }
        ro->tab = o->cur;
        ro->prev = o->prev;
        ro->fade = ro->prev && ro->tab;
        if (ro->fade) {
            ro->fwstep = 1.0f / (float)o->fade_len;
            ro->fw0 = (float)o->fade_pos * ro->fwstep;
            ro->fshift = o->fshift;
        }
        ro->noise = p->osc[k].noise;
    }
    /* the sources */
    for (k = 0; k < SYN_NLFO; k++) {   /* (Appendix O: LFO3 as LFO1 and LFO2) */
        const int16_t *lt = t->lfo_tab[k];
        float v = 0.0f, ph = t->lfo_ph[k] + sm[LFO_MDPH[k]];
        ph -= f_floor(ph);
        if (lt && p->lfo_on[k] && p->lfo_cha[k]) {   /* CHAOS: x (about -20..20) to z (about 5..45) */
            float *z = t->lz[k];
            v = f_clamp(((1.0f - p->lfo_shape[k]) * z[0] * 0.05f + p->lfo_shape[k] * (z[2] - 25.0f) * 0.06f) *
                            (p->lfo_drive[k] > 1.0f ? p->lfo_drive[k] : 1.0f), -1.0f, 1.0f);
        } else if (lt && p->lfo_on[k]) {
            v = tab16(lt, SYN_LFO_N, ph) * (1.0f / SYN_LQ);
        }
        src[LFO_SM[k]] = v;
        st->lfo_phase[k] = ph;
        st->lfo_val[k] = v;
    }
    src[SM_MOD1] = p->macro[0];        /* (v3) the macros */
    src[SM_MOD2] = p->macro[1];
    src[SM_MOD3] = p->macro[2];
    src[SM_MOD4] = p->macro[3];
    src[SM_OFF] = 0.0f;
    src[SM_ARP] = pt->arp_v[t->arp_step > 0 && t->arp_step < SYN_MAX_STEPS ? t->arp_step : 0];
    k = t->seq_step > 0 && t->seq_step < SYN_MAX_STEPS ? t->seq_step : 0;
    src[SM_SEQ1] = pt->seq_v[k];
    src[SM_SEQ2] = pt->seq_gate[k] ? (float)pt->seq_vel[k] * (1.0f / 127.0f) : 0.0f;
    src[SM_PRESS] = t->press;
    src[SM_WHEEL] = t->wheel;
    nv = newest_voice(s);
    if (nv >= 0) {
        const voice_t *v = &vc[nv];
        src[SM_ENV1] = v->env;
        src[SM_ENV2] = p->env2_on ? v->env2 : 0.0f;
        src[SM_ENV3] = r->ex_on[0] ? v->ex[0] : 0.0f;
        src[SM_VEL] = v->vel;
        src[SM_KEY] = ((float)v->note - 60.0f) * (1.0f / 48.0f);
        src[SM_RAND] = v->rnd;
    } else {
        src[SM_ENV1] = src[SM_ENV2] = src[SM_VEL] = src[SM_KEY] = src[SM_RAND] = 0.0f;
        src[SM_ENV3] = 0.0f;
    }
    if (r->drm) {                      /* DRUMS: the last hit's */
        src[SM_VEL] = t->dvel;
        src[SM_RAND] = t->drnd;
    }
    /* the rows' depths (a row on a depth: from the base depths, one level), then the S destinations */
    for (i = 0; i < SYN_ROWS; i++)
        r->deff[i] = p->row[i].depth;
    for (i = 0; i < MD_N; i++)
        sm[i] = 0.0f;
    if (p->mtx_on) {
        for (i = 0; i < SYN_ROWS; i++) {
            int d = p->row[i].dst;
            if (d >= MD_DEPTH0 && d < MD_DEPTH0 + SYN_DROWS && p->row[i].src != SM_OFF)
                r->deff[d - MD_DEPTH0] += src[p->row[i].src] * p->row[i].depth * p->row[i].unit;
        }
        for (i = 0; i < SYN_ROWS; i++) {
            int d = p->row[i].dst;
            r->deff[i] = f_clamp(r->deff[i], -1.0f, 1.0f);
            if (d >= MD_S0 && d < MD_DEPTH0 && p->row[i].src != SM_OFF)
                sm[d] += src[p->row[i].src] * r->deff[i] * p->row[i].unit;
        }
    } else {
        for (i = 0; i < SYN_ROWS; i++)
            r->deff[i] = 0.0f;
    }
    for (i = 0; i < SYN_NSRC; i++)
        st->src[i] = src[i];
    for (i = 0; i < SYN_ROWS; i++)
        st->depth[i] = r->deff[i];
    /* the LFOs move on */
    for (k = 0; k < SYN_NLFO; k++) {
        rate = p->lfo_sync[k] ? f_clamp(syn_clk.bpm, 30.0f, 300.0f) / 60.0f /
                                    SYN_LDIV_BEATS[p->lfo_div[k] < 0 ? 0 : p->lfo_div[k] % SYN_NLDIV]
                              : p->lfo_hz[k];
        rate = f_clamp(rate * f_exp2(sm[LFO_MDRATE[k]]), 0.0f, 200.0f);   /* (Appendix N: to 100 Hz,
                                                                                         and the matrix's push) */
        t->lfo_ph[k] += rate * (float)m / SYN_SR;
        t->lfo_ph[k] -= f_floor(t->lfo_ph[k]);
        if (p->lfo_cha[k] && p->lfo_on[k]) {   /* CHAOS: the attractor on (Appendix N.7: while a row reads it), about one turn of a lobe per LFO cycle (Euler, in
                                          steps of at most 0.004) */
            float *z = t->lz[k], dt = rate * (float)m * (0.75f / SYN_SR), r = p->lfo_rho[k];
            int nst = 1 + (int)(dt * 250.0f), j;
            if (z[0] == 0.0f && z[1] == 0.0f && z[2] == 0.0f)   /* (the origin is still: the start's state) */
                lfo_restart(s, k);
            if (nst > 16)
                nst = 16;
            dt /= (float)nst;
            for (j = 0; j < nst; j++) {
                float dx = 10.0f * (z[1] - z[0]), dy = z[0] * (r - z[2]) - z[1], dz = z[0] * z[1] - (8.0f / 3.0f) * z[2];
                z[0] += dx * dt;
                z[1] += dy * dt;
                z[2] += dz * dt;
            }
            if (!(z[0] == z[0]) || f_abs(z[0]) > 100.0f || f_abs(z[2]) > 150.0f)   /* (never: a NaN or a blow-up) */
                lfo_restart(s, k);
        }
    }
    /* the S destinations' values */
    t->agate = f_clamp(p->arp_gate + sm[MD_AGATE], 0.05f, 1.0f);
    t->sgate = f_clamp(p->seq_gate + sm[MD_SGATE], 0.05f, 1.0f);
    {                                  /* (Appendix N.6) a slot silent past its tails (synth_render: slot_out isn't
                                          run): its effects' values aren't needed (the CPU) */
        int live = t->quiet < 2u * t->dly_n + SYN_CHO_N + SYN_CHUNK;
        for (k = 0; k < SYN_VOICES && !live; k++)
            live = vc[k].stage != ST_IDLE && vc[k].slot == s;
        for (k = 0; k < SYN_TRACKS && !live && r->drm; k++)
            live = dv[k].on;
        if (!live)
            return;
    }
    dr = f_clamp(p->drive + sm[MD_DRIVE], 0.0f, 1.0f);
    r->drv_on = dr > 0.004f;
    r->drive = 1.0f + 7.0f * dr * dr;
    r->drive_norm = 1.0f / f_soft(r->drive * 0.5f) * 0.5f;   /* about unity gain for a signal at half scale */
    r->dist = p->dist_amt > 0.004f ? p->dist_type + 1 : 0;
    __builtin_memcpy(r->fx, p->fx_order, sizeof r->fx);
    r->dly_on = p->dly_on;
    if (r->dist) {                     /* DIST (Appendix H) */
        float a = f_clamp(p->dist_amt, 0.0f, 1.0f), bits = 12.0f - 9.0f * a;
        r->xg = r->dist == XT_FOLD + 1 ? 1.0f + 7.0f * a : 1.0f + 30.0f * a * a;
        r->xo = 0.7f * f_rsqrt(r->xg);   /* (more gain, less level after it: about the dry's loudness) */
        r->xq = 4.0f * f_exp2(bits - 1.0f);   /* CRUSH: 12 .. 3 bits of a quarter scale (a slot's usual level) */
        r->xiq = 1.0f / r->xq;
        r->xhold = 1u + (uint32_t)(a * a * 23.0f);
        r->xk = 1.0f - f_exp2(-9.0647f * 500.0f * f_exp2(5.3f * f_clamp(p->dist_tone, 0.0f, 1.0f)) / SYN_SR);
        r->xmix = f_clamp(p->dist_mix, 0.0f, 1.0f);
    }
    r->comp = p->comp_amt > 0.004f;
    if (r->comp) {                     /* COMP: threshold 0 .. -30 dB, ratio 1 .. 8, half the loss made up; the gain
                                          from the follower as the chunk starts (the next chunk ramps to it) */
        float a = f_clamp(p->comp_amt, 0.0f, 1.0f), thr = -30.0f * a, ratio = 1.0f + 7.0f * a, mk, over, db;
        mk = -thr * (1.0f - 1.0f / ratio) * 0.5f;
        db = 6.0206f * f_log2(f_max(t->cenv, 1e-6f));
        over = db - thr;
        r->cg1 = f_exp2((mk - (over > 0.0f ? over * (1.0f - 1.0f / ratio) : 0.0f)) * 0.16609640f);
        r->cka = 1.0f - f_exp2(-1.4427f / (f_max(p->comp_atk, 0.0001f) * SYN_SR));
        r->ckr = 1.0f - f_exp2(-1.4427f / (f_max(p->comp_rel, 0.005f) * SYN_SR));
        r->cmixc = f_clamp(p->comp_mix, 0.0f, 1.0f);
    } else {
        t->cg = 1.0f;
        syn_st[s].comp_gain = 1.0f;
    }
    r->dmix = p->dly_on ? f_clamp(p->dly_mix + sm[MD_DMIX], 0.0f, 1.0f) : 0.0f;
    r->dfeed = p->dly_on ? 0.5f : 0.0f;   /* off: nothing new goes in (what is in dies away unheard) */
    r->dfb = f_clamp(p->dly_fb + sm[MD_DFB], 0.0f, 0.95f);
    r->dtime = f_clamp(p->dly_time + sm[MD_DTIME], 0.01f, syn_dly_max(s)) * (SYN_SR * 0.5f);   /* in the line's samples */
    {
        float lv = f_clamp(p->level + sm[MD_LEVEL], 0.0f, 2.0f), pan = f_clamp(p->pan + sm[MD_PAN], -1.0f, 1.0f);
        r->gl = lv * (pan > 0.0f ? 1.0f - pan : 1.0f);
        r->gr = lv * (pan < 0.0f ? 1.0f + pan : 1.0f);
    }
    r->rvmix = f_clamp(p->rv_mix + sm[MD_RVSEND], 0.0f, 1.0f);   /* (v3.1) REVERB */
    r->rv_on = p->rv_on && t->rv;
    if (t->rv && (r->rv_on || t->rv_quiet < (uint32_t)SYN_SR)) {   /* (the combs' feedback for the T60, at 22.05 kHz) */
        float t60 = f_clamp(p->rv_size, 0.2f, 10.0f);
        int j;
        for (j = 0; j < 4; j++)
            r->rvg[j] = f_exp2(-9.9658f * (float)RV_LEN[j] / (t60 * SYN_SR * 0.5f));
        r->rvdamp = f_clamp(p->rv_damp, 0.0f, 0.9f);
    }
    if (r->drm) {                      /* DRUMS: the tracks' values; the bus filter (the V rows: on the bus) */
        float vc = 0.0f, vr = 0.0f, va = 0.0f, vp = 0.0f, fc, gg;
        for (i = 0; i < SYN_ROWS && p->mtx_on; i++) {
            int d = p->row[i].dst;
            float x = p->row[i].src != SM_OFF ? src[p->row[i].src] * r->deff[i] * p->row[i].unit : 0.0f;
            vc += d == MD_CUT ? x : 0.0f;
            vr += d == MD_RES ? x : 0.0f;
            va += d == MD_AMP ? x : 0.0f;
            vp += d == MD_PITCH ? x : 0.0f;
        }
        for (k = 0; k < SYN_TRACKS; k++) {
            drum_run_t *q = &r->dr[k];
            q->tune = p->dr_tune[k] + sm[MD_DTUNE0 + k] + vp;
            q->dec = p->dr_dec[k] + sm[MD_DDEC0 + k];
            q->tone = p->dr_tone[k] + sm[MD_DTONE0 + k];
            q->lev = f_clamp(p->dr_lev[k] + sm[MD_DLEV0 + k], 0.0f, 1.5f);
            q->pan = f_clamp(p->dr_pan[k], -1.0f, 1.0f);
            q->drive = p->dr_drive[k];
        }
        fc = f_clamp(r->cut * f_exp2(vc), 20.0f, 0.45f * SYN_SR);
        r->fkk = 2.0f - 1.9f * f_clamp(r->reso + vr, 0.0f, 1.0f);
        gg = f_tan_pi(fc / SYN_SR);
        r->fa1 = 1.0f / (1.0f + gg * (gg + r->fkk));
        r->fa2 = gg * r->fa1;
        r->fa3 = gg * r->fa2;
        r->dgain = f_clamp(1.0f + va, 0.0f, 2.0f);
    }
    r->cho_on = p->cho_on && t->cho;
    r->cho_type = p->cho_type;
    r->cmix = f_clamp(p->cho_mix + sm[MD_CMIX], 0.0f, 1.0f);
    crate = f_clamp(p->cho_rate * f_exp2(sm[MD_CRATE]), 0.01f, 20.0f);
    cdepth = f_clamp(p->cho_depth + sm[MD_CDEPTH], 0.0f, 1.0f);
    if (r->cho_on) {                   /* each tap's delay at the chunk's start and end (moved smoothly between) */
        float ph1 = t->cho_ph + crate * (float)m / SYN_SR;
        for (k = 0; k < 3; k++) {
            r->cd0v[k] = chorus_delay(r->cho_type, t->cho_ph + (float)k * (1.0f / 3.0f), cdepth);
            r->cd1[k] = chorus_delay(r->cho_type, ph1 + (float)k * (1.0f / 3.0f), cdepth);
        }
        t->cho_ph = ph1 - f_floor(ph1);
    }
    for (i = 0; i < (int)m; i++)
        r->mixl[i] = r->mixr[i] = 0.0f;
}

static inline float vsrc(const voice_t *v, const slot_run_t *r, int s)   /* a source for one voice */
{
    switch (s) {
    case SM_ENV1: return v->env;
    case SM_ENV2: return r->env2_on ? v->env2 : 0.0f;
    case SM_ENV3: return r->ex_on[0] ? v->ex[0] : 0.0f;
    case SM_VEL: return v->vel;
    case SM_KEY: return ((float)v->note - 60.0f) * (1.0f / 48.0f);
    case SM_RAND: return v->rnd;
    }
    return r->src[s];
}

typedef struct {                       /* an oscillator's mip levels for one voice and chunk */
    const syn_tab_t *t0, *t1, *p0, *p1;   /* the pair of levels, of the table and of the one it fades from */
    uint32_t l0, l1, lev;
    float wl;                          /* the brighter level's weight */
} osc_lv_t;

/* the mip level for a pitch: level L holds harmonics up to (512 >> L) / 2, so it is clean while inc * (512 >> L)
 * <= 1. kf + 0.8 picks the pair whose brighter level passes Nyquist by 15 % at most (where its weight is all but
 * gone); past the last level, the fundamental alone */
static void osc_levels(osc_lv_t *l, const osc_run_t *o, float inc)
{
    float kf = f_log2(inc * (float)SYN_TABLE) + 0.8f;
    uint32_t lev, l2;
    if (kf < 0.0f)
        kf = 0.0f;
    lev = (uint32_t)kf;
    l->wl = kf - (float)lev;
    if (lev >= SYN_LEVELS) {
        lev = SYN_LEVELS;
        l->wl = 0.0f;
    }
    l2 = lev < SYN_LEVELS ? lev + 1u : lev;
    l->lev = lev;
    l->l0 = SYN_TABLE >> lev;
    l->l1 = l->l0 >> 1;
    l->t0 = o->tab ? o->tab + LV_OFF[lev] : 0;
    l->t1 = o->tab ? o->tab + LV_OFF[l2] : 0;
    l->p0 = l->p1 = 0;
    if (o->fade) {
        l->p0 = o->prev + LV_OFF[lev];
        l->p1 = o->prev + LV_OFF[l2];
    }
}

static inline float lv_read(const syn_tab_t *a, const syn_tab_t *b, const syn_tab_t *tab, const osc_lv_t *l, float ph)
{
    float s = l->lev < SYN_LEVELS ? tab16(a, l->l0, ph) : fund(tab, ph);
    if (l->wl > 0.0f)
        s += ((l->lev + 1u < SYN_LEVELS ? tab16(b, l->l1, ph) : fund(tab, ph)) - s) * l->wl;
    return s;
}

/* a table oscillator at phase ph, sample i of the chunk: a swap fades from the old table to the new, gliding across
 * its shift; NOISE: a fresh random value each of its segments */
static inline float osc_read(voice_t *v, vosc_t *vo, int k, const osc_run_t *o, const osc_lv_t *l, float ph, uint32_t i)
{
    if (o->noise) {
        uint32_t sg = (uint32_t)(ph * (float)o->noise);
        if (sg != vo->nseg) {
            vo->nseg = sg;
            vo->nval = (float)(int32_t)f_hash(++v->nctr * 0x9E3779B9u + v->age + (uint32_t)k) * (1.0f / 2147483648.0f);
        }
        return vo->nval;
    }
    if (l->t0 && l->p0) {
        float w = o->fw0 + (float)i * o->fwstep, po = ph + w * o->fshift, pn = ph - (1.0f - w) * o->fshift, s, q;
        po -= f_floor(po);
        pn -= f_floor(pn);
        s = lv_read(l->t0, l->t1, o->tab, l, pn);
        q = lv_read(l->p0, l->p1, o->prev, l, po);
        return (q + (s - q) * w) * (1.0f / SYN_TQ);
    }
    if (l->t0)
        return lv_read(l->t0, l->t1, o->tab, l, ph) * (1.0f / SYN_TQ);
    return f_sin_turn(ph);             /* no table yet: a sine */
}

static float ob[SYN_OSC][SYN_CHUNK];   /* each oscillator's chunk (the render's: off the interrupt's stack) */

/* an envelope's level m samples on from e (the envelopes move per chunk: ENV1's level is ramped across it); the
 * stage moves on at the chunk's end. dm, rm: the decay's and release's falls over the m samples */
static inline float env_next(uint8_t *stage, float e, float ainc, float dm, float rm, float sus, uint32_t m)
{
    switch (*stage) {
    case ST_ATK:
        e += ainc * (float)m;
        if (e >= 1.0f) {
            e = 1.0f;
            *stage = ST_DEC;
        }
        return e;
    case ST_DEC: return sus + (e - sus) * dm;
    case ST_KILL: return e * (m == SYN_CHUNK ? 0.6164f : f_exp2(-0.02182f * (float)m));   /* 0.985 a sample */
    default: return e * rm;          /* ST_REL (ENV2: its release) */
    }
}

/* a table oscillator's chunk in the common case (no NOISE, no WARP, nothing bending its phase or frequency, both
 * mip levels tabled): ph moved on m steps of inc, each sample read after its step; returns the phase */
PLAT_RAM_CODE __attribute__((noinline)) static float tab_chunk(const osc_lv_t *l, const osc_run_t *o, float ph,
                                                               float inc, float *restrict out, uint32_t m)
{   /* (from RAM, as str_run) */
    const syn_tab_t *a = l->t0, *b = l->t1;
    const uint32_t ma = l->l0 - 1u, mb = l->l1 - 1u;
    const float fa = (float)l->l0, w1 = l->wl * (1.0f / SYN_TQ), w0 = (1.0f / SYN_TQ) - w1;
    uint32_t i, j;
    float x, fr, s0, s1;
    if (!l->p0 && l->wl > 0.875f) {      /* (Appendix N.6) the darker level all but alone: it alone (the CPU) */
        const float fb = (float)l->l1;
        for (i = 0; i < m; i++) {
            ph += inc;
            if (ph >= 1.0f)
                ph -= 1.0f;
            x = ph * fb;
            j = (uint32_t)x;
            fr = x - (float)j;
            j &= mb;
            s1 = (float)b[j];
            out[i] = (s1 + ((float)b[(j + 1u) & mb] - s1) * fr) * (1.0f / SYN_TQ);
        }
    } else if (!l->p0 && l->wl < 0.125f) {   /* one level (the brighter all but alone: clean) */
        for (i = 0; i < m; i++) {
            ph += inc;
            if (ph >= 1.0f)
                ph -= 1.0f;
            x = ph * fa;
            j = (uint32_t)x;
            fr = x - (float)j;
            j &= ma;
            s0 = (float)a[j];
            out[i] = (s0 + ((float)a[(j + 1u) & ma] - s0) * fr) * (1.0f / SYN_TQ);
        }
    } else if (!l->p0) {                 /* two levels, crossfaded */
        for (i = 0; i < m; i++) {
            ph += inc;
            if (ph >= 1.0f)
                ph -= 1.0f;
            x = ph * fa;
            j = (uint32_t)x;
            fr = x - (float)j;
            j &= ma;
            s0 = (float)a[j];
            s0 += ((float)a[(j + 1u) & ma] - s0) * fr;
            x *= 0.5f;
            j = (uint32_t)x;
            fr = x - (float)j;
            j &= mb;
            s1 = (float)b[j];
            s1 += ((float)b[(j + 1u) & mb] - s1) * fr;
            out[i] = s0 * w0 + s1 * w1;
        }
    } else {                             /* fading from the last table, gliding across the shift: one level of each
                                            (Appendix N.6: half the reads of both pairs; the CPU), the nearer of the
                                            pair, so never past Nyquist (the brighter is clean while wl <= 0.8) */
        const int dark = l->wl >= 0.5f;
        const syn_tab_t *na = dark ? b : a, *oa = dark ? l->p1 : l->p0;
        const uint32_t mk = dark ? mb : ma;
        const float fl = dark ? fa * 0.5f : fa;
        float w = o->fw0, ws = o->fwstep, sh = o->fshift, po, pn;
        for (i = 0; i < m; i++) {
            ph += inc;
            if (ph >= 1.0f)
                ph -= 1.0f;
            po = ph + w * sh;
            pn = ph - (1.0f - w) * sh;
            po += po < 0.0f ? 1.0f : po >= 1.0f ? -1.0f : 0.0f;   /* (|w x shift| < 1) */
            pn += pn < 0.0f ? 1.0f : pn >= 1.0f ? -1.0f : 0.0f;
            x = pn * fl;                 /* the new table at pn */
            j = (uint32_t)x;
            fr = x - (float)j;
            j &= mk;
            s0 = (float)na[j];
            s0 += ((float)na[(j + 1u) & mk] - s0) * fr;
            x = po * fl;                 /* the old at po */
            j = (uint32_t)x;
            fr = x - (float)j;
            j &= mk;
            s1 = (float)oa[j];
            s1 += ((float)oa[(j + 1u) & mk] - s1) * fr;
            out[i] = (s1 + (s0 - s1) * w) * (1.0f / SYN_TQ);
            w += ws;
        }
    }
    return ph;
}

static void voice_chunk(voice_t *v, uint32_t k, slot_run_t *r, uint32_t m)   /* voice k into its slot's mix */
{
    const syn_params_t *p = &syn_par[v->slot];
    float vm[MD_S0], inc, fc, g, a1, a2, a3, kk, pan, wk = 0.5f, w1 = 1.0f, w2 = 1.0f, gain, vg;
    float ainc = r->atk_inc, dcm = r->dcm, rcm = r->rcm, sus = r->sus;
    float e2inc = r->e2_inc, e2dm = r->e2dm, e2rm = r->e2rm, e2s = r->e2_sus;
    float lev[SYN_OSC], mixb[SYN_CHUNK], fin[SYN_CHUNK];
    uint32_t i;
    int j, n, warp;
    if (v->left > 0) {                 /* a generated note's gate */
        v->left -= (int32_t)m;
        if (v->left <= 0) {
            v->left = 0;
            voice_release(v);
        }
    }
    for (j = 0; j < MD_S0; j++)
        vm[j] = 0.0f;
    if (r->vmod)                       /* the matrix: this voice's V destinations */
        for (j = 0; j < SYN_ROWS; j++) {
            int d = p->row[j].dst;
            if (d > MD_NONE && d < MD_S0 && p->row[j].src != SM_OFF)
                vm[d] += vsrc(v, r, p->row[j].src) * r->deff[j] * p->row[j].unit;
        }
    if (r->tmod) {                     /* modulated times: this voice's own coefficients */
        ainc = att_inc(r->atk * f_exp2(vm[MD_ATK]));
        dcm = fall_coef_n(r->dec * f_exp2(vm[MD_DEC]), SYN_CHUNK);
        rcm = fall_coef_n(r->rel * f_exp2(vm[MD_REL]), SYN_CHUNK);
        e2inc = att_inc(r->e2a * f_exp2(vm[MD_E2A]));
        e2dm = fall_coef_n(r->e2d * f_exp2(vm[MD_E2D]), SYN_CHUNK);
        e2rm = fall_coef_n(r->e2r * f_exp2(vm[MD_E2R]), SYN_CHUNK);
    }
    if (m != SYN_CHUNK) {              /* (a short chunk: the falls over its own length) */
        float e = (float)m * (1.0f / (float)SYN_CHUNK);
        dcm = f_exp2(f_log2(dcm) * e);
        rcm = f_exp2(f_log2(rcm) * e);
        e2dm = f_exp2(f_log2(e2dm) * e);
        e2rm = f_exp2(f_log2(e2rm) * e);
    }
    sus = f_clamp(sus + vm[MD_SUS], 0.0f, 1.0f);
    e2s = f_clamp(e2s + vm[MD_E2S], 0.0f, 1.0f);
    {                                  /* glide (its time modulated too) */
        float gc = r->gcoef;
        if (vm[MD_GLIDE] != 0.0f && p->glide > 0.0005f)
            gc = 1.0f - f_exp2(-1.4427f * (float)SYN_CHUNK / (p->glide * f_exp2(vm[MD_GLIDE]) * SYN_SR));
        v->pitch += ((float)v->note - v->pitch) * gc;
    }
    inc = 440.0f * f_exp2((v->pitch - 69.0f + ss[v->slot].bend + vm[MD_PITCH]) * (1.0f / 12.0f)) / SYN_SR;
    vg = 0.3f + 0.7f * v->vel;         /* velocity: the oscillators' level (a string's: in its pluck) */
    warp = vm[MD_WARP] != 0.0f;
    if (warp) {                        /* v1's phase distortion: each table's cycle's middle moved */
        wk = 0.5f + 0.45f * f_clamp(vm[MD_WARP], -1.0f, 1.0f);
        w1 = 0.5f / wk;
        w2 = 0.5f / (1.0f - wk);
    }
    for (n = 0; n < SYN_OSC; n++)
        lev[n] = f_clamp(r->o[n].level + vm[MD_OLEV0 + n], 0.0f, 1.0f);
    for (i = 0; i < m; i++)
        mixb[i] = 0.0f;
    for (n = SYN_OSC - 1; n >= 0; n--) {   /* the last first: each may act on the one before (Appendix G) */
        const osc_run_t *o = &r->o[n];
        const syn_osc_t *q = &p->osc[n];
        vosc_t *vo = &v->o[n];
        float *out = ob[n], incn, ml = 0.0f;
        const float *mod = 0;          /* the oscillator after it, acting on it (RING, PM, FEED) */
        int mm = OM_MIX;
        if (!r->act[n])
            continue;
        if (n + 1 < SYN_OSC && r->act[n + 1] && r->o[n + 1].mode != OM_MIX) {
            mod = ob[n + 1];
            mm = r->o[n + 1].mode;
            ml = lev[n + 1];
        }
        incn = inc * o->mul * (vm[MD_OPIT0 + n] != 0.0f ? f_exp2(vm[MD_OPIT0 + n] * (1.0f / 12.0f)) : 1.0f);
        incn = f_min(incn, 0.45f);
        if (o->kind == OK_STRING) {      /* a string: tuned to the pitch now; FEED (or PM) into its loop */
            const float *fi = 0;
            if (vo->kind != OK_STRING)   /* (its function changed while the note sounds: plucked now) */
                str_pluck(v, n, q, incn, 1);
            str_tune(vo, incn, q->p[1], q->p[0]);
            if (mod && mm != OM_RING) {   /* scaled as the loop holds it, so it sounds at about its level */
                float fg = 1.5f * ml * (1.0f - vo->s.g);
                for (i = 0; i < m; i++)
                    fin[i] = fg * mod[i];
                fi = fin;
            }
            PLAT_FAR(str_run)(v, n, fi, out, m);
            syn_blk.str++;
        } else if (o->kind == OK_CHAOS) {   /* the attractor: FEED (or PM) forces it */
            const float *fi = 0;
            if (vo->kind != OK_CHAOS)
                cha_start(vo, q, ss[v->slot].ctk[n]);
            if (mod && mm != OM_RING) {
                for (i = 0; i < m; i++)
                    fin[i] = ml * mod[i];
                fi = fin;
            }
            PLAT_FAR(cha_run)(vo, q, incn, fi, out, m);
            syn_blk.cha++;
            ss[v->slot].ctk[n] = vo->c.k;   /* (the slot's next note starts as this one is tuned) */
        } else {                         /* a table: PM bends its phase, FEED its frequency */
            osc_lv_t lv;
            float ph = vo->ph;
            vo->kind = OK_TABLE;
            osc_levels(&lv, o, incn);
            if (!o->noise && !warp && mm != OM_FEED && mm != OM_PM && lv.t0 && lv.lev + 1u < SYN_LEVELS) {
                ph = PLAT_FAR(tab_chunk)(&lv, o, ph, incn, out, m);
                if (lv.p0)
                    syn_blk.fade++;
                else
                    syn_blk.tab++;
            } else {
                syn_blk.slow++;
                for (i = 0; i < m; i++) {
                    float rp;
                    ph += mm == OM_FEED ? incn * (1.0f + 2.0f * ml * mod[i]) : incn;
                    if (ph >= 1.0f || ph < 0.0f)
                        ph -= f_floor(ph);
                    rp = ph;
                    if (mm == OM_PM) {
                        rp += 0.7f * ml * mod[i];
                        rp -= f_floor(rp);
                    }
                    if (warp)
                        rp = rp < wk ? rp * w1 : 0.5f + (rp - wk) * w2;
                    out[i] = osc_read(v, vo, n, o, &lv, rp, i);
                }
            }
            vo->ph = ph;
        }
        if (o->kind != OK_TABLE && q->drive > 1.001f) {   /* a live function: DRIVE into its EDGE */
            float dg = q->drive;
            int e = q->edge;
            for (i = 0; i < m; i++)
                out[i] = edge_of(e, out[i] * dg);
        }
        if (mm == OM_RING)
            for (i = 0; i < m; i++)
                out[i] *= 1.0f - ml + ml * mod[i];
        if (o->mode == OM_MIX) {         /* heard (OSC1 always) */
            float lg = lev[n] * (o->kind == OK_STRING ? 1.0f : vg);
            for (i = 0; i < m; i++)
                mixb[i] += lg * out[i];
        }
    }
    fc = r->cut * f_exp2(vm[MD_CUT] + r->keytrack * ((float)v->note - 60.0f) * (1.0f / 12.0f));
    fc = f_clamp(fc, 20.0f, 0.45f * SYN_SR);
    kk = 2.0f - 1.9f * f_clamp(r->reso + vm[MD_RES], 0.0f, 1.0f);
    g = f_tan_pi(fc / SYN_SR);
    a1 = 1.0f / (1.0f + g * (g + kk));
    a2 = g * a1;
    a3 = g * a2;
    gain = f_clamp(1.0f + vm[MD_AMP], 0.0f, 2.0f) * 0.22f;
    pan = (k & 1u) ? 0.25f : -0.25f;
    if (r->env2_on)                    /* ENV2: a source only, read per chunk */
        v->env2 = env_next(&v->stage2, v->env2, e2inc, e2dm, e2rm, e2s, m);
    for (j = 0; j < SYN_EX; j++)       /* (Appendix N) ENV3: a source only, as ENV2 */
        if (r->ex_on[j]) {
            float dm = r->ex_dm[j], rm = r->ex_rm[j];
            if (m != SYN_CHUNK) {
                float e = (float)m * (1.0f / (float)SYN_CHUNK);
                dm = f_exp2(f_log2(dm) * e);
                rm = f_exp2(f_log2(rm) * e);
            }
            v->ex[j] = env_next(&v->xst[j], v->ex[j], r->ex_inc[j], dm, rm, r->ex_sus[j], m);
        }
    {                                  /* ENV1 (ramped across the chunk), the filter (its type chosen once), out */
        float e = v->env, e1 = env_next(&v->stage, e, ainc, dcm, rcm, sus, m), es = (e1 - e) / (float)m;
        float ic1 = v->ic1, ic2 = v->ic2, ic3 = v->ic3, ic4 = v->ic4, gl = gain * (1.0f - pan), gr = gain * (1.0f + pan);
        float *restrict ml = r->mixl, *restrict mr = r->mixr;
#define SVF_STEP                                                                                                      \
    float s = mixb[i], v3 = s - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;                          \
    ic1 = 2.0f * v1 - ic1;                                                                                            \
    ic2 = 2.0f * v2 - ic2
#define VOICE_OUT(y)                                                                                                  \
    do {                                                                                                              \
        float o_;                                                                                                     \
        e += es;                                                                                                      \
        o_ = (y) * e;                                                                                                 \
        ml[i] += o_ * gl;                                                                                             \
        mr[i] += o_ * gr;                                                                                             \
    } while (0)
        switch (r->flt_on ? r->ftype : -1) {
        case FT_LOW:
            for (i = 0; i < m; i++) {
                SVF_STEP;
                (void)s;
                VOICE_OUT(v2);
            }
            break;
        case FT_HIGH:
            for (i = 0; i < m; i++) {
                SVF_STEP;
                VOICE_OUT(s - kk * v1 - v2);
            }
            break;
        case FT_BAND:
            for (i = 0; i < m; i++) {
                SVF_STEP;
                (void)s;
                VOICE_OUT(v1);
            }
            break;
        case FT_NOTCH:
            for (i = 0; i < m; i++) {
                SVF_STEP;
                (void)v2;
                VOICE_OUT(s - kk * v1);
            }
            break;
        case FT_PEAK:                  /* low - high */
            for (i = 0; i < m; i++) {
                SVF_STEP;
                VOICE_OUT(2.0f * v2 - s + kk * v1);
            }
            break;
        case FT_LOW24:                 /* a second low-pass in series */
            for (i = 0; i < m; i++) {
                float u3, u1, u2;
                SVF_STEP;
                (void)s;
                u3 = v2 - ic4;
                u1 = a1 * ic3 + a2 * u3;
                u2 = ic4 + a2 * ic3 + a3 * u3;
                ic3 = 2.0f * u1 - ic3;
                ic4 = 2.0f * u2 - ic4;
                VOICE_OUT(u2);
            }
            break;
        default:                       /* bypassed */
            for (i = 0; i < m; i++)
                VOICE_OUT(mixb[i]);
            break;
        }
#undef SVF_STEP
#undef VOICE_OUT
        v->env = e1;
        v->ic1 = f_abs(ic1) < 1e-20f ? 0.0f : ic1;   /* no denormals */
        v->ic2 = f_abs(ic2) < 1e-20f ? 0.0f : ic2;
        v->ic3 = f_abs(ic3) < 1e-20f ? 0.0f : ic3;
        v->ic4 = f_abs(ic4) < 1e-20f ? 0.0f : ic4;
    }
    if (v->stage >= ST_REL && v->env < 0.0001f) {
        v->stage = ST_IDLE;
        v->env = 0.0f;
    }
}

static inline __attribute__((always_inline)) float line_read(const float *b, uint32_t w, float d)   /* the chorus line d samples before w */
{
    float rp = (float)w - d, fr;
    uint32_t i0, i1;
    if (rp < 0.0f)
        rp += (float)SYN_CHO_N;
    i0 = (uint32_t)rp;
    fr = rp - (float)i0;
    i0 &= SYN_CHO_N - 1u;
    i1 = (i0 + 1u) & (SYN_CHO_N - 1u);
    return b[i0] + (b[i1] - b[i0]) * fr;
}

/* the reverb's lines hold 16-bit floats (sign, a 5-bit exponent for 2^-30 .. 2^1, 10 bits of fraction): the error is
 * relative to the value, so a tail falls at its rate all the way down (int16, rounded, it hums for ever at a few lsb;
 * truncated, it dies too fast below a few hundred lsb), and no 64-bit or soft-float maths */
typedef union { float f; uint32_t u; } rv_bits_t;
static inline __attribute__((always_inline)) int16_t rv_q(float x)    /* to a line */
{
    rv_bits_t v;
    uint32_t s, h;
    int32_t e;
    v.f = x;
    s = (v.u >> 16) & 0x8000u;
    e = (int32_t)((v.u >> 23) & 0xFFu) - 96;   /* (127 - 31) */
    if (e <= 0)                        /* below 2^-30: 0 */
        return (int16_t)s;
    if (e > 31)
        return (int16_t)(s | 0x7FFFu);
    h = ((uint32_t)e << 10 | (v.u & 0x7FFFFFu) >> 13) + ((v.u >> 12) & 1u);   /* (rounded; a carry is the next power) */
    return (int16_t)(s | (h > 0x7FFFu ? 0x7FFFu : h));
}
static inline __attribute__((always_inline)) float rv_f(int16_t q)    /* from a line */
{
    rv_bits_t v;
    uint32_t h = (uint16_t)q;
    if (!(h & 0x7FFFu))
        return 0.0f;
    v.u = (h & 0x8000u) << 16 | (((h >> 10) & 31u) + 96u) << 23 | (h & 0x3FFu) << 13;
    return v.f;
}

/* (v3.1) a slot's REVERB, one pass over the chunk in place: (L + R) / 2 into four damped combs at half the rate, two
 * allpasses a side out, mixed with the dry by DRY/WET (heard 0: no input and nothing mixed in, its tail dying away) */
static inline __attribute__((always_inline)) void rev_pass(slot_state_t *t, const slot_run_t *r, float *ml,
                                                           float *mr, uint32_t m, int heard)
{
    int16_t *b = t->rv;
    float dm = r->rvdamp, mx = heard ? r->rvmix : 0.0f, dry = 1.0f - 0.5f * mx, inq = 0.0f, pk = 0.0f;
    uint32_t i;
    int c;
    for (i = 0; i < m; i++) {
        float x = heard ? 0.5f * (ml[i] + mr[i]) * RV_IN : 0.0f;
        inq = f_max(inq, f_abs(x));
        if (!t->rv_odd) {              /* half the rate: a pair averaged in */
            t->rv_acc = x;
            t->rv_odd = 1u;
        } else {
            float u = 0.5f * (t->rv_acc + x), sum = 0.0f, yl, yr;
            t->rv_odd = 0u;
            for (c = 0; c < 4; c++) {  /* the combs, each damped in its loop */
                uint32_t p = t->rv_pos[c], at = RV_OFF[c] + p;
                float y = rv_f(b[at]);
                t->rv_lp[c] = y + (t->rv_lp[c] - y) * dm;
                if (f_abs(t->rv_lp[c]) < 1e-20f)
                    t->rv_lp[c] = 0.0f;
                b[at] = rv_q(u + t->rv_lp[c] * r->rvg[c]);
                t->rv_pos[c] = (uint16_t)(p + 1u == RV_LEN[c] ? 0u : p + 1u);
                sum += y;
            }
            yl = yr = sum;
            for (c = 4; c < 8; c++) {  /* two allpasses a side, each side its own lengths */
                uint32_t p = t->rv_pos[c], at = RV_OFF[c] + p;
                float bo = rv_f(b[at]), in = c < 6 ? yl : yr, o = bo - in;
                b[at] = rv_q(in + 0.5f * bo);
                t->rv_pos[c] = (uint16_t)(p + 1u == RV_LEN[c] ? 0u : p + 1u);
                if (c < 6)
                    yl = o;
                else
                    yr = o;
            }
            t->rv_l0 = t->rv_l1;
            t->rv_r0 = t->rv_r1;
            t->rv_l1 = yl * RV_OUT;
            t->rv_r1 = yr * RV_OUT;
        }
        {                              /* between the last two outputs: one sample late */
            float ol = t->rv_odd ? 0.5f * (t->rv_l0 + t->rv_l1) : t->rv_l0;
            float orr = t->rv_odd ? 0.5f * (t->rv_r0 + t->rv_r1) : t->rv_r0;
            if (heard) {
                ml[i] = ml[i] * dry + ol * mx;
                mr[i] = mr[i] * dry + orr * mx;
            }
            pk = f_max(pk, f_abs(ol) + f_abs(orr));
        }
    }
    t->rv_quiet = inq <= 1e-7f && pk < 2e-5f ? t->rv_quiet + m : 0u;
}

/* the slot's sum: drive, DIST, COMP, chorus, delay, LEVEL and PAN, into the mix; returns the chunk's peak out */
/* (v3) the delay, one pass over the chunk: int16 at half the rate, a pair averaged in, read with interpolation;
 * heard: its repeats added to ml/mr (else only its tail dies away); *pk: the loudest repeat's size */
static inline __attribute__((always_inline)) void delay_pass(slot_state_t *t, const slot_run_t *r, float *ml,
                                                             float *mr, uint32_t m, int heard, float *pk)
{
    int16_t *dly = t->dly;
    float dmix = heard ? r->dmix : 0.0f, dfeed = heard ? r->dfeed : 0.0f, dfb = r->dfb, dtime = r->dtime;
    float dlp = t->dly_lp, din = t->dly_in, p = *pk;
    uint32_t dw = t->dly_w, dodd = t->dly_odd, dn = t->dly_n, i;
    for (i = 0; i < m; i++) {
        float rp = (float)dw - 1.0f + 0.5f * (float)dodd - dtime, fr, in, wet;
        uint32_t i0, i1;
        if (rp < 0.0f)
            rp += (float)dn;
        i0 = (uint32_t)rp;
        fr = rp - (float)i0;
        i0 &= dn - 1u;
        i1 = (i0 + 1u) & (dn - 1u);
        wet = ((float)dly[i0] + (float)(dly[i1] - dly[i0]) * fr) * (1.0f / 8192.0f);
        dlp += (wet - dlp) * 0.45f;    /* each repeat a little darker (and the half rate's images) */
        wet = dlp;
        in = dfeed * (ml[i] + mr[i]) + wet * dfb;
        if (!dodd) {
            din = in;
            dodd = 1u;
        } else {
            float q = f_clamp(0.5f * (din + in) * 8192.0f, -32767.0f, 32767.0f);
            dly[dw] = (int16_t)(int32_t)q;
            dw = (dw + 1u) & (dn - 1u);
            dodd = 0u;
        }
        if (f_abs(dlp) < 1e-20f)
            dlp = 0.0f;
        ml[i] += wet * dmix;
        mr[i] += wet * dmix;
        p = f_max(p, f_abs(wet));
    }
    t->dly_w = dw;
    t->dly_odd = dodd;
    t->dly_lp = dlp;
    t->dly_in = din;
    *pk = p;
}

PLAT_RAM_CODE __attribute__((noinline)) static float slot_out(int s, slot_run_t *r, float *outl, float *outr,
                                                              uint32_t m)   /* (from RAM) */
{
    slot_state_t *t = &ss[s];
    int16_t *dly = t->dly;
    float fm = 1.0f / (float)m, pk = 0.0f;
    float *ml = r->mixl, *mr = r->mixr;
    uint32_t i, k;
    if (r->drm && !r->flt_on) {        /* (v3) DRUMS with FX1's filter off: only its gain (the filter's loop costs
                                          a slot's chunk 2 x 32 samples) */
        float dg = r->dgain;
        if (dg != 1.0f)
            for (i = 0; i < m; i++) {
                ml[i] *= dg;
                mr[i] *= dg;
            }
    } else if (r->drm) {               /* DRUMS: FX1's filter on the bus */
        int ch;
        for (ch = 0; ch < 2; ch++) {
            float *z = t->fz[ch], z0 = z[0], z1 = z[1], *b = ch ? mr : ml, a1 = r->fa1, a2 = r->fa2, a3 = r->fa3;
            float kk = r->fkk, dg = r->dgain;
            int ft = r->flt_on ? r->ftype : -1;
            for (i = 0; i < m; i++) {
                float in = b[i] * dg, f = in;
                float v3 = in - z1, v1 = a1 * z0 + a2 * v3, v2 = z1 + a2 * z0 + a3 * v3;
                z0 = 2.0f * v1 - z0;
                z1 = 2.0f * v2 - z1;
                switch (ft) {
                case FT_LOW:
                case FT_LOW24: f = v2; break;
                case FT_HIGH: f = in - kk * v1 - v2; break;
                case FT_BAND: f = v1; break;
                case FT_NOTCH: f = in - kk * v1; break;
                case FT_PEAK: f = 2.0f * v2 - in + kk * v1; break;
                }
                b[i] = f;
            }
            z[0] = f_abs(z0) < 1e-20f ? 0.0f : z0;
            z[1] = f_abs(z1) < 1e-20f ? 0.0f : z1;
        }
    }
    if (r->drv_on) {                   /* DRIVE */
        float dg = r->drive, dn = r->drive_norm;
        for (i = 0; i < m; i++) {
            ml[i] = f_soft(ml[i] * dg) * dn;
            mr[i] = f_soft(mr[i] * dg) * dn;
        }
    }
    for (k = 0; k < 4; k++) {          /* (v3) FX CHAIN: the effects in the list's order */
        switch (r->fx[k]) {
    case FX_DIST:                      /* DIST (Appendix H): FUZZ, FOLD or CRUSH, TONE after it, MIX with the dry */
        if (!r->dist)
            break;
        {                     /* DIST (Appendix H): FUZZ, FOLD or CRUSH, TONE after it, MIX with the dry */
        float g = r->xg, o = r->xo, k = r->xk, mx = r->xmix, zl = t->xz[0], zr = t->xz[1];
        int ty = r->dist - 1;
        for (i = 0; i < m; i++) {
            float xl = ml[i], xr = mr[i], yl, yr;
            if (ty == XT_FUZZ) {
                yl = f_soft3(xl * g) * o;
                yr = f_soft3(xr * g) * o;
            } else if (ty == XT_FOLD) {
                yl = o * edge_of(FR_FOLD, xl * g);
                yr = o * edge_of(FR_FOLD, xr * g);
            } else {                   /* CRUSH: fewer steps, each value held */
                if (++t->xn >= r->xhold) {
                    float ql = xl * r->xq, qr = xr * r->xq;
                    t->xn = 0;
                    t->xh[0] = f_floor(ql + 0.5f) * r->xiq;
                    t->xh[1] = f_floor(qr + 0.5f) * r->xiq;
                }
                yl = t->xh[0];
                yr = t->xh[1];
            }
            zl += (yl - zl) * k;
            zr += (yr - zr) * k;
            ml[i] = xl + (zl - xl) * mx;
            mr[i] = xr + (zr - xr) * mx;
        }
        t->xz[0] = f_abs(zl) < 1e-20f ? 0.0f : zl;
        t->xz[1] = f_abs(zr) < 1e-20f ? 0.0f : zr;
    }
        break;
    case FX_COMP:                      /* COMP: a peak follower; the gain ramped to the chunk's target */
        if (!r->comp)
            break;
        {
        float e = t->cenv, ka = r->cka, kr = r->ckr, g = t->cg, gs = (r->cg1 - t->cg) * fm, mx = r->cmixc;
        for (i = 0; i < m; i++) {
            float a = f_max(f_abs(ml[i]), f_abs(mr[i])), gm;
            e += (a - e) * (a > e ? ka : kr);
            g += gs;
            gm = 1.0f + (g - 1.0f) * mx;
            ml[i] *= gm;
            mr[i] *= gm;
        }
        t->cenv = e < 1e-12f ? 0.0f : e;
        t->cg = r->cg1;
        syn_st[s].comp_gain = r->cg1;
    }
        break;
    case FX_CHORUS:                    /* the chorus: three taps spread across L and R, or a flanger's one fed back */
        if (r->cho_on) {
            float *cl = t->cho, cmix = r->cmix;
            uint32_t cw = t->cho_w;
            int fl = r->cho_type == CHO_FLANGER;
            for (i = 0; i < m; i++) {
                float l = ml[i], rr = mr[i];
                float a = (float)i * fm, in = 0.5f * (l + rr), d0, wl, wr;
                d0 = r->cd0v[0] + (r->cd1[0] - r->cd0v[0]) * a;
                if (fl) {
                    float tap = line_read(cl, cw, d0 + 1.0f);
                    cl[cw] = in + 0.6f * tap;
                    wl = wr = tap;
                } else {
                    float d1 = r->cd0v[1] + (r->cd1[1] - r->cd0v[1]) * a, d2 = r->cd0v[2] + (r->cd1[2] - r->cd0v[2]) * a;
                    float ta = line_read(cl, cw, d0), tb = line_read(cl, cw, d1);
                    float tc = line_read(cl, cw, d2);
                    cl[cw] = in;
                    wl = 0.7f * (ta + 0.5f * tc);
                    wr = 0.7f * (tb + 0.5f * tc);
                }
                if (f_abs(cl[cw]) < 1e-20f)
                    cl[cw] = 0.0f;
                cw = (cw + 1u) & (SYN_CHO_N - 1u);
                ml[i] = l + (wl - 0.5f * l) * cmix;
                mr[i] = rr + (wr - 0.5f * rr) * cmix;
            }
            t->cho_w = cw;
        }
        break;
    case FX_REVERB:                    /* (v3.1) the slot's own */
        if (r->rv_on)
            rev_pass(t, r, ml, mr, m, 1);
        break;
    case FX_DELAY:
        if (dly && r->dly_on) {
            delay_pass(t, r, ml, mr, m, 1, &pk);
            t->dly_tail = 2u * t->dly_n;   /* (taken out: its tail runs this long, unheard) */
        }
        break;
        }
    }
    if (dly && !r->dly_on && t->dly_tail) {   /* (v3) out of the chain: what is in dies away unheard */
        float z = 0.0f;
        delay_pass(t, r, ml, mr, m, 0, &z);
        t->dly_tail = t->dly_tail > m ? t->dly_tail - m : 0u;
    }
    if (t->rv && !r->rv_on && t->rv_quiet < (uint32_t)SYN_SR)   /* (v3.1) REVERB out: its tail dies away unheard */
        rev_pass(t, r, ml, mr, m, 0);
    {                                  /* the slot into the mix: its LEVEL and PAN */
        float gl = r->gl, gr = r->gr;
        for (i = 0; i < m; i++) {
            float l = ml[i], rr = mr[i];
            pk = f_max(pk, f_abs(l) + f_abs(rr));
            outl[i] += l * gl;
            outr[i] += rr * gr;
        }
    }
    return pk;
}

void synth_render(int32_t *lr, uint32_t n, float gain)
{
    static slot_run_t run[NSLOTS];     /* (static: off the interrupt's stack) */
    uint32_t c, i, k;
    int s, active = 0;
    float beat;
    uint32_t prof_t = plat_ticks24();   /* (Appendix W) the parts' times */
    __builtin_memset(&syn_blk, 0, sizeof syn_blk);   /* (Appendix W) this block's counts */
    __builtin_memset(syn_prof, 0, sizeof syn_prof);
    while (ring_r != ring_w) {         /* the main loop's events */
        handle(ring[ring_r % RING]);
        ring_r++;
    }
    for (s = 0; s < NSLOTS && !ss[s].seq_playing && !ss[s].arp_running; s++)
        ;
    if (s == NSLOTS)                   /* nothing on the clock: it stops (and starts at 0 with the next) */
        clk_on = 0;
    if (!follow())                     /* (Appendix M) a followed clock: running from the master's Start to its Stop */
        ext_run = ext_wait = 0;
    else if (ext_run)
        clk_on = 1;
    ext_quiet = ext_quiet < (uint32_t)SYN_SR ? ext_quiet + n : ext_quiet;
    syn_ext.alive = ext_quiet < (uint32_t)(SYN_SR * 0.5f);
    syn_ext.running = ext_run;
    beat = f_clamp(syn_clk.bpm, 30.0f, 300.0f) * (1.0f / (60.0f * SYN_SR));   /* beats a sample */
    if (shed_req) {                    /* the render ran late: the oldest voice goes, fast */
        int o = oldest_voice(-1, OLD_SOUNDING, SYN_VOICES);
        shed_req = 0;
        if (o >= 0)
            voice_kill(&vc[o]);
        syn_info.overloads++;
    }
    for (s = 0; s < NSLOTS; s++) {
        int over = slot_used(s) - slot_voices(s);
        while (over-- > 0)             /* past the slot's limit (it was lowered): its oldest voices fade out */
            voice_kill(&vc[oldest_voice(s, OLD_SOUNDING, SYN_VOICES)]);
        slot_block(s, &run[s]);
    }
    PROF(SYN_PR_START);
    for (c = 0; c < n; c += SYN_CHUNK) {
        uint32_t m = n - c < SYN_CHUNK ? n - c : SYN_CHUNK;
        float outl[SYN_CHUNK], outr[SYN_CHUNK];
        int busy[NSLOTS] = {0};        /* each slot's voices sounding (drums: any track) */
        for (s = 0; s < NSLOTS; s++)
            slot_chunk(s, &run[s], m);
        {
            float pos0 = clk_ticks();
            if (follow() && ext_run) { /* (Appendix M) the master's ticks: at their tempo, never past the next one */
                if (!ext_wait) {
                    float tk = pos0 + (float)m * beat * 24.0f, lim = (float)ext_pos + 0.999f;
                    clk_set_ticks(tk < lim ? tk : lim > pos0 ? lim : pos0);
                }
            } else if (clk_on) {       /* the shared clock: on by this chunk */
                clk_frac += (float)m * beat;
                while (clk_frac >= 1.0f) {
                    clk_frac -= 1.0f;
                    clk_whole++;
                }
            }
            if (syn_clk.mode == CLK_SEND && syn_clock_out)
                clock_send(pos0, c, m, beat * 24.0f);
            else
                snd_on = 0;
        }
        for (k = 0; k < SYN_VOICES; k++)
            if (vc[k].stage != ST_IDLE)
                busy[vc[k].slot] = 1;
        for (k = 0; k < SYN_TRACKS; k++)
            if (dv[k].on)
                for (s = 0; s < NSLOTS; s++)
                    busy[s] |= run[s].drm;
        PROF(SYN_PR_CTRL);
        for (k = 0; k < SYN_VOICES; k++)
            if (vc[k].stage != ST_IDLE)
                voice_chunk(&vc[k], k, &run[vc[k].slot], m);
        PROF(SYN_PR_VOICES);
        for (s = 0; s < NSLOTS; s++)   /* the drums: their own voices */
            if (run[s].drm)
                for (k = 0; k < SYN_TRACKS; k++)
                    if (dv[k].on) {
                        PLAT_FAR(drum_track)(s, (int)k, &run[s].dr[k], run[s].mixl, run[s].mixr, m);
                        syn_blk.drum++;
                    }
        for (i = 0; i < m; i++)
            outl[i] = outr[i] = 0.0f;
        PROF(SYN_PR_DRUMS);
        for (s = 0; s < NSLOTS; s++) {
            /* a slot silent, its voices done, longer than its delay line and chorus hold: nothing to compute (a
               slot's sum is its voices' and the lines' tails) */
            slot_state_t *t = &ss[s];
            if (busy[s] || t->quiet < 2u * t->dly_n + SYN_CHO_N + SYN_CHUNK) {
                float pk = PLAT_FAR(slot_out)(s, &run[s], outl, outr, m), o;
                syn_blk.slots++;
                t->quiet = !busy[s] && pk < 1e-5f ? t->quiet + m : 0u;
                o = pk * 0.5f * f_max(run[s].gl, run[s].gr);   /* (Appendix O: |L| + |R| + the delay's; a meter) */
                if (o > syn_st[s].out_pk)
                    syn_st[s].out_pk = o;
            }
            PROF(SYN_PR_FX1 + s);
            for (int o = 0; o < SYN_OSC; o++) {   /* the fades move on; at the end the old table is free */
                osc_state_t *os = &ss[s].osc[o];
                if (os->prev) {
                    os->fade_pos += m;
                    if (os->fade_pos >= os->fade_len || !os->cur)
                        os->prev = 0;
                }
            }
        }
        if (syn_speaker == SPK_STEREO)
            for (i = 0; i < m; i++) {
                lr[2u * (c + i)] = (int32_t)(f_soft3(outl[i]) * gain);
                lr[2u * (c + i) + 1u] = (int32_t)(f_soft3(outr[i]) * gain);
            }
        else {                         /* the speaker: the mix on both (MONO), or on L and inverted on R */
            float sg = syn_speaker == SPK_MONO_INV ? -1.0f : 1.0f;
            for (i = 0; i < m; i++) {
                float o = f_soft3(0.5f * (outl[i] + outr[i])) * gain;
                lr[2u * (c + i)] = (int32_t)o;
                lr[2u * (c + i) + 1u] = (int32_t)(o * sg);
            }
        }
        PROF(SYN_PR_OUT);
    }
    for (k = 0; k < SYN_VOICES; k++)
        active += vc[k].stage != ST_IDLE;
    syn_info.voices_on = (uint32_t)active;
    syn_blk.voices = (uint16_t)active;
}

static inline syn_tab_t tq(float x)    /* a table value, rounded */
{
    float q = f_clamp(x * SYN_TQ, -32767.0f, 32767.0f);
    return (syn_tab_t)(int32_t)(q + (q >= 0.0f ? 0.5f : -0.5f));
}

static inline float halfband(const float *a, uint32_t j, uint32_t mk)   /* (-1 0 9 16 9 0 -1) / 32, periodic */
{
    return (16.0f * a[j] + 9.0f * (a[(j + 1u) & mk] + a[(j - 1u) & mk]) - (a[(j + 3u) & mk] + a[(j - 3u) & mk])) *
           (1.0f / 32.0f);
}

void syn_build_mip(syn_tab_t *dst, float *src, float dc)
{
    uint32_t lv, i, len;
    float re = 0.0f, im = 0.0f, rn = 1.0f / (float)SYN_TABLE;
    for (i = 0; i < SYN_TABLE; i++) {    /* the top level; the fundamental (DFT bin 1): the last "level" */
        float x = src[i] - dc, ph = (float)i * rn;
        src[i] = x;
        re += x * f_cos_turn(ph);
        im += x * f_sin_turn(ph);
        dst[i] = tq(x);
    }
    dst[SYN_MIP_SIZE - 2] = tq(re * 2.0f * rn);
    dst[SYN_MIP_SIZE - 1] = tq(im * 2.0f * rn);
    for (lv = 1u; lv < SYN_LEVELS; lv++) {   /* each level: the one above, half-band filtered and halved (in place in
                                               src, as floats: no rounding carried down) */
        uint32_t h, mk;
        float o0, o1, last;
        len = SYN_TABLE >> (lv - 1u);
        h = len / 2u;
        mk = len - 1u;
        o0 = halfband(src, 0u, mk);      /* (the first two and the last read what the loop overwrites: first) */
        o1 = halfband(src, 2u, mk);
        last = halfband(src, 2u * (h - 1u), mk);
        for (i = 2u; i + 1u < h; i++)
            src[i] = halfband(src, 2u * i, mk);
        src[0] = o0;
        src[1] = o1;
        src[h - 1u] = last;
        for (i = 0; i < h; i++)
            dst[LV_OFF[lv] + i] = tq(src[i]);
    }
}
