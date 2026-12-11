/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: SysEx (presets to and from a computer, the web editor's protocol: Appendix P, W), then the buttons'
 * presses and long presses, input() (keys, buttons, encoders each frame) and the lights.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ============================================================ SysEx: presets to and from a computer (Appendix P) */
/* Over USB: F0 7D 46 52 cmd body sum F7 (7D: non-commercial; "FR"). sum: the body's bytes added, & 7F. Every number
 * in 7-bit bytes, the lowest first; a preset's bytes packed 7 to 8 (the first byte of each group: their top bits).
 * The computer asks (HELLO, GET, BULK, GLOBALS_GET, NAMES_GET), sets (SET, VIEW, FUNC, ROW, NAME, STEPS: a slot's working
 * copy, as a knob would; LOAD, STORE) or sends a preset (DUMP: preset n of slot s, n 0 the working copy, unsaved);
 * the FM-1 answers (INFO, DUMP, GLOBALS, NAMES, ACK, END) and sends dumps from the SAVE page. docs/PLAN-V2.md
 * Appendix P has the whole of it; web/editor/fractal.js speaks it. */
#define SX_H0 0x7Du
#define SX_H1 0x46u                      /* 'F' */
#define SX_H2 0x52u                      /* 'R' */
#define SX_PROTO 1u
enum { SXC_HELLO = 0x01, SXC_INFO = 0x02, SXC_GET = 0x10, SXC_BULK = 0x11, SXC_GLOBALS_GET = 0x12,
       SXC_NAMES_GET = 0x13, SXC_PERF_GET = 0x14, SXC_DUMP = 0x20, SXC_GLOBALS = 0x22, SXC_NAMES = 0x23, SXC_PERF = 0x24, SXC_SET = 0x30, SXC_VIEW = 0x31,
       SXC_ROW = 0x32, SXC_NAME = 0x33, SXC_STEPS = 0x34, SXC_FUNC = 0x35, SXC_TRANSPORT = 0x36,
       SXC_NOTE = 0x37, SXC_RANDOMIZE = 0x38, SXC_LOAD = 0x40, SXC_STORE = 0x41, SXC_ACK = 0x50,
       SXC_END = 0x51 };
enum { SXE_OK, SXE_FRAME, SXE_ENGINE, SXE_VERSION, SXE_BUSY, SXE_FLASH, SXE_RANGE };
#define SX_ALL 0x7F                      /* BULK's slot: every slot; SET's: a global value */
#define SX_PART ((uint32_t)sizeof(preset_t) / 2u)   /* a dump's two parts: 478 bytes each */
#define SX_PACKED(n) ((n) + ((n) + 6u) / 7u)
#define SX_DUMP_N (9u + SX_PACKED(SX_PART) + 2u)    /* a dump frame: 558 bytes (fm1-base takes 640 between F0 and F7) */
_Static_assert(sizeof(preset_t) % 2u == 0u && SX_DUMP_N <= SX_MAXF, "a dump part fits a frame");
#define sxb fz_scr.sx                    /* a frame being sent (built and sent in one call: the scratch is free) */
static uint32_t frx_n;
static struct {                          /* a preset coming in (two DUMP parts into pre_tmp) */
    uint8_t s, n, got;
    uint32_t at;
} frx_rx;
static struct {                          /* a bulk going out (BULK, the SAVE page's SLOT and ALL): slot s's preset n,
                                            part k, up to slot s1 */
    uint8_t on, s, s1, n, k;
    uint16_t count, total;               /* presets sent; to send */
    uint32_t sess, at;
} frx_tx;
#ifdef PLAT_HOST
static int frx_taken, frx_err = -1;        /* (the harness) dumps taken; the last ACK's status */
#endif
static void saver_stop(uint32_t btn, uint32_t keys);

static void frx_rx_drop(void) { frx_rx.got = 0; }   /* pre_tmp is used for something else */

static uint32_t frx_pack(uint8_t *o, const uint8_t *b, uint32_t n)
{
    uint32_t i, j, k = 0;
    for (i = 0; i < n; i += 7u) {
        uint32_t m = n - i < 7u ? n - i : 7u, hi = 0;
        for (j = 0; j < m; j++)
            hi |= (uint32_t)(b[i + j] >> 7) << j;
        o[k++] = (uint8_t)hi;
        for (j = 0; j < m; j++)
            o[k++] = (uint8_t)(b[i + j] & 0x7Fu);
    }
    return k;
}

static int frx_unpack(uint8_t *o, uint32_t n, const uint8_t *p, uint32_t np)   /* 0: not n bytes packed */
{
    uint32_t i, j, k = 0;
    if (np != SX_PACKED(n))
        return 0;
    for (i = 0; i < n; i += 7u) {
        uint32_t m = n - i < 7u ? n - i : 7u, hi = p[k++];
        for (j = 0; j < m; j++)
            o[i + j] = (uint8_t)(p[k++] | (hi >> j & 1u) << 7);
    }
    return 1;
}

static void frx_start(uint32_t cmd)
{
    sxb[0] = 0xF0u, sxb[1] = SX_H0, sxb[2] = SX_H1, sxb[3] = SX_H2, sxb[4] = (uint8_t)cmd;
    frx_n = 5;
}
static void frx_b(uint32_t v) { sxb[frx_n++] = (uint8_t)(v & 0x7Fu); }
static void frx_14(uint32_t v) { frx_b(v), frx_b(v >> 7); }
static int frx_end(void)                  /* the sum and F7, then out: 0 sent */
{
    uint32_t i, sum = 0;
    for (i = 5; i < frx_n; i++)
        sum += sxb[i];
    sxb[frx_n++] = (uint8_t)(sum & 0x7Fu);
    sxb[frx_n++] = 0xF7u;
    return plat_sysex_send(sxb, frx_n);
}

static void frx_ack(uint32_t cmd, int st, int s, int n)
{
#ifdef PLAT_HOST
    frx_err = st;
#endif
    frx_start(SXC_ACK);
    frx_b(cmd), frx_b((uint32_t)st), frx_b((uint32_t)s), frx_b((uint32_t)n);
    frx_end();
}

static int frx_part(int s, int n, const preset_t *p, int k)   /* part k of preset n of slot s (n 0: a working copy) */
{
    frx_start(SXC_DUMP);
    frx_b((uint32_t)s), frx_b((uint32_t)n), frx_b((uint32_t)k), frx_b(2);
    frx_n += frx_pack(sxb + frx_n, (const uint8_t *)p + SX_PART * (uint32_t)k, SX_PART);
    return frx_end();
}

static int frx_dump_work(int s, const char *name)   /* slot s's working copy (named name: 0 its own), both parts */
{
    preset_t *p = &BK->p[0];             /* (the bank buffer: free between frames) */
    slot_to_pre(&slot[s], p);
    if (name) {
        pre_name(p, name);
        pre_seal(p);
    }
    return frx_part(s, 0, p, 0) || frx_part(s, 0, p, 1) ? -1 : 0;
}

static void frx_bulk(int s0, int s1)      /* every preset of slots s0..s1, as the ring takes them (frx_frame) */
{
    if (frx_tx.on)
        return;
    frx_tx.on = 1;
    frx_tx.s = (uint8_t)s0, frx_tx.s1 = (uint8_t)s1, frx_tx.n = 1, frx_tx.k = 0, frx_tx.count = 0;
    frx_tx.total = (uint16_t)((s1 - s0 + 1) * NPRESETS);
    frx_tx.sess = plat_usb_session();
    frx_tx.at = plat_ms();
    fu.redraw |= RD_MAIN;
}

/* (Appendix W) PERF: the audio load and the worst blocks, for the web editor's log. Body: version 2, ML_N, the
 * uptime (s, 3 bytes), the average and peak load (%), XRUNS and SHED (2 bytes each, 14 bits, saturating), then two
 * records: the last whole second's worst block, and the worst since the start. A record: its load (%, 2 bytes), the
 * main loop's stage (ML_*), the page, voices, note-ons, then chunks (2 bytes each) of table oscillators, fading ones,
 * slow ones, STRING, CHAOS, drum tracks, slot_out and the reverb (a block has 8 chunks), then each stage's hot blocks
 * (over 80 %; 2 bytes each). Version 2 adds the last second's profile: PR_N, then each part's (PR_NAME) average and
 * most in 0.1 % of the block (2 bytes each), then each stage's blocks and their average load (0.1 %; 2 bytes each).
 * Sent from the main loop (ML_SYSEX), never during a bulk */
static struct {
    uint8_t on;                          /* one a second */
    uint32_t sess, seen;                 /* its USB session; worst_sec_n when the last went */
} frx_perf;

static void frx_sat14(uint32_t v) { frx_14(v < 16383u ? v : 16383u); }

static void frx_rec(const worst_t *w)
{
    worst_t c = *w;                      /* (a copy: the render may change it meanwhile) */
    int i;
    frx_sat14((uint32_t)pct(c.load));
    frx_b(c.ml), frx_b(c.page), frx_b(c.b.voices), frx_b(c.b.notes < 127u ? c.b.notes : 127u);
    frx_sat14(c.b.tab), frx_sat14(c.b.fade), frx_sat14(c.b.slow), frx_sat14(c.b.str);
    frx_sat14(c.b.cha), frx_sat14(c.b.drum), frx_sat14(c.b.slots), frx_sat14(c.b.rev);
    for (i = 0; i < ML_N; i++)
        frx_sat14(c.hot[i]);
}

static int frx_perf_send(void)
{
    uint32_t up = plat_ms() / 1000u;
    prof_t pr = prof_last;               /* (a copy: the render may change it meanwhile) */
    int k;
    frx_start(SXC_PERF);
    frx_b(2), frx_b(ML_N);
    frx_b(up), frx_b(up >> 7), frx_b(up >> 14);
    frx_sat14((uint32_t)pct(cpu_avg)), frx_sat14((uint32_t)pct(cpu_peak));
    frx_sat14(plat_xruns()), frx_sat14(syn_info.overloads);
    frx_rec(&worst_sec_last);
    frx_rec(&worst_ever);
    frx_b(PR_N);                         /* (version 2) the profile: each part's average and most, in 0.1 % */
    for (k = 0; k < PR_N; k++) {
        frx_sat14((uint32_t)(pr.avg[k] * 1000.0f + 0.5f));
        frx_sat14((uint32_t)(pr.max[k] * 1000.0f + 0.5f));
    }
    for (k = 0; k < ML_N; k++) {         /* each stage's blocks and their average load (0.1 %) */
        frx_sat14(pr.st_n[k]);
        frx_sat14((uint32_t)(pr.st_avg[k] * 1000.0f + 0.5f));
    }
    return frx_end();
}

static void frx_perf_frame(void)         /* app_frame: a report each new second, while asked for */
{
    if (!frx_perf.on)
        return;
    if (plat_usb_session() != frx_perf.sess || !frx_perf.sess) {   /* (the cable out, or the editor gone) */
        frx_perf.on = 0;
        return;
    }
    if (worst_sec_n == frx_perf.seen || frx_tx.on || plat_sysex_queued() != 0u || plat_sysex_room() == 0u)
        return;
    frx_perf.seen = worst_sec_n;
    if (frx_perf_send())
        frx_perf.on = 0;                 /* (not read: the editor stopped listening) */
}

static void frx_frame(uint32_t now)       /* app_frame: the bulk's next frames, while the ring has room */
{
    int sent = 0;
    if (!frx_tx.on)
        return;
    if (plat_usb_session() != frx_tx.sess || !frx_tx.sess) {
        frx_tx.on = 0;
        app_say("SYSEX", frx_tx.sess ? "STOPPED: CABLE" : "NO COMPUTER");
        return;
    }
    /* one frame a screen frame, once the ring is empty: fm1-base's ring holds 384 bytes, less than a frame (558), so
     * the send waits a few ms for the computer to take the rest (it gives up, -1, after 200 ms of nothing read) */
    while (frx_tx.on && sent < 1 && plat_sysex_queued() == 0u && plat_sysex_room() > 0u) {
        int b = (frx_tx.n - 1) / PRE_PER_BANK;
        bank_read(frx_tx.s, b);
        if (frx_part(frx_tx.s, frx_tx.n, &BK->p[(frx_tx.n - 1) % PRE_PER_BANK], frx_tx.k)) {
            frx_tx.on = 0;
            app_say("SYSEX", "STOPPED: NOT READ");
            return;
        }
        sent++;
        frx_tx.at = now;
        if (++frx_tx.k < 2)
            continue;
        frx_tx.k = 0;
        frx_tx.count++;
        if (++frx_tx.n <= NPRESETS)
            continue;
        frx_tx.n = 1;
        if (++frx_tx.s <= frx_tx.s1)
            continue;
        frx_tx.on = 0;                    /* all out: END, and the count */
        frx_start(SXC_END);
        frx_14(frx_tx.count);
        frx_end();
        {
            char t[16];
            t_int(t, frx_tx.count);
            t_cat(t, " PRESETS");
            app_say("SYSEX SENT", t);
        }
    }
    if (frx_tx.on && now - frx_tx.at > 3000u) {   /* the computer stopped reading */
        frx_tx.on = 0;
        app_say("SYSEX", "STOPPED: NOT READ");
    }
    if (sent)
        fu.redraw |= RD_MAIN;
}

static void frx_save_page(int what)       /* the SAVE page's SYSEX entries: 0 the sound (named as on the page), 1 the
                                            slot's presets, 2 every slot's */
{
    if (!plat_usb_session()) {
        app_say("SYSEX", "NO COMPUTER");
        return;
    }
    if (frx_tx.on) {
        app_say("SYSEX", "BUSY: SENDING");
        return;
    }
    if (what == 0) {
        char nm[PRE_NAME + 1];
        int i, end = 0;
        for (i = 0; i < PRE_NAME_MAX && fu.sv_name[i]; i++)
            if ((nm[i] = fu.sv_name[i]) != ' ')
                end = i + 1;
        nm[end] = 0;
        if (frx_dump_work(ed_slot, end ? nm : "INIT"))
            app_say("SYSEX", "NOT SENT");
        else
            app_say("SYSEX SENT", end ? nm : "INIT");
        return;
    }
    frx_bulk(what == 1 ? ed_slot : 0, what == 1 ? ed_slot : NSLOTS - 1);
}

static int frx_take(int s, int n)         /* the preset in pre_tmp, for slot s: its working copy (n 0) or preset n */
{
    preset_t *p = &pre_tmp;
    int b;
    if (bu_held)
        return SXE_BUSY;
    if (p->magic != PRE_MAGIC)
        return SXE_FRAME;
    pre_upgrade(p);                      /* (v3.1) */
    if (p->version > PRE_VERSION)
        return SXE_VERSION;
    if (!pre_ok(p))
        return p->version == PRE_VERSION ? SXE_FRAME : SXE_VERSION;
    if (pre_engine(p) != eng(s))
        return SXE_ENGINE;
    if (!n) {
        pre_to_slot(p, &slot[s]);
        slot[s].dirty = 1;
        slot_loaded(s);
        if (s == ed_slot)
            fu.pre_pending = 0;
        return SXE_OK;
    }
    b = (n - 1) / PRE_PER_BANK;
    bank_read(s, b);
    BK->p[(n - 1) % PRE_PER_BANK] = *p;
    if (bank_write(s, b) != 0)
        return SXE_FLASH;
    names_from_bank(s, b);
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static int frx_set(int s, int id, int v)  /* a value, as a knob would set it */
{
    if (id < 0 || id >= NPARAM || t_eq(REG[id].page, "OLD") || id == P_ENGINE)
        return SXE_RANGE;
    v = par_clamp(id, v);
    if (REG[id].scope == SC_GLOBAL) {
        if (glob[id] != v) {
            glob[id] = (int16_t)v;
            param_changed_s(ed_slot, id);
        }
        return SXE_OK;
    }
    if (REG[id].scope != SC_PRESET || s >= NSLOTS)   /* (another engine's value: kept, not heard) */
        return SXE_RANGE;
    if (slot[s].val[id] != v) {
        slot[s].val[id] = (int16_t)v;
        param_changed_s(s, id);
    }
    return SXE_OK;
}

static int frx_view(int s, int pw, const fr_view_t *w0)   /* a window, whole (as stored: fr_view_t's 20 bytes) */
{
    fr_view_t w = *w0;
    int v;
    for (v = 0; v < NVIEW && V_PW[v] != pw; v++)
        ;
    if (v == NVIEW || !has_view(s, v) || view_bad(&w) ||
        (!is_osc(v) && w.func >= FR_NWIN && !(is_lfo(v) && w.func == FR_CHAOS)))
        return SXE_RANGE;
    if (w.func != FR_SKETCH && w.zoom < zoom_lo(v, w.func))
        w.zoom = (int16_t)zoom_lo(v, w.func);
    slot[s].view[v] = w;
    slot[s].dirty = 1;
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static int frx_func(int s, int pw, int f)   /* a window's function, with its own defaults (as K1 on its page) */
{
    int v;
    fr_view_t *w;
    for (v = 0; v < NVIEW && V_PW[v] != pw; v++)
        ;
    if (v == NVIEW || !has_view(s, v) || f >= FR_NFUNC || (!is_osc(v) && f >= FR_NWIN && !(is_lfo(v) && f == FR_CHAOS)))
        return SXE_RANGE;
    w = &slot[s].view[v];
    if (s == ed_slot)                    /* (the kept drawings are the edited slot's: Appendix J) */
        sk_leave(v, w);
    fr_defaults(w, f);
    if (s == ed_slot)
        sk_enter(v, w);
    if (v == V_SEQ && pv(&slot[s], P_SSRC)) {   /* (the SEQ: a function, not RECORD) */
        slot[s].val[P_SSRC] = 0;
        param_changed_s(s, P_SSRC);
    }
    slot[s].dirty = 1;
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static int frx_row(int s, int i, int src, int dst, int depth)
{
    pre_row_t *r = &slot[s].mtx[i];
    if (i >= PRE_ROWS || src >= NMS || dst >= NPARAM || depth < -100 ||
        depth > 100)
        return SXE_RANGE;
    r->src = (uint8_t)src;
    r->dst_lo = (uint8_t)(dst & 0xFF);
    r->dst_hi = (uint8_t)(dst >> 8);
    r->depth = (int8_t)depth;
    slot_apply(&slot[s]);
    slot[s].dirty = 1;
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static void frx_name(int s, const uint8_t *c)   /* 16 letters (others: spaces), trailing spaces cut; none: INIT */
{
    char nm[PRE_NAME + 1];
    int i, k, end = 0;
    for (i = 0; i < PRE_NAME_MAX; i++) {
        nm[i] = ' ';
        for (k = 0; k < NSV_CHARS; k++)
            if (SV_CHARS[k] == (char)c[i])
                nm[i] = (char)c[i];
        if (nm[i] != ' ')
            end = i + 1;
    }
    nm[end] = 0;
    name_set(&slot[s], end ? nm : "INIT");
    slot[s].dirty = 1;
    fu.redraw |= RD_ALL;
}

static void frx_info(void)
{
    int s;
    frx_start(SXC_INFO);
    frx_b(SX_PROTO);
    frx_14(PRE_VERSION), frx_14(NPARAM), frx_14((uint32_t)sizeof(preset_t));
    frx_b(NSLOTS), frx_b(NPRESETS), frx_b(ed_slot);
    for (s = 0; s < NSLOTS; s++)
        frx_b((uint32_t)eng(s)), frx_b(slot[s].preset), frx_b(slot[s].dirty);
    {                                    /* (Appendix Q, after: an older reader stops before it) the sequences
                                            playing, a bit a slot */
        uint32_t m = 0;
        for (s = 0; s < NSLOTS; s++)
            m |= (uint32_t)(syn_st[s].seq_playing != 0) << s;
        frx_b(m);
    }
    frx_end();
}

static int frx_transport(int s, int op)   /* (Appendix Q) 0 stop, 1 play slot s's sequence (as PLAY on it); 2 every
                                            slot's from step 1 together, 3 every slot's stopped (GLO + PLAY) */
{
    if (op >= 2 && op <= 3) {
        seq_all(op == 2);
        return SXE_OK;
    }
    if (s >= NSLOTS || op > 1)
        return SXE_RANGE;
    if (op != (syn_st[s].seq_playing != 0))
        synth_event(s, op ? EV_SEQ_PLAY : EV_SEQ_STOP, 0, 0);
    return SXE_OK;
}

static int frx_randomize(int s, int undo)   /* (Appendix Q) RANDOMIZE on slot s, as a long SEL there (the slot becomes
                                              the edited one); undo: the last draw undone, within 3 s */
{
    uint32_t now = plat_ms();
    int can_undo = fu.rnd_at && now - fu.rnd_at < UNDO_MS && undo_slot == s;
    if (s >= NSLOTS || (undo && !can_undo))
        return SXE_RANGE;
    if (s != ed_slot)
        slot_edit(s);
    if (!undo)
        fu.rnd_at = 0;                   /* (a draw, never the undo a second long SEL would be) */
    randomize();
    fu.redraw |= RD_ALL;
    return SXE_OK;
}

static uint8_t frx_qn[128], frx_qs[128];  /* (Appendix Q) each note the computer holds: as played (KEY LOCK), its slot */
static int frx_note(int s, int note, int vel)   /* a note from the computer's keyboard, as a key on slot s plays it
                                                  (KEY LOCK snaps it; a DRUMS slot takes the drums' MIDI notes);
                                                  velocity 0: its note off */
{
    if (note > 127)
        return SXE_RANGE;
    if (!vel) {
        synth_event(frx_qs[note], EV_NOTE_OFF, frx_qn[note], 0);
        return SXE_OK;
    }
    if (s >= NSLOTS)
        return SXE_RANGE;
    frx_qs[note] = (uint8_t)s;
    frx_qn[note] = (uint8_t)note;
    if (eng(s) != ENG_DRUMS && pv(&slot[s], P_KLOCK))
        frx_qn[note] = (uint8_t)clampi(scale_quantize(scale_eff(&slot[s]), pv(&slot[s], P_ROOT), note), 0, 127);
    synth_event(s, EV_NOTE_ON, frx_qn[note], vel);
    fu.active_at = plat_ms();
    return SXE_OK;
}

static void frx_globals(void)             /* every global value: ID and value */
{
    int i, n = 0;
    for (i = 0; i < NPARAM; i++)
        n += REG[i].scope == SC_GLOBAL;
    frx_start(SXC_GLOBALS);
    frx_b((uint32_t)n);
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_GLOBAL) {
            uint32_t v = (uint32_t)(uint16_t)glob[i];
            frx_14((uint32_t)i), frx_b(v), frx_b(v >> 7), frx_b(v >> 14);
        }
    frx_end();
}

static void frx_names(int s)              /* slot s's 32 names, 16 letters each (spaces after) */
{
    int n, i;
    frx_start(SXC_NAMES);
    frx_b((uint32_t)s);
    for (n = 0; n < NPRESETS; n++) {
        const char *m = pre_names[s * NPRESETS + n];
        int end = 0;
        for (i = 0; i < PRE_NAME_MAX; i++) {
            end |= !m[i];
            frx_b(end ? ' ' : (uint32_t)m[i]);
        }
    }
    frx_end();
}

int app_sysex(const uint8_t *p, uint32_t n)   /* a frame from the computer (main loop): the bytes between F0 and F7 */
{
    const uint8_t *d = p + 4;
    uint32_t len = n - 4u, i, sum = 0, cmd;
    int s, k;
    if (n < 5u || p[0] != SX_H0 || p[1] != SX_H1 || p[2] != SX_H2)
        return 0;
    cmd = p[3];
    for (i = 0; i + 1u < len; i++)
        sum += d[i];
    if ((sum & 0x7Fu) != d[len - 1u]) {
        frx_ack(cmd, SXE_FRAME, 0, 0);
        return 1;
    }
    len--;                               /* (the body, its sum off) */
    if (saver_is_on())                   /* (the computer is someone at the FM-1) */
        saver_stop(0, 0);
    fu.active_at = plat_ms();
    s = len ? d[0] : 0;
    switch (cmd) {
    case SXC_HELLO:
        frx_info();
        break;
    case SXC_GLOBALS_GET:
        frx_globals();
        break;
    case SXC_NAMES_GET:
        if (len == 1u && s < NSLOTS)
            frx_names(s);
        break;
    case SXC_PERF_GET:                   /* (Appendix W) 0: stop, 1: one report now, 2: one a second */
        if (len != 1u || s > 2) {
            frx_ack(cmd, SXE_RANGE, s, 0);
            break;
        }
        frx_perf.on = (uint8_t)(s == 2);
        frx_perf.sess = plat_usb_session();
        frx_perf.seen = worst_sec_n;
        if (s == 1)
            frx_perf_send();
        else
            frx_ack(cmd, SXE_OK, s, 0);
        break;
    case SXC_GET:
        if (len != 2u || s >= NSLOTS || d[1] > NPRESETS) {
            frx_ack(cmd, SXE_RANGE, s, 0);
        } else if (!d[1]) {
            frx_dump_work(s, 0);
        } else {
            bank_read(s, (d[1] - 1) / PRE_PER_BANK);
            frx_part(s, d[1], &BK->p[(d[1] - 1) % PRE_PER_BANK], 0);
            frx_part(s, d[1], &BK->p[(d[1] - 1) % PRE_PER_BANK], 1);
        }
        break;
    case SXC_BULK:
        if (len != 1u || (s >= NSLOTS && s != SX_ALL))
            frx_ack(cmd, SXE_RANGE, s, 0);
        else if (frx_tx.on || !plat_usb_session())
            frx_ack(cmd, SXE_BUSY, s, 0);
        else
            frx_bulk(s == SX_ALL ? 0 : s, s == SX_ALL ? NSLOTS - 1 : s);
        break;
    case SXC_DUMP: {
        uint32_t now = plat_ms();
        int m = len > 1u ? d[1] : 0;
        k = len > 2u ? d[2] : 0;
        if (len < 4u || s >= NSLOTS || m > NPRESETS || k > 1 || d[3] != 2u ||
            !frx_unpack((uint8_t *)&pre_tmp + SX_PART * (uint32_t)k, SX_PART, d + 4, len - 4u)) {
            frx_rx.got = 0;
            frx_ack(cmd, SXE_FRAME, s, m);
            break;
        }
        if (k == 0 || frx_rx.s != s || frx_rx.n != m || now - frx_rx.at > 2000u)
            frx_rx.got = 0;
        frx_rx.s = (uint8_t)s, frx_rx.n = (uint8_t)m, frx_rx.at = now;
        frx_rx.got |= (uint8_t)(1u << k);
        if (frx_rx.got == 3u) {
            int st;
            frx_rx.got = 0;
            st = frx_take(s, m);
#ifdef PLAT_HOST
            frx_taken += st == SXE_OK;
#endif
            frx_ack(cmd, st, s, m);
        }
        break;
    }
    case SXC_SET: {
        uint32_t v = len == 6u ? (uint32_t)d[3] | (uint32_t)d[4] << 7 | (uint32_t)d[5] << 14 : 0;
        k = len == 6u ? frx_set(s, d[1] | d[2] << 7, (int16_t)(uint16_t)v) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, 0);
        break;
    }
    case SXC_VIEW: {
        fr_view_t w;
        k = len == 2u + SX_PACKED(sizeof w) && s < NSLOTS && frx_unpack((uint8_t *)&w, sizeof w, d + 2, len - 2u)
                ? frx_view(s, d[1], &w) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, d[1]);
        break;
    }
    case SXC_ROW:                        /* s, row, source, destination (14 bits), depth + 100 (14 bits) */
        k = len == 7u && s < NSLOTS ? frx_row(s, d[1], d[2], d[3] | d[4] << 7, (d[5] | d[6] << 7) - 100) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, 0);
        break;
    case SXC_FUNC:
        k = len == 3u && s < NSLOTS ? frx_func(s, d[1], d[2]) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, d[1]);
        break;
    case SXC_TRANSPORT:                  /* (Appendix Q) slot, op */
        k = len == 2u ? frx_transport(s, d[1]) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, d[1]);
        break;
    case SXC_RANDOMIZE:                  /* (Appendix Q) slot, 0 draw or 1 undo; ACK either way */
        k = len == 2u ? frx_randomize(s, d[1]) : SXE_FRAME;
        frx_ack(cmd, k, s, d[1]);
        break;
    case SXC_NOTE:                       /* (Appendix Q) slot, note, velocity (0: off) */
        k = len == 3u ? frx_note(s, d[1], d[2]) : SXE_FRAME;
        if (k)
            frx_ack(cmd, k, s, d[1]);
        break;
    case SXC_NAME:
        if (len == 1u + PRE_NAME_MAX && s < NSLOTS)
            frx_name(s, d + 1);
        else
            frx_ack(cmd, SXE_FRAME, s, 0);
        break;
    case SXC_STEPS:
        if (len == 1u + SX_PACKED(sizeof slot[0].rec) && s < NSLOTS &&
            frx_unpack((uint8_t *)slot[s].rec, sizeof slot[0].rec, d + 1, len - 1u)) {
            if (eng(s) == ENG_DRUMS)
                drum_publish(&slot[s]);
            else
                rec_publish(&slot[s]);
            slot[s].vdirty[V_SEQ] = 1;
            slot[s].dirty = 1;
            fu.redraw |= RD_ALL;
        } else {
            frx_ack(cmd, SXE_FRAME, s, 0);
        }
        break;
    case SXC_LOAD:
        if (len != 2u || s >= NSLOTS || d[1] < 1u || d[1] > NPRESETS) {
            frx_ack(cmd, SXE_RANGE, s, 0);
            break;
        }
        slot_from_preset(s, d[1]);
        slot_loaded(s);
        settings_touch();
        if (s == ed_slot)
            fu.pre_pending = 0;
        frx_ack(cmd, SXE_OK, s, d[1]);
        break;
    case SXC_STORE:
        if (len != 2u || s >= NSLOTS || d[1] < 1u || d[1] > NPRESETS)
            frx_ack(cmd, SXE_RANGE, s, 0);
        else
            frx_ack(cmd, preset_write(s, d[1]) ? (bu_held ? SXE_BUSY : SXE_FLASH) : SXE_OK, s, d[1]);
        fu.redraw |= RD_ALL;
        break;
    default:
        frx_ack(cmd, SXE_RANGE, s, 0);
        break;
    }
    return 1;
}

