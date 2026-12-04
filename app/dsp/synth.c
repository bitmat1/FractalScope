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

syn_params_t syn_par;
syn_pattern_t syn_pat;
volatile syn_status_t syn_st;
void (*syn_midi_out)(int on, int note, int vel);

static const float *volatile osc_tab;
static const float *volatile lfo_tab;
static const uint16_t LV_OFF[SYN_LEVELS + 1] = {0, 1024, 1536, 1792, 1920, 1984, 2016, 2032, 2040};

/* --------------------------------------------------------------- events --- */
#define RING 64u
static volatile uint32_t ring[RING];
static volatile uint32_t ring_w, ring_r;

int synth_event(uint32_t type, int32_t a, int32_t b)
{
    uint32_t w = ring_w;
    if (w - ring_r >= RING)
        return 0;
    ring[w % RING] = type << 24 | ((uint32_t)a & 0xFFFFu) << 8 | ((uint32_t)b & 0xFFu);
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
    uint8_t stage, note, src, echo;
} voice_t;
static voice_t vc[SYN_VOICES];
static uint32_t age_ctr;
static float bend;                     /* semitones */
static volatile uint32_t shed_req;

static void note_bit(int note, int on)
{
    uint32_t m = 1u << (note & 31);
    if (on)
        syn_st.notes[(note >> 5) & 3] |= m;
    else
        syn_st.notes[(note >> 5) & 3] &= ~m;
}

static void voice_release(voice_t *v)
{
    if (v->stage == ST_IDLE || v->stage >= ST_REL)
        return;
    v->stage = ST_REL;
    note_bit(v->note, 0);
    if (syn_midi_out && v->echo)
        syn_midi_out(0, v->note, 0);
}

static void voice_on(int note, int vel, int src, int32_t gate_samples, int echo)
{
    int i, best = -1, nv = syn_par.voices < 1 ? 1 : syn_par.voices > SYN_VOICES ? SYN_VOICES : syn_par.voices;
    uint32_t oldest = 0xFFFFFFFFu;
    if (note < 0 || note > 127)
        return;
    for (i = 0; i < nv; i++)           /* the same note from the same source: retrigger it */
        if (vc[i].stage != ST_IDLE && vc[i].note == note && vc[i].src == src) {
            best = i;
            break;
        }
    if (best < 0)
        for (i = 0; i < nv; i++)
            if (vc[i].stage == ST_IDLE) {
                best = i;
                break;
            }
    if (best < 0)                      /* the oldest releasing voice, else the oldest */
        for (i = 0; i < nv; i++)
            if (vc[i].stage >= ST_REL && vc[i].age < oldest) {
                oldest = vc[i].age;
                best = i;
            }
    if (best < 0)
        for (i = 0; i < nv; i++)
            if (vc[i].age < oldest) {
                oldest = vc[i].age;
                best = i;
            }
    {
        voice_t *v = &vc[best];
        if (v->stage != ST_IDLE && v->stage < ST_REL) {
            note_bit(v->note, 0);
            if (syn_midi_out && v->echo)
                syn_midi_out(0, v->note, 0);
        }
        if (v->stage == ST_IDLE) {     /* a fresh voice starts from silence and a clean filter */
            v->env = 0.0f;
            v->ic1 = v->ic2 = 0.0f;
            v->ph = 0.0f;
        }
        v->stage = ST_ATK;
        v->note = (uint8_t)note;
        v->src = (uint8_t)src;
        v->vel = (float)vel * (1.0f / 127.0f);
        v->left = gate_samples > 0 && gate_samples < (int32_t)SYN_CHUNK ? (int32_t)SYN_CHUNK : gate_samples;
        v->age = ++age_ctr;
        v->echo = (uint8_t)echo;
        note_bit(note, 1);
        syn_st.last_note = note;
        if (syn_midi_out && echo)
            syn_midi_out(1, note, vel);
    }
}

static void release_src_note(int src, int note)   /* note -1: every note of src */
{
    int i;
    for (i = 0; i < SYN_VOICES; i++)
        if (vc[i].src == src && (note < 0 || vc[i].note == note))
            voice_release(&vc[i]);
}

