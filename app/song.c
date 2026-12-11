/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: SEQ SONG: a song per slot (Appendix T).
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ============================================================ SONG (Appendix T) */
static void pc_out(int s);
static int song_len(int s)               /* the entries before the first END */
{
    int n = 0;
    while (n < SONG_N && song[s][n].pre != SONG_END)
        n++;
    return n;
}

static int song_live(int s) { return song_on[s] && song_len(s) > 0; }

static int song_bars(int s)              /* (T.3) the song's length: its entries' bars */
{
    int k, n = song_len(s), bars = 0;
    for (k = 0; k < n; k++)
        bars += song[s][k].bars;
    return bars;
}   /* the slot's sequence follows its song */

static void song_rest(int s, int rest)   /* a REST entry: the sequence steps silently (or no longer) */
{
    if (sg[s].rest == rest)
        return;
    sg[s].rest = (uint8_t)rest;
    syn_par[s].seq_on = !rest;
}

/* (Appendix T.2) slot s's sequence w (SQ_*: OWN, its preset's) into its working copy over its sound; 0: an empty
 * library place (the sequence it has stays) */
static int sq_take(int s, int w)
{
    sq_rec_t r;
    if (!sq_read(s, w == SQ_OWN ? slot[s].preset - 1 : w - 1, &r))
        return 0;
    sq_to_slot(&slot[s], &r);
    sq_cur[s] = (uint8_t)w;
    if (w != SQ_OWN)                     /* (another's sequence: the working copy is not its preset now) */
        slot[s].dirty = 1;
    return 1;
}

/* entry k: its preset into the slot (unless it is there, or SAME), then its sequence (unless the slot has it), or a
 * REST */
static void song_enter(int s, int k)
{
    const song_ent_t *e = &song[s][k];
    int took = 0, w;
    sg[s].ent = (uint8_t)k;
    if (e->pre == SONG_REST) {
        song_rest(s, 1);
        return;
    }
    sg[s].rest = 0;                      /* (slot_apply: the sequence sounds) */
    if (e->pre != SONG_SAME && slot[s].preset != e->pre - SONG_PRE + 1) {   /* (the same preset again: kept as it
                                                                               is, edits and all) */
        slot_from_preset(s, e->pre - SONG_PRE + 1);
        took = 2;
    }
    w = sq_canon(song_seq[s][k], slot[s].preset);
    if (w != sq_cur[s] && sq_take(s, w)) /* (the sequence it has already: kept, edits and all) */
        took |= 1;
    if (took) {
        slot_took(s);                    /* (the settings aren't written: a song changes presets every few bars) */
        if (took & 2)
            pc_out(s);
    } else {
        syn_par[s].seq_on = 1;
    }
}

static void song_start(int s)            /* a song from entry 1 (before its sequence starts) */
{
    if (!song_live(s))
        return;
    song_enter(s, 0);
    sg[s].run = 0;                       /* (song_frame finds entry 1 again from the render's new start) */
}

/* each frame: each song follows its sequence. A sequence (re)started (song_gen) finds its entry from where it is;
 * then, a step (at least 60 ms, at most a beat) before an entry ends, the next one's preset is loaded and the
 * render told to play step 1 at its first bar (EV_SEQ_AT: the steps between are silent) */
static void song_frame(void)
{
    int s, k, n;
    for (s = 0; s < NSLOTS; s++) {
        volatile syn_status_t *st = &syn_st[s];
        uint32_t gen = st->song_gen;     /* (before song_tk: the render writes song_tk first) */
        int32_t tk = st->song_tk, lead;
        if (!song_live(s) || !st->seq_playing) {
            sg[s].run = 0;
            song_rest(s, 0);
            continue;
        }
        n = song_len(s);
        if (!sg[s].run || gen != sg[s].gen) {
            int32_t total = 0, bar = tk > 0 ? tk / 96 : 0, b;
            for (k = 0; k < n; k++)
                total += song[s][k].bars;
            b = bar % total;
            for (k = 0; k < n - 1 && b >= song[s][k].bars; k++)
                b -= song[s][k].bars;
            sg[s].run = 1;
            sg[s].gen = gen;
            sg[s].next = bar - b + song[s][k].bars;
            song_enter(s, k);
            continue;
        }
        lead = (int32_t)(SYN_DIV_BEATS[syn_par[s].seq_div % SYN_NDIV] * 24.0f);
        if (lead > 24)
            lead = 24;
        if (lead < (int32_t)(tempo_now() * 0.024f) + 1)   /* (60 ms of ticks: tempo / 60 x 24 x 0.06) */
            lead = (int32_t)(tempo_now() * 0.024f) + 1;
        if (tk >= sg[s].next * 96 - lead) {
            k = sg[s].ent + 1 < n ? sg[s].ent + 1 : 0;
            song_enter(s, k);
            synth_event(s, EV_SEQ_AT, sg[s].next > 0xFFFF ? 0xFFFF : sg[s].next, 0);
            sg[s].next += song[s][k].bars;
        }
    }
}

static void song_pre_text(int pre, char *o)   /* an entry's preset as the page shows it: END, REST, SAME, 01 .. 32 */
{
    if (pre == SONG_END || pre == SONG_REST || pre == SONG_SAME) {
        o[0] = 0;
        t_cat(o, pre == SONG_END ? "END" : pre == SONG_REST ? "REST" : "SAME");
        return;
    }
    pre -= SONG_PRE - 1;
    o[0] = (char)('0' + pre / 10);
    o[1] = (char)('0' + pre % 10);
    o[2] = 0;
}

