/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: the main loop: the splash, app_ui_init, app_frame, backup and restore.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* the boot screen (APP_SPLASH, Appendix K): instead of the platform's name on paper, the intro's first frame, so the
 * zoom starts from what is already there */
void app_splash(void)
{
    intro_palette();
    intro_work(INTRO_CX, INTRO_CY, 0.0f, 0.0f);
    intro_show(0, 0, 0, 0);
}

void app_ui_init(void)
{
    uint32_t k;
    touch_on(1);
    slot_palette(ed_slot);
    fu.btn = plat_buttons();             /* buttons held at power-on: no presses at their release */
    for (k = 0; k < NB; k++)
        fu.long_done[k] = (uint8_t)(fu.btn >> k & 1u);
    if (first_run)
        first_run_make();
    else if (fu.btn >> B_SAVE & 1u)      /* SAVE held: ask to remake the factory presets */
        fu.remake = 1;
    fu.page = PG_HOME;
    fu.edit_view = V_OSC;
    fu.shown = -1;
    fu.redraw = RD_ALL;
    fu.last_arp = fu.last_seq = -2;
#ifndef PLAT_HOST
    if (!fu.remake)                      /* (the harness: only when a script asks, "intro") */
        intro_start();
#endif
    if (!intro_on)                       /* (the intro goes on from the boot screen's frame: no black between) */
        lcd_fill(0, 0, 240, 240, C_BLACK);
}