/* (Appendix M) tap tempo: SEQ on GLO1 and GLO5. The tempo from up to four intervals; a gap over 2 s starts again */
static void tap(uint32_t t)
{
    char u[16];
    int i, bpm;
    uint32_t avg;
    if (glob[P_MCLK] == CLK_FOLLOW) {
        app_say("TAP", "CLOCK FOLLOWED");
        return;
    }
    if (fu.tap_n && t - fu.tap_t[fu.tap_n - 1] > 2000u)
        fu.tap_n = 0;
    if (fu.tap_n == 5) {
        for (i = 0; i < 4; i++)
            fu.tap_t[i] = fu.tap_t[i + 1];
        fu.tap_n = 4;
    }
    fu.tap_t[fu.tap_n++] = t;
    if (fu.tap_n < 2) {
        app_say("TAP", "AGAIN");
        return;
    }
    avg = (fu.tap_t[fu.tap_n - 1] - fu.tap_t[0]) / (uint32_t)(fu.tap_n - 1);
    bpm = avg ? (int)((60000u + avg / 2u) / avg) : glob[P_TEMPO];
    glob[P_TEMPO] = (int16_t)clampi(bpm, REG[P_TEMPO].lo, REG[P_TEMPO].hi);
    param_changed(P_TEMPO);
    t_int(u, glob[P_TEMPO]);
    t_cat(u, " BPM");
    app_say("TAP TEMPO", u);
}

