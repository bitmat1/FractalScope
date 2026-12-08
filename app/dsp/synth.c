/* SPDX-License-Identifier: MPL-2.0 */
/* The sound engine: see synth.h. Float and 32-bit integer only (felucca-bsp docs/CPU.md). */
#include "synth.h"
#include "fmath.h"
#include "music.h"
#include "chaos.h"

const char *const SYN_DIV_NAME[SYN_NDIV] = {"4 BAR", "2 BAR", "1 BAR", "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16",
                                           "1/16T", "1/32"};
const float SYN_DIV_BEATS[SYN_NDIV] = {16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.6666667f, 0.5f, 0.3333333f, 0.25f,
                                       0.1666667f, 0.125f};
const char *const SYN_LFO_DEST_NAME[LFO_NDEST] = {"PITCH", "FILTER", "AMP", "WARP"};
const char *const SYN_ARP_MODE_NAME[ARP_NMODE] = {"OFF", "ON", "LATCH"};
const char *const SYN_KEYS_NAME[KEYS_NMODE] = {"TRANSPOSE", "PLAY"};
const char *const SYN_ARP_ORDER_NAME[AM_N] = {"FRACTAL", "FRAC CHG", "UP", "DOWN", "UP-DOWN", "CONVERGE", "DIVERGE",
                                              "RANDOM"};
const char *const SYN_OM_NAME[OM_N] = {"MIX", "RING", "PM"};
const char *const SYN_STROKE_NAME[STK_N] = {"DOWN", "UP", "ALTERNATE", "FRACTAL"};
const char *const SYN_CHORD_NAME[CHD_N] = {"NOTE", "TRIAD", "SEVENTH", "POWER"};
const char *const SYN_TRACK_NAME[SYN_TRACKS] = {"KICK", "SNARE", "CLAP", "C-HAT", "O-HAT", "TOM", "PERC", "FRACTAL"};
const uint8_t SYN_TRACK_GM[SYN_TRACKS] = {36, 38, 39, 42, 46, 45, 37, 76};
const char *const SYN_DFUNC_NAME[DF_N] = {"RECORD", "GROOVE", "EUCLID"};
const char *const SYN_CSYS_NAME[4] = {"ROSSLER", "LORENZ", "THOMAS", "HALVORSEN"};
const uint8_t SYN_ENGINE[NSLOTS] = {ENG_FRACTAL, ENG_FRACTAL, ENG_FRACTAL, ENG_DRUMS};   /* (Appendix F) */
const uint16_t SYN_TAB_BASE[NSLOTS] = {0, SYN_TABLE, SYN_TABLE, 0};   /* slots 2 and 3: small tables */
volatile int32_t syn_view_slot;
const char *const SYN_ENGINE_NAME[ENG_N] = {"FRACTAL", "STRING", "CHAOS", "DRUMS"};
int syn_engine_live(int engine) { return engine >= 0 && engine < ENG_N; }
float syn_dly_max(int slot) { return slot ? SYN_DLY_MAX2 : SYN_DLY_MAX; }

syn_clock_t syn_clk;
syn_params_t syn_par[NSLOTS];
syn_pattern_t syn_pat[NSLOTS];
volatile syn_status_t syn_st[NSLOTS];
volatile syn_info_t syn_info;
volatile syn_shape_t syn_shape;
volatile syn_orbit_t syn_orbit;
volatile syn_cseed_t syn_cseed[NSLOTS][2];
volatile int32_t syn_cseed_i[NSLOTS];
uint8_t syn_drum[SYN_TRACKS][SYN_MAX_STEPS];
volatile syn_dstat_t syn_dst;
void (*syn_midi_out)(int slot, int on, int note, int vel);

static const uint16_t LV_OFF[SYN_LEVELS + 1] = {0, 1024, 1536, 1792, 1920, 1984, 2016, 2032, 2040};

/* ---------------------------------------------------------- slot state --- */
#define HELD_MAX SYN_HELD
typedef struct {                       /* an oscillator's tables (the render's own) */
    const float *volatile osc_tab;     /* published by the main loop */
    const float *volatile cur;         /* the table the voices play */
    const float *volatile prev;        /* the one they fade from while a swap fades (0: none) */
    uint32_t fade_pos, fade_len;       /* the fade's samples so far and in all */
    const float *seen;                 /* the last table the main loop published, as seen here */
    uint32_t pub_since;                /* samples since it was */
    float pub_gap;                     /* the time between publications, smoothed (samples) */
    float fshift;                      /* the fade's phase shift: new(p) = old(p + fshift) (turns) */
} osc_state_t;

typedef struct {                       /* a slot's engine state (the render's own) */
    osc_state_t osc[2];                /* OSC1, OSC2 */
    const float *volatile lfo_tab[2];
    uint8_t held[HELD_MAX], n_held, keys_down;   /* the arpeggiator's notes, low to high; keys down now */
    float arp_acc, seq_acc;            /* samples until the next step */
    int32_t arp_step, seq_step, seq_playing, transpose, arp_running;
    int32_t arp_last;                  /* the note the ARP played last (-1: none): FRAC CHG holds it */
    uint32_t arp_pos;                  /* the order modes: steps since the ARP started */
    int32_t rec_skip;                  /* a step to pass once in silence (-1: none): it was just played in */
    float seq_len;                     /* the current SEQ step's length (samples) */
    float seq_held;                    /* the SEQ note last started: its gate in steps */
    float bend;                        /* semitones */
    float lfo_ph[2];                   /* 0..1 */
    float press;                       /* the keys' pressure, 0..1 (the matrix's PRESS) */
    float agate, sgate;                /* the ARP's and SEQ's gates now (modulated) */
    float glide_from;                  /* the last note's pitch, for the next note's glide (-1: none) */
    int16_t *dly;                      /* the delay line (dly_n at 22.05 kHz), its write place, the pair's first */
    uint32_t dly_n, dly_w, dly_odd;
    float dly_in, dly_lp;
    float *cho;                        /* the chorus line (SYN_CHO_N), its write place, its LFO */
    uint32_t cho_w;
    float cho_ph;
    const float *volatile exc_tab;     /* STRING: the EXCITE window (SYN_EXC_N, no DC; 0: a ramp) */
    float spos, snoise;                /* STRING: POSITION's and NOISE's matrix offsets, as of the last chunk */
    float bz[2][2][2];                 /* STRING: the body's two band-passes, each channel's states */
    struct {                           /* STRING: a strum's strings still to come */
        int32_t wait, gate;            /* samples until it sounds; its gate (0: held until released) */
        uint8_t note, vel, src;
    } pq[SYN_STR_LINES];
    uint8_t npq, stk_up;               /* how many; ALTERNATE's next stroke goes up */
    float ctt;                         /* CHAOS: the last voice's turn length (system time; 0: none yet), and */
    int32_t ctt_sys;                   /* ... the system it was for */
    float fz[2][2];                    /* DRUMS: the bus filter's states, each channel */
    float dvel, drnd;                  /* DRUMS: the last hit's velocity 0..1 and a random value (VEL, RAND) */
} slot_state_t;
static slot_state_t ss[NSLOTS];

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
typedef struct {
    float ph, env, env2, vel, ic1, ic2, ic3, ic4;
    float pitch;                       /* the note's pitch now, in semitones (gliding to note) */
    float rnd;                         /* the matrix's RAND: drawn at the note-on, -1..1 */
    float ph2;                         /* OSC2's phase */
    float nval[2];                     /* NOISE: each oscillator's value now, and the segment it is for */
    uint32_t nseg[2], nctr;
    int32_t left;                      /* generated notes: samples until the gate closes (0: held by a key) */
    uint32_t age;
    uint8_t stage, stage2, note, src, echo, slot;
    int16_t *line;                     /* the string (voices 0 .. SYN_STR_LINES - 1): its line (fixed at init) */
    uint8_t sidle, cidle;              /* the string layer, the attractor's, wasn't run for this voice since its last
                                          start (the next note starts it afresh) */
    struct {                           /* (every layer at once: the string's state and the attractor's) */
        struct {                       /* STRING: the line's write place and loop delay, and the loop's filters */
            uint32_t sw, sd;           /* the write place; the line's whole samples of the loop */
            float sp;                  /* the loop's length now, samples */
            float sa, sc, seta, sg, sgin;   /* the low-pass's side taps (DAMP); STIFF's allpasses; the fraction's
                                               allpass; the loop gain; the bow's input gain */
            float sfg;                 /* 1 - the loop's gain at the pitch: an input's gain that holds its level */
            float sx1, sx2, s1x, s1y, s2x, s2y, sfx, sfy, sbph;   /* their states; the bow's phase (turns) */
            float serr;                /* the line's last rounding error, LSBs (str_run's error feedback) */
            uint8_t sdead;             /* the string has died away (nothing computed until it is excited) */
        };
        struct {                       /* CHAOS: the orbit and the loop that keeps it in tune */
            float cx, cy, cz;          /* the state */
            float csx, csy, csz;       /* the seed: SYNC starts the orbit again here */
            float cT;                  /* a turn's length in system time (the tuning loop's estimate) */
            float cthr, cu;            /* the section: u's running mean; u last sample */
            uint32_t cn, cturns;       /* samples since the last turn; turns since the note started */
            float cdx, cdy, cpk;       /* the DC blocker's states; the level follower */
            float chb[7];              /* the half-band filter's last 2x samples (6: the newest) */
            float cdph;                /* DRIFT's phase, turns */
            uint32_t ctr;              /* the screen's orbit: samples to the next point */
        };
    };
} voice_t;
static voice_t vc[SYN_VOICES];         /* the pool: any voice plays for any slot */
static uint32_t age_ctr;
static volatile uint32_t shed_req;

