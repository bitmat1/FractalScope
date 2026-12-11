/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the screensaver (Appendix M.6, M.7).
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ============================================================ the screensaver (Appendix M.6, M.7) */
/* OCT- and OCT+ together, or SAVER_MS with nothing touched while nothing sounds: an extremely sparse tune (notes drawn
 * from each slot's SEQ window, in GLO1's scale) on strange sounds drawn for it (M.7: each slot's sound pushed to
 * extremes, long tails, the reverb; the slots' own sounds kept and put back), and a Julia set that drifts round the
 * Mandelbrot set's edge, pushed by the sound's level, its colours turned by each note. It starts MUTED: PLAY turns
 * the sound on and off; any other key, button or knob ends it (that press does nothing else) and the page it was on
 * comes back, with the slots' sounds as they were and every sequence stopped */
#define SAVER_MS 600000u                 /* 10 minutes */
#define SAVER_CHANCE 24u                 /* a slot 1-3 plays on one 1/8 step in this many (one at a time) */
#define SAVER_DRUM 16u                   /* the drums: one step in this many */
static struct {
    uint8_t on;
    uint32_t t0, next, step;             /* its start; the next 1/8 step's time; steps so far */
    int16_t note[NSLOTS];                /* each slot's note sounding (-1: none) */
    uint32_t off[NSLOTS];                /* ... and when it ends */
    float lvl;                           /* the sound's level, smoothed (0..1) */
    int32_t kick;                        /* the colours' turn the notes have added */
    uint32_t notes;                      /* notes played (the harness) */
    uint8_t dirty[NSLOTS];               /* the slots' edited marks */
    uint8_t row;                         /* the picture being worked out: its next row (0..120: then it is shown) */
    float cr, ci, wd;                    /* ... its Julia point and width */
    uint32_t eb, ek, lb, lk;             /* presses seen (buttons, keys) since the frame began; the last state read */
} sv;
static preset_t sv_keep[NHYB];           /* slots 1-3's sounds while it runs (the DRUMS': pre_undo; RANDOMIZE's undo
                                          * goes) */

static preset_t *saver_keep(int s) { return s < NHYB ? &sv_keep[s] : &pre_undo; }

/* (M.7) slot s's sound for the screensaver: RANDOMIZE's draw (pre_tmp as the scratch), then pushed further: slow
 * swells and long releases, oscillators an odd interval apart in RING, PM and FEED, CHAOS and STRING often, glide, a
 * long delay and a big reverb send; the drums detuned with long decays. (N.7) A matrix full of random sources on
 * random destinations, deep, with very slow LFOs and envelopes */