static void song_edited(void)            /* the edited slot's song changed: kept; a playing song finds its entry */
{
    sg[ed_slot].run = 0;
    settings_touch();
    fu.redraw |= RD_ALL;
}

/* (Appendix T.2) the preset whose sound entry k of slot s plays: its own, or for SAME the nearest entry's before it
 * that names one (none: the slot's preset now) */
static int song_own(int s, int k)
{
    for (; k >= 0; k--)
        if (song[s][k].pre >= SONG_PRE && song[s][k].pre < SONG_SAME)
            return song[s][k].pre - SONG_PRE + 1;
    return slot[s].preset;
}

static int song_has_seq(int pre) { return pre != SONG_END && pre != SONG_REST; }   /* (an entry that plays) */

/* K2's list: END, REST, SAME, 01 .. 32 (the codes: SONG_END, SONG_REST, SONG_SAME, SONG_PRE ..) */
static int song_pre_ord(int pre) { return pre == SONG_SAME ? 2 : pre >= SONG_PRE ? 3 + pre - SONG_PRE : pre; }
static int song_ord_pre(int o) { return o == 2 ? SONG_SAME : o >= 3 ? SONG_PRE + o - 3 : o; }

static void song_turn(int c, int32_t d, int mult)   /* the SONG page's knobs */
{
    int k = fu.sg_cur % SONG_N, x, n = song_len(ed_slot);
    song_ent_t *e = &song[ed_slot][k];
    switch (c) {
    case C_SG_ENT:                       /* (up to the END after the last: K2 there makes the song longer) */
        x = clampi(fu.sg_cur + d, 0, n < SONG_N ? n : SONG_N - 1);
        if (x == fu.sg_cur)
            return;
        fu.sg_cur = (uint8_t)x;
        fu.redraw |= RD_ALL;
        return;
    case C_SG_PRE:                       /* END, REST, SAME, 1 .. 32 (an END entry starts as the slot's preset) */
        if (e->pre == SONG_END && d > 0) {
            x = SONG_PRE + slot[ed_slot].preset - 1;
            song_seq[ed_slot][k] = SQ_OWN;
        } else {
            x = song_ord_pre(clampi(song_pre_ord(e->pre) + d, 0, 2 + NPRESETS));
        }
        if (x == e->pre)
            return;
        e->pre = (uint8_t)x;
        break;
    case C_SG_SEQ: {                     /* (Appendix T.2) P01 .. P32, S01 .. S16; its own preset's shown as OWN */
        int own = song_own(ed_slot, k), v = song_seq[ed_slot][k];
        if (!song_has_seq(e->pre))
            return;
        x = clampi((v == SQ_OWN ? SQ_P0 + own - 1 : v) + d, SQ_P0, SQ_END - 1);
        x = sq_canon(x, own);
        if (x == v)
            return;
        song_seq[ed_slot][k] = (uint8_t)x;
        break;
    }
    case C_SG_BARS:
        x = clampi(e->bars + d * (mult > 1 ? 4 : 1), 1, SONG_BARS);
        if (x == e->bars)
            return;
        e->bars = (uint8_t)x;
        break;
    }
    song_edited();
}

static void song_toggle(void)            /* (Appendix T.2) a long SEQ on SEQ SONG: the slot's song on or off */
{
    song_on[ed_slot] = (uint8_t)!song_on[ed_slot];
    app_say("SONG", song_on[ed_slot] ? (song_len(ed_slot) ? "ON" : "ON: NO ENTRIES") : "OFF");
    song_edited();
}

static void song_ins(void)               /* a long SEL on SEQ SONG: the entry copied in after itself */
{
    song_ent_t *e = song[ed_slot];
    uint8_t *q = song_seq[ed_slot];
    int k = fu.sg_cur % SONG_N, i;
    if (song_len(ed_slot) >= SONG_N || e[k].pre == SONG_END) {
        app_say("SONG", song_len(ed_slot) >= SONG_N ? "32 ENTRIES: FULL" : "NOTHING TO COPY");
        return;
    }
    for (i = SONG_N - 1; i > k; i--) {
        e[i] = e[i - 1];
        q[i] = q[i - 1];
    }
    fu.sg_cur = (uint8_t)(k + 1);
    app_say("ENTRY COPIED", "");
    song_edited();
}

static void song_del(void)               /* a long REC on SEQ SONG: the entry goes, the rest move up */
{
    song_ent_t *e = song[ed_slot];
    uint8_t *q = song_seq[ed_slot];
    int k = fu.sg_cur % SONG_N, i;
    if (e[k].pre == SONG_END) {
        app_say("SONG", "NOTHING TO DELETE");
        return;
    }
    for (i = k; i < SONG_N - 1; i++) {
        e[i] = e[i + 1];
        q[i] = q[i + 1];
    }
    e[SONG_N - 1].pre = SONG_END;
    e[SONG_N - 1].bars = 4;
    q[SONG_N - 1] = SQ_OWN;
    app_say("ENTRY DELETED", "");
    song_edited();
}
