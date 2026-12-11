/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: what the knobs and buttons do: page changes, turns (the matrix, REC, DRUMS, LEVEL with MUTE and
 * SOLO, the FX CHAIN), SAVE, RANDOMIZE, PRESET.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ================================================================== input */
static void sk_leave(int v, const fr_view_t *w)   /* (Appendix J) a window leaving ETCHSKETCH: its drawing kept */
{
    sk_keep_t *k = &sk_keep[ed_slot][v];
    if (w->func != FR_SKETCH)
        return;
    k->has = 1;
    k->pen = w->detail;
    k->smooth = w->rsv;
    __builtin_memcpy(k->pts, w, sizeof k->pts);
    settings_touch();
}

static void sk_enter(int v, fr_view_t *w)   /* ... and coming back to it: the drawing it had */
{
    const sk_keep_t *k = &sk_keep[ed_slot][v];
    if (w->func != FR_SKETCH || !k->has)
        return;
    __builtin_memcpy(w, k->pts, sizeof k->pts);
    w->detail = (uint8_t)(k->pen % FR_SK_N);
    w->rsv = (uint8_t)(k->smooth > 2 ? 2 : k->smooth);
}

static void view_changed(int v)          /* (the jobs see the new view next and take the cheapest path to it) */
{
    (void)v;
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

static void param_changed_s(int si, int id)   /* slot si's value id changed (Appendix P: any slot's) */
{
    slot_t *sl = &slot[si];
    int s;
    if (REG[id].scope == SC_GLOBAL) {    /* the clock, the screen: the settings, not the preset; every slot */
        for (s = 0; s < NSLOTS; s++)
            slot_apply(&slot[s]);
        settings_touch();
    } else {
        slot_apply(sl);
        sl->dirty = 1;
    }
    fu.redraw |= RD_ALL;
    if (id == P_ASTEPS)
        sl->vdirty[V_ARP] = 1;
    if (id == P_SSTEPS || id == P_SRANGE || id == P_SDENS || id == P_SCALE || id == P_SCALE_ON)
        sl->vdirty[V_SEQ] = 1;
    if ((id == P_ARP_ON || id == P_LATCH) && !pv(sl, id))   /* the arpeggiator's held (or latched) notes go */
        synth_event(si, EV_ARP_CLEAR, 0, 0);
    if (id == P_LATCH && !pv(sl, id))    /* LATCH off: every note of the slot stops (Appendix H) */
        synth_event(si, EV_ALL_OFF, 0, 0);
}
static void param_changed(int id) { param_changed_s(ed_slot, id); }

/* the SAVE page's name editor (section 5.4); its K1 (Appendix P): the 32 presets, then SYSEX: the sound, the slot's
 * presets, every slot's */
#define SV_NPOS (NPRESETS + 3)
static const char SV_CHARS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-!?.'&+";
#define NSV_CHARS ((int)sizeof SV_CHARS - 1)

static void sv_init(void)                /* the page opened: the edited slot's preset number and name */
{
    int i, end = 0;
    fu.sv_slot = ES->preset;
    for (i = 0; i < PRE_NAME; i++) {
        char c = i < PRE_NAME_MAX ? ES->name[i] : 0;
        int k, ok = 0;
        if (!c) {
            for (; i < PRE_NAME; i++)
                fu.sv_name[i] = ' ';
            break;
        }
        for (k = 0; k < NSV_CHARS; k++)
            ok |= SV_CHARS[k] == c;
        fu.sv_name[i] = ok ? c : ' ';
    }
    fu.sv_name[PRE_NAME] = 0;
    for (i = 0; i < PRE_NAME_MAX; i++)
        if (fu.sv_name[i] != ' ')
            end = i + 1;
    fu.sv_cur = (uint8_t)(end < PRE_NAME_MAX ? end : PRE_NAME_MAX - 1);   /* after the name: ready to add to it */
}

static void save_turn(int c, int32_t d)
{
    int i, n = d < 0 ? -d : d;
    char *nm = fu.sv_name;
    switch (c) {
    case C_SV_SLOT: {
        fu.sv_slot = (uint8_t)((fu.sv_slot - 1 + d % SV_NPOS + SV_NPOS) % SV_NPOS + 1);
        break;
    }
    case C_SV_CUR: {
        int k = fu.sv_cur + d;
        fu.sv_cur = (uint8_t)(k < 0 ? 0 : k > PRE_NAME_MAX - 1 ? PRE_NAME_MAX - 1 : k);
        break;
    }
    case C_SV_LET: {                     /* through " ", A-Z, 0-9, - ! ? . ' & + */
        int k = 0;
        for (i = 0; i < NSV_CHARS; i++)
            if (SV_CHARS[i] == nm[fu.sv_cur])
                k = i;
        nm[fu.sv_cur] = SV_CHARS[(k + d % NSV_CHARS + NSV_CHARS) % NSV_CHARS];
        break;
    }
    case C_SV_SPC:                       /* right: a space in at the cursor; left: the cursor's letter out */
        while (n--) {
            if (d > 0) {
                for (i = PRE_NAME_MAX - 1; i > fu.sv_cur; i--)
                    nm[i] = nm[i - 1];
                nm[fu.sv_cur] = ' ';
            } else {
                for (i = fu.sv_cur; i < PRE_NAME_MAX - 1; i++)
                    nm[i] = nm[i + 1];
                nm[PRE_NAME_MAX - 1] = ' ';
            }
        }
        break;
    }
    fu.redraw |= RD_MAIN;
}

static void matrix_turn(int c, int32_t d, int mult)   /* the MATRIX page: the row, and its source, dest and depth */
{
    pre_row_t *r = &ES->mtx[fu.mrow];
    switch (c) {
    case C_MROW:
        fu.mrow = (uint8_t)clampi(fu.mrow + d, 0, PRE_ROWS - 1);
        fu.redraw |= RD_ALL;
        return;
    case C_MSRC: {                       /* (the owner's order, Appendix N.5: not the stored numbers' order) */
        static const uint8_t ORD[] = {MS_OFF, MS_VEL, MS_KEY, MS_PRESS, MS_ENV1, MS_ENV2, MS_ENV3,
                                      MS_LFO1, MS_LFO2, MS_LFO3, MS_WHEEL,
                                      MS_MOD1, MS_MOD2, MS_MOD3, MS_MOD4,   /* (v3: HOME4 MACROS) */
                                      MS_RAND, MS_ARP, MS_SEQ1, MS_SEQ2};
        const int no = (int)sizeof ORD;
        int k, at = 0;
        for (k = 0; k < no; k++)
            if (ORD[k] == r->src)
                at = k;
        r->src = ORD[(at + (int)(d % no) + no) % no];
        break;
    }
    case C_MDST: {
        int id = dst_list[clampi(dst_index(row_id(r)) + d * (mult < 4 ? mult : 4), 0, n_dst - 1)];
        r->dst_lo = (uint8_t)(id & 0xFF);
        r->dst_hi = (uint8_t)(id >> 8);
        break;
    }
    case C_MDEP:
        r->depth = (int8_t)par_step(P_MD0, r->depth, d, mult);
        break;
    }
    slot_apply(ES);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

/* ------------------------------------------------------- recording (section 6.10) */
static int rec_steps(void) { return clampi(syn_par[ed_slot].seq_steps, 1, PRE_STEPS); }

static void rec_set(int i, int note, int vel)   /* a step of the edited slot: REC_GEN, REC_REST, REC_TIE or a note */
{
    ES->rec[i].note = (uint8_t)note;
    ES->rec[i].vel = (uint8_t)(note >= REC_NOTE0 ? vel : 0);
    rec_publish(ES);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

/* a step recorded or edited while the SEQ's FUNCTION is a window's: the sequence as it plays (every step GEN) becomes
 * the recorded one, and FUNCTION becomes RECORD, so the edit is heard over what was playing */
static void rec_take(void)
{
    if (pv(ES, P_SSRC))
        return;
    __builtin_memset(ES->rec, 0, sizeof ES->rec);
    pset(ES, P_SSRC, 1);
    param_changed(P_SSRC);
}

static int rec_gen_note(int i)           /* the note the fractal plays at step i (a rest: the root) */
{
    const syn_params_t *p = &syn_par[ed_slot];
    int n = 60 + p->root + (syn_pat[ed_slot].seq_gate[i] ? scale_note(p->scale, syn_pat[ed_slot].seq_deg[i]) : 0);
    return clampi(n, REC_NOTE0, 127);
}

static void rec_turn(int c, int32_t d, int mult)
{
    if (c == C_RSTEP) {                  /* the cursor, wrapping at STEPS */
        int n = rec_steps();
        fu.rec_cur = (uint8_t)(((fu.rec_cur + d) % n + n) % n);
        fu.redraw |= RD_MAIN;
    } else {                             /* NOTE: GEN, REST, SUSTAIN, then the notes up to G9 */
        int r = rec_eff(ES, fu.rec_cur), vel = ES->rec[fu.rec_cur].vel ? ES->rec[fu.rec_cur].vel : 100;
        if (r >= REC_NOTE0) {
            r += d * (mult > 1 ? 12 : 1);    /* a fast spin: octaves */
            r = r < REC_NOTE0 ? REC_TIE : r > 127 ? 127 : r;
        } else {                         /* past SUSTAIN: the fractal's note there */
            r += d;
            r = r > REC_TIE ? rec_gen_note(fu.rec_cur) : r < REC_GEN ? REC_GEN : r;
        }
        rec_take();
        rec_set(fu.rec_cur, r, vel);
    }
}

static void rec_key(int k, int note, int vel)   /* key k played while armed */
{
    int n = rec_steps(), i;
    if (note < REC_NOTE0)
        return;
    rec_take();
    fu.rec_at[k] = 0;
    if (syn_st[ed_slot].seq_playing) {   /* real time: this step, or the next one late in it */
        int cur = syn_st[ed_slot].seq_step;
        i = cur < 0 ? 0 : syn_st[ed_slot].seq_pos < REC_LATE ? cur : (cur + 1) % n;
        if (cur >= 0 && i != cur)        /* it sounds now: the next step doesn't play it again */
            synth_event(ed_slot, EV_REC_SKIP, i, 0);
        fu.rec_at[k] = (uint8_t)(i + 1);
        fu.rec_from[k] = (uint8_t)(cur < 0 ? 0 : cur);
    } else {                             /* step: at the cursor, which moves on */
        i = fu.rec_cur % n;
        fu.rec_cur = (uint8_t)((i + 1) % n);
    }
    rec_set(i, note, vel);
}

/* key k let go while recording in real time: the steps it was held through become SUSTAIN (the step it is let go in
 * too, from half way through it) */
static void rec_release(int k)
{
    int n = rec_steps(), i = fu.rec_at[k] - 1, cur = syn_st[ed_slot].seq_step, adv, off, ties, j;
    fu.rec_at[k] = 0;
    if (i < 0 || i >= n || cur < 0 || !syn_st[ed_slot].seq_playing || ES->rec[i].note < REC_NOTE0)
        return;
    adv = (cur - fu.rec_from[k] + n) % n;   /* steps the sequencer moved on while the key was down */
    off = (i - fu.rec_from[k] + n) % n;     /* 1: it was recorded on the next step (played late) */
    ties = adv - off - (syn_st[ed_slot].seq_pos < 0.5f);
    if (ties > n - 1)
        ties = n - 1;
    for (j = 1; j <= ties; j++)
        rec_set((i + j) % n, REC_TIE, 0);
}

static void rec_clear(void)              /* REC held: every step a rest, FUNCTION RECORD: a clean sheet to record on */
{
    int i;
    if (eng(ed_slot) == ENG_DRUMS) {     /* DRUMS: every track's steps off, every track RECORD */
        __builtin_memset(ES->rec, 0, sizeof ES->rec);
        for (i = 0; i < SYN_TRACKS; i++)
            pset(ES, P_DFUNC0 + i, DF_RECORD);
        param_changed(P_DFUNC0);
        fu.rec_cur = 0;
        app_say("PATTERN CLEARED", "ALL TRACKS OFF");
        return;
    }
    for (i = 0; i < PRE_STEPS; i++)
        ES->rec[i].note = REC_REST, ES->rec[i].vel = 0;
    pset(ES, P_SSRC, 1);
    param_changed(P_SSRC);
    fu.rec_cur = 0;
    app_say("STEPS CLEARED", "ALL RESTS");
}

static void go_page(int p);

static void rec_arm(void)                /* REC pressed: armed (and the REC page), or off */
{
    fu.rec_armed ^= 1u;
    if (fu.rec_armed && fu.page != PG_REC)
        go_page(PG_REC);
    app_say(fu.rec_armed ? "RECORD ARMED" : "RECORD OFF",
            !fu.rec_armed                                  ? ""
            : eng(ed_slot) == ENG_DRUMS && !syn_st[ed_slot].seq_playing ? "WHITE KEYS: STEPS"
            : syn_st[ed_slot].seq_playing                  ? "PLAY OVER THE SEQ"
                                                           : "KEYS FILL THE STEPS");
    fu.redraw |= RD_ALL;
}

/* ----------------------------------------------------- DRUMS' steps (section 8.6) */
static void drum_changed(void)           /* the edited slot's pattern edited */
{
    drum_publish(ES);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
}

/* a step of a generated track edited: the track takes the steps it plays (FUNCTION RECORD), so the edit is heard over
 * them */
static void drum_take(int tr)
{
    int n = drum_steps(ES), i;
    if (pv(ES, P_DFUNC0 + tr) == DF_RECORD)
        return;
    for (i = 0; i < n; i++)
        drum_put(ES, tr, drum_at(ES, tr, i), syn_drum[tr][i]);
    if (pv(ES, P_DFUNC0 + tr) >= DF_FRAC0)   /* (Appendix V: its Y is no rotation) */
        pset(ES, P_DROT0 + tr, 0);
    pset(ES, P_DFUNC0 + tr, DF_RECORD);
    param_changed(P_DFUNC0 + tr);
}

static void drum_step_set(int tr, int i, int v)   /* step i (as it plays) of track tr */
{
    drum_take(tr);
    drum_put(ES, tr, drum_at(ES, tr, i), v);
    drum_changed();
}

static void drum_turn(int c, int32_t d)
{
    if (c == C_TRACK) {
        fu.dtrack = (uint8_t)(((fu.dtrack + d) % SYN_TRACKS + SYN_TRACKS) % SYN_TRACKS);
        fu.redraw |= RD_ALL;
    } else {                             /* VALUE: OFF, HIT, ACCENT */
        int i = fu.rec_cur % rec_steps();
        drum_step_set(fu.dtrack, i, clampi(syn_drum[fu.dtrack][i] + d, 0, 2));
    }
}

/* key k on the DRUMS slot (Appendix K): the black keys play the drums (and pick the one the pages and the white keys
 * edit), KICK on F#3 .. FRACTAL on A#4; the white keys are that drum's steps 1-16, each press on (a hit) or off.
 * With more than 16 steps (Appendix N): the top F# shows steps 17-32 on the white keys, the top C# or D# steps 1-16
 * again (OCT+ and OCT- do as well). Armed with the transport running, the drums record in real time */
static int key_black(int k) { int m = k % 12; return m == 1 || m == 3 || m == 5 || m == 8 || m == 10; }   /* (0: F) */
static int key_ord(int k)                /* k's place among the keys of its colour, from 0 */
{
    int i, n = 0;
    for (i = 0; i < k; i++)
        n += key_black(i) == key_black(k);
    return n;
}

#define DK_PAGE1 8                       /* the black keys after the drums: C#5 and D#5 show steps 1-16, F#5 17-32 */
#define DK_PAGE2 10
static int drum_page(void) { return fu.dpage && rec_steps() > 16 ? 16 : 0; }   /* the white keys' first step */

static void drum_key(int k, int vel)
{
    int playing = syn_st[ed_slot].seq_playing, n = rec_steps(), tr = key_ord(k);
    if (!key_black(k)) {                 /* a step of the edited drum */
        int i = tr + drum_page();
        if (i < n) {
            fu.rec_cur = (uint8_t)i;
            drum_step_set(fu.dtrack, i, syn_drum[fu.dtrack][i] ? 0 : 1);
        }
        return;
    }
    if (tr >= SYN_TRACKS) {              /* (Appendix N) the step pages */
        if (n <= 16) {
            app_say("STEPS 1-16", "ALL ON THE WHITE KEYS");
            return;
        }
        fu.dpage = tr >= DK_PAGE2;
        fu.redraw |= RD_ALL;
        app_say(fu.dpage ? "STEPS 17-32" : "STEPS 1-16", "ON THE WHITE KEYS");
        return;
    }
    fu.dtrack = (uint8_t)tr;
    fu.redraw |= RD_ALL;
    synth_event(ed_slot, EV_NOTE_ON, SYN_TRACK_GM[tr], vel);
    if (fu.rec_armed && playing) {       /* real time: this step, or the next one late in it */
        int cur = syn_st[ed_slot].seq_step, i = cur < 0 ? 0 : syn_st[ed_slot].seq_pos < REC_LATE ? cur : (cur + 1) % n;
        if (cur >= 0 && i != cur)        /* it sounds now: the next step doesn't play it again */
            synth_event(ed_slot, EV_REC_SKIP, i + SYN_MAX_STEPS * (tr + 1), 0);
        drum_step_set(tr, i, vel > 100 ? 2 : 1);
    }
}

/* (v3) a LEVEL knob (GLO2's four, HOME2's K4): slow turns the level; a quick flick, four detents one way each
 * < 30 ms after the one before (the first of a movement counts), clockwise SOLOs the slot, anticlockwise MUTEs it
 * (again: off), the level put back as it was before the movement */
#define LEV_FAST 4
#define LEV_GAP_MS 150u                  /* a movement begins after this long still */
#define LEV_LOCK_MS 300u                 /* after a SOLO or MUTE the knob does nothing until it rests this long */
static void solo_mute_apply(void)
{
    int s;
    for (s = 0; s < NSLOTS; s++)
        slot_apply(&slot[s]);
    fu.redraw |= RD_ALL;
}
static void lev_turn(int k, int g, int32_t d, int mult)
{
    uint32_t now = plat_ms();
    int x;
    if ((int32_t)(now - fu.lev_lock[k]) < 0) {   /* (the rest of a fast spin) */
        fu.lev_lock[k] = now + LEV_LOCK_MS;
        return;
    }
    if (now - fu.lev_at[k] > LEV_GAP_MS) {   /* a new movement: its first detents start a flick */
        fu.lev_from[k] = (int16_t)pv(&slot[g], P_LEVEL);
        fu.lev_burst[k] = (int8_t)clampi((int)d, -100, 100);
    } else if (mult >= 16 && (fu.lev_burst[k] > 0) == (d > 0) && fu.lev_burst[k]) {
        fu.lev_burst[k] = (int8_t)clampi(fu.lev_burst[k] + (int)d, -100, 100);
    } else {                             /* slower, or turned back: a flick starts again from here */
        fu.lev_from[k] = (int16_t)pv(&slot[g], P_LEVEL);
        fu.lev_burst[k] = (int8_t)clampi((int)d, -100, 100);
    }
    fu.lev_at[k] = now;
    if (fu.lev_burst[k] >= LEV_FAST || fu.lev_burst[k] <= -LEV_FAST) {
        char t[20];
        uint8_t bit = (uint8_t)(1u << g);
        int solo = fu.lev_burst[k] > 0;
        pset(&slot[g], P_LEVEL, fu.lev_from[k]);
        if (solo)
            solo_mask ^= bit;
        else
            mute_mask ^= bit;
        fu.lev_burst[k] = 0;
        fu.lev_lock[k] = now + LEV_LOCK_MS;
        solo_mute_apply();
        __builtin_memcpy(t, "SLOT 1", 7);
        t[5] = (char)('1' + g);
        app_say(t, solo ? (solo_mask & bit ? "SOLO" : "SOLO OFF") : (mute_mask & bit ? "MUTED" : "MUTE OFF"));
        return;
    }
    x = par_step(P_LEVEL, pv(&slot[g], P_LEVEL), d, mult >= 16 ? 4 : mult);
    if (x != pv(&slot[g], P_LEVEL)) {
        pset(&slot[g], P_LEVEL, x);
        slot_apply(&slot[g]);
        slot[g].dirty = 1;
        fu.redraw |= RD_ALL;
    }
}

/* (v3) FX CHAIN: K1 the place (1-4), K2 its effect (each effect in one place at most: the ones in other places are
 * passed over; v3.1: FILTER, the voices' own, in place 1 only), K3 that effect's DRY/WET (its page's MIX), K4 ON */
static const uint8_t FX_ORD[FX_N] = {FX_NONE, FX_FILTER, FX_DIST, FX_COMP, FX_CHORUS, FX_DELAY, FX_REVERB};   /* K2's */
static void fx_turn(int c, int32_t d, int mult)
{
    int id = P_FX1 + fu.fxsel, e = pv(ES, id);
    if (c == C_FXN) {
        fu.fxsel = (uint8_t)clampi(fu.fxsel + d, 0, 3);
        fu.redraw |= RD_ALL;
        return;
    }
    if (c == C_FXE) {
        int n = d < 0 ? -d : d, dir = d < 0 ? -1 : 1, at = 0, k;
        for (k = 0; k < FX_N; k++)
            if (FX_ORD[k] == e)
                at = k;
        while (n-- > 0) {
            for (k = at + dir; k >= 0 && k < FX_N; k += dir) {   /* the next one it may have */
                int f = FX_ORD[k];
                if (f == FX_NONE || ((f != FX_FILTER || fu.fxsel == 0) && !fx_in_chain(ES, f)))
                    break;
            }
            if (k < 0 || k >= FX_N)
                break;
            at = k;
        }
        e = FX_ORD[at];
        if (e != pv(ES, id)) {
            pset(ES, id, e);
            if (e == FX_REVERB && !pv(ES, P_RVSEND))   /* (a reverb put in with its MIX at 0: heard at 25 %) */
                pset(ES, P_RVSEND, 25);
            param_changed(id);
        }
        return;
    }
    if (e == FX_NONE)
        return;
    if (c == C_FXMIX) {
        int m = FX_MIX_ID[e], x;
        if (m < 0)                       /* (the filter: none) */
            return;
        x = par_step(m, pv(ES, m), d, mult);
        if (x != pv(ES, m)) {
            pset(ES, m, x);
            param_changed(m);
        }
    } else {                             /* C_FXON */
        int o = FX_ON_ID[e], x = d > 0;
        if (x != pv(ES, o)) {
            pset(ES, o, x);
            param_changed(o);
        }
    }
}

static void turn(int i, int32_t d, int mult)   /* K1..K4: d detents at speed mult (1, 4 or 16) */
{
    int c = page_ctl(i), v = page_view(fu.page);
    int m16 = mult;
    fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    if (c == C_NONE)
        return;
    if (c == C_SOON) {
        app_say(ctl_name(i), "COMING IN V2");
        return;
    }
    if (IS_SLEV(c)) {                    /* GLO2 SLOTS: a slot's HOME LEVEL, from any slot (Appendix H; v3: HOME2) */
        lev_turn(i, SLEV_OF(c), d, mult);
        return;
    }
    if (IS_FXC(c)) {                     /* (v3) FX CHAIN */
        fx_turn(c, d, mult);
        return;
    }
    if (c == C_SGTOP) {                  /* (v3) SEQ ALL SONGS: scroll */
        fu.sgv_top = (uint8_t)clampi(fu.sgv_top + d, 0, SONG_N - 1);
        fu.redraw |= RD_ALL;
        return;
    }
    if (c == C_GSLOT) {                  /* GLO3 (Appendix K): the slot whose colours K2 and K3 pick */
        fu.gslot = (uint8_t)(((fu.gslot + d) % NSLOTS + NSLOTS) % NSLOTS);
        fu.redraw |= RD_ALL;
        return;
    }
    if (IS_SONG(c)) {                    /* (Appendix T) SEQ SONG */
        song_turn(c, d, mult);
        return;
    }
    if (IS_SL(c)) {                      /* (Appendix T.2) SEQ LIBRARY */
        sl_turn(c, d);
        return;
    }
    if (IS_SCO(c)) {                     /* GLO6 SCOPE (Appendix S): a list each, not wrapping */
        int k = C_SC0 - c, x = clampi(sc_set[k] + d, 0, SC_N[k] - 1);
        if (x != sc_set[k]) {
            sc_set[k] = (uint8_t)x;
            settings_touch();
            fu.redraw |= RD_ALL;
        }
        return;
    }
    if (c == C_COL1 || c == C_COL2) {
        uint8_t *k = &slot_col[fu.gslot][c == C_COL2];
        *k = (uint8_t)(((*k + d) % NCOL + NCOL) % NCOL);
        slot_palette(ed_slot);
        settings_touch();
        fu.redraw |= RD_ALL;
        return;
    }
    if (IS_SV(c)) {                      /* the SAVE page */
        save_turn(c, d);
        return;
    }
    if (IS_MTX(c)) {
        matrix_turn(c, d, mult);
        return;
    }
    if (IS_REC(c)) {
        rec_turn(c, d, mult);
        return;
    }
    if (IS_DRM(c)) {
        drum_turn(c, d);
        return;
    }
    if (c == C_OSC) {
        fu.osel = (uint8_t)(((fu.osel + d) % SYN_OSC + SYN_OSC) % SYN_OSC);
        fu.redraw |= RD_ALL;
        return;
    }
    if (c == C_OMODE) {                  /* (OSC1 has none: it is the mix) */
        if (fu.osel & 3)
            c = P_OMOD[fu.osel & 3];
        else
            return;
    }
    if (c >= 0) {                        /* a parameter */
        int id = ctl_param(c), x = drum_lim(ES, id, par_step(id, pv(ES, id), d, mult));
        if (x != pv(ES, id)) {
            if (id >= P_DFUNC0 && id < P_DFUNC0 + SYN_TRACKS
                && (x >= DF_FRAC0) != (pv(ES, id) >= DF_FRAC0)) {   /* (Appendix V: ROTATE and a fractal's Y share
                                                                       a value: from 0 again) */
                pset(ES, P_DROT0 + id - P_DFUNC0, 0);
            }
            pset(ES, id, x);
            if (id >= P_DFUNC0 && id < P_DFUNC0 + SYN_TRACKS)   /* (and ZOOM or HITS as the new FUNCTION reads it) */
                pset(ES, P_DDENS0 + id - P_DFUNC0, drum_lim(ES, P_DDENS0 + id - P_DFUNC0,
                                                           pv(ES, P_DDENS0 + id - P_DFUNC0)));
            param_changed(id);
            cc_out_param(id, x);
        }
        return;
    }
    if (!w)
        return;
    if (w->func == FR_SKETCH && c != C_FUNC) {   /* ETCHSKETCH: K1 moves the pen across, K2 up and down (drawing), K3
                                                    SMOOTH, K4 shakes the drawing away */
        if (c == C_ZOOM)
            fr_sk_pen(w, d, 0);
        else if (c == C_X)
            fr_sk_pen(w, 0, d);
        else if (c == C_Y)
            fr_sk_smooth(w, d);
        else if (c == C_DETAIL)
            fr_sk_shake(w);
        else if (c == C_MORPH) {         /* (Appendix J) RANDOM: a new drawing each detent; RESET: the sine again */
            if (!rng_state)
                rng_state = 0x2545F491u;
#ifndef PLAT_HOST
            rng_state ^= plat_ticks24();
#endif
            fr_sk_random(w, &rng_state);
        } else if (c == C_MORPH2)
            fr_sk_draw(w, 0);
        else
            return;
        view_changed(v);
        return;
    }
    /* a window (section 6.11): a slow detent is the finest step, a fast spin 16 of them */
    switch (c) {
    case C_ZOOM:                         /* 1/16 octave */
        w->zoom = (int16_t)clampi(w->zoom + d * m16, zoom_lo(v, w->func), fr_zoom_max(w->func));
        break;
    case C_X:                            /* one table sample: 1/1024 of the window */
        w->x += (uint32_t)(int32_t)(d * m16) * x_step(w, is_osc(v) ? win_n(ES, v) : SYN_TABLE);
        break;
    case C_Y:
        if (fr_is2d(w->func))            /* the scanline: 1/1024 of the window's width */
            w->y = f_clamp(w->y + (float)(d * m16) * (4.0f / 1024.0f) *
                                      f_exp2(-(float)w->zoom / (float)FR_ZOOM_PER_OCT), -2.0f, 2.0f);
        else                             /* 1/256 of the window's height */
            w->y = f_clamp(w->y + (float)(d * m16) * (1.0f / 256.0f), -8.0f, 8.0f);
        break;
    case C_FUNC:
        if (v == V_SEQ && eng(ed_slot) != ENG_DRUMS) {   /* the functions, then RECORD: the recorded steps (kept
                                                            while it is not) */
            int n = FR_NWIN + 1, f = pv(ES, P_SSRC) ? FR_NWIN : (int)w->func;
            f = (int)((f + d % n + n) % n);
            pset(ES, P_SSRC, f == FR_NWIN);
            param_changed(P_SSRC);
            if (f == FR_NWIN || f == (int)w->func)
                break;
            sk_leave(v, w);
            fr_defaults(w, f);
            sk_enter(v, w);
        } else {                         /* (an oscillator's: all; an LFO's: not STRING (Appendix J: CHAOS yes, the
                                            synth runs an attractor); ARP's: not the live ones) */
            int lfo = is_lfo(v), n = is_osc(v) ? FR_NFUNC : FR_NWIN + lfo;
            int f = lfo && w->func == FR_CHAOS ? FR_NWIN : (int)w->func;
            f = (int)((f + d % n + n) % n);
            if (lfo && f == FR_NWIN)
                f = FR_CHAOS;
            sk_leave(v, w);
            fr_defaults(w, f);
            sk_enter(v, w);
        }
        break;
    case C_MORPH:                        /* 0.1 % */
        w->morph = (uint16_t)clampi(w->morph + d * m16, 0, FR_MORPH_MAX);
        break;
    case C_MORPH2:
        w->morph2 = (uint16_t)clampi(w->morph2 + d * m16, 0, FR_MORPH_MAX);
        break;
    case C_DETAIL:                       /* a tenth of an octave */
        w->detail = (uint8_t)clampi(w->detail + d * m16, 0, FR_DETAIL_MAX);
        break;
    case C_EDGE:
        w->edge = (uint8_t)((w->edge + (uint32_t)(d % FR_NEDGE + FR_NEDGE)) % FR_NEDGE);
        break;
    }
    view_changed(v);
    cc_out_win(v, c, w);
}

static int is_opage(int p) { return p >= PG_EDIT1 && p <= PG_EDIT6; }   /* the oscillators' pages (SEL) */
static int is_edit(int p) { return p == PG_MIX1 || p == PG_MIX2 || p == PG_MTX; }   /* (long SEL: RANDOMIZE) */
static int win_page(int p)               /* an LFO, ARP or SEQ page: a long SEL edits its window */
{
    return (pgp(p)->view >= V_LFO && pgp(p)->view <= V_SEQ) || pgp(p)->view == V_LFO3;
}

static const page_t *pgp(int p)
{
    int e = eng(ed_slot), own = fu.edit_view == V_OSC;   /* (EDIT1/EDIT2 on another window: as FRACTAL's) */
    if (e == ENG_DRUMS) {
        if (p >= PG_EDIT1 && p <= PG_EDIT4 && (p > PG_EDIT2 || own))
            return &PG_DRM[p - PG_EDIT1];
        if (p == PG_SEQ || p == PG_SEQ_SET)
            return &PG_DRM[4 + p - PG_SEQ];
        if (p == PG_REC)
            return &PG_DRM[6];
    }
    if (page_fx(p) != FX_NONE) {         /* (v3.1) a chain place: its effect's page, titled FX1 .. FX4 */
        static page_t fxp[4];
        int k = p - PG_FX1;
        fxp[k] = FXPG[page_fx(p)];
        fxp[k].title = PG[p].title;
        return &fxp[k];
    }
    return &PG[p];
}

/* the edited slot's engine has page p (section 8.1). FRACTAL (slots 1-3): all. DRUMS: EDIT1 .. EDIT4 (its own; EDIT1
 * and EDIT2 a window's when a long SEL opened them), no MIX, ARP or ENV pages (its SEQ, SEQ SET and REC are its own) */
static int pg_ok(int p)
{
    int e = eng(ed_slot);
    if (p >= PG_FX1 && p <= PG_FX4)      /* (v3.1) a chain place with an effect */
        return page_fx(p) != FX_NONE;
    if (e == ENG_FRACTAL)
        return 1;
    if (is_opage(p))
        return p <= PG_EDIT4 && (p <= PG_EDIT2 || fu.edit_view == V_OSC);
    if (p == PG_MIX1 || p == PG_MIX2)
        return 0;
    if (e == ENG_DRUMS && (p == PG_ARP || p == PG_ARP_SET || p == PG_STRUM || p == PG_ENV1 ||
                           p == PG_ENV2 || p == PG_ENV3))
        return 0;
    return 1;
}

static int ring_step(int p, int32_t d)   /* SELECT: d pages on in the ring, past the ones the engine hasn't */
{
    int dir = d < 0 ? -1 : 1, k;
    int32_t n = d < 0 ? -d : d;
    while (n-- > 0)
        for (k = 0; k < NPAGE; k++) {
            p = (p + dir + NPAGE) % NPAGE;
            if (pg_ok(p))
                break;
        }
    return p;
}

static void go_page(int p)
{
    if (is_opage(p) && (!is_opage(fu.page) || p > PG_EDIT2))   /* reached any way but a long SEL: OSC1 */
        fu.edit_view = V_OSC;
    if (p == PG_GLO3 && fu.page != PG_GLO3)
        fu.gslot = ed_slot;
    if (p == PG_SAVE && fu.page != PG_SAVE)
        sv_init();
    if (p == PG_SEQLIB && fu.page != PG_SEQLIB) {   /* (T.3) opened: SOURCE the slot's own preset's (OWN) */
        fu.sl_place = (uint8_t)((ES->preset - 1) % NPRESETS);
        fu.sl_arm = 0;
    }
    fu.page = (uint8_t)p;
    fu.shown = -1;
    fu.redraw |= RD_ALL;
}

static void group_button(int b)          /* the group's first page; pressed again in the group, its next */
{
    int g, k;
    for (g = 0; g < NGROUP; g++)
        if (GROUP[g].button == b) {
            int p = fu.page, in = p >= GROUP[g].first && p < GROUP[g].first + GROUP[g].n;
            int i = in ? p - GROUP[g].first + 1 : 0;
            for (k = 0; k < GROUP[g].n; k++, i++)   /* (the engine's pages only) */
                if (pg_ok(GROUP[g].first + i % GROUP[g].n)) {
                    go_page(GROUP[g].first + i % GROUP[g].n);
                    return;
                }
            app_say(BTN_NAME[b], "NOT IN THIS ENGINE");
            return;
        }
}

/* SEL (Appendix H): the oscillators' pages, EDIT1 .. EDIT8 in turn (DRUMS: EDIT1 .. EDIT4). A long SEL on an LFO,
 * ARP or SEQ page opens EDIT1/EDIT2 for that page's window instead (SEL then turns between those two) */
static void sel_button(void)
{
    if (fu.edit_view != V_OSC && (fu.page == PG_EDIT1 || fu.page == PG_EDIT2)) {
        fu.page = fu.page == PG_EDIT1 ? PG_EDIT2 : PG_EDIT1;   /* (go_page would go back to OSC1) */
        fu.shown = -1;
        fu.redraw |= RD_ALL;
        return;
    }
    group_button(B_SEL);
}

static void edit_window(void)            /* a long SEL on a window page: EDIT1 for its window */
{
    fu.edit_view = (uint8_t)pgp(fu.page)->view;
    fu.page = PG_EDIT1;
    fu.shown = -1;
    fu.redraw |= RD_ALL;
    app_say("EDIT", view_name(fu.edit_view));
}

static void octave_step(int d)
{
    int o = pv(ES, P_OCT) + d;
    char t[8];
    fu.oct_d = 0;
    fu.oct_at = plat_ms();
    if (o < -3 || o > 3)
        return;
    fu.oct_d = (int8_t)d;                /* (OCT- + OCT+ undoes it: the screensaver) */
    fu.oct_dirty = ES->dirty;            /* (... and its edited mark) */
    pset(ES, P_OCT, o);
    ES->dirty = 1;
    fu.redraw |= RD_ALL;
    if (eng(ed_slot) == ENG_DRUMS)       /* (the drums: OCT+ steps 17-32 on the white keys, OCT- 1-16) */
        fu.dpage = o > 0;
    t_int(t, o);
    if (o > 0) {
        char u[8] = "+";
        t_cat(u, t);
        app_say("OCTAVE", u);
    } else {
        app_say("OCTAVE", t);
    }
}

static void slot_took(int si)            /* a slot's working copy replaced (a song's entry: the ARP keeps its notes) */
{
    slot_apply(&slot[si]);
    fu.rnd_at = fu.drnd_at = 0;
    fu.redraw |= RD_ALL;
}

static void slot_loaded(int si)          /* a slot's working copy replaced: into the engine, the windows again */
{
    slot_took(si);
    synth_event(si, EV_ARP_CLEAR, 0, 0);
    fu.rnd_at = fu.drnd_at = 0;
    fu.redraw |= RD_ALL;
}

static int preset_write(int si, int n)   /* slot si's working copy into its preset n: one bank rewritten */
{
    int b = (n - 1) / PRE_PER_BANK;
    if (bu_held)
        return -1;
    frx_rx_drop();
    slot_to_pre(&slot[si], &pre_tmp);
    bank_read(si, b);
    BK->p[(n - 1) % PRE_PER_BANK] = pre_tmp;
    if (bank_write(si, b) != 0)
        return -1;
    names_from_bank(si, b);
    slot[si].preset = (uint8_t)n;
    slot[si].dirty = 0;
    sq_cur[si] = SQ_OWN;                 /* (Appendix T.2) its sequence is its preset's now */
    settings_save();                     /* (now: a power cut after SAVE keeps the slot on its preset) */
    return 0;
}

static void save_to(int n, const char *name)   /* the edited slot, named name (0: as it is), into preset n */
{
    char t[24] = "SAVED TO ", u[4] = {(char)('0' + n / 10), (char)('0' + n % 10), 0, 0};
    if (name) {                          /* the SAVE page's name, its trailing spaces cut */
        int i, end = 0;
        for (i = 0; i < PRE_NAME && name[i]; i++)
            if (name[i] != ' ')
                end = i + 1;
        for (i = 0; i < end; i++)
            ES->name[i] = name[i];
        ES->name[end] = 0;
        if (!end)
            name_set(ES, "INIT");
    }
    if (preset_write(ed_slot, n) == 0) {
        t_cat(t, u);
        app_say(t, ES->name);
        go_page(PG_HOME);                /* (Appendix O) saved: back to HOME */
    } else {
        app_say("SAVE", bu_held ? "BUSY: BACKUP" : "FAILED");
    }
    fu.redraw |= RD_ALL;
}

static void save(void) { save_to(ES->preset, 0); }   /* quick save (long SAVE): over the slot's own preset */

static void randomize(void)              /* long SEL on the SEL and EDIT pages (section 6.12): the sound; within 3 s: undo */
{
    uint32_t now = plat_ms();
    if (fu.rnd_at && now - fu.rnd_at < UNDO_MS && undo_slot == ed_slot) {
        pre_keep_seq(&pre_undo);
        ES->dirty = undo_dirty;
        slot_loaded(ed_slot);
        app_say("RANDOMIZE", "UNDONE");
        return;
    }
    slot_to_pre(ES, &pre_undo);
    undo_dirty = ES->dirty;
    undo_slot = ed_slot;
    frx_rx_drop();
    pre_tmp = pre_undo;
#ifndef PLAT_HOST
    rng_state ^= plat_ticks24();         /* every press a new sound (the harness: the same draws every run) */
#endif
    if (!rng_state)
        rng_state = 0x2545F491u;
    pre_randomize(&pre_tmp, &rng_state, 1,   /* the sound alone: the ARP, SEQ and REC stay; as strange as the factory's */
                  (clampi(ES->preset, 1, NPRESETS) - 1) * 100 / (NPRESETS - 1));   /* preset there (Appendix N.7) */
    pre_keep_seq(&pre_tmp);
    ES->dirty = 1;
    slot_loaded(ed_slot);
    fu.rnd_at = now ? now : 1;
    app_say("RANDOMIZED", "HOLD SEL: UNDO");
    fu.msg_until = now + UNDO_MS;
}

/* (Appendix S) EUCLID's HITS (P_DDENS0) for h of n steps, as drum_hits shares them out with the sequence's DENSITY;
 * -1: that DENSITY can't give h */
static int drum_euclid_for(const slot_t *sl, int h, int n)
{
    int x = (h * 100 + n / 2) / n - (pv(sl, P_SDENS) - 50), k = clampi(x + pv(sl, P_SDENS) - 50, 0, 100);
    return x >= 0 && x <= 100 && (k * n + 50) / 100 == h ? x : -1;
}

/* (Appendix S) a long SEQ on DRUMS' SEQ pages: a new drum sequence, the same STEPS, RATE, DENSITY and SWING. KICK and
 * SNARE always play steadily, as EUCLID or RECORD: the kick on every beat (4 steps) or on 1 and 3 with a push, the
 * snare on the backbeat (with a ghost note now and then). Each other track is blank (RECORD, no steps) or EUCLID or a
 * fractal with random settings; the hats are seldom blank. Another long SEQ within 3 s: undone */
static void drum_seq_random(void)
{
    static const uint8_t BLANK[SYN_TRACKS] = {0, 0, 50, 15, 55, 60, 50, 50};   /* % blank, by track */
    uint32_t now = plat_ms(), *r = &rng_state;
    int n = drum_steps(ES), tr, i, v;
    if (fu.drnd_at && now - fu.drnd_at < UNDO_MS && undo_slot == ed_slot) {
        pre_keep_seq(&pre_undo);
        ES->dirty = undo_dirty;
        slot_loaded(ed_slot);
        app_say("DRUM SEQUENCE", "UNDONE");
        return;
    }
    slot_to_pre(ES, &pre_undo);
    undo_dirty = ES->dirty;
    undo_slot = ed_slot;
    fu.rnd_at = 0;
#ifndef PLAT_HOST
    rng_state ^= plat_ticks24();
#endif
    if (!rng_state)
        rng_state = 0x2545F491u;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        for (i = 0; i < SYN_MAX_STEPS; i++)
            drum_put(ES, tr, i, 0);
        pset(ES, P_DROT0 + tr, 0);
        pset(ES, P_DFUNC0 + tr, DF_RECORD);
    }
    /* KICK: EUCLID on the beats (if DENSITY lets it), or RECORD: the beats, 1 and 3 with a push, or the beats and
     * the last 16th */
    v = rng_range(r, 0, 3);
    if (v == 0 && n >= 4 && (i = drum_euclid_for(ES, n / 4, n)) >= 0) {
        pset(ES, P_DFUNC0, DF_EUCLID);
        pset(ES, P_DDENS0, i);
    } else {
        for (i = 0; i < n; i++) {
            int b = i % 16;
            if (b % 4 == 0 && (v != 2 || b % 8 == 0))
                drum_put(ES, 0, i, i == 0 ? 2 : 1);
            else if ((v == 2 && b == 10) || (v == 3 && b == 14))
                drum_put(ES, 0, i, 1);
        }
        if (n < 4)
            drum_put(ES, 0, 0, 2);
    }
    /* SNARE: EUCLID an eighth of the steps, 4 on (the backbeat), or RECORD: the backbeat, a ghost now and then */
    v = rng_range(r, 0, 2);
    if (v == 0 && n >= 8 && (i = drum_euclid_for(ES, n / 8, n)) >= 0) {
        pset(ES, P_DFUNC0 + 1, DF_EUCLID);
        pset(ES, P_DDENS0 + 1, i);
        pset(ES, P_DROT0 + 1, 4);
    } else {
        for (i = 0; i < n; i++) {
            int b = i % 16;
            if (b == 4 || b == 12)
                drum_put(ES, 1, i, 2);
            else if (v == 2 && (b == 7 || b == 15) && rng_range(r, 0, 1))
                drum_put(ES, 1, i, 1);
        }
        if (n < 8)
            drum_put(ES, 1, n / 2, 2);
    }
    for (tr = 2; tr < SYN_TRACKS; tr++) {   /* the others */
        int k = rng_range(r, 0, 99);
        if (k < BLANK[tr])
            continue;                    /* (RECORD, no steps) */
        if (rng_range(r, 0, 1)) {        /* EUCLID: 1 in 8 .. 3 in 4 of the steps, anywhere */
            int h = clampi(n * rng_range(r, 12, 75) / 100, 1, n), x = drum_euclid_for(ES, h, n);
            pset(ES, P_DFUNC0 + tr, DF_EUCLID);
            pset(ES, P_DDENS0 + tr, x >= 0 ? x : clampi(h * 100 / n, 0, 100));
            pset(ES, P_DROT0 + tr, rng_range(r, 0, n - 1));
        } else {                         /* a fractal, a random window */
            pset(ES, P_DFUNC0 + tr, DF_FRAC0 + rng_range(r, 0, DF_N - DF_FRAC0 - 1));
            pset(ES, P_DDENS0 + tr, rng_range(r, 0, 100));
            pset(ES, P_DX0 + tr, rng_range(r, 0, 127));
        }
    }
    drum_publish(ES);
    for (v = 0, tr = 2; tr < SYN_TRACKS; tr++)   /* (none of them heard: the closed hat on the offbeats) */
        for (i = 0; i < n; i++)
            v |= syn_drum[tr][i];
    if (!v && n >= 4) {
        for (i = 2; i < n; i += 4)
            drum_put(ES, 3, i, 1);
        pset(ES, P_DFUNC0 + 3, DF_RECORD);
    }
    for (tr = 0; tr < SYN_TRACKS; tr++)
        param_changed(P_DFUNC0 + tr);
    drum_changed();
    fu.drnd_at = now ? now : 1;
    app_say("DRUM SEQUENCE", "HOLD SEQ: UNDO");
    fu.msg_until = now + UNDO_MS;
}

static void preset_turn(int32_t d, uint32_t now)   /* PRESET: the edited slot's next preset, loaded on a pause */
{
    int t;
    if (ES->dirty && !fu.pre_pending && (!fu.warn_until || now >= fu.warn_until)) {
        fu.warn_until = now + WARN_MS;   /* edits would go: say so first, and a turn within WARN_MS goes ahead */
        app_say("UNSAVED", "TURN AGAIN");
        fu.msg_until = fu.warn_until;
        return;
    }
    t = fu.pre_pending ? fu.pre_target : ES->preset;
    fu.pre_target = (uint8_t)((t - 1 + d % NPRESETS + NPRESETS) % NPRESETS + 1);
    fu.pre_pending = 1;
    fu.pre_at = now;
    fu.warn_until = 0;
    fu.msg_until = 0;
    fu.shown = -1;
    fu.redraw |= RD_TOP;
}