static void saver_weird(int s)
{
    static const int8_t IV[] = {-24, -17, -12, -7, -5, 0, 0, 3, 7, 12, 19, 24};   /* semitones */
    preset_t *p = &pre_tmp;
    uint32_t *g = &rng_state;
    int k;
    slot_to_pre(&slot[s], p);
    pre_randomize(p, g, 1, 100);
    if (eng(s) == ENG_DRUMS) {
        for (k = 0; k < SYN_TRACKS; k++) {
            p->val[P_DTUNE0 + k] = (int16_t)rng_range(g, -24, 24);
            p->val[P_DDEC0 + k] = (int16_t)rng_range(g, 70, 100);
            p->val[P_DTONE0 + k] = (int16_t)rng_range(g, 0, 100);
        }
    } else {
        p->val[P_ATK] = (int16_t)(rng_range(g, 0, 2) ? rng_range(g, 0, 40) : rng_range(g, 70, 110));
        p->val[P_DEC] = (int16_t)rng_range(g, 85, 127);
        p->val[P_SUS] = (int16_t)rng_range(g, 40, 100);
        p->val[P_REL] = (int16_t)rng_range(g, 100, 124);
        p->val[P_GLIDE] = (int16_t)(rng_range(g, 0, 1) ? rng_range(g, 40, 95) : 0);
        p->val[P_CUT] = (int16_t)rng_range(g, 45, 120);
        p->val[P_RES] = (int16_t)rng_range(g, 30, 85);
        p->val[P_DLY_ON] = 1;
        p->val[P_DTIME] = (int16_t)rng_range(g, 40, 202);
        p->val[P_DFB] = (int16_t)rng_range(g, 55, 85);
        p->val[P_DMIX] = (int16_t)rng_range(g, 20, 45);
        p->val[P_CHO_ON] = (int16_t)rng_range(g, 0, 1);
        p->val[P_LRATE] = (int16_t)rng_range(g, 30, 95);   /* (Appendix N.7: 180 s .. 2.4 s, very slow) */
        p->val[P_L2RATE] = (int16_t)rng_range(g, 30, 95);
        for (k = 0; k < NOSC; k++) {     /* the three oscillators heard */
            int r = rng_range(g, 0, 99);
            p->val[P_OPIT[k]] = IV[rng_range(g, 0, (int)sizeof IV - 1)];
            p->val[P_ODET[k]] = (int16_t)rng_range(g, -50, 50);
            p->val[P_OLEV[k]] = (int16_t)(k < 3 ? rng_range(g, 40, 100) : 0);
            if (k)
                p->val[P_OMOD[k]] = (int16_t)(k < 3 ? rng_range(g, 0, OM_N - 1) : OM_MIX);
            if (k < 3 && r < 30)
                pre_random_func(p, PW_OSCN[k], FR_CHAOS, g);
            else if (k < 3 && r < 50)
                pre_random_func(p, PW_OSCN[k], FR_STRING, g);
        }
        /* (Appendix N.7) ENV2, ENV3 and the LFOs very slow, their swings large: row 1 VEL -> AMP, then 9-14 rows
         * from random sources to random destinations, deep */
        p->val[P_L3RATE] = (int16_t)rng_range(g, 30, 95);   /* (180 s .. 2.4 s) */
        p->val[P_E2A] = (int16_t)rng_range(g, 70, 120);
        p->val[P_E2D] = (int16_t)rng_range(g, 90, 127);
        p->val[P_E2S] = (int16_t)rng_range(g, 10, 100);
        p->val[P_E2R] = (int16_t)rng_range(g, 100, 127);
        p->val[P_E3A] = (int16_t)rng_range(g, 80, 127);
        p->val[P_E3D] = (int16_t)rng_range(g, 90, 127);
        p->val[P_E3S] = (int16_t)rng_range(g, 0, 100);
        p->val[P_E3R] = (int16_t)rng_range(g, 100, 127);
        pre_wild_rows(p, g, 1, rng_range(g, 9, 14), 45, 100, ENG_FRACTAL);
    }
    if (eng(s) == ENG_DRUMS)             /* (the drums: their own wild rows, from the top) */
        pre_wild_rows(p, g, 0, rng_range(g, 6, 10), 40, 100, ENG_DRUMS);
    p->val[P_RVSEND] = (int16_t)rng_range(g, 40, 70);   /* (v3.1: its own reverb, big) */
    p->val[P_RVSIZE] = 45;
    p->val[P_RVTONE] = 55;
    pre_fx_on(p);
    pre_seal(p);
    pre_to_slot(p, &slot[s]);
    slot_apply(&slot[s]);
}

static int saver_is_on(void) { return sv.on; }

static void saver_start(uint32_t now)
{
    int s;
    sv.on = 1;
    sv.t0 = sv.next = now;
    sv.step = 0;
    sv.lvl = 0.0f;
    sv.row = 0;
    sv.eb = sv.ek = 0;                   /* (what is held now, OCT- and OCT+, is not a press) */
    sv.lb = plat_buttons();
    sv.lk = fu.keys;
    sv_mute = 1;                         /* (M.7) it starts muted */
    if (!rng_state)
        rng_state = 0x2545F491u;
#ifndef PLAT_HOST
    rng_state ^= plat_ticks24();
#endif
    fu.rnd_at = 0;                       /* (pre_undo keeps the DRUMS' sound now) */
    for (s = 0; s < NSLOTS; s++) {       /* the slots' sounds kept, their sequences stopped, their notes off */
        sv.note[s] = -1;
        if (syn_st[s].seq_playing)
            synth_event(s, EV_SEQ_STOP, 0, 0);
        synth_event(s, EV_ALL_OFF, 0, 0);
        slot_to_pre(&slot[s], saver_keep(s));
        sv.dirty[s] = slot[s].dirty;
        saver_weird(s);
    }
    intro_palette();
}