/* ------------------------------------------------------- arp and seq --- */
#define HELD_MAX 16
static uint8_t held[HELD_MAX], n_held, keys_down;
static float arp_acc, seq_acc;
static int32_t arp_step, seq_step, seq_playing, transpose, arp_running;

static void held_add(int note)
{
    int i, j;
    for (i = 0; i < n_held; i++)
        if (held[i] == note)
            return;
    if (n_held >= HELD_MAX)
        return;
    for (i = 0; i < n_held && held[i] < note; i++)
        ;
    for (j = n_held; j > i; j--)
        held[j] = held[j - 1];
    held[i] = (uint8_t)note;
    n_held++;
}

static void held_remove(int note)
{
    int i, j;
    for (i = 0; i < n_held; i++)
        if (held[i] == note) {
            for (j = i; j < n_held - 1; j++)
                held[j] = held[j + 1];
            n_held--;
            return;
        }
}

static float step_len(int div, int step)   /* samples, with swing on the pairs */
{
    float beats = SYN_DIV_BEATS[div < 0 ? 0 : div >= SYN_NDIV ? SYN_NDIV - 1 : div];
    float bpm = f_clamp(syn_par.bpm, 30.0f, 300.0f), len = beats * 60.0f / bpm * SYN_SR;
    float sw = f_clamp(syn_par.swing, 0.0f, 0.5f) * 0.5f;
    return (step & 1) ? len * (1.0f - sw) : len * (1.0f + sw);
}

static void arp_fire(void)
{
    int steps = syn_par.arp_steps < 1 ? 1 : syn_par.arp_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : syn_par.arp_steps;
    int oct = syn_par.arp_oct < 1 ? 1 : syn_par.arp_oct > 4 ? 4 : syn_par.arp_oct, pool, idx, note;
    float len;
    arp_step = (arp_step + 1) % steps;
    len = step_len(syn_par.arp_div, arp_step);
    release_src_note(SRC_ARP, -1);
    if (!n_held)
        return;
    pool = n_held * oct;
    idx = mus_arp_index(syn_pat.arp_v[arp_step], pool);
    note = held[idx % n_held] + 12 * (idx / n_held);
    voice_on(note, 100, SRC_ARP, (int32_t)(len * f_clamp(syn_par.arp_gate, 0.05f, 1.0f)), 1);
    arp_acc += len;
}

static void seq_fire(void)
{
    int steps = syn_par.seq_steps < 1 ? 1 : syn_par.seq_steps > SYN_MAX_STEPS ? SYN_MAX_STEPS : syn_par.seq_steps;
    float len;
    seq_step = (seq_step + 1) % steps;
    len = step_len(syn_par.seq_div, seq_step);
    if (syn_pat.seq_gate[seq_step]) {
        int note = 60 + syn_par.root + scale_note(syn_par.scale, syn_pat.seq_deg[seq_step] + transpose);
        while (note > 108)
            note -= 12;
        while (note < 24)
            note += 12;
        release_src_note(SRC_SEQ, -1);
        voice_on(note, syn_pat.seq_vel[seq_step], SRC_SEQ, (int32_t)(len * f_clamp(syn_par.seq_gate, 0.05f, 1.0f)), 1);
    }
    seq_acc += len;
}

static void clock_chunk(void)
{
    if (syn_par.arp_mode != ARP_OFF && n_held) {
        if (!arp_running) {            /* the first key: step at once */
            arp_running = 1;
            arp_acc = 0.0f;
            arp_step = -1;
        }
        arp_acc -= (float)SYN_CHUNK;
        while (arp_acc <= 0.0f)
            arp_fire();
    } else if (arp_running) {
        arp_running = 0;
        arp_step = -1;
        release_src_note(SRC_ARP, -1);
    }
    if (seq_playing) {
        seq_acc -= (float)SYN_CHUNK;
        while (seq_acc <= 0.0f)
            seq_fire();
    }
    syn_st.arp_step = arp_running ? arp_step : -1;
    syn_st.seq_step = seq_playing ? seq_step : -1;
    syn_st.seq_playing = seq_playing;
    syn_st.arp_held = n_held;
    syn_st.transpose = transpose;
}