static void long_press(int b)
{
    int s, p = fu.page;
    switch (b) {
    case B_PLAY:
        play_all();
        break;
    case B_HOME:                         /* (Appendix I) keys held: the edited slot's LATCH on, so they stay; none
                                            held: every slot's LATCH off, its notes off, the transport stopped */
        if (fu.keys) {
            if (eng(ed_slot) == ENG_DRUMS) {
                app_say("LATCH", "NOT ON DRUMS");
            } else {
                if (!pv(ES, P_LATCH)) {
                    pset(ES, P_LATCH, 1);
                    param_changed(P_LATCH);
                }
                app_say("LATCH", "ON");
            }
            break;
        }
        for (s = 0; s < NSLOTS; s++) {
            if (eng(s) != ENG_DRUMS && pv(&slot[s], P_LATCH)) {
                pset(&slot[s], P_LATCH, 0);
                slot_apply(&slot[s]);
                slot[s].dirty = 1;
            }
            synth_event(s, EV_ALL_OFF, 0, 0);
            synth_event(s, EV_SEQ_STOP, 0, 0);
        }
        fu.redraw |= RD_ALL;
        app_say("LATCH OFF", "ALL NOTES OFF");
        break;
    case B_SAVE: save(); break;          /* quick save */
    case B_ARP: toggle(P_ARP_ON); break;
    case B_REC:                          /* (Appendix T: on SEQ SONG, the entry goes) */
        if (p == PG_SONG)
            song_del();
        else
            rec_clear();
        break;
    case B_FX:                           /* (v3.1) an FX page's effect; FX CHAIN: the place's; elsewhere every
                                            effect in the chain, all on or all off */
        if (page_fx(p) != FX_NONE)
            toggle(FX_ON_ID[page_fx(p)]);
        else if (p == PG_FXCH && pv(ES, P_FX1 + fu.fxsel) != FX_NONE)
            toggle(FX_ON_ID[pv(ES, P_FX1 + fu.fxsel) % FX_N]);
        else {
            int k, on = 1;
            for (k = 0; k < 4; k++)
                if (fx_on(ES, pv(ES, P_FX1 + k)))
                    on = 0;
            for (k = 0; k < 4; k++)
                if (pv(ES, P_FX1 + k) != FX_NONE)
                    pset(ES, FX_ON_ID[pv(ES, P_FX1 + k) % FX_N], on);
            param_changed(P_FLT_ON);
            app_say("ALL FX", on ? "ON" : "OFF");
        }
        break;
    case B_EDIT: toggle(P_MTX_ON); break;   /* (Appendix H: the matrix is EDIT's) */
    case B_GLO:                          /* (Appendix J) the edited slot's SCALE and KEY LOCK, both on or both off */
        if (eng(ed_slot) == ENG_DRUMS) {
            app_say("SCALE", "NOT ON DRUMS");
        } else {
            int on = !(pv(ES, P_SCALE_ON) && pv(ES, P_KLOCK));
            pset(ES, P_SCALE_ON, on);
            pset(ES, P_KLOCK, on);
            param_changed(P_SCALE_ON);
            param_changed(P_KLOCK);
            app_say("SCALE + KEY LOCK", on ? "ON" : "OFF");
        }
        break;
    case B_SEQ:                          /* (Appendix S: only on DRUMS' SEQ pages, has_long; T.2: SEQ SONG and SEQ
                                            LIBRARY) */
        if (p == PG_SONG || p == PG_SEQLIB)   /* (T.3: SEQ LIBRARY's too) */
            song_toggle();
        else
            drum_seq_random();
        break;
    case B_SEL:                          /* (only on the SEL, EDIT and window pages, and SEQ SONG: has_long) */
        if (p == PG_SONG)                /* (Appendix T.2) the entry copied */
            song_ins();
        else if (win_page(p))
            edit_window();
        else
            randomize();
        break;
    }
}