static void saver_stop(uint32_t btn, uint32_t keys)   /* (what is held now does nothing at its release) */
{
    uint32_t k;
    int s;
    for (s = 0; s < NSLOTS; s++) {       /* the slots' own sounds again, every sequence stopped */
        if (sv.note[s] >= 0) {
            synth_event(s, EV_NOTE_OFF, sv.note[s], 0);
            sv.note[s] = -1;
        }
        synth_event(s, EV_ALL_OFF, 0, 0);
        synth_event(s, EV_SEQ_STOP, 0, 0);   /* (the owner: a sequence stays stopped after it) */
        pre_to_slot(saver_keep(s), &slot[s]);
        slot[s].dirty = sv.dirty[s];
        slot_apply(&slot[s]);
    }
    sv.on = 0;
    sv_mute = 0;
    fu.btn = btn;
    for (k = 0; k < NB; k++)
        fu.long_done[k] = (uint8_t)(btn >> k & 1u);
    fu.keys = keys;
    fu.active_at = plat_ms();
    fu.shown = -1;
    fu.redraw = RD_ALL;
    lcd_fill(0, 0, 240, 240, C_BLACK);
}

static void saver_tune(uint32_t now)     /* the notes: on the 1/8 steps at the tempo */
{
    int s;
    uint32_t st = (uint32_t)(30000.0f / tempo_now());   /* a 1/8 step, ms */
    for (s = 0; s < NSLOTS; s++)
        if (sv.note[s] >= 0 && (int32_t)(now - sv.off[s]) >= 0) {
            synth_event(s, EV_NOTE_OFF, sv.note[s], 0);
            sv.note[s] = -1;
        }
    if ((int32_t)(now - sv.next) < 0)
        return;
    sv.next = (int32_t)(now - sv.next) > (int32_t)st ? now + st : sv.next + st;
    sv.step++;
    for (s = 0; s < NSLOTS; s++) {
        slot_t *sl = &slot[s];
        if (sv.note[s] >= 0)
            continue;
        if (eng(s) == ENG_DRUMS) {       /* a soft hit of its pattern's first track that has steps */
            int tr, i, pick = 0;
            if (rng_next(&rng_state) % SAVER_DRUM)
                continue;
            for (tr = SYN_TRACKS - 1; tr >= 0; tr--)
                for (i = 0; i < SYN_MAX_STEPS; i++)
                    if (syn_drum[tr][i])
                        pick = tr;
            synth_event(s, EV_NOTE_ON, SYN_TRACK_GM[pick], (int32_t)(36u + rng_next(&rng_state) % 20u) | SYN_NO_ECHO);
            sv.notes++;
        } else if (!(rng_next(&rng_state) % SAVER_CHANCE)) {
            /* the SEQ window's curve at a slowly moving place: a degree of the scale over two octaves */
            const fr_cols_t *c = wcols(sl, V_SEQ);
            int col = (int)((sv.step * 3u + (uint32_t)s * 41u) % FR_COLS), y = (c->lo[col] + c->hi[col]) / 2;
            int deg = (y + 127) * 14 / 255, note = 48 + pv(sl, P_ROOT) + scale_note(pv(sl, P_SCALE), deg);
            note = clampi(note, 24, 108);
            synth_event(s, EV_NOTE_ON, note, (int32_t)(48u + rng_next(&rng_state) % 24u) | SYN_NO_ECHO);
            sv.note[s] = (int16_t)note;
            sv.off[s] = now + st * (3u + rng_next(&rng_state) % 6u);   /* (M.7: 3 to 8 steps) */
            sv.kick += 3 + note % 12;
            sv.notes++;
        }
    }
}

/* (M.7) the buttons and keys, read several times a frame: a frame here is long on the FM-1 (the picture, and the render
 * busy with the strange sounds), and a press that came and went between two reads of what is held would be lost */
static void saver_poll(void)
{
    uint32_t b = plat_buttons(), k;
    touch_poll();
    k = touch_keys();
    sv.eb |= b & ~sv.lb;
    sv.ek |= k & ~sv.lk;
    sv.lb = b;
    sv.lk = k;
}

