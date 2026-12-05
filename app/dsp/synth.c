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

syn_clock_t syn_clk;
syn_params_t syn_par[NSLOTS];
syn_pattern_t syn_pat[NSLOTS];
volatile syn_status_t syn_st[NSLOTS];
volatile syn_info_t syn_info;
void (*syn_midi_out)(int slot, int on, int note, int vel);

static const uint16_t LV_OFF[SYN_LEVELS + 1] = {0, 1024, 1536, 1792, 1920, 1984, 2016, 2032, 2040};

/* ---------------------------------------------------------- slot state --- */
#define HELD_MAX 16
typedef struct {                       /* a slot's engine state (the render's own) */
    const float *volatile osc_tab;     /* published by the main loop */
    const float *volatile lfo_tab;
    uint8_t held[HELD_MAX], n_held, keys_down;   /* the arpeggiator's notes, low to high; keys down now */
    float arp_acc, seq_acc;            /* samples until the next step */
    int32_t arp_step, seq_step, seq_playing, transpose, arp_running;
    float bend;                        /* semitones */
    float lfo_ph;                      /* 0..1 */
    float *dly;                        /* the delay line (dly_len floats), its write place, its repeats' low-pass */
    uint32_t dly_w;
    float dly_lp;
} slot_state_t;
static slot_state_t ss[NSLOTS];
static uint32_t dly_len;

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
    float ph, env, vel, ic1, ic2;
    int32_t left;                      /* generated notes: samples until the gate closes (0: held by a key) */
    uint32_t age;
    uint8_t stage, note, src, echo, slot;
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
    if (note < 0 || note > 127)
        return;
    v = &vc[voice_pick(s, note, src)];
    if (v->stage != ST_IDLE && v->stage < ST_REL) {
        note_bit(v->slot, v->note, 0);
        if (syn_midi_out && v->echo)
            syn_midi_out(v->slot, 0, v->note, 0);
    }
    if (v->stage == ST_IDLE) {         /* a fresh voice starts from silence and a clean filter */
        v->env = 0.0f;
        v->ic1 = v->ic2 = 0.0f;
        v->ph = 0.0f;
    }
    v->stage = ST_ATK;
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

static void arp_fire(int s)
{
    slot_state_t *t = &ss[s];
    const syn_params_t *p = &syn_par[s];
    int steps = p->arp_steps < 1 ? 1 : p->arp_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : p->arp_steps;
    int oct = p->arp_oct < 1 ? 1 : p->arp_oct > 4 ? 4 : p->arp_oct, pool, idx, note;
    float len;
    t->arp_step = (t->arp_step + 1) % steps;
    len = step_len(p->arp_div, t->arp_step);
    release_src_note(s, SRC_ARP, -1);
    if (!t->n_held)
        return;
    pool = t->n_held * oct;
    idx = mus_arp_index(syn_pat[s].arp_v[t->arp_step], pool);
    note = t->held[idx % t->n_held] + 12 * (idx / t->n_held);
    voice_on(s, note, 100, SRC_ARP, (int32_t)(len * f_clamp(p->arp_gate, 0.05f, 1.0f)), 1);
    t->arp_acc += len;
}

