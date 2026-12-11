/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: SEQ COPY TO LIBRARY: the sequence library page (Appendix T.2).
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ============================================================ SEQ LIBRARY (Appendix T.2) */

static void sl_label(int q, char *o) { sq_text(SQ_P0 + q, o); }   /* place q (0..47): P01 .. P32, S01 .. S16 */


#define SL_ARM_MS 5000u                  /* (T.3) K4 COPY: its second turn within this */
#define SL_NQ (NPRESETS + SQ_N)          /* the places: P01 .. P32, S01 .. S16 */

static int sl_armed(uint32_t now) { return fu.sl_arm && now - fu.sl_arm < SL_ARM_MS; }

static void sq_to_pre(preset_t *p, int e, const sq_rec_t *r)   /* a sequence into a stored preset (its sound kept) */
{
    fr_view_t w;
    int i, n;
    const int16_t *id = sq_ids(e, &n);
    __builtin_memcpy(p->rec, r->rec, sizeof r->rec);
    __builtin_memcpy(&w, r->view, sizeof w);
    if (!view_bad(&w) && w.func < FR_NWIN)
        pre_view_put(p, PW_SEQ, &w);
    for (i = 0; i < n; i++)
        if (id[i] < p->nvals)
            p->val[id[i]] = (int16_t)clampi(r->v[i], REG[id[i]].lo, REG[id[i]].hi);
    pre_seal(p);                         /* (its CRC again: a bank's preset that fails it reads as INIT) */
}

/* (T.3) K4 COPY's second turn: the SOURCE's sequence into DESTINATION .. UNTIL (the source itself skipped), each
 * preset bank and the library object rewritten once; a place the slot plays (IN USE) is put into it too */
static void sl_copy(void)
{
    int src = fu.sl_place % SL_NQ, a = fu.sl_dst % SL_NQ, z = fu.sl_until > fu.sl_dst ? fu.sl_until % SL_NQ : a;
    int q, b, n = 0, bad = 0, use = 0;
    sq_rec_t r;
    char t[8], u[24];
    sq_text(sq_canon(SQ_P0 + src, ES->preset), t);   /* (the slot's own preset's: OWN) */
    if (bu_held) {
        app_say("NOT COPIED", "BUSY");
        return;
    }
    frx_rx_drop();
    if (!sq_read(ed_slot, src, &r)) {
        app_say(t, "EMPTY: NOTHING TO COPY");
        return;
    }
    for (b = a / PRE_PER_BANK; b * PRE_PER_BANK <= z && b < NBANKS; b++) {   /* the presets' own, a bank at a time */
        int any = 0;
        bank_read(ed_slot, b);
        for (q = b * PRE_PER_BANK; q < (b + 1) * PRE_PER_BANK; q++)
            if (q >= a && q <= z && q != src) {
                sq_to_pre(&BK->p[q % PRE_PER_BANK], eng(ed_slot), &r);
                any = 1;
                n++;
            }
        if (any && bank_write(ed_slot, b) != 0)
            bad = 1;
    }
    if (z >= NPRESETS) {                 /* the library's */
        sq_bank_read(ed_slot);
        for (q = a > NPRESETS ? a : NPRESETS; q <= z; q++)
            if (q != src) {
                SQB->r[ed_slot & 1][(q - NPRESETS) % SQ_N] = r;
                n++;
            }
        if (plat_store_save((uint32_t)(OBJ_SEQ0 + ed_slot / 2), fz_io, sizeof(sq_bank_t)) != 0)
            bad = 1;
    }
    for (q = a; q <= z; q++)             /* the one the slot plays: the copy plays (no edit to save over it) */
        if (q != src && sq_canon(SQ_P0 + q, ES->preset) == sq_cur[ed_slot])
            use = 1;
    if (use) {
        sq_to_slot(ES, &r);
        slot_took(ed_slot);
    }
    fu.redraw |= RD_ALL;
    if (bad) {
        app_say("COPY", "NOT ALL WRITTEN");
        return;
    }
    u[0] = 0;
    t_cat(u, "COPIED TO ");
    t_int(u + 10, n);
    t_cat(u, n == 1 ? " PLACE" : " PLACES");
    app_say(t, u);
}

