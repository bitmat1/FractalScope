/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the fm1-base contract: the buffers, app_init, app_render and the engine's callbacks.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ================================================================ contract */
static int16_t fz_delay[SYN_DLY_TOTAL] PLAT_POOL;        /* the slots' delay lines: int16 at 22.05 kHz, 743/371 ms */
static int16_t fz_rev[SYN_RV_N] PLAT_POOL;               /* (Appendix M.5) the reverb's lines */
static float fz_cho[NSLOTS * SYN_CHO_N] PLAT_POOL;       /* each slot's chorus line: 23 ms */
static int16_t fz_str[SYN_STR_LINES * SYN_STR_N];   /* the string lines: int16 in RAM, 16 KB (Appendix G) */

/* the render's notes, to USB: slot s on channel s + 1 (DRUMS: the General MIDI drum channel, 10) */
static void midi_out_cb(int s, int on, int note, int vel)
{
    uint32_t ch = mch_out(s);
    if (on)
        plat_midi_send(0x09u | (0x90u | ch) << 8 | (uint32_t)note << 16 | (uint32_t)vel << 24, TO_USB);
    else
        plat_midi_send(0x08u | (0x80u | ch) << 8 | (uint32_t)note << 16, TO_USB);
}

/* (Appendix M) CLOCK SEND: the render says when each tick, Start and Stop is due (at the time the block it is
 * rendering will be heard: its start, plus where in it, plus one block of output), and app_tick_fast (10 kHz) sends
 * each one then with plat_midi_rt, ahead of anything queued */
#define CLK_Q 16u
static volatile uint32_t clk_q_t[CLK_Q]; /* each message's due time (plat_ticks24) */
static volatile uint8_t clk_q_m[CLK_Q];  /* ... and its status byte */
static volatile uint32_t clk_q_w, clk_q_r;
static uint32_t rnd_t0;                  /* plat_ticks24 as the block being rendered started */
#define T24_PER_SAMPLE (24000000.0f / SYN_SR)

static void clock_out_cb(int what, float at)   /* (the render) */
{
    static const uint8_t ST[3] = {0xF8u, 0xFAu, 0xFCu};   /* CO_TICK, CO_START, CO_STOP */
    uint32_t w = clk_q_w;
    if (w - clk_q_r >= CLK_Q)            /* (full: dropped) */
        return;
    clk_q_t[w % CLK_Q] = rnd_t0 + (uint32_t)((at + (float)APP_BLOCK) * T24_PER_SAMPLE);
    clk_q_m[w % CLK_Q] = ST[what % 3];
    clk_q_w = w + 1u;
}

void app_tick_fast(void)                 /* 10 kHz, in the timer interrupt: a due clock message out */
{
    uint32_t r = clk_q_r;
    if (r == clk_q_w)
        return;
#ifndef PLAT_HOST                        /* (the harness sends them as it renders) */
    if ((int32_t)(plat_ticks24() - clk_q_t[r % CLK_Q]) < 0)
        return;
#endif
    if (plat_midi_rt(0x0Fu | (uint32_t)clk_q_m[r % CLK_Q] << 8))   /* (CIN 15: one byte) */
        clk_q_r = r + 1u;
}

static void midi_one(int s, uint32_t st, uint32_t d1, uint32_t d2);

static void midi_in(void)                /* in the render: the packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu, ch = st & 0x0Fu;
        int s, any = 0;
        if (st >= 0xF0u) {               /* (Appendix M) the clock, followed with CLOCK on FOLLOW */
            if (glob[P_MCLK] == CLK_FOLLOW) {
                uint32_t t = plat_midi_in_t24();
                if (st == 0xF8u)
                    synth_clock_in(CI_TICK, t, 0);
                else if (st == 0xFAu)
                    synth_clock_in(CI_START, t, 0);
                else if (st == 0xFBu)
                    synth_clock_in(CI_CONT, t, 0);
                else if (st == 0xFCu)
                    synth_clock_in(CI_STOP, t, 0);
                else if (st == 0xF2u)
                    synth_clock_in(CI_SPP, t, (int32_t)(d1 | d2 << 7));
            }
            continue;
        }
        if (st < 0x80u)
            continue;
        for (s = 0; s < NSLOTS; s++)     /* GLO4 MIDI (Appendix J): every slot on this channel (two on one: layered) */
            if (midi_ch[s] == (int8_t)ch) {
                midi_one(s, st, d1, d2);
                midi_seen = (uint8_t)(midi_seen | 1u << s);
                any = 1;
            }
        if (!any) {                      /* a channel no slot has: the edited slot */
            midi_one(ed_slot, st, d1, d2);
            midi_seen = (uint8_t)(midi_seen | 1u << ed_slot);
        }
    }
}