/* a layer of slot s's voices sounds (Appendix F): its level above 0, or a matrix row moves it */
static int layer_on(int s, float lvl, int md)
{
    const syn_params_t *p = &syn_par[s];
    int i;
    if (SYN_ENGINE[s] != ENG_FRACTAL)
        return 0;
    if (lvl > 0.0005f)
        return 1;
    for (i = 0; i < SYN_ROWS && p->mtx_on; i++)
        if (p->row[i].dst == md && p->row[i].src != SM_OFF && p->row[i].depth != 0.0f)
            return 1;
    return 0;
}
static int uses_str(int s) { return layer_on(s, syn_par[s].lay_str, MD_LSTR); }
static int uses_cha(int s) { return layer_on(s, syn_par[s].lay_cha, MD_LCHA); }

static int slot_lim(int s)             /* the voices the slot may use: 0 .. this - 1 (the string: those with a line) */
{
    return uses_str(s) ? SYN_STR_LINES : SYN_VOICES;
}

static int slot_voices(int s)          /* the slot's polyphony limit (the attractor sounding: 4, section 8.2) */
{
    int nv = syn_par[s].voices, lim = uses_cha(s) && slot_lim(s) > 4 ? 4 : slot_lim(s);
    return nv < 1 ? 1 : nv > lim ? lim : nv;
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

static int voice_pick(int s, int note, int src)   /* (STRING: only the voices with a string line) */
{
    int i, best, lim = slot_lim(s);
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
static inline float tab_read(const float *t, uint32_t len, float ph);   /* (the render's, below) */
/* Karplus-Strong (docs/PLAN-V2.md section 8.4): a line one period long, read D samples after it was written, through
 * a 3-tap low-pass (DAMP: delay 1), two first-order allpasses (STIFF: the higher partials' loop shorter, so they are
 * stretched sharp) and a first-order allpass for the fraction, times the loop gain (DECAY, the same time at every
 * pitch). The pluck fills the line with one period of the EXCITE window, combed at POSITION, plus NOISE. */
static float ap_delay(float c, float w)   /* (c + z^-1) / (1 + c z^-1): its phase delay at w radians, samples */
{
    float t = w * (1.0f / F_TWO_PI);
    return 1.0f - 2.0f * f_atan(c * f_sin_turn(t) / (1.0f + c * f_cos_turn(t))) / w;
}

/* the loop for pitch inc (cycles a sample) and the values now; bowing: a shorter decay while the bow holds it */
static void str_tune(voice_t *v, float inc, float damp, float stiff, float decay, float bow)
{
    float P = 1.0f / f_max(inc, 1e-5f), w, tau = 2.0f, c = -0.7f * f_clamp(stiff, 0.0f, 1.0f), R, d, d2, e, G, H;
    int k;
    while (P > (float)(SYN_STR_N - 8u))   /* below 43 Hz: an octave up */
        P *= 0.5f;
    P = f_max(P, 6.0f);
    w = F_TWO_PI / P;
    for (k = 0; k < 8 && c != 0.0f; k++) {   /* STIFF, less of it where the period is too short to hold it */
        tau = 2.0f * ap_delay(c, w);
        if (P - 1.0f - tau >= 2.5f)
            break;
        c *= 0.5f;
    }
    if (k == 8) {
        c = 0.0f;
        tau = 2.0f;                    /* (two one-sample delays) */
    }
    R = P - 1.0f - tau;                /* the low-pass's sample, STIFF's allpasses: the rest is the line + fraction */
    v->sd = (uint32_t)(R - 0.5f);
    d = R - (float)v->sd;              /* 0.5 .. 1.5 */
    e = ap_delay((1.0f - d) / (1.0f + d), w);   /* (its delay at the pitch itself, not at 0 Hz: corrected once) */
    d2 = f_clamp(d + (d - e), 0.3f, 2.0f);
    v->seta = (1.0f - d2) / (1.0f + d2);
    v->sc = c;
    {                                  /* DAMP: lighter above 690 Hz (64 samples), where a loop pass comes so often
                                          that the low-pass alone would kill the note, whatever DECAY says */
        float k = P * (1.0f / 64.0f);
        v->sa = 0.25f * f_clamp(damp, 0.0f, 1.0f) * (k >= 1.0f ? 1.0f : k * f_sqrt(k));
    }
    v->sp = P;
    if (bow > 0.0f)
        decay = decay / (1.0f + 8.0f * bow);
    G = f_exp2(-9.966f * P / (SYN_SR * f_max(decay, 0.05f)));   /* -60 dB in decay seconds, at the fundamental */
    H = 1.0f - 2.0f * v->sa + 2.0f * v->sa * f_cos_turn(1.0f / P);   /* the low-pass's gain there, made up */
    v->sg = f_min(G / H, 0.99995f);
    v->sgin = (1.0f - G) * bow;
    v->sfg = 1.0f - G;
}

/* a string line holds int16 (RAM, Appendix F): x SL_Q, so +-2 fits. str_run carries each sample's rounding error into
 * the next (first-order error feedback): no bias, so the decay is the same at every pitch (truncation toward 0 damped
 * high notes, which pass through the line more often; rounding would hold a dying string's last steps for ever) */
#define SL_Q 16384.0f
#define SL_DEAD (4.0f / SL_Q)            /* a string below 4 LSBs has died away */
static inline float sl_get(const int16_t *L, uint32_t i) { return (float)L[i] * (1.0f / SL_Q); }
static inline void sl_put(int16_t *L, uint32_t i, float x)   /* (a pluck's write: truncated toward 0) */
{
    L[i] = (int16_t)(int32_t)(f_clamp(x, -1.9999f, 1.9999f) * SL_Q);
}

static inline float exc_read(const float *e, uint32_t n, float u)   /* the exciting table (n points) at u turns
                                                                       (none yet: a ramp) */
{
    return e ? tab_read(e, n, u) : 1.0f - 2.0f * u;
}

/* the table that plucks slot s's strings: the top level of the oscillator TUNE's EXCITE names (OSC1 or OSC2), as the
 * voices play it; n its points (0: none yet) */
static const float *exc_tab(int s, uint32_t *n)
{
    const float *t = ss[s].osc[syn_par[s].str_exc & 1].cur;
    *n = t ? (SYN_TAB_BASE[s] ? SYN_SMALL : SYN_TABLE) : 0u;
    return t;
}

/* One period of the EXCITE window into the line, combed at POSITION (in the window's own phase: half a period takes
 * out the even harmonics), plus NOISE. The fill is periodic at the loop's exact length and reaches past the D samples
 * the loop reads first, so a fresh string's filters run over the older part and meet the first read in step (from
 * rest they would bend its first samples, and that error would go round with the note) */
static void str_pluck(voice_t *v, int s, int fresh)
{
    const syn_params_t *p = &syn_par[s];
    slot_state_t *t = &ss[s];
    uint32_t en;
    const float *e = exc_tab(s, &en);
    int16_t *L = v->line;
    float beta, nz, pk = 0.0f, amp = 0.25f + 0.75f * v->vel, inv, rn, rp, sum = 0.0f, mean;
    uint32_t n, i, k, mm, msk = SYN_STR_N - 1u, w = v->sw & msk;   /* (masked: the voice may have played another
                                                                     * engine, whose state shares sw's place) */
    str_tune(v, 440.0f * f_exp2((v->pitch - 69.0f + t->bend + p->str_semi) * (1.0f / 12.0f)) / SYN_SR, p->str_damp,
             p->str_stiff, p->str_decay, 0.0f);
    n = (uint32_t)(v->sp + 0.5f);
    rn = 1.0f / (float)n;
    rp = 1.0f / v->sp;
    mm = n + 64u < SYN_STR_N - 4u ? n + 64u : SYN_STR_N - 4u;   /* the samples written, ending at the write place */
    beta = f_clamp(0.02f + 0.48f * (p->str_pos + t->spos), 0.02f, 0.5f);   /* POSITION: the comb's delay, turns */
    nz = f_clamp(p->str_noise + t->snoise, 0.0f, 1.0f);
    for (i = 0; i < n; i++) {          /* the combed window's peak */
        float u = (float)i * rn, c = exc_read(e, en, u) - exc_read(e, en, u + (u < beta ? 1.0f - beta : -beta));
        pk = f_max(pk, f_abs(c));
    }
    inv = pk > 1e-6f ? (1.0f - nz) / pk : 0.0f;
    if (fresh)
        for (i = 0; i < SYN_STR_N; i++)
            L[i] = 0;
    for (k = mm; k >= 1u; k--) {       /* k samples before the write place: the window at phase -k / P */
        float u = -(float)k * rp, c, r, x;
        uint32_t j = (w - k) & msk;
        u -= f_floor(u);
        c = exc_read(e, en, u) - exc_read(e, en, u + (u < beta ? 1.0f - beta : -beta));
        r = (float)(int32_t)f_hash(v->age * 0x9E3779B9u + k) * (1.0f / 2147483648.0f);
        x = amp * (c * inv + nz * r);
        sl_put(L, j, fresh ? x : sl_get(L, j) * 0.5f + x * 0.8f);
        if (k <= n)
            sum += sl_get(L, j);
    }
    mean = sum * rn;                   /* no DC: the loop keeps it longest of all */
    for (k = mm; k >= 1u; k--)
        sl_put(L, (w - k) & msk, sl_get(L, (w - k) & msk) - mean);
    if (fresh) {                       /* the filters over the reads before the first: in step with the string */
        float a = v->sa, b = 1.0f - 2.0f * v->sa, c = v->sc, eta = v->seta;
        v->sx1 = v->sx2 = v->s1x = v->s1y = v->s2x = v->s2y = v->sfx = v->sfy = 0.0f;
        v->sbph = 0.0f;
        for (k = mm; k > v->sd; k--) {
            float x = sl_get(L, (w - k) & msk), f = a * x + b * v->sx1 + a * v->sx2, y1, y2;
            v->sx2 = v->sx1;
            v->sx1 = x;
            y1 = c * f + v->s1x - c * v->s1y;
            v->s1x = f;
            v->s1y = y1;
            y2 = c * y1 + v->s2x - c * v->s2y;
            v->s2x = y1;
            v->s2y = y2;
            v->sfy = eta * y2 + v->sfx - eta * v->sfy;
            v->sfx = y2;
        }
    }
    v->sdead = 0;
    v->sidle = 0;
}

/* the string's next m samples into out; bow: BOW now (0 once the key is up), e the exciting table (en points); in: the
 * other layers fed into the loop (FEED; 0: none) */
static void str_run(voice_t *v, const float *e, uint32_t en, float bow, const float *fin, float *out, uint32_t m)
{
    int16_t *L = v->line;
    float a = v->sa, b = 1.0f - 2.0f * v->sa, c = v->sc, eta = v->seta, g = v->sg, gin = v->sgin;
    float x1 = v->sx1, x2 = v->sx2, p1x = v->s1x, p1y = v->s1y, p2x = v->s2x, p2y = v->s2y, fx = v->sfx, fy = v->sfy;
    float ph = v->sbph, dph = 1.0f / v->sp, peak = 0.0f, er = v->serr;
    uint32_t i, msk = SYN_STR_N - 1u, wp = v->sw & msk, d = v->sd & msk;
    if (v->sdead && bow <= 0.0f && !fin) {
        for (i = 0; i < m; i++)
            out[i] = 0.0f;
        return;
    }
    for (i = 0; i < m; i++) {
        float x = sl_get(L, (wp - d) & msk), f, y1, y2, y3, in = 0.0f;
        f = a * x + b * x1 + a * x2;   /* DAMP */
        x2 = x1;
        x1 = x;
        y1 = c * f + p1x - c * p1y;    /* STIFF */
        p1x = f;
        p1y = y1;
        y2 = c * y1 + p2x - c * p2y;
        p2x = y1;
        p2y = y2;
        y3 = eta * y2 + fx - eta * fy; /* the fraction */
        fx = y2;
        fy = y3;
        if (bow > 0.0f) {              /* BOW: the window at the pitch, a little noise, kept up by the loop */
            in = gin * (exc_read(e, en, ph) +
                        0.15f * (float)(int32_t)f_hash(wp * 0x9E3779B9u + v->age) * (1.0f / 2147483648.0f));
            ph += dph;
            ph -= ph >= 1.0f ? 1.0f : 0.0f;
        }
        if (fin)                       /* FEED: the other layers into the loop (kept up by it, as the bow is) */
            in += fin[i];
        y3 = y3 * g + in;
        {                              /* y3 into the line, rounded down, its error carried into the next sample */
            float q = f_clamp(y3, -1.9999f, 1.9999f) * SL_Q + er;
            int32_t k = (int32_t)(q + 32768.0f) - 32768;   /* (floor: q + 32768 is positive) */
            k = k < -32767 ? -32767 : k > 32767 ? 32767 : k;
            er = q - (float)k;
            L[wp] = (int16_t)k;
        }
        wp = (wp + 1u) & msk;
        peak = f_max(peak, f_abs(y3));
        out[i] = x;
    }
    if (peak < SL_DEAD && bow <= 0.0f && !fin) {   /* died away: no denormals, no work until the next pluck */
        v->sdead = 1;
        x1 = x2 = p1x = p1y = p2x = p2y = fx = fy = er = 0.0f;
    }
    v->serr = er;
    v->sx1 = x1;
    v->sx2 = x2;
    v->s1x = p1x;
    v->s1y = p1y;
    v->s2x = p2x;
    v->s2y = p2y;
    v->sfx = fx;
    v->sfy = fy;
    v->sbph = ph;
    v->sw = wp;
}


/* -------------------------------------------------------------- CHAOS --- */
/* (docs/PLAN-V2.md section 8.5) Each voice integrates its slot's system (chaos.h), two midpoint steps a sample, and
 * plays the orbit's projection through a half-band filter (2x down to 1x), a DC blocker and a level follower, then
 * FOLD. A turn is timed where u rises through its running mean; the loop moves the step so the turns average the
 * note's period (LOCK: how hard). SYNC starts the orbit again from its seed every n turns. */
static void chaos_on(voice_t *v, int s, int fresh)
{
    const syn_params_t *p = &syn_par[s];
    slot_state_t *t = &ss[s];
    const volatile syn_cseed_t *k = &syn_cseed[s][syn_cseed_i[s] & 1];
    ch_sys_t c;
    ch_v3 st;
    int i;
    v->cturns = 0;
    if (!fresh && !p->cha_sync)        /* a note again on a voice that sounds: the orbit goes on */
        return;
    ch_setup(&c, p->cha_sys, p->cha_chaos, p->cha_shape);
    if (k->ok) {                       /* the slot's seed (the main loop's: no settling here) */
        st.x = k->x;
        st.y = k->y;
        st.z = k->z;
        v->cthr = k->thr;
    } else {                           /* none yet: from the start, 4 turns to settle a little */
        float h, sum = 0.0f;
        int n = ch_steps(&c, c.t0 * (1.0f / 16.0f), &h) * 16;
        st = ch_start(c.sys);
        for (i = 0; i < 4 * n; i++) {
            ch_rk2(&c, &st, h);
            if (i >= 2 * n)
                sum += ch_u(&c, st);
        }
        v->cthr = sum / (float)(2 * n);
    }
    if (!p->cha_sync)                  /* (free: each note its own orbit) */
        st.x += 0.01f * v->rnd;
    if (ch_bad(&c, st) || !(v->cthr == v->cthr))
        st = ch_start(c.sys), v->cthr = ch_u(&c, st);
    v->cx = v->csx = st.x;
    v->cy = v->csy = st.y;
    v->cz = v->csz = st.z;
    v->cu = ch_u(&c, st);
    v->cn = 0;
    v->cT = c.t0 * (t->ctt > 0.0f && t->ctt_sys == c.sys ? t->ctt : 1.0f);   /* (the slot's last voice's tuning) */
    v->cdx = v->cdy = 0.0f;
    v->cpk = 0.3f;
    for (i = 0; i < 7; i++)
        v->chb[i] = 0.0f;
    v->cdph = 0.5f + 0.5f * v->rnd;
    v->ctr = 0;
}

/* the orbit's next m samples into out, at pitch inc (cycles a sample); trace: write the screen's orbit too */
static void chaos_run(voice_t *v, int s, float chaos, float shape, float view, float fold, float inc, float *out,
                      uint32_t m, int trace)
{
    const syn_params_t *p = &syn_par[s];
    slot_state_t *t = &ss[s];
    ch_sys_t c;
    ch_v3 st;
    float cv, sv, g = 0.5f * f_clamp(p->cha_lock, 0.0f, 1.0f), dt, h, fg = 1.0f + 4.0f * fold, a = 0.25f * inc;
    int j, nh;
    uint32_t i, k, min_n = (uint32_t)(0.4f / inc), stride = 1u + (uint32_t)(6.0f / (inc * (float)SYN_ORBIT_N));
    st.x = v->cx;
    st.y = v->cy;
    st.z = v->cz;
    if (p->cha_drift > 0.0f) {         /* DRIFT: CHAOS wanders, at 0.02..0.12 Hz, each voice its own */
        v->cdph += (0.07f + 0.05f * v->rnd) * (float)m * (1.0f / SYN_SR);
        v->cdph -= f_floor(v->cdph);
        chaos += p->cha_drift * 0.12f * f_sin_turn(v->cdph);
    }
    ch_setup(&c, p->cha_sys, chaos, shape);
    cv = f_cos_turn(0.25f * view);
    sv = f_sin_turn(0.25f * view);
    dt = v->cT * inc * 0.5f;           /* system time a half sample: a turn in one period */
    nh = ch_steps(&c, dt, &h);         /* (in steps short enough to stay stable: high notes take more) */
    for (i = 0; i < m; i++) {
        float y, u, p1, p2, p3, q = 0.0f, d, *hb = v->chb;
        for (k = 0; k < 2u; k++) {
            for (j = 0; j < nh; j++)
                ch_rk2(&c, &st, h);
            ch_proj(&c, st, &p1, &p2, &p3);
            q = p1 * cv + p2 * sv;
            hb[0] = hb[1], hb[1] = hb[2], hb[2] = hb[3], hb[3] = hb[4], hb[4] = hb[5], hb[5] = hb[6], hb[6] = q;
        }
        y = (16.0f * hb[3] + 9.0f * (hb[2] + hb[4]) - (hb[0] + hb[6])) * (1.0f / 32.0f);   /* half-band: 2x to 1x */
        if (trace && ++v->ctr >= stride && q == q && p3 == p3) {   /* the screen's orbit: about 6 turns in its 256
                                                                    * points (not while diverging: NaN) */
            uint32_t w = syn_orbit.w % SYN_ORBIT_N;
            v->ctr = 0;
            syn_orbit.h[w] = (int16_t)(int32_t)f_clamp(q * 8192.0f, -32767.0f, 32767.0f);
            syn_orbit.v[w] = (int16_t)(int32_t)f_clamp(p3 * 8192.0f, -32767.0f, 32767.0f);
            syn_orbit.w = w + 1u;
        }
        u = ch_u(&c, st);
        v->cthr += (u - v->cthr) * a;  /* (its mean over about four periods) */
        v->cn++;
        if (v->cu < v->cthr && u >= v->cthr && v->cn >= min_n) {   /* a turn: the step trimmed to the note */
            float meas = f_clamp((float)v->cn * v->cT * inc, 0.5f * v->cT, 2.0f * v->cT);
            v->cT += g * (meas - v->cT);
            dt = v->cT * inc * 0.5f;
            nh = ch_steps(&c, dt, &h);
            v->cn = 0;
            if (p->cha_sync > 0 && ++v->cturns >= (uint32_t)p->cha_sync) {   /* SYNC: from the seed again */
                v->cturns = 0;
                st.x = v->csx;
                st.y = v->csy;
                st.z = v->csz;
                u = ch_u(&c, st);
            }
        }
        v->cu = u;
        if (ch_bad(&c, st)) {          /* diverged (or NaN): from the seed, the tuning from the start */
            st.x = v->csx;
            st.y = v->csy;
            st.z = v->csz;
            if (ch_bad(&c, st))
                st = ch_start(c.sys);
            v->cT = c.t0;
            dt = v->cT * inc * 0.5f;
            nh = ch_steps(&c, dt, &h);
            v->cu = v->cthr = ch_u(&c, st);
            for (k = 0; k < 7u; k++)
                hb[k] = 0.0f;
            y = 0.0f;
        }
        d = y - v->cdx + 0.9995f * v->cdy;   /* the DC off (3.5 Hz) */
        v->cdx = y;
        v->cdy = f_abs(d) < 1e-20f ? 0.0f : d;
        v->cpk = f_max(f_abs(d), v->cpk * 0.99955f);   /* the level, held: its peaks at 1 (50 ms release) */
        q = d / f_max(v->cpk, 0.05f);
        out[i] = 0.3f * f_sin_turn(0.25f * f_clamp(q * fg, -16.0f, 16.0f));   /* FOLD (at 0: a soft round top);
                                                                             * 0.3: level with the other engines (P7e) */
    }
    v->cx = st.x;
    v->cy = st.y;
    v->cz = st.z;
    t->ctt = v->cT / c.t0;             /* (a new voice starts as this one is tuned) */
    t->ctt_sys = c.sys;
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

static float dcoef(float t) { return f_exp2(-9.966f / (f_max(t, 0.002f) * SYN_SR)); }   /* -60 dB in t seconds */
static float pole(float fc) { return 1.0f - f_exp2(-9.0647f * fc / SYN_SR); }   /* a one-pole's step at fc Hz */
static inline float dnoise(uint32_t *z)
{
    *z = *z * 1664525u + 1013904223u;
    return (float)(int32_t)*z * (1.0f / 2147483648.0f);
}

static void drum_hit(int s, int tr, int vel, float semi, int out_note, int echo)
{
    drum_t *d = &dv[tr];
    d->on = 1;
    d->choke = 0;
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
static void drum_track(int s, int tr, const drum_run_t *q, float *l, float *r, uint32_t m)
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
    dn = 1.0f / f_soft(dg);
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
    for (i = 0; i < m; i++) {
        float x = 0.0f, n;
        switch (tr) {
        case TR_KICK:
            d->ph[0] += f0 * (1.0f + k1 * d->pe);
            d->ph[0] -= d->ph[0] >= 1.0f ? 1.0f : 0.0f;
            x = f_sin_turn(d->ph[0]) * d->env;
            if (d->t < 200u)           /* the beater's click */
                x += dnoise(&d->nz) * tone * 0.6f * (1.0f - (float)d->t * (1.0f / 200.0f));
            break;
        case TR_SNARE:
            d->ph[0] += f0 * (1.0f + fs * d->pe);
            d->ph[0] -= d->ph[0] >= 1.0f ? 1.0f : d->ph[0] < 0.0f ? -1.0f : 0.0f;
            d->ph[1] += f1 * (1.0f + fs * d->pe);
            d->ph[1] -= d->ph[1] >= 1.0f ? 1.0f : d->ph[1] < 0.0f ? -1.0f : 0.0f;
            d->env2 *= e2c;
            n = dnoise(&d->nz);
            d->z1 += (n - d->z1) * k1;
            x = 0.45f * (f_sin_turn(d->ph[0]) + 0.6f * f_sin_turn(d->ph[1])) * d->env2 +
                0.8f * nmul * (n - d->z1) * d->env;
            break;
        case TR_CLAP: {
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
            break;
        }
        case TR_CHAT:
        case TR_OHAT: {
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
            break;
        }
        case TR_TOM:
            d->ph[0] += f0 * (1.0f + 0.7f * smul * d->pe);
            d->ph[0] -= d->ph[0] >= 1.0f ? 1.0f : 0.0f;
            x = f_sin_turn(d->ph[0]) * d->env;
            if (d->t < 130u)
                x += dnoise(&d->nz) * tone * 0.5f * (1.0f - (float)d->t * (1.0f / 130.0f));
            break;
        case TR_PERC: {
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
            break;
        }
        default: {
            float w = e ? tab_read(e, SYN_EXC_N, d->ph[0]) : f_sin_turn(d->ph[0]);
            d->ph[0] += f0 * (1.0f + fs * d->pe);
            d->ph[0] -= f_floor(d->ph[0]);
            d->z1 += (w - d->z1) * k1;
            x = d->z1 * d->env * (d->t < 44u ? (float)d->t * (1.0f / 44.0f) : 1.0f) * 1.5f;
            break;
        }
        }
        if (nbody > 0.0f && (tr == TR_KICK || tr == TR_TOM || tr == TR_PERC || tr == TR_FRACT))
            x += nbody * dnoise(&d->nz) * d->env;   /* NOISE above 0: some in the tonal drums */
        if (snap > 0.0f && d->t < 90u)   /* SNAP: a 2 ms click */
            x += snap * 0.9f * dnoise(&d->nz) * (1.0f - (float)d->t * (1.0f / 90.0f));
        if (ainc > 0.0f)               /* ATTACK: the hit faded in */
            x *= f_min((float)d->t * ainc, 1.0f);
        d->pe *= pc;
        d->env *= ec;
        d->t++;
        if (dg > 1.0001f)
            x = f_soft(x * dg) * dn;
        l[i] += x * gl;
        r[i] += x * gr;
    }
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
    fresh = v->stage == ST_IDLE || v->slot != s;   /* (STRING: a line of its own to start from) */
    if (v->stage != ST_IDLE && v->stage < ST_REL) {
        note_bit(v->slot, v->note, 0);
        if (syn_midi_out && v->echo)
            syn_midi_out(v->slot, 0, v->note, 0);
    }
    if (v->stage == ST_IDLE) {         /* a fresh voice starts from silence and a clean filter */
        v->env = v->env2 = 0.0f;
        v->ic1 = v->ic2 = v->ic3 = v->ic4 = 0.0f;
        v->ph = v->ph2 = 0.0f;
        v->nseg[0] = v->nseg[1] = 0xFFFFFFFFu;
    }
    {                                  /* glide: from the slot's last note */
        slot_state_t *t = &ss[s];
        v->pitch = syn_par[s].glide > 0.0f && t->glide_from >= 0.0f ? t->glide_from : (float)note;
        t->glide_from = (float)note;
        for (int k = 0; k < 2; k++)    /* LFO retrigger on every note */
            if (syn_par[s].lfo_retrig[k] == RT_NOTE)
                t->lfo_ph[k] = syn_par[s].lfo_phase[k];
    }
    v->rnd = (float)(int32_t)f_hash(age_ctr * 0x9E3779B9u + (uint32_t)note) * (1.0f / 2147483648.0f);
    v->stage = ST_ATK;
    v->stage2 = ST_ATK;
    v->slot = (uint8_t)s;
    v->note = (uint8_t)note;
    v->src = (uint8_t)src;
    v->vel = (float)vel * (1.0f / 127.0f);
    v->left = gate_samples > 0 && gate_samples < (int32_t)SYN_CHUNK ? (int32_t)SYN_CHUNK : gate_samples;
    v->age = ++age_ctr;
    v->echo = (uint8_t)echo;
    if (uses_str(s) && v->line)        /* the layers that sound: the string plucked, the orbit started (a voice whose
                                          layer hasn't run since: from the start) */
        str_pluck(v, s, fresh || v->sdead || v->sidle);
    else
        v->sidle = 1;
    if (uses_cha(s))
        chaos_on(v, s, fresh || v->cidle);
    else
        v->cidle = 1;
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
    int i, up, nv = n > SYN_STR_LINES ? SYN_STR_LINES : n;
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
        } else if (t->npq < SYN_STR_LINES) {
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
    len = step_len(p->arp_div, t->arp_step);
    t->arp_acc += len;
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
    len = t->seq_len = step_len(p->seq_div, i);
    t->seq_acc += len;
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
        len = step_len(p->seq_div, j);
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
    t->seq_len = step_len(p->seq_div, i);
    t->seq_acc += t->seq_len;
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

static void clock_chunk(int s)
{
    slot_state_t *t = &ss[s];
    volatile syn_status_t *st = &syn_st[s];
    if (t->npq)
        strum_chunk(s);
    if (SYN_ENGINE[s] == ENG_DRUMS) {  /* the drums' sequencer: no ARP */
        if (t->seq_playing) {
            t->seq_acc -= (float)SYN_CHUNK;
            while (t->seq_acc <= 0.0f)
                drum_fire(s);
        }
    } else if (syn_par[s].arp_mode != ARP_OFF && t->n_held) {
        if (!t->arp_running) {         /* the first key: step at once */
            t->arp_running = 1;
            t->arp_acc = 0.0f;
            t->arp_step = -1;
            t->arp_pos = 0;
        }
        t->arp_acc -= (float)SYN_CHUNK;
        while (t->arp_acc <= 0.0f)
            arp_fire(s);
    } else if (t->arp_running) {
        t->arp_running = 0;
        t->arp_step = -1;
        t->arp_last = -1;
        release_src_note(s, SRC_ARP, -1);
    }
    if (t->seq_playing && SYN_ENGINE[s] != ENG_DRUMS) {
        t->seq_acc -= (float)SYN_CHUNK;
        while (t->seq_acc <= 0.0f)
            seq_fire(s);
    }
    st->arp_step = t->arp_running ? t->arp_step : -1;
    st->arp_pos = t->arp_pos;
    st->seq_held = t->seq_held;
    st->seq_step = t->seq_playing ? t->seq_step : -1;
    st->seq_playing = t->seq_playing;
    st->arp_held = t->n_held;
    for (int k = 0; k < t->n_held; k++)
        st->held[k] = t->held[k];
    st->arp_note = t->arp_running ? t->arp_last : -1;
    st->seq_pos = t->seq_playing && t->seq_len > 0.0f ? f_clamp(1.0f - t->seq_acc / t->seq_len, 0.0f, 1.0f) : 0.0f;
    st->transpose = t->transpose;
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
        if (t->keys_down == 0) {       /* the first key: LFOs set to FIRST restart; a latched chord is replaced */
            int k;
            for (k = 0; k < 2; k++)
                if (p->lfo_retrig[k] == RT_FIRST)
                    t->lfo_ph[k] = p->lfo_phase[k];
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
        if (p->arp_mode != ARP_LATCH)
            held_remove(t, a);
        if (!p->latch || p->arp_mode != ARP_OFF)   /* LATCH: the keys' notes stay until the next chord */
            release_src_note(s, SRC_KEY, a);
        break;
    case EV_ALL_OFF:
        t->n_held = 0;
        t->keys_down = 0;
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
    case EV_SEQ_PLAY: {
        int k;
        t->seq_playing = 1;
        t->seq_step = -1;
        t->stk_up = 0;                 /* (ALTERNATE starts down)*/
        t->seq_acc = 0.0f;
        t->rec_skip = -1;
        for (k = 0; k < 2; k++)        /* clocked LFOs line up with the transport (at their PHASE) */
            if (p->lfo_sync[k])
                t->lfo_ph[k] = p->lfo_phase[k];
        break;
    }
    case EV_PRESS:
        t->press = (float)a * (1.0f / 127.0f);
        break;
    case EV_SEQ_STOP:
        t->seq_playing = 0;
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
    for (s = 0; s < SYN_VOICES; s++) {  /* STRING's lines: the first voices' */
        vc[s].line = str_buf && s < SYN_STR_LINES ? str_buf + (uint32_t)s * SYN_STR_N : 0;
        for (i = 0; vc[s].line && i < SYN_STR_N; i++)
            vc[s].line[i] = 0;
        vc[s].sdead = 1;
    }
    syn_clk.bpm = 120.0f;
    syn_clk.swing = 0.0f;
    for (s = 0; s < NSLOTS; s++) {
        slot_state_t *t = &ss[s];
        t->osc[0].pub_gap = t->osc[1].pub_gap = 2048.0f;   /* (a first table: the longest fade) */
        t->dly_n = s ? SYN_DLY_N2 : SYN_DLY_N;
        t->dly = delay_buf ? delay_buf + (s ? SYN_DLY_N + (uint32_t)(s - 1) * SYN_DLY_N2 : 0u) : 0;
        t->cho = cho_buf ? cho_buf + (uint32_t)s * SYN_CHO_N : 0;
        for (i = 0; t->dly && i < t->dly_n; i++)
            t->dly[i] = 0;
        for (i = 0; t->cho && i < SYN_CHO_N; i++)
            t->cho[i] = 0.0f;
        t->arp_step = t->seq_step = -1;
        t->arp_last = t->rec_skip = -1;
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
    p->dly_time = 0.25f;
    p->dly_fb = 0.35f;
    p->dly_mix = 0.2f;
    p->cho_type = CHO_CHORUS;
    p->cho_rate = 0.5f;
    p->cho_depth = 0.4f;
    p->cho_mix = 0.3f;
    for (i = 0; i < 2; i++) {
        p->lfo_hz[i] = 2.0f;
        p->lfo_phase[i] = 0.0f;
        p->lfo_sync[i] = 0;
        p->lfo_div[i] = 4;
        p->lfo_retrig[i] = RT_FREE;
        p->lfo_on[i] = 1;
    }
    p->arp_mode = ARP_OFF;
    p->arp_div = 8;
    p->arp_order = AM_FRACTAL;
    p->osc_mix = 0.0f;
    p->osc_mode = OM_MIX;
    p->osc2_semi = 0.0f;
    p->osc_noise[0] = p->osc_noise[1] = 0;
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
    p->str_decay = 2.0f;
    p->str_damp = 0.4f;
    p->str_pos = 0.25f;
    p->str_stiff = 0.0f;
    p->str_noise = 0.1f;
    p->str_bow = 0.0f;
    p->str_body = 0.3f;
    p->str_size = 0.5f;
    p->str_spread = 0.5f;
    p->str_strum = 0.0f;
    p->str_stroke = STK_DOWN;
    p->str_chord = CHD_NOTE;
    p->str_ring = 0;
    p->cha_sys = CS_ROSSLER;
    p->cha_chaos = 0.1f;
    p->cha_shape = 0.5f;
    p->cha_view = 0.0f;
    p->cha_lock = 0.7f;
    p->cha_sync = 0;
    p->cha_fold = p->cha_drift = 0.0f;
    p->lay_frac = 1.0f;                /* (the layers: FRACTAL alone, as before Appendix F) */
    p->lay_str = p->lay_cha = p->feed = 0.0f;
    p->str_semi = p->cha_semi = 0.0f;
    p->str_exc = 0;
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

void syn_set_osc(int slot, int osc, const float *mip) { ss[slot].osc[osc & 1].osc_tab = mip; }
int syn_osc_uses(int slot, int osc, const float *mip)
{
    const osc_state_t *o = &ss[slot].osc[osc & 1];
    return mip == o->osc_tab || mip == o->cur || mip == o->prev;
}
void syn_set_lfo(int slot, int which, const float *tab) { ss[slot].lfo_tab[which & 1] = tab; }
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
static inline float tab_read(const float *t, uint32_t len, float ph)
{
    float x = ph * (float)len, fr;
    uint32_t i = (uint32_t)x;
    fr = x - (float)i;
    i &= len - 1u;
    return t[i] + (t[(i + 1u) & (len - 1u)] - t[i]) * fr;
}

static inline float fund(const float *t, uint32_t base, float ph)   /* the table's fundamental: past the last level */
{
    return t[SYN_MIP_SIZE - 2 - base] * f_cos_turn(ph) + t[SYN_MIP_SIZE - 1 - base] * f_sin_turn(ph);
}

static float att_inc(float t) { return 1.0f / (f_max(t, 0.0005f) * SYN_SR); }
static float fall_coef(float t) { return f_exp2(-1.4427f * 4.6f / (f_max(t, 0.001f) * SYN_SR)); }   /* -40 dB in t */

typedef struct {                       /* an oscillator's tables for one chunk */
    const float *tab, *prev;           /* the table; the one this chunk fades from (0: none) */
    int fade;
    float fw0, fwstep;                 /* the new table's weight at the chunk's start, and per sample */
    float fshift;                      /* the old table read at p + w x fshift, the new at p - (1 - w) x fshift */
    uint32_t noise;                    /* NOISE: fresh random values a period (0: the table) */
    uint32_t base;                     /* SYN_TAB_BASE: a small table (its levels from the second on) */
} osc_run_t;

typedef struct {                       /* a slot's values for one block, and for one chunk (the matrix's S results) */
    osc_run_t o[2];                    /* OSC1, OSC2 */
    float mix, semi2;                  /* OSC2: how much (0..1), its pitch from OSC1's (semitones) */
    int mode, mix_mod;                 /* OM_*; a row moves MIX (OSC2 then runs whatever MIX is) */
    float atk, dec, rel, e2a, e2d, e2r;   /* the envelopes' times (a voice with modulated times: its own coefs) */
    float atk_inc, dcoef, rcoef, sus, e2_inc, e2_dcoef, e2_rcoef, e2_sus;
    float cut, reso, keytrack, gcoef;
    int ftype, flt_on, env2_on, vmod, tmod;
    float deff[SYN_ROWS];              /* each row's depth this chunk */
    float src[SYN_NSRC];               /* the slot's sources this chunk (per-voice ones: the newest voice) */
    float sm[MD_N];                    /* the S destinations' sums this chunk */
    float drive, drive_norm, dmix, dfb, dtime, dfeed, gl, gr;
    int cho_on, cho_type;
    float cmix, cd0, cd1[3], cd0v[3];  /* the chorus's mix; its taps' delays at the chunk's start and end */
    float mixl[SYN_CHUNK], mixr[SYN_CHUNK];
    int str, cha, osc;                 /* the layers that run: the string, the attractor, the oscillators */
    float lf, ls, lc, feed;            /* the layers' levels; FEED */
    float smul, cmul;                  /* the string's and the attractor's pitch, times the note's */
    float sbody, sspread, ba1[2], ba2[2], ba3[2];   /* the body (0: none), the voices' spread; its band-passes */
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
    r->dcoef = fall_coef(p->dec);
    r->rcoef = fall_coef(p->rel);
    r->sus = f_clamp(p->sus, 0.0f, 1.0f);
    r->e2_inc = att_inc(p->e2atk);
    r->e2_dcoef = fall_coef(p->e2dec);
    r->e2_rcoef = fall_coef(p->e2rel);
    r->e2_sus = f_clamp(p->e2sus, 0.0f, 1.0f);
    r->cut = p->cutoff;
    r->reso = p->reso;
    r->keytrack = p->keytrack;
    r->ftype = p->ftype;
    r->flt_on = p->flt_on;
    r->env2_on = p->env2_on;
    r->gcoef = p->glide > 0.0005f ? 1.0f - f_exp2(-1.4427f * (float)SYN_CHUNK / (p->glide * SYN_SR)) : 1.0f;
    r->mix = f_clamp(p->osc_mix, 0.0f, 1.0f);
    r->semi2 = p->osc2_semi;
    r->mode = p->osc_mode;
    r->vmod = r->tmod = r->mix_mod = 0;
    r->str = uses_str(s);
    r->cha = uses_cha(s);
    r->lf = f_clamp(p->lay_frac, 0.0f, 1.0f);
    r->ls = f_clamp(p->lay_str, 0.0f, 1.0f);
    r->lc = f_clamp(p->lay_cha, 0.0f, 1.0f);
    r->feed = r->str ? f_clamp(p->feed, 0.0f, 1.0f) : 0.0f;
    /* the oscillators: heard, or feeding the string */
    r->osc = layer_on(s, p->lay_frac, MD_LFRAC) || (r->str && layer_on(s, p->feed, MD_FEED));
    r->smul = f_exp2(p->str_semi * (1.0f / 12.0f));
    r->cmul = f_exp2(p->cha_semi * (1.0f / 12.0f));
    r->drm = SYN_ENGINE[s] == ENG_DRUMS;
    for (i = 0; i < SYN_ROWS && p->mtx_on; i++) {
        int d = p->row[i].dst;
        if (p->row[i].src == SM_OFF || d == MD_NONE)
            continue;
        if (d == MD_MIX)
            r->mix_mod = 1;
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

static float chorus_delay(int type, float ph, float depth)   /* a tap's delay in samples at LFO phase ph */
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
    for (k = 0; k < 2; k++) {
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
                float d = o->cur[SYN_MIP_TAG - SYN_TAB_BASE[s]] - o->prev[SYN_MIP_TAG - SYN_TAB_BASE[s]];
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
        ro->noise = p->osc_noise[k];
        ro->base = SYN_TAB_BASE[s];
    }
    /* the sources */
    for (k = 0; k < 2; k++) {
        const float *lt = t->lfo_tab[k];
        float v = 0.0f, ph = t->lfo_ph[k] + sm[k ? MD_L2PH : MD_L1PH];
        ph -= f_floor(ph);
        if (lt && p->lfo_on[k])
            v = tab_read(lt, SYN_LFO_N, ph);
        src[SM_LFO1 + k] = v;
        st->lfo_phase[k] = ph;
        st->lfo_val[k] = v;
    }
    src[SM_OFF] = 0.0f;
    src[SM_ARP] = pt->arp_v[t->arp_step > 0 && t->arp_step < SYN_MAX_STEPS ? t->arp_step : 0];
    k = t->seq_step > 0 && t->seq_step < SYN_MAX_STEPS ? t->seq_step : 0;
    src[SM_SEQ1] = pt->seq_v[k];
    src[SM_SEQ2] = pt->seq_gate[k] ? (float)pt->seq_vel[k] * (1.0f / 127.0f) : 0.0f;
    src[SM_PRESS] = t->press;
    nv = newest_voice(s);
    if (nv >= 0) {
        const voice_t *v = &vc[nv];
        src[SM_ENV1] = v->env;
        src[SM_ENV2] = p->env2_on ? v->env2 : 0.0f;
        src[SM_VEL] = v->vel;
        src[SM_KEY] = ((float)v->note - 60.0f) * (1.0f / 48.0f);
        src[SM_RAND] = v->rnd;
    } else {
        src[SM_ENV1] = src[SM_ENV2] = src[SM_VEL] = src[SM_KEY] = src[SM_RAND] = 0.0f;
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
            if (d >= MD_DEPTH0 && d < MD_DEPTH0 + SYN_ROWS && p->row[i].src != SM_OFF)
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
    for (k = 0; k < 2; k++) {
        rate = p->lfo_sync[k] ? f_clamp(syn_clk.bpm, 30.0f, 300.0f) / 60.0f /
                                    SYN_DIV_BEATS[p->lfo_div[k] < 0 ? 0 : p->lfo_div[k] % SYN_NDIV]
                              : p->lfo_hz[k];
        rate *= f_exp2(sm[k ? MD_L2RATE : MD_L1RATE]);
        t->lfo_ph[k] += rate * (float)m / SYN_SR;
        t->lfo_ph[k] -= f_floor(t->lfo_ph[k]);
    }
    /* the S destinations' values */
    t->agate = f_clamp(p->arp_gate + sm[MD_AGATE], 0.05f, 1.0f);
    t->sgate = f_clamp(p->seq_gate + sm[MD_SGATE], 0.05f, 1.0f);
    dr = f_clamp(p->drive + sm[MD_DRIVE], 0.0f, 1.0f);
    r->drive = 1.0f + 7.0f * dr * dr;
    r->drive_norm = 1.0f / f_soft(r->drive * 0.5f) * 0.5f;   /* about unity gain for a signal at half scale */
    r->dmix = p->dly_on ? f_clamp(p->dly_mix + sm[MD_DMIX], 0.0f, 1.0f) : 0.0f;
    r->dfeed = p->dly_on ? 0.5f : 0.0f;   /* off: nothing new goes in (what is in dies away unheard) */
    r->dfb = f_clamp(p->dly_fb + sm[MD_DFB], 0.0f, 0.95f);
    r->dtime = f_clamp(p->dly_time + sm[MD_DTIME], 0.01f, syn_dly_max(s)) * (SYN_SR * 0.5f);   /* in the line's samples */
    {
        float lv = f_clamp(p->level + sm[MD_LEVEL], 0.0f, 2.0f), pan = f_clamp(p->pan + sm[MD_PAN], -1.0f, 1.0f);
        r->gl = lv * (pan > 0.0f ? 1.0f - pan : 1.0f);
        r->gr = lv * (pan < 0.0f ? 1.0f + pan : 1.0f);
    }
    if (r->str) {                      /* STRING's: POSITION and NOISE (read at a pluck), the body, the spread */
        float size = f_clamp(p->str_size + sm[MD_SSIZE], 0.0f, 1.0f), f0 = 420.0f * f_exp2(-2.2f * size);
        t->spos = sm[MD_SPOS];
        t->snoise = sm[MD_SNOISE];
        r->sbody = f_clamp(p->str_body + sm[MD_SBODY], 0.0f, 1.0f);
        r->sspread = f_clamp(p->str_spread + sm[MD_SSPREAD], 0.0f, 1.0f);
        for (k = 0; k < 2; k++) {      /* the air and the top: f0 and 2.35 f0, Q about 3 */
            float g = f_tan_pi((k ? 2.35f * f0 : f0) / SYN_SR);
            r->ba1[k] = 1.0f / (1.0f + g * (g + 0.35f));
            r->ba2[k] = g * r->ba1[k];
            r->ba3[k] = g * r->ba2[k];
        }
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
    case SM_VEL: return v->vel;
    case SM_KEY: return ((float)v->note - 60.0f) * (1.0f / 48.0f);
    case SM_RAND: return v->rnd;
    }
    return r->src[s];
}

typedef struct {                       /* an oscillator's mip levels for one voice and chunk */
    const float *t0, *t1, *p0, *p1;    /* the pair of levels, of the table and of the one it fades from */
    uint32_t l0, l1, lev, base;
    float wl;                          /* the brighter level's weight */
} osc_lv_t;

/* the mip level for a pitch: level L holds harmonics up to (1024 >> L) / 2, so it is clean while inc * (1024 >> L)
 * <= 1. kf + 0.8 picks the pair whose brighter level passes Nyquist by 15 % at most (where its weight is all but
 * gone); past the last level, the fundamental alone */
static void osc_levels(osc_lv_t *l, const osc_run_t *o, float inc)
{
    float kf = f_log2(inc * (float)SYN_TABLE) + 0.8f;
    uint32_t lev;
    float k0 = o->base ? 1.0f : 0.0f;  /* (a small table: from its own top level, the big one's second) */
    if (kf < k0)
        kf = k0;
    lev = (uint32_t)kf;
    l->wl = kf - (float)lev;
    if (lev >= SYN_LEVELS) {
        lev = SYN_LEVELS;
        l->wl = 0.0f;
    }
    l->lev = lev;
    l->base = o->base;
    l->l0 = SYN_TABLE >> lev;
    l->l1 = l->l0 >> 1;
    l->t0 = o->tab ? o->tab + LV_OFF[lev] - o->base : 0;
    l->t1 = o->tab ? o->tab + LV_OFF[lev < SYN_LEVELS ? lev + 1u : lev] - o->base : 0;
    l->p0 = l->p1 = 0;
    if (o->fade) {
        l->p0 = o->prev + LV_OFF[lev] - o->base;
        l->p1 = o->prev + LV_OFF[lev < SYN_LEVELS ? lev + 1u : lev] - o->base;
    }
}

static inline float lv_read(const float *a, const float *b, const float *tab, const osc_lv_t *l, float ph)
{
    float s = l->lev < SYN_LEVELS ? tab_read(a, l->l0, ph) : fund(tab, l->base, ph);
    if (l->wl > 0.0f)
        s += ((l->lev + 1u < SYN_LEVELS ? tab_read(b, l->l1, ph) : fund(tab, l->base, ph)) - s) * l->wl;
    return s;
}

/* an oscillator at phase ph, sample i of the chunk: a swap fades from the old table to the new, gliding across
 * its shift; NOISE: a fresh random value each of its segments */
static inline float osc_read(voice_t *v, int k, const osc_run_t *o, const osc_lv_t *l, float ph, uint32_t i)
{
    if (o->noise) {
        uint32_t sg = (uint32_t)(ph * (float)o->noise);
        if (sg != v->nseg[k]) {
            v->nseg[k] = sg;
            v->nval[k] = (float)(int32_t)f_hash(++v->nctr * 0x9E3779B9u + v->age + (uint32_t)k) * (1.0f / 2147483648.0f);
        }
        return v->nval[k];
    }
    if (l->t0 && l->p0) {
        float w = o->fw0 + (float)i * o->fwstep, po = ph + w * o->fshift, pn = ph - (1.0f - w) * o->fshift, s, q;
        po -= f_floor(po);
        pn -= f_floor(pn);
        s = lv_read(l->t0, l->t1, o->tab, l, pn);
        q = lv_read(l->p0, l->p1, o->prev, l, po);
        return q + (s - q) * w;
    }
    if (l->t0)
        return lv_read(l->t0, l->t1, o->tab, l, ph);
    return f_sin_turn(ph);             /* no table yet: a sine */
}

static int orbit_voice = -1;           /* the CHAOS slot's newest voice: it writes the screen's orbit */

static void voice_chunk(voice_t *v, uint32_t k, slot_run_t *r, uint32_t m)   /* voice k into its slot's mix */
{
    const syn_params_t *p = &syn_par[v->slot];
    float vm[MD_S0], inc, inc2 = 0.0f, mix, fc, g, a1, a2, a3, kk, pan, wk = 0.5f, w1 = 1.0f, w2 = 1.0f, gain;
    float ainc = r->atk_inc, dco = r->dcoef, rco = r->rcoef, sus = r->sus;
    float e2inc = r->e2_inc, e2d = r->e2_dcoef, e2r = r->e2_rcoef, e2s = r->e2_sus;
    osc_lv_t l1v, l2v;
    uint32_t i;
    int j, use2, str = r->str && v->line, cha = r->cha, osc = r->osc;
    float lf, ls, lc, fd, vg;
    float obuf[SYN_CHUNK], cbuf[SYN_CHUNK], sbuf[SYN_CHUNK], fbuf[SYN_CHUNK];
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
        dco = fall_coef(r->dec * f_exp2(vm[MD_DEC]));
        rco = fall_coef(r->rel * f_exp2(vm[MD_REL]));
        e2inc = att_inc(r->e2a * f_exp2(vm[MD_E2A]));
        e2d = fall_coef(r->e2d * f_exp2(vm[MD_E2D]));
        e2r = fall_coef(r->e2r * f_exp2(vm[MD_E2R]));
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
    mix = f_clamp(r->mix + vm[MD_MIX], 0.0f, 1.0f);
    lf = f_clamp(r->lf + vm[MD_LFRAC], 0.0f, 1.0f);   /* the layers (Appendix F) */
    ls = f_clamp(r->ls + vm[MD_LSTR], 0.0f, 1.0f);
    lc = f_clamp(r->lc + vm[MD_LCHA], 0.0f, 1.0f);
    fd = str ? f_clamp(r->feed + vm[MD_FEED], 0.0f, 1.0f) : 0.0f;
    vg = 0.3f + 0.7f * v->vel;         /* velocity: the oscillators' and the attractor's level (the string: its pluck) */
    use2 = osc && mix > 0.0005f;       /* OSC2 costs nothing while it isn't heard */
    if (vm[MD_WARP] != 0.0f) {         /* v1's phase distortion: the cycle's middle moved */
        wk = 0.5f + 0.45f * f_clamp(vm[MD_WARP], -1.0f, 1.0f);
        w1 = 0.5f / wk;
        w2 = 0.5f / (1.0f - wk);
    }
    if (osc) {                         /* the oscillators: OSC2, then with OSC1 crossfaded, ring, or bending its phase */
        osc_levels(&l1v, &r->o[0], inc);
        if (use2) {
            inc2 = inc * f_exp2((r->semi2 + vm[MD_PITCH2]) * (1.0f / 12.0f));
            osc_levels(&l2v, &r->o[1], inc2);
        }
        for (i = 0; i < m; i++) {
            float ph, o1;
            v->ph += inc;
            if (v->ph >= 1.0f)
                v->ph -= 1.0f;
            ph = v->ph < wk ? v->ph * w1 : 0.5f + (v->ph - wk) * w2;
            if (use2) {
                float s2;
                v->ph2 += inc2;
                if (v->ph2 >= 1.0f)
                    v->ph2 -= f_floor(v->ph2);
                s2 = osc_read(v, 1, &r->o[1], &l2v, v->ph2, i);
                if (r->mode == OM_PM) {
                    ph += mix * 0.7f * s2;
                    o1 = osc_read(v, 0, &r->o[0], &l1v, ph - f_floor(ph), i);
                } else {
                    o1 = osc_read(v, 0, &r->o[0], &l1v, ph, i);
                    o1 = r->mode == OM_RING ? o1 * (1.0f - mix + mix * s2) : o1 + (s2 - o1) * mix;
                }
            } else {
                o1 = osc_read(v, 0, &r->o[0], &l1v, ph, i);
            }
            obuf[i] = o1;
        }
    }
    if (cha) {                         /* the attractor: the orbit at its pitch */
        chaos_run(v, v->slot, p->cha_chaos + vm[MD_CCHAOS], p->cha_shape + vm[MD_CSHAPE],
                  f_clamp(p->cha_view + vm[MD_CVIEW], 0.0f, 1.0f), f_clamp(p->cha_fold + vm[MD_CFOLD], 0.0f, 1.0f),
                  inc * r->cmul, cbuf, m, (int)k == orbit_voice);
        v->cidle = 0;
    } else {
        v->cidle = 1;
    }
    if (str) {                         /* the string: its loop tuned to the pitch now, bowed, and fed the others */
        uint32_t en;
        const float *e = exc_tab(v->slot, &en);
        float bow = v->stage < ST_REL ? f_clamp(p->str_bow + vm[MD_SBOW], 0.0f, 1.0f) : 0.0f;
        str_tune(v, inc * r->smul, p->str_damp + vm[MD_SDAMP], p->str_stiff + vm[MD_SSTIFF],
                 f_clamp(p->str_decay * f_exp2(vm[MD_SDECAY]), 0.05f, 40.0f), bow);
        if (fd > 0.0f && v->stage < ST_REL) {   /* FEED: as the bow is scaled, so the loop holds it at its level */
            float fg = 1.5f * fd * v->sfg;
            for (i = 0; i < m; i++)
                fbuf[i] = fg * ((osc ? obuf[i] : 0.0f) + (cha ? cbuf[i] : 0.0f));
        }
        str_run(v, e, en, bow, fd > 0.0f && v->stage < ST_REL ? fbuf : 0, sbuf, m);
        v->sidle = 0;
    } else {
        v->sidle = 1;
    }
    for (i = 0; i < m; i++)            /* the layers, mixed */
        obuf[i] = (osc ? lf * vg * obuf[i] : 0.0f) + (cha ? lc * vg * cbuf[i] : 0.0f) + (str ? ls * sbuf[i] : 0.0f);
    fc = r->cut * f_exp2(vm[MD_CUT] + r->keytrack * ((float)v->note - 60.0f) * (1.0f / 12.0f));
    fc = f_clamp(fc, 20.0f, 0.45f * SYN_SR);
    kk = 2.0f - 1.9f * f_clamp(r->reso + vm[MD_RES], 0.0f, 1.0f);
    g = f_tan_pi(fc / SYN_SR);
    a1 = 1.0f / (1.0f + g * (g + kk));
    a2 = g * a1;
    a3 = g * a2;
    gain = f_clamp(1.0f + vm[MD_AMP], 0.0f, 2.0f) * 0.22f;
    pan = (k & 1u) ? 0.25f : -0.25f;
    if (str)                           /* SPREAD: the strings apart, alternately left and right */
        pan = (k & 1u) ? 0.9f * r->sspread : -0.9f * r->sspread;
    for (i = 0; i < m; i++) {
        float s = obuf[i], v1, v2, v3, out, f;
        switch (v->stage) {
        case ST_ATK:
            v->env += ainc;
            if (v->env >= 1.0f) {
                v->env = 1.0f;
                v->stage = ST_DEC;
            }
            break;
        case ST_DEC:
            v->env = sus + (v->env - sus) * dco;
            break;
        case ST_REL:
            v->env *= rco;
            break;
        default:                       /* ST_KILL: about 3 ms */
            v->env *= 0.985f;
            break;
        }
        switch (v->stage2) {           /* ENV2: a source only */
        case ST_ATK:
            v->env2 += e2inc;
            if (v->env2 >= 1.0f) {
                v->env2 = 1.0f;
                v->stage2 = ST_DEC;
            }
            break;
        case ST_DEC:
            v->env2 = e2s + (v->env2 - e2s) * e2d;
            break;
        default:
            v->env2 *= e2r;
            break;
        }
        v3 = s - v->ic2;               /* TPT state-variable filter */
        v1 = a1 * v->ic1 + a2 * v3;
        v2 = v->ic2 + a2 * v->ic1 + a3 * v3;
        v->ic1 = 2.0f * v1 - v->ic1;
        v->ic2 = 2.0f * v2 - v->ic2;
        switch (r->flt_on ? r->ftype : -1) {
        case FT_LOW: f = v2; break;
        case FT_HIGH: f = s - kk * v1 - v2; break;
        case FT_BAND: f = v1; break;
        case FT_NOTCH: f = s - kk * v1; break;
        case FT_PEAK: f = 2.0f * v2 - s + kk * v1; break;   /* low - high */
        case FT_LOW24: {               /* a second low-pass in series */
            float u3 = v2 - v->ic4, u1 = a1 * v->ic3 + a2 * u3, u2 = v->ic4 + a2 * v->ic3 + a3 * u3;
            v->ic3 = 2.0f * u1 - v->ic3;
            v->ic4 = 2.0f * u2 - v->ic4;
            f = u2;
            break;
        }
        default: f = s; break;         /* bypassed */
        }
        out = f * v->env * gain;
        r->mixl[i] += out * (1.0f - pan);
        r->mixr[i] += out * (1.0f + pan);
    }
    if (v->stage >= ST_REL && v->env < 0.0001f) {
        v->stage = ST_IDLE;
        v->env = 0.0f;
    }
    v->ic1 = f_abs(v->ic1) < 1e-20f ? 0.0f : v->ic1;   /* no denormals */
    v->ic2 = f_abs(v->ic2) < 1e-20f ? 0.0f : v->ic2;
    v->ic3 = f_abs(v->ic3) < 1e-20f ? 0.0f : v->ic3;
    v->ic4 = f_abs(v->ic4) < 1e-20f ? 0.0f : v->ic4;
}

static inline float line_read(const float *b, uint32_t w, float d)   /* the chorus line d samples before w */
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

/* the slot's sum: drive, chorus, delay, LEVEL and PAN, into the mix */
static void slot_out(int s, slot_run_t *r, float *outl, float *outr, uint32_t m)
{
    slot_state_t *t = &ss[s];
    int16_t *dly = t->dly;
    float fm = 1.0f / (float)m;
    uint32_t i;
    for (i = 0; i < m; i++) {
        float l, rr, wet = 0.0f;
        if (r->str && r->sbody > 0.0005f) {   /* STRING's body: two band-passes (unity at their peaks) added */
            int ch, k;
            for (ch = 0; ch < 2; ch++) {
                float in = ch ? r->mixr[i] : r->mixl[i], add = 0.0f;
                for (k = 0; k < 2; k++) {
                    float *z = t->bz[ch][k], v3 = in - z[1], v1 = r->ba1[k] * z[0] + r->ba2[k] * v3;
                    float v2 = z[1] + r->ba2[k] * z[0] + r->ba3[k] * v3;
                    z[0] = 2.0f * v1 - z[0];
                    z[1] = 2.0f * v2 - z[1];
                    add += (k ? 0.7f : 1.0f) * 0.35f * v1;   /* (0.35 v1: the band-pass, unity at its peak) */
                }
                if (ch)
                    r->mixr[i] = in + 1.6f * r->sbody * add;
                else
                    r->mixl[i] = in + 1.6f * r->sbody * add;
            }
        }
        if (r->drm) {                  /* DRUMS: FX1's filter on the bus */
            int ch;
            for (ch = 0; ch < 2; ch++) {
                float in = (ch ? r->mixr[i] : r->mixl[i]) * r->dgain, *z = t->fz[ch], f = in;
                float v3 = in - z[1], v1 = r->fa1 * z[0] + r->fa2 * v3, v2 = z[1] + r->fa2 * z[0] + r->fa3 * v3;
                z[0] = 2.0f * v1 - z[0];
                z[1] = 2.0f * v2 - z[1];
                switch (r->flt_on ? r->ftype : -1) {
                case FT_LOW:
                case FT_LOW24: f = v2; break;
                case FT_HIGH: f = in - r->fkk * v1 - v2; break;
                case FT_BAND: f = v1; break;
                case FT_NOTCH: f = in - r->fkk * v1; break;
                case FT_PEAK: f = 2.0f * v2 - in + r->fkk * v1; break;
                }
                if (ch)
                    r->mixr[i] = f;
                else
                    r->mixl[i] = f;
            }
        }
        l = f_soft(r->mixl[i] * r->drive) * r->drive_norm;
        rr = f_soft(r->mixr[i] * r->drive) * r->drive_norm;
        if (r->cho_on) {
            float *cl = t->cho, a = (float)i * fm, in = 0.5f * (l + rr), d0, wl, wr;
            d0 = r->cd0v[0] + (r->cd1[0] - r->cd0v[0]) * a;
            if (r->cho_type == CHO_FLANGER) {   /* one tap, fed back */
                float tap = line_read(cl, t->cho_w, d0 + 1.0f);
                cl[t->cho_w] = in + 0.6f * tap;
                wl = wr = tap;
            } else {                   /* three taps, spread across L and R */
                float d1 = r->cd0v[1] + (r->cd1[1] - r->cd0v[1]) * a, d2 = r->cd0v[2] + (r->cd1[2] - r->cd0v[2]) * a;
                float ta = line_read(cl, t->cho_w, d0), tb = line_read(cl, t->cho_w, d1);
                float tc = line_read(cl, t->cho_w, d2);
                cl[t->cho_w] = in;
                wl = 0.7f * (ta + 0.5f * tc);
                wr = 0.7f * (tb + 0.5f * tc);
            }
            if (f_abs(cl[t->cho_w]) < 1e-20f)
                cl[t->cho_w] = 0.0f;
            t->cho_w = (t->cho_w + 1u) & (SYN_CHO_N - 1u);
            l += (wl - 0.5f * l) * r->cmix;
            rr += (wr - 0.5f * rr) * r->cmix;
        }
        if (dly) {                     /* int16 at half the rate: a pair averaged in, read with interpolation */
            float rp = (float)t->dly_w - 1.0f + 0.5f * (float)t->dly_odd - r->dtime, fr, in;
            uint32_t i0, i1;
            if (rp < 0.0f)
                rp += (float)t->dly_n;
            i0 = (uint32_t)rp;
            fr = rp - (float)i0;
            i0 &= t->dly_n - 1u;
            i1 = (i0 + 1u) & (t->dly_n - 1u);
            wet = ((float)dly[i0] + (float)(dly[i1] - dly[i0]) * fr) * (1.0f / 8192.0f);
            t->dly_lp += (wet - t->dly_lp) * 0.45f;   /* each repeat a little darker (and the half rate's images) */
            wet = t->dly_lp;
            in = r->dfeed * (l + rr) + wet * r->dfb;
            if (!t->dly_odd) {
                t->dly_in = in;
                t->dly_odd = 1u;
            } else {
                float q = f_clamp(0.5f * (t->dly_in + in) * 8192.0f, -32767.0f, 32767.0f);
                dly[t->dly_w] = (int16_t)(int32_t)q;
                t->dly_w = (t->dly_w + 1u) & (t->dly_n - 1u);
                t->dly_odd = 0u;
            }
            if (f_abs(t->dly_lp) < 1e-20f)
                t->dly_lp = 0.0f;
        }
        outl[i] += (l + wet * r->dmix) * r->gl;
        outr[i] += (rr + wet * r->dmix) * r->gr;
    }
    if (r->drm) {
        float *z = &t->fz[0][0];
        for (i = 0; i < 4u; i++)
            z[i] = f_abs(z[i]) < 1e-20f ? 0.0f : z[i];
    }
    if (r->str) {                      /* (no denormals in the body) */
        float *z = &t->bz[0][0][0];
        for (i = 0; i < 8u; i++)
            z[i] = f_abs(z[i]) < 1e-20f ? 0.0f : z[i];
    }
}

static void shape_take(void)           /* the edited slot's newest voice's string, for the screen */
{
    int s = syn_view_slot, nv = -1, j;
    if (s >= 0 && s < NSLOTS && uses_str(s))
        nv = newest_voice(s);
    if (nv < 0 || !vc[nv].line || vc[nv].sdead || vc[nv].sidle) {
        syn_shape.on = 0;
        return;
    }
    {
        const voice_t *v = &vc[nv];
        uint32_t n = (uint32_t)(v->sp + 0.5f);
        for (j = 0; j < SYN_SHAPE_N; j++)
            syn_shape.y[j] = sl_get(v->line, (v->sw - n + (uint32_t)j * n / SYN_SHAPE_N) & (SYN_STR_N - 1u));
        syn_shape.period = v->sp;
        syn_shape.on = 1;
    }
}

void synth_render(int32_t *lr, uint32_t n, float gain)
{
    static slot_run_t run[NSLOTS];     /* (static: off the interrupt's stack) */
    uint32_t c, i, k;
    int s, active = 0;
    while (ring_r != ring_w) {         /* the main loop's events */
        handle(ring[ring_r % RING]);
        ring_r++;
    }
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
    orbit_voice = syn_view_slot >= 0 && syn_view_slot < NSLOTS && run[syn_view_slot].cha ?
                  newest_voice(syn_view_slot) : -1;   /* (the edited slot's newest voice draws the screen's orbit) */
    syn_orbit.on = orbit_voice >= 0;
    for (c = 0; c < n; c += SYN_CHUNK) {
        uint32_t m = n - c < SYN_CHUNK ? n - c : SYN_CHUNK;
        float outl[SYN_CHUNK], outr[SYN_CHUNK];
        for (s = 0; s < NSLOTS; s++)
            slot_chunk(s, &run[s], m);
        for (k = 0; k < SYN_VOICES; k++)
            if (vc[k].stage != ST_IDLE)
                voice_chunk(&vc[k], k, &run[vc[k].slot], m);
        for (s = 0; s < NSLOTS; s++)   /* the drums: their own voices */
            if (run[s].drm)
                for (k = 0; k < SYN_TRACKS; k++)
                    if (dv[k].on)
                        drum_track(s, (int)k, &run[s].dr[k], run[s].mixl, run[s].mixr, m);
        for (i = 0; i < m; i++)
            outl[i] = outr[i] = 0.0f;
        for (s = 0; s < NSLOTS; s++) {
            slot_out(s, &run[s], outl, outr, m);
            for (int o = 0; o < 2; o++) {   /* the fades move on; at the end the old table is free */
                osc_state_t *os = &ss[s].osc[o];
                if (os->prev) {
                    os->fade_pos += m;
                    if (os->fade_pos >= os->fade_len || !os->cur)
                        os->prev = 0;
                }
            }
        }
        for (i = 0; i < m; i++) {
            lr[2u * (c + i)] = (int32_t)(f_soft(outl[i]) * gain);
            lr[2u * (c + i) + 1u] = (int32_t)(f_soft(outr[i]) * gain);
        }
    }
    for (k = 0; k < SYN_VOICES; k++)
        active += vc[k].stage != ST_IDLE;
    syn_info.voices_on = (uint32_t)active;
    shape_take();
}

void syn_build_mip(float *dst, const float *src, float dc, uint32_t base)
{
    uint32_t lv, i, len, n = SYN_TABLE - base / 2u, l0 = base ? 1u : 0u;   /* (a small table: 512 points, from level 1) */
    for (i = 0; i < n; i++)
        dst[i] = src[i] - dc;
    for (lv = l0 + 1u; lv < SYN_LEVELS; lv++) {   /* each level: the one above, half-band filtered and halved */
        const float *a = dst + LV_OFF[lv - 1u] - base;
        float *b = dst + LV_OFF[lv] - base;
        len = SYN_TABLE >> (lv - 1u);
        for (i = 0; i < len / 2u; i++) {
            uint32_t j = 2u * i, mk = len - 1u;
            /* 7-tap half-band: (-1 0 9 16 9 0 -1) / 32, periodic */
            b[i] = (16.0f * a[j] + 9.0f * (a[(j + 1u) & mk] + a[(j - 1u) & mk]) - (a[(j + 3u) & mk] + a[(j - 3u) & mk])) *
                   (1.0f / 32.0f);
        }
    }
    {                                  /* the fundamental (DFT bin 1 of the top level): the last "level" */
        float re = 0.0f, im = 0.0f, rn = 1.0f / (float)n;
        for (i = 0; i < n; i++) {
            float ph = (float)i * rn;
            re += dst[i] * f_cos_turn(ph);
            im += dst[i] * f_sin_turn(ph);
        }
        dst[SYN_MIP_SIZE - 2 - base] = re * 2.0f * rn;
        dst[SYN_MIP_SIZE - 1 - base] = im * 2.0f * rn;
    }
}