static void short_press(int b)           /* at the release (PLAY and OCT: at the press, below) */
{
    switch (b) {
    case B_SAVE:                         /* on the SAVE page: write, to its SLOT with its name */
        if (fu.page == PG_SAVE && fu.sv_slot > NPRESETS)   /* (Appendix P) SYSEX out */
            frx_save_page(fu.sv_slot - NPRESETS - 1);
        else if (fu.page == PG_SEQLIB)   /* (Appendix T.2) the sequence into the library */
            sl_store();
        else if (fu.page == PG_SAVE)
            save_to(fu.sv_slot, fu.sv_name);
        else
            go_page(PG_SAVE);
        break;
    case B_REC: rec_arm(); break;
    case B_SEL: sel_button(); break;
    case B_SEQ:                          /* (Appendix M) on the pages that show TEMPO: a tap */
        if (fu.page == PG_GLO1 || fu.page == PG_GLO5)
            tap(fu.down_at[B_SEQ]);
        else
            group_button(b);
        break;
    default: group_button(b); break;
    }
}

static int acts_on_press(int b) { return b == B_PLAY || b == B_OCTDN || b == B_OCTUP; }
static int has_long(int b)
{
    if (b == B_PLAY)                     /* (Appendix L) acts at the press, and held: every sequence from step 1 */
        return 1;
    if (b == B_SEQ)                      /* (Appendix S) on DRUMS' SEQ pages: a new drum sequence; (Appendix T) on
                                            SEQ SONG: an entry more */
        return fu.page == PG_SONG || fu.page == PG_SEQLIB ||
               (eng(ed_slot) == ENG_DRUMS && (fu.page == PG_SEQ || fu.page == PG_SEQ_SET));
    return !acts_on_press(b) && b != B_ENV && b != B_LFO &&   /* (Appendix H: SEQ had no long press; N.5: nor ENV
                                                                 and LFO, always on) */
           (b != B_SEL || is_opage(fu.page) || is_edit(fu.page) || win_page(fu.page) || fu.page == PG_SONG);
}