#define SAVER_IT 48                      /* the Julia set's iterations at most */
#define SAVER_T24 (5u * 24000u)          /* the rows' time a frame: 5 ms (plat_ticks24) */
static void saver_frame(uint32_t now)    /* the picture: a Julia set breathing with the sound, worked out a few rows a
                                            frame and shown when whole */
{
    uint32_t t = now - sv.t0;
#ifndef PLAT_HOST
    uint32_t t0 = plat_ticks24();
#endif
    uint8_t *ib = intro_ib();
    int px, n = 0;
    if (!sv.row) {                       /* a new picture: the point and width from the sound's level now */
        uint32_t i, w = scope_w;
        float pk = 0.0f, th, r;
        for (i = 0; i < 512u; i++) {     /* the level: the tap's peak over 12 ms */
            uint32_t j = (w - 1u - i) & (SCOPE_N - 1u);
            float a = (float)(scope_l[j] + scope_r[j]) * (1.0f / 32768.0f);
            a = a < 0.0f ? -a : a;
            pk = a > pk ? a : pk;
        }
        pk = f_clamp(pk * 2.0f, 0.0f, 1.0f);
        sv.lvl += (pk - sv.lvl) * (pk > sv.lvl ? 0.5f : 0.04f);
        th = (float)t * (1.0f / 50000.0f);   /* (turns: once round in 50 s) */
        r = 0.7885f + 0.06f * sv.lvl;
        sv.cr = r * f_sin_turn(th + 0.25f);
        sv.ci = r * f_sin_turn(th);
        sv.wd = 3.0f * (1.0f - 0.25f * sv.lvl);
        cv_begin(240, INTRO_BAND, C_BLACK);  /* (waits for the last transfer, which may have read the tail) */
    }
    while (sv.row < 120u) {
        float half = sv.wd * 0.5f, y = (float)sv.row * sv.wd / 120.0f - half;
        for (px = 0; px < 120; px++)
            ib[sv.row * 120u + (uint32_t)px] = esc_byte((float)px * sv.wd / 120.0f - half, y, sv.cr, sv.ci, SAVER_IT);
        sv.row++;
        n++;
        if ((n & 7) == 0)
            saver_poll();
#ifdef PLAT_HOST
        if (n >= 40)                     /* (the harness: a picture every three frames, the same each run) */
            break;
#else
        if (plat_ticks24() - t0 > SAVER_T24)
            break;
#endif
    }
    if (sv.row < 120u)
        return;
    sv.row = 0;
    intro_top = sv_mute ? "MUTED - PLAY: SOUND ON" : "PLAY: MUTE";
    intro_band_cb = saver_poll;
    intro_show((int)(t / 80u) + sv.kick, 0, 0, "PRESS ANY KEY - EXCEPT PLAY");
    intro_band_cb = 0;
    intro_top = 0;
}

static int saver_run(uint32_t now)       /* app_frame's: 1 while the screensaver has the screen */
{
    uint32_t btn, keys, k;
    int moved = 0;
    if (!sv.on)
        return 0;
    saver_poll();                        /* (and the presses seen while the last frame was worked out) */
    btn = sv.lb;
    keys = sv.lk;
    for (k = 0; k < NE; k++)
        moved |= plat_enc((int)k) != 0;
    if (sv.eb == 1u << B_PLAY && !sv.ek && !moved) {
        sv_mute = !sv_mute;              /* (M.7) PLAY: the sound on and off */
    } else if (sv.eb || sv.ek || moved) {   /* any other press: back to normal */
        sv.eb = sv.ek = 0;
        saver_stop(btn, keys);
        return 0;
    }
    sv.eb = sv.ek = 0;
    fu.btn = btn;
    fu.keys = keys;
    plat_lights(sv_mute ? 0u : LED_PLAY_GREEN, 0u, 1u << B_PLAY, 0u, 1);   /* PLAY: green with the sound on */
    plat_lights_mid(0u, 0u);
    cc_frame();                          /* (MIDI still plays; its CCs and presets too) */
    jobs_run(2u);
    saver_tune(now);
    saver_frame(now);
    return 1;
}