static void seq_fire(int s)
{
    slot_state_t *t = &ss[s];
    const syn_params_t *p = &syn_par[s];
    const syn_pattern_t *pt = &syn_pat[s];
    int steps = p->seq_steps < 1 ? 1 : p->seq_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : p->seq_steps;
    float len;
    t->seq_step = (t->seq_step + 1) % steps;
    len = step_len(p->seq_div, t->seq_step);
    if (pt->seq_gate[t->seq_step] && p->seq_on) {
        int note = 60 + p->root + scale_note(p->scale, pt->seq_deg[t->seq_step] + t->transpose);
        while (note > 108)
            note -= 12;
        while (note < 24)
            note += 12;
        release_src_note(s, SRC_SEQ, -1);
        voice_on(s, note, pt->seq_vel[t->seq_step], SRC_SEQ, (int32_t)(len * f_clamp(p->seq_gate, 0.05f, 1.0f)), 1);
    }
    t->seq_acc += len;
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
        }
        t->arp_acc -= (float)SYN_CHUNK;
        while (t->arp_acc <= 0.0f)
            arp_fire(s);
    } else if (t->arp_running) {
        t->arp_running = 0;
        t->arp_step = -1;
        release_src_note(s, SRC_ARP, -1);
    }
    if (t->seq_playing) {
        t->seq_acc -= (float)SYN_CHUNK;
        while (t->seq_acc <= 0.0f)
            seq_fire(s);
    }
    st->arp_step = t->arp_running ? t->arp_step : -1;
    st->seq_step = t->seq_playing ? t->seq_step : -1;
    st->seq_playing = t->seq_playing;
    st->arp_held = t->n_held;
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
        if (p->arp_mode != ARP_OFF) {
            if (p->arp_mode == ARP_LATCH && t->keys_down == 0)
                t->n_held = 0;         /* a new chord replaces the latched one */
            held_add(t, a);
        } else if (t->seq_playing && p->seq_on && p->seq_keys == KEYS_TRANSPOSE && a >= 0) {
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
    case EV_SEQ_PLAY:
        t->seq_playing = 1;
        t->seq_step = -1;
        t->seq_acc = 0.0f;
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
void synth_init(float *delay_buf, uint32_t delay_len)
{
    uint32_t i;
    int s;
    dly_len = delay_buf ? delay_len : 0u;
    syn_clk.bpm = 120.0f;
    syn_clk.swing = 0.0f;
    for (s = 0; s < NSLOTS; s++) {
        slot_state_t *t = &ss[s];
        t->dly = delay_buf ? delay_buf + (uint32_t)s * delay_len : 0;
        for (i = 0; i < dly_len; i++)
            t->dly[i] = 0.0f;
        t->arp_step = t->seq_step = -1;
        syn_st[s].arp_step = syn_st[s].seq_step = -1;
        syn_st[s].last_note = -1;
    }
}

void synth_defaults(syn_params_t *p)
{
    p->atk = 0.005f;
    p->dec = 0.4f;
    p->sus = 0.6f;
    p->rel = 0.3f;
    p->cutoff = 6000.0f;
    p->reso = 0.2f;
    p->fenv = 1.5f;
    p->keytrack = 0.5f;
    p->drive = 1.2f;
    p->dly_time = 0.25f;
    p->dly_fb = 0.35f;
    p->dly_mix = 0.2f;
    p->lfo_hz = 2.0f;
    p->lfo_depth = 0.0f;
    p->lfo_sync = 0;
    p->lfo_div = 4;
    p->lfo_dest = LFO_FILTER;
    p->arp_mode = ARP_OFF;
    p->arp_div = 8;
    p->arp_oct = 2;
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
}

void syn_set_osc(int slot, const float *mip) { ss[slot].osc_tab = mip; }
void syn_set_lfo(int slot, const float *tab) { ss[slot].lfo_tab = tab; }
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

typedef struct {                       /* a slot's values for one block (k_*) and one chunk (the modulation) */
    const float *tab;
    float atk_inc, dcoef, rcoef, sus, drive, drive_norm, dmix, dfb, dtime, dfeed, kk;
    int flt_on;
    float pmod, cmod, amod, wk, w1, w2;
    float mixl[SYN_CHUNK], mixr[SYN_CHUNK];
} slot_run_t;

static void slot_block(int s, slot_run_t *r)   /* the slot's coefficients for this block */
{
    const syn_params_t *p = &syn_par[s];
    r->tab = ss[s].osc_tab;
    r->atk_inc = 1.0f / (f_max(p->atk, 0.0005f) * SYN_SR);
    r->dcoef = f_exp2(-1.4427f * 4.6f / (f_max(p->dec, 0.001f) * SYN_SR));   /* -40 dB in the decay time */
    r->rcoef = f_exp2(-1.4427f * 4.6f / (f_max(p->rel, 0.001f) * SYN_SR));
    r->sus = f_clamp(p->sus, 0.0f, 1.0f);
    r->drive = f_clamp(p->drive, 1.0f, 8.0f);
    r->drive_norm = 1.0f / f_soft(r->drive * 0.5f) * 0.5f;   /* about unity gain for a signal at half scale */
    r->dmix = p->dly_on ? f_clamp(p->dly_mix, 0.0f, 1.0f) : 0.0f;
    r->dfeed = p->dly_on ? 0.5f : 0.0f;   /* off: nothing new goes in (what is in dies away unheard) */
    r->flt_on = p->flt_on;
    r->dfb = f_clamp(p->dly_fb, 0.0f, 0.95f);
    r->dtime = f_clamp(p->dly_time * SYN_SR, 1.0f, (float)(dly_len ? dly_len - 2u : 1u));
    r->kk = 2.0f - 1.9f * f_clamp(p->reso, 0.0f, 1.0f);
}

static void slot_chunk(int s, slot_run_t *r, uint32_t m)   /* the clock and the LFO, for one chunk of m samples */
{
    slot_state_t *t = &ss[s];
    const syn_params_t *p = &syn_par[s];
    const float *ltab = t->lfo_tab;
    float lv = 0.0f, depth = f_clamp(p->lfo_depth, 0.0f, 1.0f), rate;
    uint32_t i;
    clock_chunk(s);
    rate = p->lfo_sync ? f_clamp(syn_clk.bpm, 30.0f, 300.0f) / 60.0f /
                             SYN_DIV_BEATS[p->lfo_div < 0 ? 0 : p->lfo_div % SYN_NDIV]
                       : p->lfo_hz;
    t->lfo_ph += rate * (float)m / SYN_SR;
    t->lfo_ph -= f_floor(t->lfo_ph);
    if (ltab)
        lv = tab_read(ltab, SYN_LFO_N, t->lfo_ph);
    syn_st[s].lfo_phase = t->lfo_ph;
    syn_st[s].lfo_val = lv;
    r->pmod = p->lfo_dest == LFO_PITCH ? lv * depth * depth * 12.0f : 0.0f;
    r->cmod = p->lfo_dest == LFO_FILTER ? lv * depth * 4.0f : 0.0f;
    r->amod = p->lfo_dest == LFO_AMP ? 1.0f - depth * 0.5f * (1.0f - lv) : 1.0f;
    r->wk = p->lfo_dest == LFO_WARP ? 0.5f + 0.45f * lv * depth : 0.5f;
    r->w1 = 0.5f / r->wk;
    r->w2 = 0.5f / (1.0f - r->wk);
    for (i = 0; i < m; i++)
        r->mixl[i] = r->mixr[i] = 0.0f;
}

static void voice_chunk(voice_t *v, uint32_t k, slot_run_t *r, uint32_t m)   /* voice k into its slot's mix */
{
    const syn_params_t *p = &syn_par[v->slot];
    const float *tab = r->tab, *t0, *t1;
    float inc, kf, wl, fc, g, a1, a2, a3, pan;
    uint32_t l0, l1, lev, i;
    if (v->left > 0) {                 /* a generated note's gate */
        v->left -= (int32_t)m;
        if (v->left <= 0) {
            v->left = 0;
            voice_release(v);
        }
    }
    inc = 440.0f * f_exp2(((float)v->note - 69.0f + ss[v->slot].bend + r->pmod) * (1.0f / 12.0f)) / SYN_SR;
    /* the mip level for this pitch: level L holds harmonics up to (1024 >> L) / 2, so it is clean while
     * inc * (1024 >> L) <= 1. kf + 0.8 picks the pair whose brighter level passes Nyquist by 15 % at most
     * (where its weight is all but gone); past the last level, the fundamental alone */
    kf = f_log2(inc * (float)SYN_TABLE) + 0.8f;
    if (kf < 0.0f)
        kf = 0.0f;
    lev = (uint32_t)kf;
    wl = kf - (float)lev;
    if (lev >= SYN_LEVELS) {
        lev = SYN_LEVELS;
        wl = 0.0f;
    }
    l0 = SYN_TABLE >> lev;
    l1 = l0 >> 1;
    fc = p->cutoff * f_exp2(p->fenv * v->env + r->cmod + p->keytrack * ((float)v->note - 60.0f) * (1.0f / 12.0f));
    fc = f_clamp(fc, 20.0f, 0.45f * SYN_SR);
    g = f_tan_pi(fc / SYN_SR);
    a1 = 1.0f / (1.0f + g * (g + r->kk));
    a2 = g * a1;
    a3 = g * a2;
    pan = (k & 1u) ? 0.25f : -0.25f;
    t0 = tab ? tab + LV_OFF[lev] : 0;
    t1 = tab ? tab + LV_OFF[lev < SYN_LEVELS ? lev + 1u : lev] : 0;
    for (i = 0; i < m; i++) {
        float ph, s, v1, v2, v3, out;
        switch (v->stage) {
        case ST_ATK:
            v->env += r->atk_inc;
            if (v->env >= 1.0f) {
                v->env = 1.0f;
                v->stage = ST_DEC;
            }
            break;
        case ST_DEC:
            v->env = r->sus + (v->env - r->sus) * r->dcoef;
            break;
        case ST_REL:
            v->env *= r->rcoef;
            break;
        default:                       /* ST_KILL: about 3 ms */
            v->env *= 0.985f;
            break;
        }
        v->ph += inc;
        if (v->ph >= 1.0f)
            v->ph -= 1.0f;
        ph = v->ph < r->wk ? v->ph * r->w1 : 0.5f + (v->ph - r->wk) * r->w2;
        if (t0) {
            s = lev < SYN_LEVELS ? tab_read(t0, l0, ph) : fund(tab, ph);
            if (wl > 0.0f)
                s += ((lev + 1u < SYN_LEVELS ? tab_read(t1, l1, ph) : fund(tab, ph)) - s) * wl;
        } else {
            s = f_sin_turn(ph);        /* no table yet: a sine */
        }
        v3 = s - v->ic2;               /* TPT state-variable filter, low-pass */
        v1 = a1 * v->ic1 + a2 * v3;
        v2 = v->ic2 + a2 * v->ic1 + a3 * v3;
        v->ic1 = 2.0f * v1 - v->ic1;
        v->ic2 = 2.0f * v2 - v->ic2;
        out = (r->flt_on ? v2 : s) * v->env * (0.3f + 0.7f * v->vel) * r->amod * 0.22f;
        r->mixl[i] += out * (1.0f - pan);
        r->mixr[i] += out * (1.0f + pan);
    }
    if (v->stage >= ST_REL && v->env < 0.0001f) {
        v->stage = ST_IDLE;
        v->env = 0.0f;
    }
    v->ic1 = f_abs(v->ic1) < 1e-20f ? 0.0f : v->ic1;   /* no denormals */
    v->ic2 = f_abs(v->ic2) < 1e-20f ? 0.0f : v->ic2;
}

static void slot_out(int s, slot_run_t *r, float *outl, float *outr, uint32_t m)   /* drive, delay, into the mix */
{
    slot_state_t *t = &ss[s];
    float *dly = t->dly;
    uint32_t i;
    for (i = 0; i < m; i++) {
        float l = f_soft(r->mixl[i] * r->drive) * r->drive_norm, rr = f_soft(r->mixr[i] * r->drive) * r->drive_norm;
        float wet = 0.0f;
        if (dly) {
            float rp = (float)t->dly_w - r->dtime, fr;
            uint32_t i0, i1;
            if (rp < 0.0f)
                rp += (float)dly_len;
            i0 = (uint32_t)rp;
            fr = rp - (float)i0;
            i1 = i0 + 1u >= dly_len ? 0u : i0 + 1u;
            wet = dly[i0] + (dly[i1] - dly[i0]) * fr;
            t->dly_lp += (wet - t->dly_lp) * 0.45f;   /* each repeat a little darker */
            dly[t->dly_w] = r->dfeed * (l + rr) + t->dly_lp * r->dfb;
            if (f_abs(dly[t->dly_w]) < 1e-20f)
                dly[t->dly_w] = 0.0f;
            t->dly_w = t->dly_w + 1u >= dly_len ? 0u : t->dly_w + 1u;
        }
        outl[i] += l + wet * r->dmix;
        outr[i] += rr + wet * r->dmix;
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
        for (s = 0; s < NSLOTS; s++)
            slot_out(s, &run[s], outl, outr, m);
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