static void press_now(int b)
{
    if (b == B_PLAY) {
        int o;
        fu.play_mask = 0;
        for (o = 0; o < NSLOTS; o++)
            if (syn_st[o].seq_playing)
                fu.play_mask |= (uint8_t)(1u << o);
        transport();
    } else
        octave_step(b == B_OCTUP ? 1 : -1);
}

static int enc_speed(int k, int32_t d, uint32_t now)   /* 16 for detents < 30 ms apart, 4 for < 70 ms, else 1 */
{
    uint32_t n = (uint32_t)(d < 0 ? -d : d), since = now - fu.enc_at[k], frame = now - fu.last_input, iv;
    /* one detent: the time since the last one. Several in one read: they came since the last read */
    iv = (n > 1u && frame < since ? frame : since) / n;
    fu.enc_at[k] = now;
    return iv < 30u ? 16 : iv < 70u ? 4 : 1;
}

static void factory_remake(void);
static void randomize_all(void);

static void input(void)
{
    uint32_t btn = plat_buttons(), keys, k, now = plat_ms();
    touch_poll();
    keys = touch_keys();
    if (keys != fu.keys || btn != fu.btn)   /* (the screensaver's timer) */
        fu.active_at = now;
    if (fu.rndall && (keys & ~fu.keys)) {   /* (Appendix N.5) a key: no (that key plays nothing, to its release) */
        fu.rndall = 0;
        fu.key_eat |= keys & ~fu.keys;
        fu.redraw |= RD_ALL;
        app_say("PRESETS KEPT", "");
    }
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if (fu.key_eat & bit) {          /* (the answer's key) */
            if (!(keys & bit))
                fu.key_eat &= ~bit;
            continue;
        }
        if ((keys & bit) && !(fu.keys & bit) && eng(ed_slot) == ENG_DRUMS) {
            fu.key_note[k] = SYN_TRACK_GM[0];
            fu.key_slot[k] = ed_slot;
            drum_key((int)k, touch_vel(k));
        } else if ((keys & bit) && !(fu.keys & bit)) {
            int note = 53 + (int)k + 12 * pv(ES, P_OCT);
            if (pv(ES, P_KLOCK) && !scale_has(scale_eff(ES), pv(ES, P_ROOT), note)) {
                fu.key_note[k] = KEY_MUTED;      /* (v3) KEY LOCK: a key out of the key plays nothing */
                fu.key_slot[k] = ed_slot;
                continue;
            }
            note = note < 0 ? 0 : note > 127 ? 127 : note;
            fu.key_note[k] = (uint8_t)note;
            fu.key_slot[k] = ed_slot;
            synth_event(ed_slot, EV_NOTE_ON, note, touch_vel(k));
            if (fu.rec_armed)
                rec_key((int)k, note, touch_vel(k));
        } else if (!(keys & bit) && (fu.keys & bit)) {
            if (fu.key_note[k] == KEY_MUTED)     /* (v3) a key KEY LOCK muted */
                continue;
            synth_event(fu.key_slot[k], EV_NOTE_OFF, fu.key_note[k], 0);
            if (fu.rec_armed && eng(fu.key_slot[k]) != ENG_DRUMS)
                rec_release((int)k);
        }
    }
    {                                    /* the pressure: the hardest-pressed held key (the matrix's PRESS) */
        uint32_t pr = 0, p;
        for (k = 0; k < NKEYS; k++)
            if (keys >> k & 1u && (p = touch_pressure(k)) > pr)
                pr = p;
        if (pr != fu.press && synth_event(ed_slot, EV_PRESS, (int32_t)pr, 0))
            fu.press = (uint8_t)pr;
    }
    for (k = 0; k < NB; k++) {
        uint32_t on = btn >> k & 1u, was = fu.btn >> k & 1u;
        if (fu.rndall && on && !was) {   /* (Appendix N.5) the question: PLAY randomizes, any other button leaves */
            fu.rndall = 0;
            fu.long_done[k] = 1;         /* (nothing at its release) */
            if (k == B_PLAY)
                randomize_all();
            else
                app_say("PRESETS KEPT", "");
            fu.redraw |= RD_ALL;
            continue;
        }
        if (fu.remake && on && !was) {   /* the question: SAVE remakes, any other button leaves */
            fu.remake = 0;
            fu.long_done[k] = 1;         /* (nothing at its release) */
            if (k == B_SAVE)
                factory_remake();
            else
                app_say("PRESETS KEPT", "");
            fu.redraw |= RD_ALL;
            continue;
        }
        if (on && !was) {
            fu.down_at[k] = now;
            fu.long_done[k] = 0;
            if ((k == B_ENV || k == B_GLO) && (btn >> (k == B_ENV ? B_GLO : B_ENV) & 1u)) {
                fu.long_done[B_ENV] = fu.long_done[B_GLO] = 1;   /* (Appendix N.5) ENV + GLO: the question */
                fu.rndall = 1;
                fu.redraw |= RD_ALL;
                app_say("RANDOMIZE ALL PRESETS?", "PLAY: YES");
            } else if (k == B_PLAY && (btn >> B_GLO & 1u)) {
                fu.long_done[B_GLO] = fu.long_done[B_PLAY] = 1;   /* (Appendix Q) GLO + PLAY: every slot */
                glo_play();
            } else if ((k == B_OCTDN || k == B_OCTUP) && (btn >> (k == B_OCTDN ? B_OCTUP : B_OCTDN) & 1u)) {
                if (!saver_is_on()) {    /* (Appendix M) OCT- and OCT+ together: the screensaver, the octave kept */
                    if (fu.oct_d && now - fu.oct_at < 2000u) {
                        pset(ES, P_OCT, pv(ES, P_OCT) - fu.oct_d);
                        ES->dirty = fu.oct_dirty;
                        slot_apply(ES);
                        fu.redraw |= RD_ALL;
                    }
                    fu.oct_d = 0;
                    saver_start(now);
                }
            } else if (acts_on_press((int)k))
                press_now((int)k);
        } else if (on && was) {
            if (has_long((int)k) && !fu.long_done[k] && now - fu.down_at[k] >= LONG_MS) {
                fu.long_done[k] = 1;
                long_press((int)k);
            }
        } else if (!on && was && !acts_on_press((int)k) && !fu.long_done[k]) {
            short_press((int)k);
        }
    }
    for (k = 0; k < NE; k++) {
        int32_t d = plat_enc((int)k);
        int mult;
        if (!d)
            continue;
        fu.active_at = now;
        mult = enc_speed((int)k, d, now);
        if (k == EN_SELECT) {            /* the ring, one page a detent */
            go_page(ring_step(fu.page, d));
        } else if (k == EN_ALGO) {       /* the edited slot: its engine, colour, pages and destinations */
            slot_edit((ed_slot + (d % NSLOTS) + NSLOTS) % NSLOTS);
        } else if (k == EN_PRESET) {
            preset_turn(d, now);
        } else {
            int i = (int)(k - EN_K1);
            uint32_t said = fu.msg_until;
            turn(i, d, mult);
            fu.turned_at[i] = now;
            if (page_ctl(i) != C_SOON && fu.msg_until == said) {   /* (a message the turn gave stays) */
                fu.shown = (int8_t)i;
                fu.shown_until = now + SHOW_MS;
                fu.msg_until = 0;
            }
            fu.redraw |= RD_TOP | RD_FOOT;
        }
    }
    fu.keys = keys;
    fu.btn = btn;
    fu.last_input = now;
}