static void sl_turn(int c, int32_t d)    /* SEQ LIBRARY's knobs */
{
    uint32_t now = plat_ms();
    int x;
    if (c == C_SL_COPY) {                /* clockwise: asked, then copied; anticlockwise: not */
        if (d < 0) {
            if (sl_armed(now))
                app_say("COPY", "CANCELLED");
            fu.sl_arm = 0;
        } else if (sl_armed(now)) {
            fu.sl_arm = 0;
            sl_copy();
        } else {
            char t[8], u[8], m[28];
            fu.sl_arm = now ? now : 1;
            sq_text(sq_canon(SQ_P0 + fu.sl_place % SL_NQ, ES->preset), t);
            sl_label(fu.sl_dst % SL_NQ, u);
            m[0] = 0;
            t_cat(m, t);
            t_cat(m, " TO ");
            t_cat(m, u);
            if (fu.sl_until > fu.sl_dst) {
                sl_label(fu.sl_until % SL_NQ, u);
                t_cat(m, "-");
                t_cat(m, u);
            }
            app_say("SURE? TURN AGAIN", m);
            fu.msg_until = fu.sl_arm + SL_ARM_MS;
        }
        fu.redraw |= RD_ALL;
        return;
    }
    fu.sl_arm = 0;                       /* (another knob: the question goes) */
    if (c == C_SL) {
        x = clampi(fu.sl_place + d, 0, SL_NQ - 1);
        if (x == fu.sl_place)
            return;
        fu.sl_place = (uint8_t)x;
    } else if (c == C_SL_DST) {          /* (UNTIL follows: never before it) */
        x = clampi(fu.sl_dst + d, 0, SL_NQ - 1);
        if (x == fu.sl_dst)
            return;
        fu.sl_dst = (uint8_t)x;
        if (fu.sl_until < x)
            fu.sl_until = (uint8_t)x;
    } else {                             /* UNTIL: DESTINATION (-- : it alone) .. S16 */
        x = clampi(fu.sl_until + d, fu.sl_dst, SL_NQ - 1);
        if (x == fu.sl_until)
            return;
        fu.sl_until = (uint8_t)x;
    }
    fu.redraw |= RD_ALL;
}

static void sl_store(void)               /* SAVE on SEQ LIBRARY: the slot's sequence into DESTINATION (S01 .. S16) */
{
    int q = fu.sl_dst % SL_NQ;
    sq_rec_t r;
    char t[8];
    sl_label(q, t);
    if (q < NPRESETS) {                  /* (a preset's own: saved with the preset, SAVE's page) */
        app_say(t, "SAVE IT AS ITS PRESET");
        return;
    }
    sq_from_slot(ES, &r);
    if (sq_write(ed_slot, q - NPRESETS, &r) != 0) {
        app_say(t, "NOT STORED");
        return;
    }
    sq_cur[ed_slot] = (uint8_t)(SQ_P0 + q);
    fu.redraw |= RD_ALL;
    app_say("SEQUENCE STORED", t);
}

static void transport(void)              /* PLAY (Appendix H): the edited slot's sequence starts (in step with any
                                            other slot playing) or stops. (Appendix T) a song starts from entry 1, its
                                            step 1 on the next bar line if another slot is on the clock */
{
    int run = !syn_st[ed_slot].seq_playing;
    if (run)
        song_start(ed_slot);
    synth_event(ed_slot, run ? EV_SEQ_PLAY : EV_SEQ_STOP, 0, run && song_live(ed_slot));
    if (run && glob[P_MCLK] == CLK_FOLLOW && !syn_ext.running)   /* (Appendix M: it steps on the master's clock) */
        app_say("PLAY", "WAITING FOR CLOCK");
    else
        app_say(run ? "PLAY" : "STOP", "");
}

static void seq_all(int run)             /* (Appendix Q) every slot's sequence: from step 1 together, or stopped */
{
    int s;
    if (!run) {
        for (s = 0; s < NSLOTS; s++)
            synth_event(s, EV_SEQ_STOP, 0, 0);
        app_say("STOP", "ALL SLOTS");
    } else if (glob[P_MCLK] == CLK_FOLLOW) {   /* (the master's clock: each starts on it, as PLAY does) */
        for (s = 0; s < NSLOTS; s++)
            if (!syn_st[s].seq_playing) {
                song_start(s);
                synth_event(s, EV_SEQ_PLAY, 0, 0);
            }
        app_say("PLAY ALL SLOTS", syn_ext.running ? "" : "WAITING FOR CLOCK");
    } else {
        for (s = 0; s < NSLOTS; s++)     /* (Appendix T) every song from entry 1 */
            song_start(s);
        synth_event(ed_slot, EV_SEQ_ALL, (1 << NSLOTS) - 1, 0);
        app_say("PLAY ALL SLOTS", "FROM STEP 1");
    }
}

static void glo_play(void)               /* (Appendix Q) GLO held, PLAY: all four from step 1; all four playing: stop */
{
    int s, n = 0;
    for (s = 0; s < NSLOTS; s++)
        n += syn_st[s].seq_playing != 0;
    seq_all(n < NSLOTS);
}

static void toggle(int id)               /* a long press: an on/off value */
{
    int on = !pv(ES, id);
    pset(ES, id, on);
    param_changed(id);
    app_say(REG[id].name, on ? "ON" : id == P_FLT_ON ? "BYPASS" : "OFF");
}

static void play_all(void)               /* (Appendix L) a long PLAY: the sequences that played when it went down,
                                            and the edited slot's, start again from step 1 together, with every
                                            running ARP */
{
    static const char *const N[] = {"", "1 SLOT", "2 SLOTS", "3 SLOTS", "4 SLOTS"};
    int m = fu.play_mask | 1 << ed_slot, o, n = 0;
    if (glob[P_MCLK] == CLK_FOLLOW) {    /* (Appendix M: a restart here would leave the master's bar) */
        app_say("FROM STEP 1", "CLOCK FOLLOWED");
        return;
    }
    for (o = 0; o < NSLOTS; o++)         /* (Appendix T) their songs from entry 1 */
        if (m >> o & 1)
            song_start(o);
    synth_event(ed_slot, EV_SEQ_ALL, m, 0);
    for (o = 0; o < NSLOTS; o++)
        n += m >> o & 1;
    app_say("FROM STEP 1", N[n]);
}
