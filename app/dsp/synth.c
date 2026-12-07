/* SPDX-License-Identifier: MPL-2.0 */
/* The sound engine: see synth.h. Float and 32-bit integer only (felucca-bsp docs/CPU.md). */
#include "synth.h"
#include "fmath.h"
#include "music.h"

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
const uint8_t SYN_ENGINE[NSLOTS] = {ENG_FRACTAL, ENG_STRING, ENG_CHAOS, ENG_DRUMS};
const char *const SYN_ENGINE_NAME[ENG_N] = {"FRACTAL", "STRING", "CHAOS", "DRUMS"};
int syn_engine_live(int engine) { return engine == ENG_FRACTAL; }
float syn_dly_max(int slot) { return slot ? SYN_DLY_MAX2 : SYN_DLY_MAX; }

syn_clock_t syn_clk;
syn_params_t syn_par[NSLOTS];
syn_pattern_t syn_pat[NSLOTS];
volatile syn_status_t syn_st[NSLOTS];
volatile syn_info_t syn_info;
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
} voice_t;
static voice_t vc[SYN_VOICES];         /* the pool: any voice plays for any slot */
static uint32_t age_ctr;
static volatile uint32_t shed_req;

static int slot_voices(int s)          /* the slot's polyphony limit */
{
    int nv = syn_par[s].voices;
    return nv < 1 ? 1 : nv > SYN_VOICES ? SYN_VOICES : nv;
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

/* the oldest voice that passes: slot s (-1: any slot), releasing only (or any sounding one); -1: none */
enum { OLD_RELEASING, OLD_SOUNDING };
static int oldest_voice(int s, int which)
{
    int i, best = -1;
    uint32_t oldest = 0xFFFFFFFFu;
    for (i = 0; i < SYN_VOICES; i++) {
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
    int i, best;
    for (i = 0; i < SYN_VOICES; i++)   /* the same note from the same source in the slot: retrigger it */
        if (vc[i].stage != ST_IDLE && vc[i].slot == s && vc[i].note == note && vc[i].src == src)
            return i;
    if (slot_used(s) < slot_voices(s)) {   /* under the limit: a free voice, else the oldest releasing anywhere */
        for (i = 0; i < SYN_VOICES; i++)
            if (vc[i].stage == ST_IDLE)
                return i;
        if ((best = oldest_voice(-1, OLD_RELEASING)) >= 0)
            return best;
    }
    if ((best = oldest_voice(s, OLD_RELEASING)) >= 0)   /* at the limit: steal from the slot itself */
        return best;
    if ((best = oldest_voice(s, OLD_SOUNDING)) >= 0)
        return best;
    best = oldest_voice(-1, OLD_SOUNDING);   /* (under the limit, but every voice busy in other slots) */
    return best >= 0 ? best : 0;
}

static void voice_on(int s, int note, int vel, int src, int32_t gate_samples, int echo)
{
    voice_t *v;
    if (note < 0 || note > 127 || SYN_ENGINE[s] != ENG_FRACTAL)   /* (the pool is FRACTAL's; stubs are silent) */
        return;
    v = &vc[voice_pick(s, note, src)];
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
    note_bit(s, note, 1);
    syn_st[s].last_note = note;
    if (syn_midi_out && echo)
        syn_midi_out(s, 1, note, vel);
}

static void release_src_note(int s, int src, int note)   /* note -1: every note of src in the slot */
{
    int i;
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
    voice_on(s, note, vel, SRC_SEQ, (int32_t)held, 1);
}

static void clock_chunk(int s)
{
    slot_state_t *t = &ss[s];
    volatile syn_status_t *st = &syn_st[s];
    if (syn_par[s].arp_mode != ARP_OFF && t->n_held) {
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
    if (t->seq_playing) {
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
void synth_init(int16_t *delay_buf, float *cho_buf)
{
    uint32_t i;
    int s;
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
void synth_shed(void) { shed_req = 1u; }

void synth_panic(void)
{
    int i, s;
    for (i = 0; i < SYN_VOICES; i++)
        vc[i].stage = ST_IDLE;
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

static inline float fund(const float *t, float ph)   /* the table's fundamental: past the last level */
{
    return t[SYN_MIP_SIZE - 2] * f_cos_turn(ph) + t[SYN_MIP_SIZE - 1] * f_sin_turn(ph);
}

static float att_inc(float t) { return 1.0f / (f_max(t, 0.0005f) * SYN_SR); }
static float fall_coef(float t) { return f_exp2(-1.4427f * 4.6f / (f_max(t, 0.001f) * SYN_SR)); }   /* -40 dB in t */

typedef struct {                       /* an oscillator's tables for one chunk */
    const float *tab, *prev;           /* the table; the one this chunk fades from (0: none) */
    int fade;
    float fw0, fwstep;                 /* the new table's weight at the chunk's start, and per sample */
    float fshift;                      /* the old table read at p + w x fshift, the new at p - (1 - w) x fshift */
    uint32_t noise;                    /* NOISE: fresh random values a period (0: the table) */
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
                float d = o->cur[SYN_MIP_TAG] - o->prev[SYN_MIP_TAG];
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
    uint32_t l0, l1, lev;
    float wl;                          /* the brighter level's weight */
} osc_lv_t;

/* the mip level for a pitch: level L holds harmonics up to (1024 >> L) / 2, so it is clean while inc * (1024 >> L)
 * <= 1. kf + 0.8 picks the pair whose brighter level passes Nyquist by 15 % at most (where its weight is all but
 * gone); past the last level, the fundamental alone */
static void osc_levels(osc_lv_t *l, const osc_run_t *o, float inc)
{
    float kf = f_log2(inc * (float)SYN_TABLE) + 0.8f;
    uint32_t lev;
    if (kf < 0.0f)
        kf = 0.0f;
    lev = (uint32_t)kf;
    l->wl = kf - (float)lev;
    if (lev >= SYN_LEVELS) {
        lev = SYN_LEVELS;
        l->wl = 0.0f;
    }
    l->lev = lev;
    l->l0 = SYN_TABLE >> lev;
    l->l1 = l->l0 >> 1;
    l->t0 = o->tab ? o->tab + LV_OFF[lev] : 0;
    l->t1 = o->tab ? o->tab + LV_OFF[lev < SYN_LEVELS ? lev + 1u : lev] : 0;
    l->p0 = l->p1 = 0;
    if (o->fade) {
        l->p0 = o->prev + LV_OFF[lev];
        l->p1 = o->prev + LV_OFF[lev < SYN_LEVELS ? lev + 1u : lev];
    }
}

static inline float lv_read(const float *a, const float *b, const float *tab, const osc_lv_t *l, float ph)
{
    float s = l->lev < SYN_LEVELS ? tab_read(a, l->l0, ph) : fund(tab, ph);
    if (l->wl > 0.0f)
        s += ((l->lev + 1u < SYN_LEVELS ? tab_read(b, l->l1, ph) : fund(tab, ph)) - s) * l->wl;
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

static void voice_chunk(voice_t *v, uint32_t k, slot_run_t *r, uint32_t m)   /* voice k into its slot's mix */
{
    const syn_params_t *p = &syn_par[v->slot];
    float vm[MD_S0], inc, inc2 = 0.0f, mix, fc, g, a1, a2, a3, kk, pan, wk = 0.5f, w1 = 1.0f, w2 = 1.0f, gain;
    float ainc = r->atk_inc, dco = r->dcoef, rco = r->rcoef, sus = r->sus;
    float e2inc = r->e2_inc, e2d = r->e2_dcoef, e2r = r->e2_rcoef, e2s = r->e2_sus;
    osc_lv_t l1v, l2v;
    uint32_t i;
    int j, use2;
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
    osc_levels(&l1v, &r->o[0], inc);
    mix = f_clamp(r->mix + vm[MD_MIX], 0.0f, 1.0f);
    use2 = mix > 0.0005f;              /* OSC2 costs nothing while it isn't heard */
    if (use2) {
        inc2 = inc * f_exp2((r->semi2 + vm[MD_PITCH2]) * (1.0f / 12.0f));
        osc_levels(&l2v, &r->o[1], inc2);
    }
    fc = r->cut * f_exp2(vm[MD_CUT] + r->keytrack * ((float)v->note - 60.0f) * (1.0f / 12.0f));
    fc = f_clamp(fc, 20.0f, 0.45f * SYN_SR);
    kk = 2.0f - 1.9f * f_clamp(r->reso + vm[MD_RES], 0.0f, 1.0f);
    g = f_tan_pi(fc / SYN_SR);
    a1 = 1.0f / (1.0f + g * (g + kk));
    a2 = g * a1;
    a3 = g * a2;
    if (vm[MD_WARP] != 0.0f) {         /* v1's phase distortion: the cycle's middle moved */
        wk = 0.5f + 0.45f * f_clamp(vm[MD_WARP], -1.0f, 1.0f);
        w1 = 0.5f / wk;
        w2 = 0.5f / (1.0f - wk);
    }
    gain = f_clamp(1.0f + vm[MD_AMP], 0.0f, 2.0f) * (0.3f + 0.7f * v->vel) * 0.22f;
    pan = (k & 1u) ? 0.25f : -0.25f;
    for (i = 0; i < m; i++) {
        float ph, s, v1, v2, v3, out, f;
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
        v->ph += inc;
        if (v->ph >= 1.0f)
            v->ph -= 1.0f;
        ph = v->ph < wk ? v->ph * w1 : 0.5f + (v->ph - wk) * w2;
        if (use2) {                    /* OSC2, then with OSC1: crossfaded, ring, or bending OSC1's phase */
            float s2;
            v->ph2 += inc2;
            if (v->ph2 >= 1.0f)
                v->ph2 -= f_floor(v->ph2);
            s2 = osc_read(v, 1, &r->o[1], &l2v, v->ph2, i);
            if (r->mode == OM_PM) {
                ph += mix * 0.7f * s2;
                s = osc_read(v, 0, &r->o[0], &l1v, ph - f_floor(ph), i);
            } else {
                s = osc_read(v, 0, &r->o[0], &l1v, ph, i);
                s = r->mode == OM_RING ? s * (1.0f - mix + mix * s2) : s + (s2 - s) * mix;
            }
        } else {
            s = osc_read(v, 0, &r->o[0], &l1v, ph, i);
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
        float l = f_soft(r->mixl[i] * r->drive) * r->drive_norm, rr = f_soft(r->mixr[i] * r->drive) * r->drive_norm;
        float wet = 0.0f;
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
        int o = oldest_voice(-1, OLD_SOUNDING);
        shed_req = 0;
        if (o >= 0)
            voice_kill(&vc[o]);
        syn_info.overloads++;
    }
    for (s = 0; s < NSLOTS; s++) {
        int over = slot_used(s) - slot_voices(s);
        while (over-- > 0)             /* past the slot's limit (it was lowered): its oldest voices fade out */
            voice_kill(&vc[oldest_voice(s, OLD_SOUNDING)]);
        slot_block(s, &run[s]);
    }
    for (c = 0; c < n; c += SYN_CHUNK) {
        uint32_t m = n - c < SYN_CHUNK ? n - c : SYN_CHUNK;
        float outl[SYN_CHUNK], outr[SYN_CHUNK];
        for (s = 0; s < NSLOTS; s++)
            slot_chunk(s, &run[s], m);
        for (k = 0; k < SYN_VOICES; k++)
            if (vc[k].stage != ST_IDLE)
                voice_chunk(&vc[k], k, &run[vc[k].slot], m);
        for (i = 0; i < m; i++)
            outl[i] = outr[i] = 0.0f;
        for (s = 0; s < NSLOTS; s++) {
            if (syn_engine_live(SYN_ENGINE[s]))   /* (a stub engine: nothing to send through its effects) */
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
}

void syn_build_mip(float *dst, const float *src, float dc)
{
    uint32_t lv, i, len;
    for (i = 0; i < SYN_TABLE; i++)
        dst[i] = src[i] - dc;
    for (lv = 1; lv < SYN_LEVELS; lv++) {   /* each level: the one above, half-band filtered and halved */
        const float *a = dst + LV_OFF[lv - 1u];
        float *b = dst + LV_OFF[lv];
        len = SYN_TABLE >> (lv - 1u);
        for (i = 0; i < len / 2u; i++) {
            uint32_t j = 2u * i, mk = len - 1u;
            /* 7-tap half-band: (-1 0 9 16 9 0 -1) / 32, periodic */
            b[i] = (16.0f * a[j] + 9.0f * (a[(j + 1u) & mk] + a[(j - 1u) & mk]) - (a[(j + 3u) & mk] + a[(j - 3u) & mk])) *
                   (1.0f / 32.0f);
        }
    }
    {                                  /* the fundamental (DFT bin 1 of the top level): the last "level" */
        float re = 0.0f, im = 0.0f;
        for (i = 0; i < SYN_TABLE; i++) {
            float ph = (float)i * (1.0f / (float)SYN_TABLE);
            re += dst[i] * f_cos_turn(ph);
            im += dst[i] * f_sin_turn(ph);
        }
        dst[SYN_MIP_SIZE - 2] = re * (2.0f / (float)SYN_TABLE);
        dst[SYN_MIP_SIZE - 1] = im * (2.0f / (float)SYN_TABLE);
    }
}