static void midi_one(int s, uint32_t st, uint32_t d1, uint32_t d2)   /* a channel message for slot s */
{
    switch (st & 0xF0u) {
    case 0x90u:                      /* (a note on at velocity 0 is a note off) */
        if (d2)
            synth_event_now(s, EV_NOTE_ON, (int32_t)d1, (int32_t)(d2 | SYN_NO_ECHO));
        else
            synth_event_now(s, EV_NOTE_OFF, (int32_t)d1, 0);
        break;
    case 0x80u:
        synth_event_now(s, EV_NOTE_OFF, (int32_t)d1, 0);
        break;
    case 0xE0u:
        synth_event_now(s, EV_BEND, (int32_t)(d1 | d2 << 7), 0);
        break;
    case 0xD0u:                      /* channel pressure: the matrix's PRESS */
        synth_event_now(s, EV_PRESS, (int32_t)d1, 0);
        break;
    case 0xB0u:
        if (d1 == 123u || d1 == 120u)
            synth_event_now(s, EV_ALL_OFF, 0, 0);
        else if (glob[P_MCC] != CC_OFF) {   /* (Appendix M) the pedal and the wheel here; the rest in the main loop */
            if (d1 == 64u)
                synth_event_now(s, EV_SUS, d2 >= 64u, 0);
            else if (d1 == 1u)
                synth_event_now(s, EV_WHEEL, (int32_t)d2, 0);
            else
                cc_push(s, 0u, d1, d2);
        }
        break;
    case 0xC0u:                          /* (Appendix M) a preset */
        if (glob[P_MPC])
            cc_push(s, 1u, d1, 0u);
        break;
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t t0 = plat_ticks24();
    float load;
    rnd_t0 = t0;
    midi_in();
    synth_render(lr, n, (float)master_q12 * (1.0f / 4096.0f) * 8300000.0f);
    {                                    /* the scope's tap (section 6.8): L and R, 24 bits to 16 */
        uint32_t i, w = scope_w;
        for (i = 0; i < n; i++) {
            int32_t l = lr[2u * i] >> 8, r = lr[2u * i + 1u] >> 8;
            scope_l[(w + i) & (SCOPE_N - 1u)] = (int16_t)(l > 32767 ? 32767 : l < -32767 ? -32767 : l);
            scope_r[(w + i) & (SCOPE_N - 1u)] = (int16_t)(r > 32767 ? 32767 : r < -32767 ? -32767 : r);
        }
        scope_w = w + n;
    }
    if (sv_mute || sv_gain < 1.0f) {     /* (M.7) the screensaver's mute: a 10 ms ramp, after the scope's tap */
        uint32_t i;
        float tg = sv_mute ? 0.0f : 1.0f, g = sv_gain;
        for (i = 0; i < n; i++) {
            g += (tg - g) * 0.002f;
            lr[2u * i] = (int32_t)((float)lr[2u * i] * g);
            lr[2u * i + 1u] = (int32_t)((float)lr[2u * i + 1u] * g);
        }
        sv_gain = f_abs(g - tg) < 1e-4f ? tg : g;
    }
    /* ticks / (n frames in ticks) = ticks * SR / (24e6 * n) */
    load = (float)(plat_ticks24() - t0) * (SYN_SR / ((float)PLAT_TICKS_PER_US * 1000000.0f)) / (float)(n ? n : 1u);
    cpu_avg += (load - cpu_avg) * 0.03f;
    if (load < 0.9f)                     /* (Appendix W) app_overload's run of slow blocks ends */
        over_run = 0;
    shed_gap += shed_gap < 1000u;
    if (load > cpu_win)
        cpu_win = load;
    cpu_win_n += n;
    {                                    /* (Appendix W) the worst block, and the hot ones by the main loop's stage */
        uint8_t ml = ml_at < ML_N ? ml_at : ML_OTHER, pg = fu.page;
        float tk = SYN_SR / ((float)PLAT_TICKS_PER_US * 1000000.0f) / (float)(n ? n : 1u), rest = load;
        int k;
        for (k = 0; k < SYN_PR_N; k++) { /* the parts: ticks to a share of the block */
            float f = (float)syn_prof[k] * tk;
            rest -= f;
            pr_sum[k] += f;
            pr_max[k] = f > pr_max[k] ? f : pr_max[k];
        }
        rest = rest > 0.0f ? rest : 0.0f;
        pr_sum[PR_APP] += rest;
        pr_max[PR_APP] = rest > pr_max[PR_APP] ? rest : pr_max[PR_APP];
        pr_blocks++;
        st_sum[ml] += load;
        st_cnt[ml] = (uint16_t)(st_cnt[ml] < 0xFFFFu ? st_cnt[ml] + 1u : st_cnt[ml]);
        worst_note(&worst_cur, load, ml, pg);
        worst_note(&worst_ever, load, ml, pg);
        worst_note(&worst_sec, load, ml, pg);
        worst_n += n;
        if (worst_n >= WORST_WIN) {
            worst_last = worst_cur;
            __builtin_memset(&worst_cur, 0, sizeof worst_cur);
            worst_n = 0;
        }
    }
    if (cpu_win_n >= 44100u) {           /* a whole second: its peak, and its worst block (Appendix W) */
        cpu_peak = cpu_win;
        cpu_win = 0.0f;
        cpu_win_n = 0;
        worst_sec_last = worst_sec;
        __builtin_memset(&worst_sec, 0, sizeof worst_sec);
        {                                /* (Appendix W) the second's profile */
            int k;
            for (k = 0; k < PR_N; k++) {
                prof_last.avg[k] = pr_blocks ? pr_sum[k] / (float)pr_blocks : 0.0f;
                prof_last.max[k] = pr_max[k];
                pr_sum[k] = pr_max[k] = 0.0f;
            }
            for (k = 0; k < ML_N; k++) {
                prof_last.st_n[k] = st_cnt[k];
                prof_last.st_avg[k] = st_cnt[k] ? st_sum[k] / (float)st_cnt[k] : 0.0f;
                st_sum[k] = 0.0f;
                st_cnt[k] = 0;
            }
            pr_blocks = 0;
        }
        worst_sec_n++;
    }
}

#ifdef APP_STATS
/* (Appendix W) the debug stats' 7 bytes (fm1.toml debug_stats; APP_STATS_LAYOUT names them): the worst block since
 * the start, in % of its time, the main loop's stage then (ML_*), its voices, its oscillators on the slow path and
 * fading (chunks / 8: how many ran), and the hot blocks since the start */
void app_stats(uint8_t out[PLAT_STATS_APP])
{
    const worst_t *w = &worst_ever;
    uint32_t hot = 0, i, p = (uint32_t)pct(w->load);
    for (i = 0; i < ML_N; i++)
        hot += w->hot[i];
    out[0] = (uint8_t)(p < 255u ? p : 255u);
    out[1] = w->ml;
    out[2] = (uint8_t)w->b.voices;
    out[3] = (uint8_t)((w->b.slow + 7u) / 8u);
    out[4] = (uint8_t)((w->b.fade + 7u) / 8u);
    out[5] = (uint8_t)(hot < 0xFFFFu ? hot : 0xFFFFu);
    out[6] = (uint8_t)((hot < 0xFFFFu ? hot : 0xFFFFu) >> 8);
}

int app_stats_quiet(void)                /* a flash write now disturbs nothing: no sequence, ARP or note sounding */
{
    int s;
    for (s = 0; s < NSLOTS; s++)
        if (syn_st[s].seq_playing || syn_st[s].arp_step >= 0)
            return 0;
    return syn_info.voices_on == 0;
}
#endif

void app_panic(void) { synth_panic(); }
/* (Appendix W) fm1-base calls this after any block over 90 % of its time. One such block is not a reason to cut a note
 * (with audio_ahead a late block plays whole if the next catches up): a voice is shed only when the load stays high,
 * the smoothed load over 95 % or 8 blocks running over 90 % (46 ms), and at most one each 8 blocks */
void app_overload(void)
{
    over_run++;
    if ((cpu_avg > 0.95f || over_run >= 8u) && shed_gap >= 8u) {
        synth_shed();
        shed_gap = 0;
        over_run = 0;
    }
}

static uint8_t bank_miss[NSLOTS];        /* each slot's banks not in the store (first_run_make writes them) */

static void load_all(void)               /* the settings, the names and the slots' presets, as at power-on */
{
    int s, b, i;
    settings_load();
    names_load();
#ifndef PLAT_HOST
    fac_seed ^= plat_ticks24() * 0x9E3779B9u;   /* (each FM-1, each time, its own set; the harness: the same) */
#endif
    first_run = 0;                       /* a bank not there (a first run, or an FM-1 from before Appendix F): its
                                          * factory set, made by app_ui_init. Never over a bank that exists, but
                                          * once (Appendix H): banks from before FAC_GEN are all made anew */
    for (s = 0; s < NSLOTS; s++) {
        bank_miss[s] = (uint8_t)(banks_made < FAC_GEN ? (1u << NBANKS) - 1u : ~bank_found[s] & ((1u << NBANKS) - 1u));
        first_run |= bank_miss[s] != 0;
        for (b = 0; b < NBANKS; b++)     /* the missing banks' names now, as first_run_make will write them */
            if (bank_miss[s] >> b & 1u)
                for (i = 0; i < PRE_PER_BANK; i++) {
                    slot_factory(&pre_tmp, s, b * PRE_PER_BANK + i, 0);
                    __builtin_memcpy(pre_names[s * NPRESETS + b * PRE_PER_BANK + i], pre_tmp.name, PRE_NAME);
                }
    }
    for (s = 0; s < NSLOTS; s++) {
        int n = slot[s].preset >= 1 && slot[s].preset <= NPRESETS ? slot[s].preset : 1;
        if (bank_miss[s] >> ((n - 1) / PRE_PER_BANK) & 1u) {   /* (its bank made later: the factory's now) */
            slot_factory(&pre_tmp, s, n - 1, 0);
            pre_to_slot(&pre_tmp, &slot[s]);
            slot[s].preset = (uint8_t)n;
            slot[s].dirty = 0;
        } else
            slot_from_preset(s, n);
    }
    themes_init();
    fu.pre_pending = 0;
    fu.rnd_at = 0;
}

void app_init(void)
{
    int v, s;
    load_all();
    dst_init(eng(ed_slot));
    plat_stats_enable(1);                /* (Appendix W) the debug stats' snapshots, every 5 minutes (fm1.toml) */
    synth_init(fz_delay, fz_cho, fz_str);
    syn_set_reverb(fz_rev);
    for (s = 0; s < NSLOTS; s++) {
        synth_defaults(&syn_par[s]);
        disc_init(&slot[s]);
        slot_apply(&slot[s]);
        for (v = 0; v < NVIEW; v++) {
            slot[s].vdirty[v] = 1;
            slot[s].want[v] = slot[s].view[v];
        }
    }
    syn_midi_out = midi_out_cb;
    syn_clock_out = clock_out_cb;
    themes_init();
    cols_init();
    job.busy = 0;
    while (jobs_pending()) {             /* every window ready before the first note */
        syn_osc_settle();                /* (no render yet: each table taken as it is published) */
        jobs_run(0);
    }
    fu.mini_func = -1;
}

static const char *making_line;          /* making_screen's second line */
static void making_draw(void)
{
    text_centre(50, &FONT_M, "MAKING PRESETS", C_HI);
    text_centre(84, &FONT_XS, making_line, C_GRAY);
}
static void making_screen(const char *line)   /* "MAKING PRESETS" over the main area */
{
    making_line = line;
    main_halves(making_draw);
}

static void first_run_make(void)         /* the missing banks (Appendix F): about a second, with the sound running */
{
    int s;
    making_screen("NEW SOUNDS IN EVERY SLOT");
    for (s = 0; s < NSLOTS; s++)
        slot_banks_make(s, bank_miss[s], 0);
    banks_made = FAC_GEN;
    first_run = 0;
    settings_save();
}

/* SAVE held at power-on, then SAVE (Appendix H): every preset of every slot made again (Appendix R: slots 1-3 the
 * named sounds, the drums a new draw; the saved ones go too). The slots that weren't edited load their new sound */
static void factory_remake(void)
{
    int s;
#ifndef PLAT_HOST
    fac_seed = f_hash(fac_seed ^ plat_ticks24());
#else
    fac_seed = f_hash(fac_seed);
#endif
    making_screen("THE FACTORY SET IN EVERY SLOT");
    for (s = 0; s < NSLOTS; s++)
        slot_banks_make(s, (1u << NBANKS) - 1u, 0);
    banks_made = FAC_GEN;
    settings_save();
    for (s = 0; s < NSLOTS; s++)
        if (!slot[s].dirty) {
            slot_from_preset(s, slot[s].preset >= 1 && slot[s].preset <= NPRESETS ? slot[s].preset : 1);
            slot_loaded(s);
        }
    app_say("ALL PRESETS", "REMADE");
}

/* (Appendix N.5) ENV + GLO, then PLAY: every preset of every slot a new random sound, each keeping its name; every
 * slot loads its new sound (edits not saved go) */
static void randomize_all(void)
{
    int s;
#ifndef PLAT_HOST
    fac_seed = f_hash(fac_seed ^ plat_ticks24());
#else
    fac_seed = f_hash(fac_seed);
#endif
    making_screen("NEW SOUNDS, THE SAME NAMES");
    for (s = 0; s < NSLOTS; s++)
        slot_banks_make(s, (1u << NBANKS) - 1u, 1);
    banks_made = FAC_GEN;
    settings_save();
    for (s = 0; s < NSLOTS; s++) {
        slot_from_preset(s, slot[s].preset >= 1 && slot[s].preset <= NPRESETS ? slot[s].preset : 1);
        slot_loaded(s);
    }
    app_say("ALL PRESETS", "RANDOMIZED");
}