static void handle(uint32_t e)
{
    uint32_t type = e >> 24;
    int a = (int)((e >> 8) & 0xFFFFu), b = (int)(e & 0xFFu);
    if (type == EV_NOTE_ON && a > 127)
        return;
    switch (type) {
    case EV_NOTE_ON:
        if (syn_par.arp_mode != ARP_OFF) {
            if (syn_par.arp_mode == ARP_LATCH && keys_down == 0)
                n_held = 0;            /* a new chord replaces the latched one */
            held_add(a);
        } else if (seq_playing && syn_par.seq_keys == KEYS_TRANSPOSE && a >= 0) {
            transpose = scale_degree(syn_par.scale, syn_par.root, 60 + syn_par.root, a);
        } else {
            voice_on(a, (b & 0x7F) ? (b & 0x7F) : 100, SRC_KEY, 0, !(b & SYN_NO_ECHO));
        }
        keys_down++;
        break;
    case EV_NOTE_OFF:
        if (keys_down)
            keys_down--;
        if (syn_par.arp_mode != ARP_LATCH)
            held_remove(a);
        release_src_note(SRC_KEY, a);
        break;
    case EV_ALL_OFF:
        n_held = 0;
        keys_down = 0;
        release_src_note(SRC_KEY, -1);
        release_src_note(SRC_ARP, -1);
        release_src_note(SRC_SEQ, -1);
        break;
    case EV_ARP_CLEAR:
        n_held = 0;
        break;
    case EV_SEQ_PLAY:
        seq_playing = 1;
        seq_step = -1;
        seq_acc = 0.0f;
        break;
    case EV_SEQ_STOP:
        seq_playing = 0;
        release_src_note(SRC_SEQ, -1);
        break;
    case EV_BEND:                      /* a: 14-bit, 8192 centre */
        bend = (float)(a - 8192) * (1.0f / 8192.0f) * syn_par.bend_range;
        break;
    }
    (void)b;
}

void synth_event_now(uint32_t type, int32_t a, int32_t b)
{
    handle(type << 24 | ((uint32_t)a & 0xFFFFu) << 8 | ((uint32_t)b & 0xFFu));
}

/* ---------------------------------------------------------------- delay --- */
static float *dly;
static uint32_t dly_len, dly_w;
static float dly_lp;

/* --------------------------------------------------------------- render --- */
static float lfo_ph;

void synth_init(float *delay_buf, uint32_t delay_len)
{
    uint32_t i;
    dly = delay_buf;
    dly_len = delay_len;
    for (i = 0; i < delay_len; i++)
        dly[i] = 0.0f;
    arp_step = seq_step = -1;
    syn_st.arp_step = syn_st.seq_step = -1;
    syn_st.last_note = -1;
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
    p->bpm = 120.0f;
    p->swing = 0.0f;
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
}

void syn_set_osc(const float *mip) { osc_tab = mip; }
void syn_set_lfo(const float *tab) { lfo_tab = tab; }
void synth_shed(void) { shed_req = 1u; }

void synth_panic(void)
{
    int i;
    for (i = 0; i < SYN_VOICES; i++)
        vc[i].stage = ST_IDLE;
    for (i = 0; i < 4; i++)
        syn_st.notes[i] = 0;
    n_held = 0;
    keys_down = 0;
}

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