void app_input_only(void) { input(); }

static void lights(void)
{
    uint32_t b = pgp(fu.page)->button == B_REC ? 0 : 1u << pgp(fu.page)->button, dim = 0, keys = fu.keys, mid = 0, k;
    uint32_t dkeys = 0;
    int s;
    if (fu.rec_armed)                    /* REC: lit while record is armed, and only then (not for its page) */
        b |= 1u << B_REC;
    if (syn_st[ed_slot].seq_playing)     /* PLAY: green while the transport runs */
        b |= LED_PLAY_GREEN;
    if (ES->dirty)
        b |= 1u << B_SAVE;
    /* dim: the buttons whose function is on in the edited slot */
    if (pv(ES, P_ARP_ON))
        dim |= 1u << B_ARP;
    if (syn_st[ed_slot].seq_playing)     /* (Appendix H: the sequence is PLAY's) */
        dim |= 1u << B_SEQ;
    if (fx_live(ES, FX_FILTER) || fx_live(ES, FX_DIST) || fx_live(ES, FX_COMP) || fx_live(ES, FX_CHORUS) ||
        fx_live(ES, FX_DELAY) || fx_live(ES, FX_REVERB))   /* (v3: an effect in the FX CHAIN and ON) */
        dim |= 1u << B_FX;
    if (pv(ES, P_MTX_ON))
        dim |= 1u << B_EDIT;
    if (row_uses(ES, MS_LFO1) || row_uses(ES, MS_LFO2) || row_uses(ES, MS_LFO3))
        dim |= 1u << B_LFO;              /* (Appendix N.5: an LFO a row reads) */
    if (pv(ES, P_SCALE_ON) && eng(ed_slot) != ENG_DRUMS)
        dim |= 1u << B_GLO;
    if (row_uses(ES, MS_ENV2) || row_uses(ES, MS_ENV3))
        dim |= 1u << B_ENV;              /* (an envelope a row reads) */
    if (eng(ed_slot) == ENG_DRUMS) {     /* DRUMS (Appendix K): the white keys the edited drum's steps (lit an accent,
                                            half a hit, the playhead lit); the black keys the drums, lit as they
                                            sound, the edited one half */
        int n = rec_steps(), page = drum_page(), cur = syn_st[ed_slot].seq_step;
        keys = 0;
        for (k = 0; k < NKEYS; k++) {
            int i = key_ord((int)k);
            if (!key_black((int)k)) {
                i += page;
                if (i >= n)
                    continue;
                if (syn_drum[fu.dtrack][i] == 2 || (syn_st[ed_slot].seq_playing && cur == i))
                    keys |= 1u << k;
                else if (syn_drum[fu.dtrack][i] == 1)
                    mid |= 1u << k;
            } else if (i < SYN_TRACKS) {
                if (syn_dst.lvl[i] > 0.05f || (fu.keys >> k & 1u))
                    keys |= 1u << k;
                else if (i == fu.dtrack)
                    mid |= 1u << k;
            } else if (n > 16 && i <= DK_PAGE2) {   /* (Appendix N) the step pages' keys: the one shown lit, half */
                if ((i >= DK_PAGE2) == (page == 16))
                    mid |= 1u << k;
            }
        }
        plat_lights(b, keys, dim, 0, 1);
        plat_lights_mid(0, mid);
        return;
    }
    for (k = 0; k < NKEYS; k++) {        /* the keys: lit with the edited slot's notes, half with the others' */
        int note = 53 + (int)k + 12 * pv(ES, P_OCT);
        if (note < 0 || note > 127)
            continue;
        if (pv(ES, P_KLOCK) && scale_has(scale_eff(ES), pv(ES, P_ROOT), note))
            dkeys |= 1u << k;            /* (v3) KEY LOCK: the keys in the key glow; the others stay dark (muted) */
        for (s = 0; s < NSLOTS; s++)
            if (syn_st[s].notes[note >> 5] >> (note & 31) & 1u) {
                if (s == ed_slot)
                    keys |= 1u << k;
                else
                    mid |= 1u << k;
            }
    }
    plat_lights(b, keys, dim, dkeys, 1);
    plat_lights_mid(0, mid);
}