static void frame_run(void)
{
    uint32_t now = plat_ms(), i;
    int v = page_view(fu.page), s;
    uint8_t snd = 0;
    ml_at = ML_SAVER;                    /* (Appendix W: what the main loop is doing, for the worst block) */
    if (intro_run(now))
        return;
    if (saver_run(now))
        return;
    ml_at = ML_INPUT;
    input();
    if (sv.on)                           /* (OCT- + OCT+ just started it) */
        return;
    ml_at = ML_OTHER;
    {                                    /* (Appendix N.7) an LFO runs while a row reads it, and while its own page is
                                            open (its picture moves; with no row it is still heard nowhere) */
        int p = fu.page;
        syn_par[ed_slot].lfo_on[0] = row_uses(ES, MS_LFO1) || p == PG_LFO1 || p == PG_LFO1_SET;
        syn_par[ed_slot].lfo_on[1] = row_uses(ES, MS_LFO2) || p == PG_LFO2 || p == PG_LFO2_SET;
        syn_par[ed_slot].lfo_on[2] = row_uses(ES, MS_LFO3) || p == PG_LFO3 || p == PG_LFO3_SET;
    }
    cc_frame();
    if (!bu_held)                        /* (Appendix T; a backup or restore has fz_io) */
        song_frame();
    ml_at = ML_SYSEX;
    frx_frame(now);                       /* (Appendix P) a SysEx bulk going out */
    frx_perf_frame();                     /* (Appendix W) the load reports */
    ml_at = ML_OTHER;
    vu_frame(now);                       /* (Appendix O) GLO2's meters */
    syn_clk.mode = glob[P_MCLK];         /* (Appendix M) the clock: GLO5's mode, the followed tempo */
    syn_clk.bpm = tempo_now();
    if (glob[P_MCLK] == CLK_FOLLOW) {
        int b = syn_ext.alive ? (int)(syn_ext.bpm + 0.5f) : -1;
        if (b != fu.ext_shown) {
            fu.ext_shown = (int16_t)b;
            fu.redraw |= RD_TOP;
        }
        if (syn_ext.bpm > 0.0f && (syn_ext.bpm > fu.ext_applied + 1.0f || syn_ext.bpm < fu.ext_applied - 1.0f)) {
            fu.ext_applied = syn_ext.bpm;   /* (FX2's SYNC time follows it) */
            for (s = 0; s < NSLOTS; s++)
                slot_apply(&slot[s]);
        }
    }
    {                                    /* (Appendix M.6) the screensaver after SAVER_MS of quiet */
        int quiet = !midi_seen && !fu.sounding;
        for (s = 0; s < NSLOTS; s++)
            quiet &= !syn_st[s].seq_playing && syn_st[s].arp_step < 0 && !(eng(s) != ENG_DRUMS && pv(&slot[s], P_LATCH));
        if (!quiet)
            fu.active_at = now;
        else if ((int32_t)(now - fu.active_at) >= (int32_t)SAVER_MS) {   /* (signed: the screensaver's end, in this
                                                                              frame, sets it later than now) */
            saver_start(now);
            return;
        }
    }
    /* the speaker's output (GLO3 SPEAKER, Appendix H): headphones in, stereo as it is */
    syn_speaker = plat_headphones() == 1 ? SPK_STEREO : glob[P_SPEAKER] % SPK_N;
    for (s = 0; s < NSLOTS; s++)          /* GLO4 MIDI (Appendix J): each slot's channel, 0-based (-1 off), for the
                                             render's midi_in */
        midi_ch[s] = (int8_t)(glob[s < NSLOTS - 1 ? P_MCH1 + s : P_MCHD] - 1);
    if (midi_seen) {                     /* the lights on GLO4: 150 ms from a slot's last message */
        uint8_t m = midi_seen;
        midi_seen = 0;
        for (s = 0; s < NSLOTS; s++)
            if (m >> s & 1u)
                midi_lit[s] = now + 150u;
    }
    for (s = 0; s < SYN_NLFO; s++)       /* the LFOs' trace (a CHAOS one is drawn from it) */
        lfo_hist[s][lfo_hist_w] = (int8_t)(syn_st[ed_slot].lfo_val[s] * 127.0f);
    lfo_hist_w = (uint8_t)((lfo_hist_w + 1u) % 240u);
    v = page_view(fu.page);
    ml_at = ML_MATRIX;
    mod_frame();
    ml_at = ML_TABLES;
    if (jobs_run(4u))
        fu.redraw |= RD_MAIN;
    ml_at = ML_OTHER;
    if (job.busy && job.slot == ed_slot && job.view == v)   /* the progress bar */
        fu.redraw |= RD_MAIN;
    if (syn_st[ed_slot].arp_step != fu.last_arp || syn_st[ed_slot].seq_step != fu.last_seq ||
        syn_st[ed_slot].seq_playing != fu.last_play) {
        fu.last_arp = syn_st[ed_slot].arp_step;
        fu.last_seq = syn_st[ed_slot].seq_step;
        fu.last_play = syn_st[ed_slot].seq_playing;
        if (v == V_ARP || v == V_SEQ || (fu.page == PG_REC && eng(ed_slot) == ENG_DRUMS))
            fu.redraw |= RD_MAIN;
        fu.redraw |= RD_TOP;
    }
    for (s = 0; s < NSLOTS; s++) {       /* the header's dots: which slots sound */
        if (syn_st[s].notes[0] | syn_st[s].notes[1] | syn_st[s].notes[2] | syn_st[s].notes[3])
            snd |= (uint8_t)(1u << s);
        if (eng(s) == ENG_DRUMS) {       /* (the drums: a drum still ringing) */
            int tr;
            for (tr = 0; tr < SYN_TRACKS; tr++)
                if (syn_dst.lvl[tr] > 0.05f)
                    snd |= (uint8_t)(1u << s);
        }
    }
    if (snd != fu.sounding) {
        fu.sounding = snd;
        fu.redraw |= RD_TOP;
    }
    for (s = 0; s < NSLOTS; s++)         /* recording: the edited slot's keys play, never transpose */
        syn_par[s].rec_live = fu.rec_armed && s == ed_slot;
    {                                    /* the ARP's pool changed: its lines */
        int32_t h = syn_st[ed_slot].arp_held, j;
        for (j = 0; j < syn_st[ed_slot].arp_held && j < SYN_HELD; j++)
            h = h * 131 + syn_st[ed_slot].held[j];
        if (h != fu.last_held) {
            fu.last_held = h;
            if (v == V_ARP)
                fu.redraw |= RD_MAIN;
        }
    }
    if ((is_lfo(v) || fu.page == PG_MTX || fu.page == PG_HOME || page_fx(fu.page) == FX_COMP || fu.page == PG_SONG ||
         fu.page == PG_GLO2 || fu.page == PG_GLO4 || fu.page == PG_GLO5 || fu.page == PG_GLO6 || fu.page == PG_MIX1 ||
         fu.page == PG_MIX2 || fu.page == PG_MACRO || fu.page == PG_SONGS ||   /* (v3) */
         (fu.page >= PG_EDIT1 && fu.page <= PG_EDIT4 && eng(ed_slot) == ENG_DRUMS)) &&
        now - fu.last_anim >= 33u) {
        fu.last_anim = now;              /* the LFO's dot, the matrix's amounts, the scope, the string, the orbit, the
                                          * modulated mix, the pads, COMP's gain, the MIDI lights, GLO2's meters: 30 a
                                          * second */
        fu.redraw |= RD_MAIN;
    }
    if (pv(ES, P_MTX_ON) && now - fu.last_mod >= 50u) {   /* the footer's modulation bars, 20 times a second */
        int k, any = 0;
        for (k = 0; k < 4; k++)
            any |= ctl_id(page_ctl(k), v) >= 0 && mod_routed(ES, ctl_id(page_ctl(k), v));
        if (any) {
            fu.last_mod = now;
            fu.redraw |= RD_FOOT;
        }
    }
    {                                    /* the battery gauge: looked at four times a second, drawn when it changes */
        static uint32_t bat_at;
        static int32_t bat_was = -2;
        if (now - bat_at >= 250u) {
            int32_t k = bat_fill(now) * 2 + bat_low;
            bat_at = now;
            if (k != bat_was) {
                bat_was = k;
                fu.redraw |= RD_TOP;
            }
        }
    }
    {                                    /* the CPU meter, twice a second */
        static uint32_t cpu_at;
        if ((fu.page == PG_GLO2 || fu.page == PG_GLO3) && now - cpu_at >= 500u) {
            cpu_at = now;
            fu.redraw |= RD_TOP | RD_MAIN;
        }
    }
    if (fu.pre_pending && now - fu.pre_at >= PRE_LOAD_MS) {   /* PRESET paused: load it */
        fu.pre_pending = 0;
        if (fu.pre_target != ES->preset || ES->dirty) {
            ml_at = ML_STORE;            /* (a preset read from the flash) */
            slot_from_preset(ed_slot, fu.pre_target);
            slot_loaded(ed_slot);
            settings_touch();
            pc_out(ed_slot);
            ml_at = ML_OTHER;
        }
        fu.redraw |= RD_ALL;
    }
    if (fu.rnd_at && now - fu.rnd_at >= UNDO_MS)
        fu.rnd_at = 0;
    if (set_due && (int32_t)(now - set_due) >= 0 && !bu_held) {
        ml_at = ML_STORE;
        settings_save();
        ml_at = ML_OTHER;
    }
    if (fu.msg_until && now >= fu.msg_until) {
        fu.msg_until = 0;
        fu.redraw |= RD_TOP;
    }
    if (fu.shown >= 0 && now >= fu.shown_until) {
        fu.shown = -1;
        fu.redraw |= RD_TOP;
    }
    for (i = 0; i < 4u; i++)             /* a turned control's highlight goes out */
        if (fu.turned_at[i] && now - fu.turned_at[i] >= LIT_MS) {
            fu.turned_at[i] = 0;
            fu.redraw |= RD_FOOT;
        }
    lights();
    if (ann_on())
        ann_tick(now);
    ml_at = ML_DRAW;
    if (fu.redraw & RD_TOP)
        draw_top();
    if (fu.redraw & RD_MAIN)
        draw_main();
    if (fu.redraw & RD_FOOT)
        draw_foot();
    fu.redraw = 0;
}

void app_frame(void)
{
    frame_run();
    ml_at = ML_IDLE;                     /* (Appendix W) outside the app's frame: the platform's own work */
}

/* backup and restore over USB (fm1-base device/backup.c) */
int app_backup_playing(void)             /* a restore waits for the transport to stop */
{
    int s;
    for (s = 0; s < NSLOTS; s++)
        if (syn_st[s].seq_playing)
            return 1;
    return 0;
}

void app_backup_flush(void)              /* a backup starts: the settings due are written first */
{
    if (set_due)
        settings_save();
}

void app_backup_hold(int on) { bu_held = (uint8_t)(on != 0); }

void app_backup_restored(void)           /* everything from the flash again, as at power-on (then app_ui_init) */
{
    int s;
    load_all();
    for (s = 0; s < NSLOTS; s++) {
        synth_event(s, EV_ALL_OFF, 0, 0);
        slot_apply(&slot[s]);
    }
}