void synth_render(int32_t *lr, uint32_t n, float gain)
{
    uint32_t c, i, k;
    const float *tab = osc_tab, *ltab = lfo_tab;
    float atk_inc, dcoef, rcoef, sus, drive, drive_norm, dmix, dfb, dtime;
    int nv = syn_par.voices < 1 ? 1 : syn_par.voices > SYN_VOICES ? SYN_VOICES : syn_par.voices, active = 0;
    while (ring_r != ring_w) {         /* the main loop's events */
        handle(ring[ring_r % RING]);
        ring_r++;
    }
    if (shed_req) {                    /* the render ran late: the oldest voice goes, fast */
        uint32_t oldest = 0xFFFFFFFFu;
        int o = -1;
        shed_req = 0;
        for (i = 0; i < SYN_VOICES; i++)
            if (vc[i].stage != ST_IDLE && vc[i].stage != ST_KILL && vc[i].age < oldest) {
                oldest = vc[i].age;
                o = (int)i;
            }
        if (o >= 0) {
            voice_release(&vc[o]);
            vc[o].stage = ST_KILL;
        }
        syn_st.overloads++;
    }
    for (i = (uint32_t)nv; i < SYN_VOICES; i++)   /* voices past the limit fade out */
        if (vc[i].stage != ST_IDLE && vc[i].stage != ST_KILL) {
            voice_release(&vc[i]);
            vc[i].stage = ST_KILL;
        }
    atk_inc = 1.0f / (f_max(syn_par.atk, 0.0005f) * SYN_SR);
    dcoef = f_exp2(-1.4427f * 4.6f / (f_max(syn_par.dec, 0.001f) * SYN_SR));   /* -40 dB in the decay time */
    rcoef = f_exp2(-1.4427f * 4.6f / (f_max(syn_par.rel, 0.001f) * SYN_SR));
    sus = f_clamp(syn_par.sus, 0.0f, 1.0f);
    drive = f_clamp(syn_par.drive, 1.0f, 8.0f);
    drive_norm = 1.0f / f_soft(drive * 0.5f) * 0.5f;   /* about unity gain for a signal at half scale */
    dmix = f_clamp(syn_par.dly_mix, 0.0f, 1.0f);
    dfb = f_clamp(syn_par.dly_fb, 0.0f, 0.95f);
    dtime = f_clamp(syn_par.dly_time * SYN_SR, 1.0f, (float)(dly_len ? dly_len - 2u : 1u));
    for (c = 0; c < n; c += SYN_CHUNK) {
        uint32_t m = n - c < SYN_CHUNK ? n - c : SYN_CHUNK;
        float lv = 0.0f, pmod, cmod, amod, wk, w1, w2, mixl[SYN_CHUNK], mixr[SYN_CHUNK];
        float depth = f_clamp(syn_par.lfo_depth, 0.0f, 1.0f), rate;
        clock_chunk();
        rate = syn_par.lfo_sync ? f_clamp(syn_par.bpm, 30.0f, 300.0f) / 60.0f /
                                      SYN_DIV_BEATS[syn_par.lfo_div < 0 ? 0 : syn_par.lfo_div % SYN_NDIV]
                                : syn_par.lfo_hz;
        lfo_ph += rate * (float)m / SYN_SR;
        lfo_ph -= f_floor(lfo_ph);
        if (ltab)
            lv = tab_read(ltab, SYN_LFO_N, lfo_ph);
        syn_st.lfo_phase = lfo_ph;
        syn_st.lfo_val = lv;
        pmod = syn_par.lfo_dest == LFO_PITCH ? lv * depth * depth * 12.0f : 0.0f;
        cmod = syn_par.lfo_dest == LFO_FILTER ? lv * depth * 4.0f : 0.0f;
        amod = syn_par.lfo_dest == LFO_AMP ? 1.0f - depth * 0.5f * (1.0f - lv) : 1.0f;
        wk = syn_par.lfo_dest == LFO_WARP ? 0.5f + 0.45f * lv * depth : 0.5f;
        w1 = 0.5f / wk;
        w2 = 0.5f / (1.0f - wk);
        for (i = 0; i < m; i++)
            mixl[i] = mixr[i] = 0.0f;
        for (k = 0; k < SYN_VOICES; k++) {
            voice_t *v = &vc[k];
            float inc, kf, wl, fc, g, kk, a1, a2, a3, pan;
            const float *t0, *t1;
            uint32_t l0, l1, lev;
            if (v->stage == ST_IDLE)
                continue;
            if (v->left > 0) {         /* a generated note's gate */
                v->left -= (int32_t)m;
                if (v->left <= 0) {
                    v->left = 0;
                    voice_release(v);
                }
            }
            inc = 440.0f * f_exp2(((float)v->note - 69.0f + bend + pmod) * (1.0f / 12.0f)) / SYN_SR;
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
            fc = syn_par.cutoff * f_exp2(syn_par.fenv * v->env + cmod +
                                         syn_par.keytrack * ((float)v->note - 60.0f) * (1.0f / 12.0f));
            fc = f_clamp(fc, 20.0f, 0.45f * SYN_SR);
            g = f_tan_pi(fc / SYN_SR);
            kk = 2.0f - 1.9f * f_clamp(syn_par.reso, 0.0f, 1.0f);
            a1 = 1.0f / (1.0f + g * (g + kk));
            a2 = g * a1;
            a3 = g * a2;
            pan = (k & 1u) ? 0.25f : -0.25f;
            t0 = tab ? tab + LV_OFF[lev] : 0;
            t1 = tab ? tab + LV_OFF[lev < SYN_LEVELS ? lev + 1u : lev] : 0;
            for (i = 0; i < m; i++) {
                float p, s, v1, v2, v3, out;
                switch (v->stage) {
                case ST_ATK:
                    v->env += atk_inc;
                    if (v->env >= 1.0f) {
                        v->env = 1.0f;
                        v->stage = ST_DEC;
                    }
                    break;
                case ST_DEC:
                    v->env = sus + (v->env - sus) * dcoef;
                    break;
                case ST_REL:
                    v->env *= rcoef;
                    break;
                default:               /* ST_KILL: about 3 ms */
                    v->env *= 0.985f;
                    break;
                }
                v->ph += inc;
                if (v->ph >= 1.0f)
                    v->ph -= 1.0f;
                p = v->ph < wk ? v->ph * w1 : 0.5f + (v->ph - wk) * w2;
                if (t0) {
                    s = lev < SYN_LEVELS ? tab_read(t0, l0, p) : fund(tab, p);
                    if (wl > 0.0f)
                        s += ((lev + 1u < SYN_LEVELS ? tab_read(t1, l1, p) : fund(tab, p)) - s) * wl;
                } else {
                    s = f_sin_turn(p);  /* no table yet: a sine */
                }
                v3 = s - v->ic2;       /* TPT state-variable filter, low-pass */
                v1 = a1 * v->ic1 + a2 * v3;
                v2 = v->ic2 + a2 * v->ic1 + a3 * v3;
                v->ic1 = 2.0f * v1 - v->ic1;
                v->ic2 = 2.0f * v2 - v->ic2;
                out = v2 * v->env * (0.3f + 0.7f * v->vel) * amod * 0.22f;
                mixl[i] += out * (1.0f - pan);
                mixr[i] += out * (1.0f + pan);
            }
            if (v->stage >= ST_REL && v->env < 0.0001f) {
                v->stage = ST_IDLE;
                v->env = 0.0f;
            }
            v->ic1 = f_abs(v->ic1) < 1e-20f ? 0.0f : v->ic1;   /* no denormals */
            v->ic2 = f_abs(v->ic2) < 1e-20f ? 0.0f : v->ic2;
        }
        for (i = 0; i < m; i++) {      /* drive, delay, out */
            float l = f_soft(mixl[i] * drive) * drive_norm, r = f_soft(mixr[i] * drive) * drive_norm, wet = 0.0f;
            if (dly) {
                float rp = (float)dly_w - dtime, fr;
                uint32_t i0, i1;
                if (rp < 0.0f)
                    rp += (float)dly_len;
                i0 = (uint32_t)rp;
                fr = rp - (float)i0;
                i1 = i0 + 1u >= dly_len ? 0u : i0 + 1u;
                wet = dly[i0] + (dly[i1] - dly[i0]) * fr;
                dly_lp += (wet - dly_lp) * 0.45f;   /* each repeat a little darker */
                dly[dly_w] = 0.5f * (l + r) + dly_lp * dfb;
                if (f_abs(dly[dly_w]) < 1e-20f)
                    dly[dly_w] = 0.0f;
                dly_w = dly_w + 1u >= dly_len ? 0u : dly_w + 1u;
            }
            l = f_soft(l + wet * dmix) * gain;
            r = f_soft(r + wet * dmix) * gain;
            lr[2u * (c + i)] = (int32_t)l;
            lr[2u * (c + i) + 1u] = (int32_t)r;
        }
    }
    for (k = 0; k < SYN_VOICES; k++)
        active += vc[k].stage != ST_IDLE;
    syn_st.voices_on = (uint32_t)active;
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
