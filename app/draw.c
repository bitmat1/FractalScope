/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: drawing: the header, the pages, the windows, the scope.
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ================================================================== drawing */
#define TOP_H 38
#define MAIN_Y 38
#define MAIN_H 164
#define FOOT_Y 202
#define FOOT_H 38

static void hline_dotted(int32_t y, int32_t step, uint16_t c)
{
    int32_t x;
    for (x = 0; x < 240; x += step)
        cv_pset(x, y, c);
}

static void vline_dotted(int32_t x, int32_t y0, int32_t y1, int32_t step, uint16_t c)
{
    int32_t y;
    for (y = y0; y < y1; y += step)
        cv_pset(x, y, c);
}

static int32_t wy(int32_t q, int32_t mid, int32_t amp) { return mid - (q * amp) / 127; }   /* a column value's row */

static void draw_cols(const fr_cols_t *cl, int ghost, uint16_t col, int32_t mid, int32_t amp)
{
    int32_t c, plo = 0, phi = 0;
    if (ghost)                           /* the function before folding, clipped to the window */
        for (c = 0; c < FR_COLS; c++) {
            int32_t y0 = wy(cl->ghi[c], mid, amp), y1 = wy(cl->glo[c], mid, amp);
            cv_rect(c, y0, 1, y1 - y0 + 1, C_LINE);
        }
    for (c = 0; c < FR_COLS; c++) {      /* the waveform: each column's span, joined to the last */
        int32_t lo = cl->lo[c], hi = cl->hi[c], y0, y1;
        if (c) {
            if (lo > phi)
                lo = phi;
            if (hi < plo)
                hi = plo;
        }
        plo = cl->lo[c];
        phi = cl->hi[c];
        y0 = wy(hi, mid, amp);
        y1 = wy(lo, mid, amp);
        cv_rect(c, y0, 1, y1 - y0 + 1, col);
    }
}

static uint16_t mini_rgb(uint32_t b)     /* the minimap's ramp: dark blue to white */
{
    return RGB(b * 3u / 5u, b * 4u / 5u, b);
}

static void draw_minimap(int v)
{
    const fr_view_t *w = wwin(ES, v)->valid ? &wwin(ES, v)->have : &ES->view[v];   /* (what plays) */
    const int32_t mw = 64, mh = 40, x0 = 240 - 64 - 3, y0 = 3;
    float re0, re1, it, ib, wr0, wr1, wim;
    int32_t x, y, sx0, sx1, sy;
    if (fu.mini_func != w->func || fu.mini_morph != w->morph || fu.mini_morph2 != w->morph2) {
        fr_overview(w, fu.mini, mw, mh);
        fu.mini_func = w->func;
        fu.mini_morph = (int16_t)w->morph;
        fu.mini_morph2 = (int16_t)w->morph2;
    }
    cv_rect(x0 - 1, y0 - 1, mw + 2, mh + 2, C_LINE);
    for (y = 0; y < mh; y++)
        for (x = 0; x < mw; x++)
            cv_pset(x0 + x, y0 + y, mini_rgb(fu.mini[y * mw + x]));
    fr_overview_box(w->func, &re0, &re1, &it, &ib);
    fr_view_span(w, &wr0, &wr1, &wim);
    sx0 = x0 + (int32_t)((wr0 - re0) / (re1 - re0) * (float)mw);
    sx1 = x0 + (int32_t)((wr1 - re0) / (re1 - re0) * (float)mw);
    sy = y0 + (int32_t)((wim - it) / (ib - it) * (float)mh);
    if (sx1 <= sx0)
        sx1 = sx0 + 1;
    if (sy >= y0 && sy < y0 + mh) {      /* the scanline, and the window on it */
        for (x = x0; x < x0 + mw; x += 2)
            cv_pset(x, sy, C_GRAY);
        for (x = sx0 < x0 ? x0 : sx0; x <= sx1 && x < x0 + mw; x++)
            cv_pset(x, sy, C_WHITE);
        cv_rect(sx0, sy - 2, 1, 5, C_WHITE);
        cv_rect(sx1, sy - 2, 1, 5, C_WHITE);
    }
}

/* the ARP's pool as lines, note i of n at height -1 + (2i + 1)/n, named at the left; each step's nearest line, the
 * playhead, and the note playing lit (section 6.9) */
static void draw_steps_arp(int32_t mid, int32_t amp, int dim)
{
    volatile syn_status_t *st = &syn_st[ed_slot];
    int steps = pv(ES, P_ASTEPS), n = st->arp_held, cur = st->arp_step, playing = st->arp_note, j;
    uint8_t held[SYN_HELD];
    if (n > SYN_HELD)
        n = SYN_HELD;
    for (j = 0; j < n; j++)
        held[j] = st->held[j];
    for (j = 0; j < n; j++) {            /* the lines */
        int32_t y = mid + amp - (2 * amp * (2 * j + 1)) / (2 * n);
        if (held[j] == playing && cur >= 0)
            cv_rect(0, y, 240, 1, C_WHITE);
        else
            hline_dotted(y, 3, C_GRAY);
    }
    if (pv(ES, P_AORDER) >= AM_UP) {     /* an order mode: the notes in turn, a period of them; the one playing lit */
        int order = pv(ES, P_AORDER) - AM_UP, per, k0 = 0;
        per = order == 2 ? 2 * n - 2 : order == 5 ? 8 : n;
        per = per < 2 ? 2 : per > 16 ? 16 : per;
        if (cur >= 0 && st->arp_pos)
            k0 = (int)((st->arp_pos - 1u) / (uint32_t)per) * per;
        for (j = 0; n && j < per; j++) {
            int32_t xa = j * 240 / per, xb = (j + 1) * 240 / per;
            int idx = mus_arp_order(order, (uint32_t)(k0 + j), n), now = cur >= 0 && st->arp_pos == (uint32_t)(k0 + j + 1);
            int32_t y = mid + amp - (2 * amp * (2 * idx + 1)) / (2 * n);
            if (j)
                vline_dotted(xa, mid - amp, mid + amp, 4, C_LINE);
            cv_rect(xa + 2, y - 2, xb - xa - 3, 5, now ? C_WHITE : dim ? C_GRAY : C_AMB);
            if (now)
                cv_rect((xa + xb) / 2, mid - amp, 1, 2 * amp + 1, C_WHITE);
        }
        steps = 0;                       /* (no fractal steps) */
        cur = -1;
    }
    for (j = 0; j < steps; j++) {        /* each step: its value, and the line nearest it */
        int32_t xa = j * 240 / steps, xb = (j + 1) * 240 / steps;
        uint16_t c = j == cur ? C_WHITE : dim ? C_GRAY : C_AMB;
        if (j)
            vline_dotted(xa, mid - amp, mid + amp, 4, C_LINE);
        if (n) {
            int idx = mus_arp_index(ES->arp_v[j], n);
            int32_t y = mid + amp - (2 * amp * (2 * idx + 1)) / (2 * n);
            cv_rect(xa + 2, y - 1, xb - xa - 3, 3, c);
        }
        cv_rect((xa + xb) / 2 - 1, wy((int32_t)(ES->arp_v[j] * 127.0f), mid, amp) - 1, 3, 3, c);
    }
    if (cur >= 0 && cur < steps) {       /* the playhead */
        int32_t x = (2 * cur + 1) * 120 / steps;
        cv_rect(x, mid - amp, 1, 2 * amp + 1, C_WHITE);
    }
    for (j = 0; j < n; j++) {            /* the names, over the steps */
        char t[8];
        int32_t y = mid + amp - (2 * amp * (2 * j + 1)) / (2 * n), w;
        note_text(held[j], t);
        w = text_w(&FONT_XS, t);
        cv_rect(0, y - 5, w + 4, 10, C_BLACK);
        cv_text(2, y - 5, &FONT_XS, t, held[j] == playing && st->arp_step >= 0 ? C_WHITE : C_HI);
    }
    if (!n)
        cv_text(4, 2, &FONT_S, "HOLD NOTES TO PLAY THEM", C_WHITE);
}

static int rec_deg(int note)             /* a recorded note as a degree from the root, for the bars */
{
    int sc = scale_eff(ES), root = pd(ES, P_ROOT);
    return scale_degree(sc, root, 60 + root, note);
}

/* step j as a bar: its row and height (the velocity); 0 for a rest (recorded or generated), 1 a note */
static int seq_bar(int j, int half, int32_t mid, int32_t amp, int32_t *y, int32_t *vh)
{
    int r = rec_eff(ES, j), deg, vel, gate;
    if (r >= REC_NOTE0) {
        deg = rec_deg(r), vel = ES->rec[j].vel, gate = 1;
    } else {
        deg = syn_pat[ed_slot].seq_deg[j], vel = syn_pat[ed_slot].seq_vel[j];
        gate = r == REC_GEN && syn_pat[ed_slot].seq_gate[j];
    }
    deg = clampi(deg, -half, half);
    *y = mid - (deg * amp) / half;
    *vh = 2 + vel / 32;
    return gate;
}

/* the sequence: a bar a step at its degree, its height the velocity; SUSTAIN carries the bar before it on. rec: the
 * REC page (generated steps dim, recorded ones bright, a box at the cursor) */
static void draw_steps_seq(int32_t mid, int32_t amp, int dim, int rec)
{
    int steps = pv(ES, P_SSTEPS), half = pv(ES, P_SRANGE) * scale_len(scale_eff(ES)) / 2, j, k;
    int cur = syn_st[ed_slot].seq_step, held = 0, held_lit = 0;
    int32_t held_y = 0, held_h = 0;
    uint16_t held_c = C_GRAY;
    if (half < 1)
        half = 1;
    if (steps > PRE_STEPS)
        steps = PRE_STEPS;
    for (k = steps - 1; k > 0 && rec_eff(ES, k) == REC_TIE; k--)   /* SUSTAIN at step 1 holds the last note */
        ;
    if (rec_eff(ES, 0) == REC_TIE && k > 0 && seq_bar(k, half, mid, amp, &held_y, &held_h)) {
        held = 1;
        held_c = rec_eff(ES, k) >= REC_NOTE0 ? C_HI : dim || rec ? C_GRAY : C_AMB;
        held_lit = 0;
        for (j = k; j < steps; j++)      /* (it plays now if the sequencer is anywhere from it on) */
            held_lit |= j == cur;
    }
    for (j = 0; j < steps; j++) {
        int32_t xa = j * 240 / steps, xb = (j + 1) * 240 / steps, y, vh;
        int r = rec_eff(ES, j);
        if (j)
            vline_dotted(xa, mid - amp, mid + amp, 4, C_LINE);
        if (r == REC_TIE) {              /* SUSTAIN: the note before, on through this step */
            if (held) {
                held_lit |= j == cur;
                cv_rect(xa - 2, held_y - held_h / 2, xb - xa + 1, held_h, held_lit ? C_WHITE : held_c);
            } else {                     /* nothing sounding to hold: a dotted line */
                int32_t x;
                for (x = xa + 2; x < xb - 1; x += 3)
                    cv_pset(x, mid, C_DIM);
            }
        } else if (seq_bar(j, half, mid, amp, &y, &vh)) {   /* a note: a bar */
            uint16_t c = r >= REC_NOTE0 ? C_HI : dim || rec ? C_GRAY : C_AMB;
            cv_rect(xa + 2, y - vh / 2, xb - xa - 3, vh, j == cur ? C_WHITE : c);
            held = 1, held_y = y, held_h = vh, held_c = c, held_lit = j == cur;
        } else {                         /* a generated rest: an outline; a recorded rest: a gap */
            held = 0;
            if (r != REC_REST)
                cv_rect(xa + 2, y, xb - xa - 3, 1, j == cur ? C_WHITE : C_DIM);
        }
        if (rec && j == fu.rec_cur) {    /* the cursor */
            cv_rect(xa + 1, mid - amp, xb - xa - 1, 1, C_WHITE);
            cv_rect(xa + 1, mid + amp, xb - xa - 1, 1, C_WHITE);
            cv_rect(xa + 1, mid - amp, 1, 2 * amp + 1, C_WHITE);
            cv_rect(xb - 1, mid - amp, 1, 2 * amp + 1, C_WHITE);
        }
    }
}

static void draw_rec(void)               /* the sequence with its recorded steps, the cursor's step named */
{
    const int32_t top = 22, h = MAIN_H - top - 4, mid = top + h / 2, amp = h / 2 - 2;
    char t[28], u[10];
    int r = rec_eff(ES, fu.rec_cur);
    hline_dotted(mid, 3, C_DIM);
    cv_rect(0, mid - amp - 1, 240, 1, C_LINE);
    cv_rect(0, mid + amp + 1, 240, 1, C_LINE);
    draw_steps_seq(mid, amp, 0, 1);
    t[0] = 0;
    t_cat(t, "STEP ");
    t_int(u, fu.rec_cur + 1);
    t_cat(t, u);
    t_cat(t, ": ");
    if (r >= REC_NOTE0)
        note_text(r, u);
    else
        u[0] = 0, t_cat(u, rec_kind(r));
    t_cat(t, u);
    cv_text(4, 2, &FONT_S, t, C_WHITE);
    if (fu.rec_armed) {                  /* armed: a red dot, and what a key does now */
        const char *m = syn_st[ed_slot].seq_playing ? "REC" : "STEP REC";
        int32_t w = text_w(&FONT_S, m);
        cv_rect(236 - w - 14, 6, 9, 9, RGB(240, 60, 50));
        cv_text(236 - w, 2, &FONT_S, m, C_WHITE);
    } else if (!pv(ES, P_SSRC)) {        /* the SEQ plays its window's function: every step GEN */
        const char *m = "ALL GEN";
        cv_text(236 - text_w(&FONT_S, m), 2, &FONT_S, m, C_GRAY);
    }
}

static void draw_view_area(int v, int dim)
{
    const int32_t h = MAIN_H, mid = h / 2, amp = h / 2 - 6;
    const fr_view_t *w = wwin(ES, v)->valid ? &wwin(ES, v)->have : &ES->view[v];
    int is2d = fr_is2d(w->func), steps = v == V_ARP || v == V_SEQ;
    /* the window: its edges, the centre line, quarters */
    hline_dotted(mid, 3, C_DIM);
    hline_dotted(mid - amp / 2, 6, C_LINE);
    hline_dotted(mid + amp / 2, 6, C_LINE);
    cv_rect(0, mid - amp - 1, 240, 1, C_LINE);
    cv_rect(0, mid + amp + 1, 240, 1, C_LINE);
    if (!steps) {
        vline_dotted(60, mid - amp, mid + amp, 6, C_LINE);
        vline_dotted(120, mid - amp, mid + amp, 3, C_DIM);
        vline_dotted(180, mid - amp, mid + amp, 6, C_LINE);
    }
    if (is_lfo(v) && w->func == FR_CHAOS) {   /* (Appendix J) CHAOS: its value, the last 4 s */
        int k = lfo_of(v);
        int32_t x, py = -1;
        for (x = 0; x < 240; x++) {
            int32_t y = wy(lfo_hist[k][(lfo_hist_w + x) % 240u], mid, amp);
            if (py < 0)
                py = y;
            cv_rect(x, y < py ? y : py, 1, (y < py ? py - y : y - py) + 1, dim ? C_GRAY : C_HI);
            py = y;
        }
        cv_rect(236, py - 2, 5, 5, C_WHITE);
        cv_text(4, 2, &FONT_XS, "LORENZ: NEVER REPEATS", C_GRAY);
        return;
    }
    draw_cols(wcols(ES, v), !is2d && !dim,
              v == V_SEQ && pv(ES, P_SSRC)            ? C_DIM   /* RECORD: only GEN steps follow it */
              : v == V_ARP && pv(ES, P_AORDER) >= AM_UP ? C_LINE
              : dim || steps                            ? C_GRAY
                                                        : C_HI,
              mid, amp);
    if (v == V_ARP)
        draw_steps_arp(mid, amp, dim);
    if (v == V_SEQ) {
        int k = syn_st[ed_slot].seq_step, r = k >= 0 ? rec_eff(ES, k) : REC_REST;
        draw_steps_seq(mid, amp, dim, 0);
        if (k >= 0 && (r >= REC_NOTE0 || r == REC_TIE || (r == REC_GEN && syn_pat[ed_slot].seq_gate[k]))) {
            char t[8];
            note_text(syn_st[ed_slot].last_note, t);
            cv_text(4, 2, &FONT_B, t, C_WHITE);
        }
        if (pv(ES, P_SSRC) && !dim)      /* FUNCTION RECORD: the recorded steps play */
            cv_text(236 - text_w(&FONT_S, "RECORD"), 4, &FONT_S, "RECORD", C_WHITE);
    }
    if (is_lfo(v)) {                     /* the LFO's position on its curve */
        int k = lfo_of(v);
        int32_t x = (int32_t)(syn_st[ed_slot].lfo_phase[k] * 240.0f);
        int32_t y = wy((int32_t)(syn_st[ed_slot].lfo_val[k] * 127.0f), mid, amp);
        vline_dotted(x, mid - amp, mid + amp, 2, C_GRAY);
        cv_rect(x - 2, y - 2, 5, 5, C_WHITE);
    }
    if (w->func == FR_SKETCH && !dim && !steps) {   /* ETCHSKETCH: the pen, where K1 and K2 draw */
        int col = w->detail % FR_SK_N;
        int32_t x = col * 240 / FR_SK_N, lv = fr_sk_get(w, col);
        int32_t y = mid - (int32_t)((float)(2 * lv - (FR_SK_LV - 1)) * (float)amp / (float)(FR_SK_LV - 1));
        vline_dotted(x, mid - amp, mid + amp, 2, C_GRAY);
        cv_rect(x - 3, y - 3, 7, 7, C_WHITE);
        cv_rect(x - 1, y - 1, 3, 3, C_BLACK);
    }
    if (is2d)
        draw_minimap(v);
    if (is_osc(v) && job.busy && job.slot == ed_slot && job.view == v)   /* evaluating: how far */
        cv_rect(0, h - 2, (int32_t)(job.pos * 240u / win_n(ES, v)), 2, C_AMB);
}


static void draw_env(int ia, int id, int is, int ir)   /* an ADSR: ENV1's or ENV2's values */
{
    const int32_t top = 14, bot = MAIN_H - 14, h = bot - top;
    float a = time_of(pv(ES, ia)), d = time_of(pv(ES, id)), r = time_of(pv(ES, ir));
    float s = (float)pv(ES, is) * 0.01f;
    int32_t xa = 10 + (int32_t)(f_sqrt(a) * 48.0f), xd = xa + 4 + (int32_t)(f_sqrt(d) * 48.0f);
    int32_t xs = xd + 40, xr = xs + 4 + (int32_t)(f_sqrt(r) * 48.0f), ys = bot - (int32_t)(s * (float)h);
    cv_rect(0, bot + 1, 240, 1, C_LINE);
    hline_dotted(top, 4, C_LINE);
    cv_line(10, bot, xa, top, C_HI);
    cv_line(xa, top, xd, ys, C_HI);
    cv_line(xd, ys, xs, ys, C_HI);
    cv_line(xs, ys, xr, bot, C_HI);
    cv_text(xa - 3, bot + 3, &FONT_T, "A", C_GRAY);
    cv_text(xd - 3, bot + 3, &FONT_T, "D", C_GRAY);
    cv_text((xd + xs) / 2 - 3, ys - 13, &FONT_T, "S", C_GRAY);
    cv_text(xr - 3, bot + 3, &FONT_T, "R", C_GRAY);
}

static void text_centre(int32_t y, const felucca_font_t *f, const char *s, uint16_t c);
/* (Appendix N) a source no matrix row reads: says so at the foot of its page */
static void draw_unused(int src, int32_t y)
{
    int k, n = 0;
    for (k = 0; k < PRE_ROWS; k++)
        n += ES->mtx[k].src == src;
    if (!n)
        text_centre(y, &FONT_XS, "NO ROW USES IT: SET ONE ON EDIT", C_AMB);
}



static void cpu_text(char *t)            /* "CPU 23% (31)": the render's load now, and the most in the last second */
{
    char u[12];
    t[0] = 0;
    t_cat(t, "CPU ");
    t_int(u, pct(cpu_avg));
    t_cat(t, u);
    t_cat(t, "% (");
    t_int(u, pct(cpu_peak));
    t_cat(t, u);
    t_cat(t, ")");
}

static void text_centre(int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text((240 - text_w(f, s)) / 2, y, f, s, c);
}

static int page_switch(int p)            /* the on/off value a page's button turns (-1: none) */
{
    switch (p) {
    case PG_ARP: case PG_ARP_SET: return P_ARP_ON;
    case PG_FX1:                         /* (v3.1) a chain place: its effect's ON */
    case PG_FX2:
    case PG_FX3:
    case PG_FX4:
        return page_fx(p) != FX_NONE ? FX_ON_ID[page_fx(p)] : -1;
    case PG_MTX: return P_MTX_ON;
    case PG_GLO1: return P_SCALE_ON;
    }
    return -1;
}

static void draw_off_tag(void)           /* "ARP OFF: HOLD ARP", where the page's function is off */
{
    int id = page_switch(fu.page);
    char t[40];
    if (id < 0 || pv(ES, id))
        return;
    t[0] = 0;
    t_cat(t, REG[id].name);
    t_cat(t, id == P_FLT_ON ? " BYPASSED: HOLD " : " OFF: HOLD ");
    t_cat(t, BTN_NAME[pgp(fu.page)->button]);
    cv_rect(0, MAIN_H - 19, text_w(&FONT_S, t) + 10, 19, C_BLACK);
    cv_text(5, MAIN_H - 17, &FONT_S, t, C_WHITE);
}

/* The scope (section 6.8): the tap's last SCOPE_N samples, copied at 8 bits scaled to their peak (the second half
 * draws the first's copy). TIME (Appendix S, GLO6) AUTO: with a note sounding in the edited slot, 2 of its periods
 * from a rising zero crossing (the steepest in the last period that leaves room for them), so a held note stands
 * still; otherwise 8 ms (1 ms a division), free running. 1 or 4 CYCLES as AUTO's 2; 0.5, 1 or 2 ms a division,
 * still triggered by a note. A min/max line per column, scaled to the recent peak (GAIN AUTO) or fixed. CHANNELS
 * L+R: one trace of (L + R) / 2; L/R: L above in green, R below in amber. LISSAJOUS: L across, R up a quarter of the
 * note's period later (90 degrees: a sine draws a circle, mono a diagonal no longer) */
#define SC_TRACE2 RGB(255, 196, 96)      /* (Appendix S) R's trace and halo */
#define SC_GLOW2 RGB(110, 76, 26)
static void draw_scope(int32_t top, int32_t h)
{
    static int8_t b[2][SCOPE_N];         /* L and R, oldest first, 127 the copy's peak */
    static float bfs, span;              /* the copy's peak (full scale 1); the samples drawn */
    static uint32_t start;
    static int32_t dly, cyc;             /* LISSAJOUS: R's samples later than L's; the periods drawn (0: none) */
    static const float SC_MS[6] = {0.0f, 0.0f, 0.0f, 0.5f, 1.0f, 2.0f};   /* TIME's ms a division */
    static const float SC_G[5] = {1.0f, 1.0f, 2.0f, 4.0f, 16.0f};         /* GAIN's */
    volatile syn_status_t *st = &syn_st[ed_slot];
    const int xy = sc_set[SC_XY], two = sc_set[SC_CHAN] == 1 && !xy, tm = sc_set[SC_TIME] % 6;
    const int32_t x0 = SC_X0, x1 = SC_X1, wd = x1 - x0, bot = top + h - 1, mid = top + h / 2;
    uint32_t w = scope_w, i, sounding = st->notes[0] | st->notes[1] | st->notes[2] | st->notes[3];
    int note = st->last_note, x, moved = 0, t;
    float pk = 0.0f, disp;
    if (!cv_pass2) {
        int32_t m = 64;                  /* (the copy's peak: at least 1/512 of full scale) */
        float q, per = note >= 0 ? SYN_SR / (440.0f * f_exp2((float)(note - 69) * (1.0f / 12.0f))) : 0.0f, sp;
        for (i = 0; i < SCOPE_N; i++) {
            int32_t a = scope_l[i], c = scope_r[i];
            a = a < 0 ? -a : a;
            c = c < 0 ? -c : c;
            m = a > m ? a : m;
            m = c > m ? c : m;
        }
        q = 127.0f / (float)m;
        for (i = 0; i < SCOPE_N; i++) {  /* (oldest first; the render may write on meanwhile: clamped) */
            uint32_t j = (w + i) & (SCOPE_N - 1u);
            b[0][i] = (int8_t)clampi(iround((float)scope_l[j] * q), -127, 127);
            b[1][i] = (int8_t)clampi(iround((float)scope_r[j] * q), -127, 127);
        }
        bfs = (float)m * (1.0f / 32768.0f);
        cyc = 0;
        if (tm >= 3) {
            sp = SYN_SR * SC_MS[tm] * 0.008f;
        } else if (sounding && per >= 8.0f) {
            cyc = tm == 1 ? 1 : tm == 2 ? 4 : 2;
            while (cyc > 1 && per * (float)cyc > (float)(SCOPE_N - 8u))
                cyc--;
            sp = per * (float)cyc;
        } else {
            sp = 352.8f;                 /* (8 ms: 1 ms a division) */
        }
        if (sp > (float)(SCOPE_N - 8u))
            sp = (float)(SCOPE_N - 8u);
        start = SCOPE_N - 1u - (uint32_t)sp;
        span = sp;
        fu.scope_trig = 0;
        if (sounding && note >= 0 && per >= 8.0f) {
            int32_t last = (int32_t)(SCOPE_N - 4u) - (int32_t)sp, first = last - (int32_t)per, k, best = -1, slope = 0;
            for (k = last; k >= first && k >= 1; k--) {
                int32_t a = b[0][k - 1] + (two || xy ? b[0][k - 1] : b[1][k - 1]);
                int32_t c = b[0][k] + (two || xy ? b[0][k] : b[1][k]);
                int32_t e = b[0][k + 3] + (two || xy ? b[0][k + 3] : b[1][k + 3]);
                if (a < 0 && c >= 0 && e - a > slope) {
                    slope = e - a;
                    best = k;
                }
            }
            if (best >= 0) {
                start = (uint32_t)best;
                fu.scope_trig = 1;
            }
        }
        if (!fu.scope_trig)
            cyc = 0;
        dly = xy ? (int32_t)((per >= 8.0f ? per : SYN_SR / 440.0f) * 0.25f + 0.5f) : 0;
        if ((int32_t)start < dly)
            start = (uint32_t)dly;
    }
    for (i = start; i < start + (uint32_t)span && i < SCOPE_N; i++) {
        int32_t a = two || xy ? (b[0][i] < 0 ? -b[0][i] : b[0][i]) : (b[0][i] + b[1][i]) / 2;
        int32_t c = two || xy ? (b[1][i] < 0 ? -b[1][i] : b[1][i]) : 0;
        a = a < 0 ? -a : a;
        a = c > a ? c : a;
        pk = (float)a > pk ? (float)a : pk;
    }
    pk *= bfs * (1.0f / 127.0f);
    if (!cv_pass2)
        fu.scope_pk = pk > fu.scope_pk ? pk : fu.scope_pk * 0.95f + pk * 0.05f;
    disp = sc_set[SC_GAIN] ? 1.0f / SC_G[sc_set[SC_GAIN] % 5] : (fu.scope_pk > 1.0f / 64.0f ? fu.scope_pk : 1.0f / 64.0f);
    /* (Appendix J) drawn as an oscilloscope: a dark green screen with a graticule (8 x 4 divisions, the centre axes
     * ticked in fifths), the last trace as a faint afterglow, a phosphor trace with a halo, and its readouts */
    {
        static int16_t ghost[240];       /* (the trace before: pass 2 draws pass 1's copy) */
        int16_t ya[240], yb[240];
        int32_t d;
        if (!cv_pass2)
            for (x = 0; x < 240; x++)
                ghost[x] = fu.scope_y[x];
        cv_rect(x0 - 2, top - 2, wd + 4, h + 4, SC_BEZEL);
        cv_rect(x0, top, wd, h, SC_BG);
        for (d = 1; d < 8; d++)          /* the graticule */
            vline_dotted(x0 + d * wd / 8, top + 1, bot, 4, SC_GRID);
        for (d = 1; d < 4; d++)
            for (x = x0 + 2; x < x1; x += 4)
                cv_pset(x, top + d * h / 4, SC_GRID);
        for (x = x0; x < x1; x += 2)     /* the centre axes, brighter, with ticks */
            cv_pset(x, mid, SC_AXIS);
        for (d = top; d < bot; d += 2)
            cv_pset(x0 + wd / 2, d, SC_AXIS);
        for (d = 0; d <= 40; d++)
            cv_rect(x0 + d * wd / 40, mid - (d % 5 ? 1 : 2), 1, d % 5 ? 3 : 5, SC_AXIS);
        for (d = 0; d <= 20; d++)
            cv_rect(x0 + wd / 2 - (d % 5 ? 1 : 2), top + d * (h - 1) / 20, d % 5 ? 3 : 5, 1, SC_AXIS);
        if (xy) {                        /* (Appendix S) LISSAJOUS: a line from sample to sample, its halo first */
            const int32_t amp = h / 2 - 4, cx = x0 + wd / 2;
            const float g = (float)amp * bfs / (127.0f * disp);
            int pass;
            for (pass = 0; pass < 2; pass++) {
                int32_t px = 0, py = 0;
                for (i = start; i < start + (uint32_t)span && i < SCOPE_N; i++) {
                    int32_t lx = clampi(cx + (int32_t)((float)b[0][i] * g), x0 + 1, x1 - 2);
                    int32_t ly = clampi(mid - (int32_t)((float)b[1][i - (uint32_t)dly] * g), top + 1, bot - 1);
                    if (i > start) {
                        if (pass)
                            cv_line(px, py, lx, ly, SC_TRACE);
                        else {
                            cv_line(px - 1, py, lx - 1, ly, SC_GLOW);
                            cv_line(px + 1, py, lx + 1, ly, SC_GLOW);
                            cv_line(px, py - 1, lx, ly - 1, SC_GLOW);
                            cv_line(px, py + 1, lx, ly + 1, SC_GLOW);
                        }
                    }
                    px = lx;
                    py = ly;
                }
            }
            if (!cv_pass2)
                fu.scope_diff = 0;
        }
        for (t = 0; !xy && t < 1 + two; t++) {
            const int32_t tmid = two ? top + h / 4 + t * (h / 2) : mid, tamp = two ? h / 4 - 2 : h / 2 - 2;
            const int32_t ttop = two ? top + t * (h / 2) : top, tbot = two ? ttop + h / 2 - 1 : bot;
            const float g = (float)tamp * bfs / (127.0f * disp);
            if (two && t)                /* the halves' line */
                for (x = x0; x < x1; x += 3)
                    cv_pset(x, ttop, SC_AXIS);
            if (!t)
                for (x = x0; x < x1; x++) {   /* the afterglow: the last trace, faint */
                    int32_t gy = ghost[x];
                    if (gy > ttop && gy < tbot)
                        cv_rect(x, gy, 1, 2, SC_GHOST);
                }
            for (x = x0; x < x1; x++) {
                uint32_t a = start + (uint32_t)((float)(x - x0) * span / (float)wd);
                uint32_t e = start + (uint32_t)((float)(x - x0 + 1) * span / (float)wd);
                int32_t lo = 32767, hi = -32768, y0, y1;
                if (e >= SCOPE_N)
                    e = SCOPE_N - 1u;
                for (i = a; i <= e; i++) {   /* (to the next column's first sample: the line joins) */
                    int32_t v = two ? b[t][i] : (b[0][i] + b[1][i]) / 2;
                    lo = v < lo ? v : lo;
                    hi = v > hi ? v : hi;
                }
                y0 = clampi(tmid - (int32_t)((float)hi * g), ttop + 1, tbot - 1);
                y1 = clampi(tmid - (int32_t)((float)lo * g), ttop + 1, tbot - 1);
                ya[x] = (int16_t)y0;
                yb[x] = (int16_t)y1;
                cv_rect(x - 1, y0 - 1, 3, y1 - y0 + 3, t ? SC_GLOW2 : SC_GLOW);   /* the halo */
            }
            for (x = x0; x < x1; x++) {  /* the trace */
                int32_t y0 = ya[x], y1 = yb[x];
                cv_rect(x, y0, 1, y1 - y0 + 1, t ? SC_TRACE2 : SC_TRACE);
                if (!cv_pass2 && !t) {
                    moved += (y0 + y1) / 2 - fu.scope_y[x] < 0 ? fu.scope_y[x] - (y0 + y1) / 2 : (y0 + y1) / 2 - fu.scope_y[x];
                    fu.scope_y[x] = (int16_t)((y0 + y1) / 2);
                }
            }
            if (!cv_pass2 && !t)
                fu.scope_diff = (int16_t)(moved * 10 / wd);
        }
        {                                /* the readouts: channels, time base, trigger, the peak */
            char s[24], u[12];
            float db = 20.0f * f_log2(fu.scope_pk > 1e-4f ? fu.scope_pk : 1e-4f) * 0.30103f;
            if (xy) {
                cv_text(x0 + 3, top + 1, &FONT_XS, "X L  Y R +90 DEG", SC_TEXT);
            } else if (two) {
                cv_text(x0 + 3, top + 1, &FONT_XS, "CH1 L", SC_TRACE);
                cv_text(x0 + 3, top + h / 2 + 1, &FONT_XS, "CH2 R", SC_TRACE2);
            } else {
                cv_text(x0 + 3, top + 1, &FONT_XS, "CH1 L+R", SC_TEXT);
            }
            s[0] = 0;
            if (cyc) {
                note_text(note, u);
                t_cat(s, u);
                t_cat(s, " ");
                t_int(u, cyc);
                t_cat(s, u);
                t_cat(s, cyc == 1 ? " CYCLE" : " CYCLES");
            } else {
                if (tm >= 3)
                    t_fix(s, SC_MS[tm], tm == 3 ? 1 : 0, 0);
                else
                    t_cat(s, "1");
                t_cat(s, " MS/DIV");
            }
            cv_text(x1 - 3 - text_w(&FONT_XS, s), top + 1, &FONT_XS, s, SC_TEXT);
            cv_text(x0 + 3, bot - 12, &FONT_XS, fu.scope_trig ? "TRIG RISE" : "AUTO", fu.scope_trig ? SC_TRACE : SC_TEXT);
            s[0] = 0;
            t_cat(s, "PK ");
            t_int(u, (int32_t)(db - 0.5f));
            t_cat(s, u);
            t_cat(s, " DB");
            cv_text(x1 - 3 - text_w(&FONT_XS, s), bot - 12, &FONT_XS, s, SC_TEXT);
        }
    }
}

static void draw_home(void)              /* the preset, large; the scope of the output below */
{
    char t[8];
    int32_t x;
    t[0] = (char)('0' + ES->preset / 10 % 10);
    t[1] = (char)('0' + ES->preset % 10);
    t[2] = 0;
    x = cv_text(10, 4, &FONT_L, t, C_AMB);
    {                                    /* the name: large if it fits, else the smaller bold */
        const felucca_font_t *f = x + 10 + text_w(&FONT_M, ES->name) + 12 <= 236 ? &FONT_M : &FONT_B;
        int32_t y = f == &FONT_M ? 10 : 14;
        x = cv_text(x + 10, y, f, ES->name, C_HI);
        if (ES->dirty)
            cv_text(x + 2, y, f, "*", C_WHITE);
    }
    draw_scope(SCOPE_Y, SCOPE_H);
}

static void draw_save(void)              /* the name, a letter to a cell, the cursor's lit; where it goes */
{
    char t[48], u[PRE_NAME + 1];
    int i;
    int32_t x;
    int sx = fu.sv_slot > NPRESETS ? fu.sv_slot - NPRESETS : 0;   /* (Appendix P) 1..3: a SYSEX entry */
    x = cv_text(10, 6, &FONT_S, "TO", C_GRAY);
    u[0] = (char)('0' + fu.sv_slot / 10);
    u[1] = (char)('0' + fu.sv_slot % 10);
    u[2] = 0;
    cv_text(x + 6, 0, &FONT_M, sx ? "SYSEX" : u, C_AMB);
    cv_rect(2, 28, 236, 40, C_LINE);
    cv_rect(3, 29, 234, 38, C_BLACK);
    for (i = 0; i < PRE_NAME_MAX; i++) {   /* 16 cells of 14 px: room for the large letters */
        char c[2] = {fu.sv_name[i], 0};
        int on = i == fu.sv_cur;
        const felucca_font_t *f = text_w(&FONT_M, c) <= 13 ? &FONT_M : &FONT_B;
        x = 8 + i * 14;
        if (on)
            cv_rect(x, 31, 14, 34, C_HI);
        if (c[0] == ' ')                 /* a space: a dot, so the cells can be counted */
            cv_rect(x + 6, 56, 2, 2, on ? C_BLACK : C_DIM);
        else
            cv_text(x + (14 - text_w(f, c)) / 2, f == &FONT_M ? 36 : 40, f, c, on ? C_BLACK : C_WHITE);
    }
    if (sx) {                            /* (Appendix P) out over USB: what goes, and how far a bulk has gone */
        t[0] = 0;
        if (sx == 1) {
            t_cat(t, "THIS SOUND, NAMED AS ABOVE");
        } else if (sx == 2) {
            t_cat(t, "SLOT ");
            t_int(u, ed_slot + 1);
            t_cat(t, u);
            t_cat(t, ": ITS 32 PRESETS");
        } else {
            t_cat(t, "ALL 128 PRESETS, 4 SLOTS");
        }
        cv_text(8, 78, &FONT_S, t, C_AMB);
        if (frx_tx.on) {
            int all = frx_tx.total;
            t[0] = 0;
            t_cat(t, "SENDING ");
            t_int(u, frx_tx.count);
            t_cat(t, u);
            t_cat(t, " OF ");
            t_int(u, all);
            t_cat(t, u);
            text_centre(104, &FONT_B, t, C_WHITE);
            cv_rect(20, 130, 200, 6, C_LINE);
            cv_rect(20, 130, 200 * frx_tx.count / (all ? all : 1), 6, C_HI);
        } else {
            text_centre(108, &FONT_B, "PRESS SAVE TO SEND", C_WHITE);
            text_centre(132, &FONT_XS, "AS SYSEX OVER USB (WEB EDITOR, DAW)", C_GRAY);
        }
        return;
    }
    t[0] = 0;
    t_cat(t, "NOW IN ");
    t_cat(t, u);
    t_cat(t, ": ");
    name_of(ed_slot, fu.sv_slot, u);
    t_cat(t, u);
    cv_text(8, 78, &FONT_S, t, fu.sv_slot == ES->preset ? C_GRAY : C_AMB);
    text_centre(108, &FONT_B, "PRESS SAVE TO WRITE", C_WHITE);
    text_centre(132, &FONT_XS, "ANY PAGE BUTTON LEAVES WITHOUT SAVING", C_GRAY);
}

static void draw_filter(void)            /* FILTER: its response, 20 Hz .. 20 kHz, +12 .. -36 dB */
{
    const int32_t top = 8, h = 110;
    float fc = cut_of(pv(ES, P_CUT)), k = 2.0f - 1.9f * (float)pv(ES, P_RES) * 0.01f;
    int32_t x, py = 0, xc, on = pv(ES, P_FLT_ON), ft = pd(ES, P_FTYPE);
    char t[40], u[16];
    for (x = 0; x < 240; x++) {          /* the state-variable filter's outputs: |H|^2 = num / den */
        float f = 20.0f * f_exp2((float)x * (10.0f / 240.0f)), wv = f / fc, w2 = wv * wv;
        float den = (1.0f - w2) * (1.0f - w2) + (wv * k) * (wv * k), num = 1.0f, db;
        int32_t y;
        switch (ft) {
        case FT_HIGH: num = w2 * w2; break;
        case FT_BAND: num = (wv * k) * (wv * k); break;
        case FT_NOTCH: num = (1.0f - w2) * (1.0f - w2); break;
        case FT_PEAK: num = (1.0f + w2) * (1.0f + w2); break;
        }
        num = num > 1e-9f ? num : 1e-9f;
        den = den > 1e-9f ? den : 1e-9f;
        db = on ? 10.0f * 0.30103f * (f_log2(num) - f_log2(den)) : 0.0f;
        if (ft == FT_LOW24 && on)        /* two in series */
            db *= 2.0f;
        y = top + (int32_t)((12.0f - db) * (float)h / 48.0f);
        y = y < top ? top : y > top + h ? top + h : y;
        cv_rect(x, y, 1, top + h - y + 1, C_LINE);
        if (x)
            cv_line(x - 1, py, x, y, on ? C_HI : C_DIM);
        py = y;
    }
    xc = (int32_t)(f_log2(fc / 20.0f) * 24.0f);
    vline_dotted(xc, top, top + h, 3, on ? C_WHITE : C_DIM);
    hline_dotted(top + h / 4, 6, C_DIM);   /* 0 dB */
    t[0] = 0;
    t_cat(t, FTYPE_NAME[ft % 6]);
    t_cat(t, "   DRIVE ");
    par_fmt(P_DRIVE, pv(ES, P_DRIVE), u);
    t_cat(t, u);
    cv_text(6, top + h + 12, &FONT_XS, t, C_GRAY);
}

static void draw_delay(void)             /* DELAY: the repeats over two seconds, each bar its level */
{
    const int32_t base = 120, h = 96;
    int sync = pv(ES, P_DSYNC), halved = 0, on = pv(ES, P_DLY_ON), k;
    float tm = sync ? sync_time(ed_slot, pd(ES, P_DDIV), tempo_now(), &halved)
                    : dms_of(pv(ES, P_DTIME)) * 0.001f;
    float fb = (float)pv(ES, P_DFB) * 0.01f, a = (float)pv(ES, P_DMIX) * 0.01f;
    uint16_t c = on ? C_HI : C_DIM;
    char t[40], u[12];
    cv_rect(0, base + 1, 240, 1, C_LINE);
    vline_dotted(120, base - h, base, 4, C_LINE);   /* 1 s */
    cv_text(2, base + 5, &FONT_T, "0", C_GRAY);
    cv_text(112, base + 5, &FONT_T, "1 S", C_GRAY);
    cv_text(220, base + 5, &FONT_T, "2 S", C_GRAY);
    cv_rect(2, base - h, 4, h, on ? C_WHITE : C_GRAY);   /* the sound itself */
    for (k = 1; k < 64 && a > 0.01f; k++) {
        int32_t x = 2 + (int32_t)(tm * (float)k * 118.0f), bh = (int32_t)(a * (float)h);
        if (x > 236)
            break;
        cv_rect(x, base - bh, 3, bh, c);
        a *= fb;
    }
    if (sync) {                          /* the division at the tempo, and whether it was halved to fit */
        t[0] = 0;
        t_cat(t, SYN_DIV_NAME[pd(ES, P_DDIV) % SYN_NDIV]);
        t_cat(t, " = ");
        t_int(u, (int32_t)(tm * 1000.0f + 0.5f));
        t_cat(t, u);
        t_cat(t, halved ? " MS (HALVED TO FIT)" : " MS");
        cv_text(10, 4, &FONT_XS, t, C_GRAY);
    }
}

static void draw_chorus(void)            /* CHORUS: each tap's delay over one cycle of the chorus's LFO */
{
    const int32_t top = 14, h = 100;
    int fl = pv(ES, P_CTYPE) == CHO_FLANGER, on = pv(ES, P_CHO_ON), taps = fl ? 1 : 3, k;
    float depth = (float)pv(ES, P_CDEPTH) * 0.01f, maxd = fl ? 0.006f : 0.020f;
    int32_t x, py[3] = {0, 0, 0};
    cv_rect(0, top + h + 1, 240, 1, C_LINE);
    hline_dotted(top, 4, C_LINE);
    for (x = 0; x < 240; x++)
        for (k = 0; k < taps; k++) {     /* (as the render's chorus_delay) */
            float ph = (float)x / 240.0f + (float)k / 3.0f, uu = 0.5f + 0.5f * f_sin_turn(ph);
            float dl = fl ? 0.0003f + 0.0057f * uu * depth : 0.007f + 0.013f * uu * depth;
            int32_t y = top + h - (int32_t)(dl / maxd * (float)h);
            if (x)
                cv_line(x - 1, py[k], x, y, on ? (k ? C_AMB : C_HI) : C_DIM);
            py[k] = y;
        }
    cv_text(6, top + h + 6, &FONT_XS, fl ? "FLANGER 0.3-6 MS, FEEDBACK" : "CHORUS 3 TAPS 7-20 MS, STEREO", C_GRAY);
}

static void draw_dist(void)              /* DIST (Appendix H): what it does to a level, -1/2 .. 1/2 scale in */
{
    const int32_t top = 10, h = 104, cx = 120, cy = top + h / 2;
    int ty = pv(ES, P_XTYPE) % XT_N;
    float a = (float)pv(ES, P_XAMT) * 0.01f, mx = (float)pv(ES, P_XMIX) * 0.01f;
    float g = ty == XT_FOLD ? 1.0f + 7.0f * a : 1.0f + 30.0f * a * a, o = 0.7f * f_rsqrt(g);
    float q = 4.0f * f_exp2(11.0f - 9.0f * a);   /* (as synth.c's slot_chunk and slot_out) */
    int32_t x, py = 0;
    static const char *const TXT[XT_N] = {"FUZZ: A SOFT CLIP, LOUDER ROUNDER", "FOLD: LOUD PARTS FOLD BACK",
                                          "CRUSH: FEWER BITS, HELD SAMPLES"};
    cv_rect(0, cy, 240, 1, C_LINE);
    cv_rect(cx, top, 1, h, C_LINE);
    hline_dotted(top, 4, C_LINE);
    hline_dotted(top + h, 4, C_LINE);
    for (x = 0; x < 240; x++) {
        float in = ((float)x - 120.0f) / 240.0f, y;   /* -1/2 .. 1/2 */
        if (ty == XT_FUZZ)
            y = f_soft3(in * g) * o;
        else if (ty == XT_FOLD)
            y = o * fr_edge(FR_FOLD, in * g);
        else
            y = f_floor(in * q + 0.5f) / q;
        y = a > 0.004f ? in + (y - in) * mx : in;
        {
            int32_t yy = cy - (int32_t)(y * (float)h);
            yy = yy < top ? top : yy > top + h ? top + h : yy;
            if (x)
                cv_line(x - 1, py, x, yy, a > 0.004f ? C_HI : C_DIM);
            py = yy;
        }
    }
    cv_text(6, top + h + 6, &FONT_XS, a > 0.004f ? TXT[ty] : "AMOUNT 0: OFF", C_GRAY);
}

static void draw_comp(void)              /* COMP (Appendix H): level in against out, -48 .. 0 dB; the gain now */
{
    const int32_t top = 10, h = 104, x0 = 8, w = 160;
    float a = (float)pv(ES, P_KAMT) * 0.01f, thr = -30.0f * a, ratio = 1.0f + 7.0f * a;
    float mk = -thr * (1.0f - 1.0f / ratio) * 0.5f, gdb;
    int32_t i, px = 0, py = 0, on = a > 0.004f, gy;
    char t[16], u[8];
    cv_rect(x0, top, w, h, C_LINE);
    cv_rect(x0 + 1, top + 1, w - 2, h - 2, C_BLACK);
    cv_line(x0, top + h, x0 + w, top, C_LINE);   /* (unity) */
    for (i = 0; i <= 48; i++) {          /* dB in, -48 .. 0 */
        float in = (float)i - 48.0f, over = in - thr;
        float out = in + (on ? mk - (over > 0.0f ? over * (1.0f - 1.0f / ratio) : 0.0f) : 0.0f);
        int32_t x = x0 + i * w / 48, y = top + h - (int32_t)((out + 48.0f) * (float)h / 48.0f);
        y = y < top ? top : y > top + h ? top + h : y;
        if (i)
            cv_line(px, py, x, y, on ? C_HI : C_DIM);
        px = x;
        py = y;
    }
    gdb = 6.0206f * f_log2(f_max(syn_st[ed_slot].comp_gain, 1e-4f));   /* the gain now, -24 .. +12 dB */
    gdb = f_clamp(gdb, -24.0f, 12.0f);
    gy = top + (int32_t)((12.0f - gdb) * (float)h / 36.0f);
    cv_rect(196, top, 22, h, C_LINE);
    cv_rect(197, top + 1, 20, h - 2, C_BLACK);
    {
        int32_t y0 = top + h / 3;        /* (0 dB) */
        cv_rect(194, y0, 26, 1, C_GRAY);
        if (gy < y0)
            cv_rect(198, gy, 18, y0 - gy, C_AMB);
        else
            cv_rect(198, y0, 18, gy - y0 + 1, on ? C_HI : C_DIM);
    }
    t[0] = 0;
    if (gdb >= 0.05f)
        t_cat(t, "+");
    t_int(u, (int32_t)(gdb + (gdb < 0.0f ? -0.5f : 0.5f)));
    t_cat(t, u);
    t_cat(t, " DB");
    cv_text(207 - text_w(&FONT_XS, t) / 2, top + h + 6, &FONT_XS, t, C_GRAY);
    cv_text(6, top + h + 6, &FONT_XS, on ? "LEVEL IN > OUT; THE GAIN NOW" : "AMOUNT 0: OFF", C_GRAY);
}

static uint16_t mix565(uint16_t a, uint16_t b, float t);

/* REVERB (Appendix M.5; v3.1 the slot's own): the tail's fall over 6 s at SIZE (a level line from 0 to -60 dB),
 * brighter with TONE; every slot's MIX as a bar (lit: the edited slot's; none: its reverb not running) */
static void draw_reverb(void)
{
    const int32_t top = 10, h = 96, x0 = 8, w = 150;
    float t60 = (float)pv(ES, P_RVSIZE) * 0.1f, tone = (float)pv(ES, P_RVTONE) * 0.01f;   /* (v3.1: the slot's) */
    uint16_t hi = mix565(C_DIM, C_HI, 0.35f + 0.65f * tone);
    int32_t i, s;
    char t[24], u[8];
    cv_rect(x0, top, w, h, C_LINE);
    cv_rect(x0 + 1, top + 1, w - 2, h - 2, C_BLACK);
    for (i = 1; i < 6; i++)              /* (a second a line) */
        cv_rect(x0 + i * w / 6, top + 1, 1, h - 2, C_LINE);
    for (i = 1; i < w - 1; i++) {        /* the tail: its level in dB (0 .. -60 over 0 .. 6 s), filled, shimmering as
                                            a reverb's echoes do; brighter with TONE */
        float sec = (float)i * 6.0f / (float)w, db = -60.0f * sec / t60, r;
        int32_t bh;
        r = (float)(f_hash((uint32_t)i * 2654435761u) & 255u) * (1.0f / 255.0f);
        db -= 8.0f * r * (0.3f + 0.7f * tone);
        bh = (int32_t)((60.0f + db) * (float)(h - 2) / 60.0f);
        if (bh > 0)
            cv_rect(x0 + i, top + h - 1 - bh, 1, bh, mix565(C_BLACK, hi, 0.25f + 0.75f * (float)bh / (float)h));
    }
    cv_text(x0, top + h + 3, &FONT_XS, "0", C_GRAY);
    cv_text(x0 + w - text_w(&FONT_XS, "6 S"), top + h + 3, &FONT_XS, "6 S", C_GRAY);
    for (s = 0; s < NSLOTS; s++) {       /* (v3.1) every slot's REVERB: its MIX, dim when not running */
        int32_t v = pv(&slot[s], P_RVSEND), bx = 174 + s * 16, bh = v * (h - 2) / 100;
        int live = fx_live(&slot[s], FX_REVERB);
        cv_rect(bx, top, 12, h, C_LINE);
        cv_rect(bx + 1, top + 1, 10, h - 2, C_BLACK);
        if (bh > 0 && live)
            cv_rect(bx + 1, top + h - 1 - bh, 10, bh, s == ed_slot ? C_HI : C_DIM);
        t_int(u, s + 1);
        cv_text(bx + 6 - text_w(&FONT_XS, u) / 2, top + h + 3, &FONT_XS, u, s == ed_slot ? C_HI : C_GRAY);
    }
    t[0] = 0;
    t_cat(t, "THIS SLOT'S OWN REVERB");
    cv_text(6, top + h + 20, &FONT_XS, t, C_GRAY);
}

#define MTX_SHOWN 8                      /* (Appendix N) rows on the page at once: ROW scrolls through the 16 */
static void draw_matrix(void)            /* MATRIX: 8 of the 16 rows; the edited one lit; each row's amount now */
{
    int i, si = ed_slot, on = pv(ES, P_MTX_ON);
    char t[32], u[16];
    if (fu.mrow < fu.mtop)               /* (the edited row in view) */
        fu.mtop = fu.mrow;
    else if (fu.mrow >= fu.mtop + MTX_SHOWN)
        fu.mtop = (uint8_t)(fu.mrow - MTX_SHOWN + 1);
    {                                    /* the scroll bar: where the 8 shown are among the 16 */
        const int32_t th = 8 * 19 * MTX_SHOWN / PRE_ROWS;
        cv_rect(238, 1, 2, 8 * 19, C_LINE);
        cv_rect(238, 1 + fu.mtop * 19 * 8 / PRE_ROWS, 2, th, C_GRAY);
    }
    for (i = fu.mtop; i < fu.mtop + MTX_SHOWN && i < PRE_ROWS; i++) {
        const pre_row_t *r = &ES->mtx[i];
        int32_t y = 3 + (i - fu.mtop) * 19, x;
        int off = r->src == MS_OFF || r->src >= NMS, id = row_id(r);
        uint16_t c = off ? C_DIM : on ? C_WHITE : C_GRAY;
        if (i == fu.mrow)
            cv_rect(0, y - 2, 236, 18, C_LINE);
        t_int(t, i + 1);                 /* the large font where the row has room */
        cv_text(3, y - 1, &FONT_S, t, i == fu.mrow ? C_HI : C_GRAY);
        cv_text(21, y - 1, &FONT_S, off ? "OFF" : SRC_NAME[r->src], c);
        if (off)
            continue;
        cv_text(64, y - 1, &FONT_S, ">", C_GRAY);
        par_fmt(P_MD0, r->depth, u);
        cv_text(206 - text_w(&FONT_S, u), y - 1, &FONT_S, u, c);
        dst_label(id < NPARAM ? id : P_PITCH, t);
        {
            const felucca_font_t *f = 75 + text_w(&FONT_S, t) + 6 <= 206 - text_w(&FONT_S, u) ? &FONT_S : &FONT_XS;
            cv_text(75, f == &FONT_S ? y - 1 : y, f, t, c);
        }
        {                                /* the amount now: source x depth, from the centre */
            float a = f_clamp(syn_st[si].src[r->src] * syn_st[si].depth[i], -1.0f, 1.0f);
            int32_t len = (int32_t)(a * 14.0f);
            x = 221;
            cv_rect(x, y + 12, 1, 3, C_GRAY);
            if (len > 0)
                cv_rect(x, y + 5, len, 6, on ? C_HI : C_DIM);
            else if (len < 0)
                cv_rect(x + len, y + 5, -len, 6, on ? C_AMB : C_DIM);
        }
    }
}

/* (Appendix T) SEQ SONG: 8 of the song's entries (ENTRY scrolls), the edited one lit; each its preset's number and
 * name (or REST, or END) and its bars; the one playing marked, with how far through its bars it is */
static void text_fit(char *o, const char *m, int n, int32_t w)   /* m (up to n letters), cut to w pixels (FONT_XS) */
{
    int k;
    for (k = 0; k < n && m[k]; k++) {
        o[k] = m[k];
        o[k + 1] = 0;
        if (text_w(&FONT_XS, o) > w) {
            o[k] = 0;
            break;
        }
    }
    o[k] = 0;
}

static void draw_song(void)
{
    const song_ent_t *e = song[ed_slot];
    int i, n = song_len(ed_slot), live = song_live(ed_slot) && syn_st[ed_slot].seq_playing && sg[ed_slot].run;
    int shown = n < SONG_N ? n + 1 : SONG_N;   /* (the entries, and the END after them) */
    char t[24];
    if (fu.sg_cur < fu.sg_top)
        fu.sg_top = fu.sg_cur;
    else if (fu.sg_cur >= fu.sg_top + MTX_SHOWN)
        fu.sg_top = (uint8_t)(fu.sg_cur - MTX_SHOWN + 1);
    if (shown > MTX_SHOWN) {             /* the scroll bar */
        cv_rect(238, 1, 2, 8 * 19, C_LINE);
        cv_rect(238, 1 + fu.sg_top * 19 * 8 / shown, 2, 8 * 19 * MTX_SHOWN / shown, C_GRAY);
    }
    for (i = fu.sg_top; i < fu.sg_top + MTX_SHOWN && i < shown; i++) {
        int32_t y = 3 + (i - fu.sg_top) * 19, x;
        int play = live && i == sg[ed_slot].ent, pre = e[i].pre;
        uint16_t c = song_on[ed_slot] ? C_WHITE : C_GRAY;
        if (i == fu.sg_cur)
            cv_rect(0, y - 2, 236, 18, C_LINE);
        t_int(t, i + 1);
        cv_text(3, y - 1, &FONT_S, t, i == fu.sg_cur ? C_HI : C_GRAY);
        if (play)
            cv_text(24, y - 1, &FONT_S, ">", C_HI);
        if (pre == SONG_END) {
            cv_text(36, y - 1, &FONT_S, n ? "END: AGAIN FROM 1" : "END", C_DIM);
            continue;
        }
        song_pre_text(pre, t);
        x = cv_text(36, y - 1, &FONT_S, t, pre == SONG_REST || pre == SONG_SAME ? C_GRAY : c);
        if (pre >= SONG_PRE && pre < SONG_SAME) {   /* the preset's name, in the room before the sequence */
            char nm[PRE_NAME + 1];
            text_fit(nm, pre_names[ed_slot * NPRESETS + (pre - SONG_PRE) % NPRESETS], PRE_NAME, 136 - (x + 5));
            cv_text(x + 5, y, &FONT_XS, nm, c);
        }
        if (song_has_seq(pre)) {         /* (Appendix T.2) its sequence: OWN, P01 .. P32, S01 .. S16 */
            int v = sq_canon(song_seq[ed_slot][i], song_own(ed_slot, i));
            sq_text(v, t);
            cv_text(140, y, &FONT_XS, t, v == SQ_OWN ? C_GRAY : song_on[ed_slot] ? C_HI : C_GRAY);
        }
        t_int(t, e[i].bars);
        t_cat(t, e[i].bars == 1 ? " BAR" : " BARS");
        cv_text(206 - text_w(&FONT_XS, t), y, &FONT_XS, t, c);
        if (play) {                      /* how far through its bars: 0..1 over 20 px */
            int32_t start = (sg[ed_slot].next - e[i].bars) * 96, tk = syn_st[ed_slot].song_tk;
            float f = f_clamp((float)(tk - start) / (float)(e[i].bars * 96), 0.0f, 1.0f);
            cv_rect(212, y + 5, 20, 6, C_LINE);
            cv_rect(212, y + 5, (int32_t)(f * 20.0f), 6, C_HI);
        }
    }
    cv_text(6, MAIN_H - 12, &FONT_XS, song_on[ed_slot] ? "SONG ON: LONG SEQ TURNS IT OFF" :
                                                         "SONG OFF: LONG SEQ TURNS IT ON",
            song_on[ed_slot] ? C_GRAY : C_DIM);
}

/* (Appendix T.2) SEQ LIBRARY: the place K1 shows (a preset's sequence or the library's): its steps and how they
 * play, whether the slot has it now, and what SAVE and a long SEQ do here */
static void draw_glo(void)               /* GLO1: the scale on one octave's keys */
{
    static const uint8_t WHITE[7] = {0, 2, 4, 5, 7, 9, 11}, BLACK[5] = {1, 3, 6, 8, 10}, BX[5] = {1, 2, 4, 5, 6};
    const int32_t kx = 22, ky = 66, kw = 28, kh = 70;
    int i, sc = scale_eff(ES), root = pv(ES, P_ROOT), on = pv(ES, P_SCALE_ON);
    char t[24], u[8];
    int32_t x = cv_text(10, 6, &FONT_M, SCALE_NAME[pv(ES, P_SCALE)], on ? C_HI : C_DIM);
    if (!on)
        cv_text(x + 8, 12, &FONT_S, "OFF: CHROMATIC", C_GRAY);
    t[0] = 0;
    t_cat(t, "ROOT ");
    t_cat(t, NOTE_NAME[root]);
    t_cat(t, "   ");
    tempo_text(u);
    t_cat(t, u);
    t_cat(t, " BPM");
    cv_text(10, 38, &FONT_S, t, C_WHITE);
    for (i = 0; i < 7; i++) {            /* one octave from C: the key's notes lit, the root white */
        int pc = WHITE[i];
        uint16_t c = pc == root ? C_WHITE : scale_has(sc, root, pc) ? C_HI : C_DIM;
        cv_rect(kx + i * kw, ky, kw - 2, kh, c);
    }
    for (i = 0; i < 5; i++) {
        int pc = BLACK[i];
        uint16_t c = pc == root ? C_WHITE : scale_has(sc, root, pc) ? C_AMB : C_LINE;
        cv_rect(kx + BX[i] * kw - 9, ky, 16, kh * 6 / 10, C_BLACK);
        cv_rect(kx + BX[i] * kw - 8, ky, 14, kh * 6 / 10 - 1, c);
    }
}

/* (Appendix O) GLO2's meters: each slot's output (syn_st out_pk) in dB, -48 .. +6, falling 30 dB a second; its peak
 * held a second, then falling 20 dB a second */
#define VU_LO (-48.0f)
#define VU_HI 6.0f
static float vu_db[NSLOTS] = {VU_LO, VU_LO, VU_LO, VU_LO}, vu_pk[NSLOTS] = {VU_LO, VU_LO, VU_LO, VU_LO};
static uint32_t vu_pk_at[NSLOTS], vu_at;

static void vu_frame(uint32_t now)       /* each frame: the render's peaks taken */
{
    float dt = (float)(now - vu_at) * 0.001f;
    int s;
    vu_at = now;
    if (dt > 0.2f)
        dt = 0.2f;
    for (s = 0; s < NSLOTS; s++) {
        float p = syn_st[s].out_pk, d;
        syn_st[s].out_pk = 0.0f;
        d = p > 1e-6f ? f_clamp(6.0206f * f_log2(p), VU_LO, VU_HI) : VU_LO;   /* (20 log10) */
        vu_db[s] = f_max(d, vu_db[s] - 30.0f * dt);
        if (d >= vu_pk[s]) {
            vu_pk[s] = d;
            vu_pk_at[s] = now;
        } else if (now - vu_pk_at[s] > 1000u) {
            vu_pk[s] = f_max(VU_LO, vu_pk[s] - 20.0f * dt);
        }
    }
}

static int32_t vu_y(float d, int32_t top, int32_t h)   /* a level's height in a meter */
{
    return top + h - (int32_t)((d - VU_LO) * (float)h / (VU_HI - VU_LO) + 0.5f);
}

static void draw_slots(void)             /* GLO2 SLOTS (Appendix H; O: each slot's output, a meter in its colour; the
                                            LEVELs are the footer's) */
{
    const int32_t top = 22, h = 92, w = 30;
    int g;
    char t[24];
    for (g = 0; g < NSLOTS; g++) {
        int32_t x = 15 + g * 60, y = vu_y(vu_db[g], top, h), y0 = vu_y(0.0f, top, h), yp = vu_y(vu_pk[g], top, h);
        uint16_t c = slot_c1(g);
        float d;
        t_int(t, g + 1);
        cv_text(x + w / 2 - text_w(&FONT_B, t) / 2, 0, &FONT_B, t, g == ed_slot ? C_WHITE : C_GRAY);
        cv_rect(x, top, w, h, C_LINE);
        cv_rect(x + 1, top + 1, w - 2, h - 2, C_BLACK);
        for (d = -12.0f; d > VU_LO; d -= 12.0f)   /* (-12, -24, -36 dB) */
            cv_rect(x + 2, vu_y(d, top, h), w - 4, 1, C_LINE);
        if (vu_db[g] > VU_LO) {
            cv_rect(x + 2, y > y0 ? y : y0, w - 4, top + h - 1 - (y > y0 ? y : y0), c);
            if (y < y0)                  /* (past full scale: white) */
                cv_rect(x + 2, y, w - 4, y0 - y, C_WHITE);
        }
        if (vu_pk[g] > VU_LO)            /* the peak, held */
            cv_rect(x + 2, yp - 1, w - 4, 2, C_WHITE);
        cv_rect(x - 3, y0, w + 6, 1, C_GRAY);   /* (0 dB) */
        if (g == ed_slot)
            cv_rect(x - 2, top + h + 3, w + 4, 2, c);
        if (vu_pk[g] > VU_LO) {          /* the peak in dB */
            t_int(t, (int32_t)(vu_pk[g] + (vu_pk[g] < 0.0f ? -0.5f : 0.5f)));
            t_cat(t, " DB");
        } else {
            t[0] = 0;
            t_cat(t, "--");
        }
        cv_text(x + w / 2 - text_w(&FONT_XS, t) / 2, top + h + 8, &FONT_XS, t, C_GRAY);
        if (mute_mask >> g & 1u || solo_mask >> g & 1u) {   /* (v3) M or S on the meter */
            const char *m = mute_mask >> g & 1u ? "M" : "S";
            cv_rect(x + w - 12, top + 2, 10, 13, mute_mask >> g & 1u ? C_GRAY : C_HI);
            cv_text(x + w - 11, top + 2, &FONT_XS, m, C_BLACK);
        }
    }
}

/* (v3) FX CHAIN: the slot's sound from IN through the four places to OUT, each place its effect, ON or OFF and its
 * DRY/WET; the place K1 picks framed */
static void draw_fxchain(void)
{
    int k;
    char t[24];
    cv_text(6, 4, &FONT_XS, "IN", C_GRAY);
    for (k = 0; k < 4; k++) {
        int32_t y = 20 + k * 30, x = 30;
        int e = pv(ES, P_FX1 + k), on = e != FX_NONE && pv(ES, FX_ON_ID[e]);
        uint16_t c = e == FX_NONE ? C_DIM : on ? C_WHITE : C_GRAY;
        cv_rect(14, y - 6, 2, 30, C_LINE);       /* the signal's path down the list */
        if (k == fu.fxsel)
            cv_rect(x - 4, y - 3, 208, 26, C_LINE);
        t_int(t, k + 1);
        cv_text(x, y, &FONT_B, t, k == fu.fxsel ? C_HI : C_GRAY);
        cv_text(x + 18, y, &FONT_B, e == FX_NONE ? "EMPTY" : FX_NAME[e], c);
        if (e != FX_NONE) {
            int m = FX_MIX_ID[e];
            cv_text(x + 100, y + 2, &FONT_XS, on ? "ON" : "OFF", on ? C_HI : C_DIM);
            if (m >= 0) {
                float f = (float)(pv(ES, m) - REG[m].lo) / (float)(REG[m].hi - REG[m].lo);
                cv_rect(x + 130, y + 6, 60, 6, C_LINE);
                cv_rect(x + 130, y + 6, (int32_t)(f * 60.0f), 6, on ? C_HI : C_GRAY);
            } else {                     /* (the filter: per note, always first) */
                cv_text(x + 130, y + 2, &FONT_XS, "PER NOTE", on ? C_GRAY : C_DIM);
            }
        }
    }
    cv_rect(14, 138, 2, 8, C_LINE);
    cv_text(6, 146, &FONT_XS, "OUT: LEVEL AND PAN", C_GRAY);
}

/* (v3) SEQ ALL SONGS: the four slots' songs side by side from entry K1 on, each entry its preset and bars, the one
 * playing marked; a column dim while its song is off */
static void draw_songs(void)
{
    int g, i;
    char t[24], u[8];
    for (g = 0; g < NSLOTS; g++) {
        int32_t x = 2 + g * 60;
        int n = song_len(g), live = song_live(g) && syn_st[g].seq_playing && sg[g].run;
        uint16_t c = song_on[g] ? C_WHITE : C_DIM;
        t[0] = 0;
        t_cat(t, "SLOT ");
        t_int(u, g + 1);
        t_cat(t, u);
        cv_text(x + 2, 0, &FONT_XS, t, song_on[g] ? slot_c1(g) : C_GRAY);
        cv_text(x + 44, 0, &FONT_XS, song_on[g] ? "ON" : "", C_HI);
        for (i = fu.sgv_top; i < fu.sgv_top + 8 && i < SONG_N; i++) {
            int32_t y = 16 + (i - fu.sgv_top) * 17;
            int pre = song[g][i].pre, play = live && i == sg[g].ent;
            if (i > n)
                break;
            if (play)
                cv_rect(x, y - 1, 58, 16, C_LINE);
            if (pre == SONG_END) {
                cv_text(x + 2, y, &FONT_XS, n ? "END" : "--", C_DIM);
                continue;
            }
            song_pre_text(pre, t);
            cv_text(x + 2, y, &FONT_XS, t, play ? C_HI : c);
            t_int(u, song[g][i].bars);
            cv_text(x + 56 - text_w(&FONT_XS, u), y, &FONT_XS, u, play ? C_HI : C_GRAY);
        }
    }
    cv_text(6, MAIN_H - 12, &FONT_XS, "EACH ENTRY: PRESET AND BARS", C_DIM);
}

static void t_kv(char *t, const char *k, int32_t v)   /* (Appendix W) "  KEY n" onto t */
{
    char u[12];
    if (t[0])
        t_cat(t, "  ");
    t_cat(t, k);
    t_cat(t, " ");
    t_int(u, v);
    t_cat(t, u);
}

static void draw_glo3(void)              /* GLO3: the CPU meter, large, the worst block, and the slots' colours */
{
    char t[64], u[12];
    int i, s;
    int32_t x;
    const worst_t *w = worst_cur.load > worst_last.load ? &worst_cur : &worst_last;
    cv_text(10, 2, &FONT_S, "AUDIO LOAD", C_GRAY);
    t[0] = 0;
    t_cat(t, "XRUNS ");                  /* audio blocks missed since the start; SHED: voices the render dropped */
    t_int(u, (int32_t)plat_xruns());
    t_cat(t, u);
    t_cat(t, "  SHED ");
    t_int(u, (int32_t)syn_info.overloads);
    t_cat(t, u);
    cv_text(230 - text_w(&FONT_XS, t), 3, &FONT_XS, t, C_GRAY);
    t_int(t, pct(cpu_avg));
    t_cat(t, "%");
    x = cv_text(10, 16, &FONT_L, t, C_HI);
    t[0] = 0;
    t_cat(t, "PEAK ");
    t_int(u, pct(cpu_peak));
    t_cat(t, u);
    t_cat(t, "%");
    cv_text(x + 14, 30, &FONT_S, t, C_WHITE);
    /* (Appendix W) the worst block of the last 10 s: what the main loop was doing, on which page; what the render did
     * (oscillators: how many ran of each kind, chunks / 8); the hot blocks (over 80 %) by the main loop's stage */
    t[0] = 0;
    t_cat(t, "WORST ");
    t_int(u, pct(w->load));
    t_cat(t, u);
    t_cat(t, "%");
    if (w->load > 0.0f) {
        t_cat(t, "  IN ");
        t_cat(t, ML_NAME[w->ml % ML_N]);
        t_cat(t, "  ON ");
        t_cat(t, PG[w->page % NPAGE].title);
    }
    t_cat(t, "  (EVER ");
    t_int(u, pct(worst_ever.load));
    t_cat(t, u);
    t_cat(t, "%)");
    cv_text(10, 50, &FONT_T, t, C_WHITE);
    t[0] = 0;
    t_kv(t, "VOICES", w->b.voices);
    t_kv(t, "NOTES", w->b.notes);
    t_kv(t, "SLOTS", (w->b.slots + 7) / 8);
    t_kv(t, "DRUMS", (w->b.drum + 7) / 8);
    if (w->b.rev)
        t_cat(t, "  REVERB");
    cv_text(10, 61, &FONT_T, t, C_GRAY);
    t[0] = 0;
    t_kv(t, "TABLE", (w->b.tab + 7) / 8);
    t_kv(t, "FADE", (w->b.fade + 7) / 8);
    t_kv(t, "SLOW", (w->b.slow + 7) / 8);
    t_kv(t, "STRING", (w->b.str + 7) / 8);
    t_kv(t, "CHAOS", (w->b.cha + 7) / 8);
    cv_text(10, 72, &FONT_T, t, C_GRAY);
    {                                    /* (Appendix W) the last second: each busy stage's average load (the three with
                                            the most blocks), then where the time went */
        prof_t pr = prof_last;
        uint8_t done[ML_N] = {0};
        int k;
        t[0] = 0;
        t_cat(t, "BY STAGE:");
        for (k = 0; k < 3; k++) {
            int best = -1;
            for (i = 0; i < ML_N; i++)
                if (!done[i] && pr.st_n[i] && (best < 0 || pr.st_n[i] > pr.st_n[best]))
                    best = i;
            if (best < 0)
                break;
            done[best] = 1;
            t_cat(t, "  ");
            t_cat(t, ML_NAME[best]);
            t_cat(t, " ");
            t_int(u, pct(pr.st_avg[best]));
            t_cat(t, u);
            t_cat(t, "%");
        }
        cv_text(10, 83, &FONT_T, t, C_GRAY);
        t[0] = 0;
        t_cat(t, "TIME:");
        {
            static const struct { const char *n; uint8_t a, b; } TP[] = {
                {"VOICES", SYN_PR_VOICES, SYN_PR_VOICES}, {"DRUMS", SYN_PR_DRUMS, SYN_PR_DRUMS},
                {"FX", SYN_PR_FX1, SYN_PR_FX4}, {"REV", SYN_PR_REV, SYN_PR_REV}, {"CTRL", SYN_PR_CTRL, SYN_PR_CTRL}};
            float rest = pr.avg[SYN_PR_START] + pr.avg[SYN_PR_OUT] + pr.avg[PR_APP];
            for (k = 0; k < (int)(sizeof TP / sizeof TP[0]); k++) {
                float f = 0.0f;
                for (i = TP[k].a; i <= TP[k].b; i++)
                    f += pr.avg[i];
                t_cat(t, "  ");
                t_cat(t, TP[k].n);
                t_cat(t, " ");
                t_int(u, pct(f));
                t_cat(t, u);
                t_cat(t, "%");
            }
            t_cat(t, "  REST ");
            t_int(u, pct(rest));
            t_cat(t, u);
            t_cat(t, "%");
        }
        cv_text(10, 94, &FONT_T, t, C_GRAY);
    }
    /* (Appendix K) each slot's COLOUR1 over its COLOUR2, the one K1 picks outlined; the 32 colours below, its two
     * marked (1 above, 2 below) */
    for (s = 0; s < NSLOTS; s++) {
        int32_t sx = 10 + s * 56;
        cv_rect(sx, 108, 48, 14, COL32[slot_col[s][0] % NCOL].rgb);
        cv_rect(sx, 122, 48, 8, COL32[slot_col[s][1] % NCOL].rgb);
        t_int(u, s + 1);
        cv_text(sx + 20, 109, &FONT_XS, u, C_BLACK);
        if (s == fu.gslot) {
            cv_rect(sx - 2, 106, 52, 1, C_WHITE);
            cv_rect(sx - 2, 131, 52, 1, C_WHITE);
            cv_rect(sx - 2, 106, 1, 26, C_WHITE);
            cv_rect(sx + 49, 106, 1, 26, C_WHITE);
        }
    }
    for (i = 0; i < NCOL; i++) {
        int32_t sx = 8 + i * 7;
        cv_rect(sx, 144, 6, 12, COL32[i].rgb);
        if (i == slot_col[fu.gslot][0])
            cv_rect(sx, 140, 6, 2, C_WHITE);
        if (i == slot_col[fu.gslot][1])
            cv_rect(sx, 158, 6, 2, C_WHITE);
    }
}

/* GLO4 MIDI (Appendix J): which channel plays which slot; a slot's light flashes as its messages come in */
static void draw_midi(void)
{
    int g;
    char t[40];
    cv_text(10, 4, &FONT_S, "MIDI IN: USB AND TRS", C_GRAY);
    for (g = 0; g < NSLOTS; g++) {
        int32_t y = 26 + g * 26, ch = glob[g < NSLOTS - 1 ? P_MCH1 + g : P_MCHD];
        uint16_t c = slot_c1(g);
        t[0] = 0;
        t_cat(t, "SLOT ");
        t_int(t + 5, g + 1);
        t_cat(t, g == NSLOTS - 1 ? " DRUMS" : "");
        cv_rect(10, y + 3, 10, 10, plat_ms() < midi_lit[g] ? c : C_DIM);
        cv_text(28, y, &FONT_S, t, g == ed_slot ? C_WHITE : C_GRAY);
        t[0] = 0;
        if (ch) {
            t_cat(t, "CHANNEL ");
            t_int(t + 8, ch);
        } else {
            t_cat(t, "OFF");
        }
        cv_text(150, y, &FONT_S, t, ch ? c : C_DIM);
    }
    cv_text(10, 134, &FONT_XS, "OTHER CHANNELS PLAY THE EDITED SLOT;", C_GRAY);
    cv_text(10, 148, &FONT_XS, "TWO SLOTS ON ONE CHANNEL PLAY TOGETHER", C_GRAY);
}

static void draw_sync(void)              /* (Appendix M) GLO5 SYNC: the clock's state, what the CCs do */
{
    int m = glob[P_MCLK] % CLK_N, run = 0, s;
    char t[40], u[16];
    for (s = 0; s < NSLOTS; s++)
        run |= syn_st[s].seq_playing || syn_st[s].arp_step >= 0;
    cv_text(10, 4, &FONT_S, "MIDI CLOCK", C_GRAY);
    cv_text(10, 20, &FONT_M, REG[P_MCLK].list[m], C_HI);
    t[0] = 0;
    if (m == CLK_INT) {
        t_cat(t, "OWN TEMPO, NOTHING SENT");
    } else if (m == CLK_SEND) {
        t_cat(t, "TICKS OUT OVER USB, ");
        t_cat(t, run ? "RUNNING" : "STOPPED");
    } else if (syn_ext.alive && syn_ext.bpm > 0.0f) {
        t_cat(t, "IN: ");
        t_int(u, (int)(syn_ext.bpm + 0.5f));
        t_cat(t, u);
        t_cat(t, " BPM, ");
        t_cat(t, syn_ext.running ? "RUNNING" : "STOPPED");
    } else {
        t_cat(t, "WAITING FOR CLOCK (USB, TRS)");
    }
    cv_text(10, 46, &FONT_S, t, m == CLK_FOLLOW && !syn_ext.alive ? C_AMB : C_WHITE);
    cv_rect(214, 24, 12, 12, m == CLK_FOLLOW ? (syn_ext.alive ? C_HI : C_DIM) : m == CLK_SEND && run ? C_HI : C_DIM);
    cv_text(10, 74, &FONT_XS, glob[P_MCC] ? "CC 20-23: THE FOUR KNOBS ON SCREEN" : "CC: OFF", C_GRAY);
    if (glob[P_MCC]) {
        cv_text(10, 88, &FONT_XS, "64 SUSTAIN  1 WHEEL  74 CUTOFF  71 RESO", C_GRAY);
        cv_text(10, 102, &FONT_XS, "7 LEVEL  10 PAN  102-117 OSC ZOOM X Y MORPH", C_GRAY);
    }
    cv_text(10, 120, &FONT_XS, glob[P_MPC] == PC_128 ? "PROGRAM 0-127: SLOT 1 1-32 .. SLOT 4 1-32" :
            glob[P_MPC] == PC_SLOT ? "PROGRAM CHANGE 0-31: PRESETS 1-32" : "PROGRAM CHANGE: OFF", C_GRAY);
    cv_text(10, 142, &FONT_XS, "SEQ HERE OR ON GLO1: TAP THE TEMPO", C_HI);
}

/* the header's battery gauge (fm1-base's APP_BATTERY_RAW): a white outline under the slots' dots, as wide as
 * their row and against the screen's right edge, filled green by the level, red when low. The reading is ADC counts, where plat_battery's bars start at 531 / 561 / 591; the gauge
 * reads 501 as empty and 621 as full (an estimate: not measured against the cell's volts), and is red under 531 (no
 * bars) until 535. Charging (plat_battery_charging 2): the fill steps from the level to full, twice a second */
#define BAT_EMPTY 501
#define BAT_FULL 621
#define BAT_LOW 531
#define BAT_GREEN RGB(60, 210, 90)
#define BAT_RED RGB(240, 60, 50)
static uint8_t bat_low;                  /* the gauge is red */
#define BAT_X (236 - NSLOTS * 7 + 3)     /* the outline's left: the first slot dot's (draw_top: 4 px dots, 7 apart) */
static int32_t bat_w(void)               /* the outline's width: the dots' row, to the screen's right edge */
{
    return 236 - BAT_X;
}
static int32_t bat_fill(uint32_t now)    /* the fill's pixels, of bat_w() - 4; -1: not read yet */
{
    int32_t raw = plat_battery_raw(), wi = bat_w() - 4, f;
    if (raw <= 0)
        return -1;
    if (raw < BAT_LOW)
        bat_low = 1;
    else if (raw >= BAT_LOW + 4)
        bat_low = 0;
    f = ((raw - BAT_EMPTY) * wi + (BAT_FULL - BAT_EMPTY) / 2) / (BAT_FULL - BAT_EMPTY);   /* (rounded) */
    f = f < 0 ? 0 : f > wi ? wi : f;
    if (bat_low && f < 1)
        f = 1;                           /* (the red always shows) */
    if (plat_battery_charging() == 2)
        f += (wi - f) * (int32_t)(now / 500u % 4u) / 3;
    return f;
}
static void draw_battery(uint32_t now)
{
    int32_t w = bat_w(), x = BAT_X, f = bat_fill(now);
    cv_rect(x, 21, w, 1, C_WHITE);
    cv_rect(x, 29, w, 1, C_WHITE);
    cv_rect(x, 21, 1, 9, C_WHITE);
    cv_rect(x + w - 1, 21, 1, 9, C_WHITE);
    if (f > 0)
        cv_rect(x + 2, 23, f, 5, bat_low ? BAT_RED : BAT_GREEN);
}

static void draw_top(void)
{
    char t[48], u[16];
    int32_t x, xr = 236, w;
    int v = page_view(fu.page), s, i;
    uint32_t now = plat_ms();
    cv_begin(240, TOP_H, C_BLACK);
    /* the right: a dot per slot (its colour, lit while it sounds), the transport, the key and the tempo */
    for (s = NSLOTS - 1; s >= 0; s--) {
        uint16_t c = fu.sounding >> s & 1u ? slot_c1(s) : s == ed_slot ? C_GRAY : C_DIM;
        cv_rect(xr - 4, 9, 4, 4, c);
        xr -= 7;
    }
    if (syn_st[ed_slot].seq_playing) {   /* a play triangle */
        for (i = 0; i < 5; i++)
            cv_rect(xr - 7 + i, 6 + i, 1, 10 - 2 * i, C_WHITE);
        xr -= 11;
    }
    tempo_text(u);
    w = text_w(&FONT_XS, u);
    cv_text(xr - w, 6, &FONT_XS, u, C_WHITE);
    xr -= w + 8;
    /* (Appendix S) the key, bold and white, while KEY LOCK is on; off: not shown (the drums have no scale) */
    if (eng(ed_slot) != ENG_DRUMS && pv(ES, P_KLOCK)) {
        t[0] = 0;
        t_cat(t, NOTE_NAME[pv(ES, P_ROOT)]);
        t_cat(t, " ");
        t_cat(t, SCALE_NAME[pv(ES, P_SCALE)]);
        w = text_w(&FONT_B, t);
        cv_text(xr - w, 3, &FONT_B, t, C_WHITE);
        xr -= w + 8;
    }
    /* the left: slot, preset number and name, "*" if edited (PRESET turning: the preset it will load, dim) */
    {
        int n = fu.pre_pending ? fu.pre_target : ES->preset, dirty = ES->dirty && !fu.pre_pending;
        t_int(u, ed_slot + 1);
        x = cv_text(6, 3, &FONT_B, u, C_AMB);
        cv_rect(x + 2, 10, 2, 2, C_AMB);
        u[0] = (char)('0' + n / 10 % 10);
        u[1] = (char)('0' + n % 10);
        u[2] = 0;
        x = cv_text(x + 6, 3, &FONT_B, u, fu.pre_pending ? C_GRAY : C_AMB) + 6;
        if (fu.pre_pending)
            name_of(ed_slot, n, t);
        else {
            t[0] = 0;
            t_cat(t, ES->name);
        }
        w = xr - x - (dirty ? text_w(&FONT_B, "*") : 0);
        for (i = 0; t[i]; i++)
            ;
        while (--i >= 0 && text_w(&FONT_B, t) > w)   /* too long: shortened */
            t[i] = 0;
        x = cv_text(x, 3, &FONT_B, t, fu.pre_pending ? C_GRAY : C_HI);
        if (dirty)
            cv_text(x, 3, &FONT_B, "*", C_WHITE);
    }
    /* the second row: a message, the value just turned, or the page */
    if (now < fu.msg_until) {
        x = cv_text(6, 21, &FONT_XS, fu.msg[0], C_WHITE);
        cv_text(x + 8, 21, &FONT_XS, fu.msg[1], C_HI);
    } else if (fu.shown >= 0 && now < fu.shown_until) {
        x = cv_text(6, 21, &FONT_XS, ctl_name(fu.shown), C_GRAY);
        ctl_value(fu.shown, u);
        cv_text(x + 8, 20, &FONT_B, u, C_WHITE);
    } else {
        /* (Appendix K) the oscillators' pages: OSC1 FUNCTION, OSC1 SETTINGS, ...; a window's opened by a long SEL its
         * own name (LFO1 FUNCTION) */
        x = cv_text(6, 20, &FONT_B, is_opage(fu.page) && v >= 0 ? view_name(v) : pgp(fu.page)->title, C_HI);
        if (is_opage(fu.page) && v >= 0) {
            x = cv_text(x + 8, 21, &FONT_S, (fu.page - PG_EDIT1) % 2 ? "SETTINGS" : "FUNCTION", C_WHITE);
            cv_text(x + 8, 21, &FONT_S, FR_SHORT[ES->view[v].func], C_GRAY);
        } else if (fu.page == PG_REC && fu.rec_armed) {
            cv_rect(x + 8, 25, 8, 8, RGB(240, 60, 50));
            cv_text(x + 20, 21, &FONT_S, "ARMED", C_WHITE);
        } else if (fu.page == PG_HOME && eng(ed_slot) == ENG_DRUMS) {   /* (its only HOME page) */
            cv_text(x + 8, 21, &FONT_S, SYN_ENGINE_NAME[eng(ed_slot)], C_WHITE);
        } else if (eng(ed_slot) == ENG_DRUMS && ((fu.page >= PG_EDIT1 && fu.page <= PG_EDIT4) || fu.page == PG_SEQ_SET)) {
            cv_text(x + 8, 21, &FONT_S, SYN_TRACK_NAME[fu.dtrack], C_WHITE);
        } else if (pgp(fu.page)->sub) {
            cv_text(x + 8, 21, &FONT_S, pgp(fu.page)->sub, C_WHITE);
        } else if (v >= 0) {
            cv_text(x + 8, 21, &FONT_S, v == V_SEQ && pv(ES, P_SSRC) ? "RECORD" : FR_NAME[ES->view[v].func], C_WHITE);
        }
        if (fu.page == PG_GLO2 || fu.page == PG_GLO3) {   /* the CPU meter, while GLO2 or GLO3 is open */
            cpu_text(t);
            cv_text(BAT_X - 6 - text_w(&FONT_XS, t), 22, &FONT_XS, t, C_AMB);   /* (left of the battery) */
        }
    }
    if (fu.page == PG_SONG) {            /* (T.3) the song's length: its entries' bars, left of the battery */
        int bars = song_bars(ed_slot);
        t[0] = 0;
        t_cat(t, "TOTAL - ");
        t_int(u, bars);
        t_cat(t, u);
        t_cat(t, bars == 1 ? " BAR" : " BARS");
        cv_text(BAT_X - 6 - text_w(&FONT_XS, t), 22, &FONT_XS, t, C_WHITE);
    }
    draw_battery(now);
    cv_rect(0, TOP_H - 1, 240, 1, C_LINE);
    cv_blit(0, 0);
}

/* ARP STRUM: six strings and when the stroke reaches each (down: the lowest, drawn at the bottom, first), over
 * the 300 ms the slowest strum takes; what the ARP and the SEQ do with it */
static void draw_strum(void)
{
    const int32_t x0 = 30, x1 = 226, top = 14, gap = 15;
    int v = pv(ES, P_STRUM), stroke = pv(ES, P_STROKE), ch = pv(ES, P_SCHORD), ring = pv(ES, P_SRING), k;
    float dt = strum_of(v);
    int32_t px = 0, py = 0;
    char t[40];
    for (k = 0; k < 6; k++) {            /* k 0: the lowest string, at the bottom */
        int32_t y = top + (5 - k) * gap, i = stroke == STK_UP ? 5 - k : k, x;
        x = x0 + (int32_t)((float)i * dt * (float)(x1 - x0) / 0.3f);
        cv_rect(x0 - 8, y, x1 - x0 + 8, 1 + (k < 3), C_LINE);   /* (the lower three thicker) */
        cv_rect(x - 2, y - 2, 5, 5 + (k < 3), v ? C_HI : C_GRAY);
        if (k && v)
            cv_line(px, py, x, y, C_DIM);
        px = x;
        py = y;
    }
    t[0] = 0;
    t_cat(t, !v ? "OFF: CHORDS PLAY AT ONCE"
             : stroke == STK_UP ? "UP: HIGH STRING FIRST"
             : stroke == STK_ALT ? "ALTERNATE: DOWN, UP, DOWN"
             : stroke == STK_FRACTAL ? "FRACTAL: THE WINDOW CHOOSES"
                                     : "DOWN: LOW STRING FIRST");
    text_centre(top + 5 * gap + 14, &FONT_S, t, v ? C_WHITE : C_GRAY);
    t[0] = 0;
    t_cat(t, v ? "ARP: ALL HELD NOTES   " : "ARP: ONE NOTE   ");
    t_cat(t, "SEQ: ");
    t_cat(t, ch == CHD_NOTE ? (v ? "ONE STRING" : "ONE NOTE") : SYN_CHORD_NAME[ch]);
    if (ring)
        t_cat(t, "   RING");
    cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
}

/* DRUMS' pages (section 8.6) */
static uint16_t mix565(uint16_t a, uint16_t b, float t)   /* a to b, t 0..1 */
{
    int32_t k = (int32_t)(f_clamp(t, 0.0f, 1.0f) * 32.0f), r, g, bl;
    r = ((a >> 11) * (32 - k) + (b >> 11) * k) >> 5;
    g = (((a >> 5) & 63) * (32 - k) + ((b >> 5) & 63) * k) >> 5;
    bl = ((a & 31) * (32 - k) + (b & 31) * k) >> 5;
    return (uint16_t)(r << 11 | g << 5 | bl);
}

/* KIT: the 8 pads, each lit as its drum sounds; the edited one outlined, its TUNE and DECAY as bars */
static void draw_kit(void)
{
    int tr;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t x = 4 + (tr & 3) * 59, y = 6 + (tr >> 2) * 64, w = 54, h = 58;
        float l = syn_dst.lvl[tr];
        uint16_t bg = mix565(C_BLACK, C_HI, l * 0.8f);
        cv_rect(x, y, w, h, tr == fu.dtrack ? C_WHITE : C_LINE);
        cv_rect(x + 1, y + 1, w - 2, h - 2, C_BLACK);
        cv_rect(x + 3, y + 3, w - 6, h - 6, bg);
        cv_text(x + (w - text_w(&FONT_XS, SYN_TRACK_NAME[tr])) / 2, y + 8, &FONT_XS, SYN_TRACK_NAME[tr],
                l > 0.4f ? C_BLACK : tr == fu.dtrack ? C_WHITE : C_GRAY);
        {                                /* TUNE: from the middle, -24..24 semitones */
            int32_t tu = pv(ES, P_DTUNE0 + tr) * (w / 2 - 6) / 24;
            cv_rect(tu < 0 ? x + w / 2 + tu : x + w / 2, y + h - 16, (tu < 0 ? -tu : tu) + 1, 3, C_AMB);
        }
        cv_rect(x + 6, y + h - 10, (w - 12) * pv(ES, P_DDEC0 + tr) / 100, 3, C_GRAY);
    }
    cv_text(6, MAIN_H - 22, &FONT_XS, "KEYS 1-8 THE PADS   9-27 FRACT, PITCHED", C_GRAY);
}

static const char *const DR_SHORT[SYN_TRACKS] = {"BD", "SD", "CP", "CH", "OH", "TM", "PC", "FR"};

/* MIX: each track's LEVEL as a bar, its PAN as a dot below; DRIVE as the bar's top tick */
static void draw_dmix(void)
{
    const int32_t top = 10, h = 96;
    int tr;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t x = 6 + tr * 29, lv = pv(ES, P_DLEV0 + tr) * h / 100, pan = pv(ES, P_DPAN0 + tr);
        int32_t dr = pv(ES, P_DDRV0 + tr);
        uint16_t c = tr == fu.dtrack ? C_WHITE : C_HI;
        float l = syn_dst.lvl[tr];
        cv_rect(x, top, 22, h, C_LINE);
        cv_rect(x + 1, top + 1, 20, h - 2, C_BLACK);
        cv_rect(x + 3, top + h - lv, 16, lv, mix565(c == C_WHITE ? C_GRAY : C_DIM, c, 0.5f + 0.5f * l));
        if (dr)
            cv_rect(x + 3, top + h - lv - 3, 16 * dr / 100 + 1, 2, C_AMB);
        hline_dotted(top + h + 14, 6, C_LINE);
        cv_rect(x + 11 + pan * 11 / 50 - 2, top + h + 12, 5, 5, c);
        cv_text(x + (22 - text_w(&FONT_XS, DR_SHORT[tr])) / 2, top + h + 22, &FONT_XS, DR_SHORT[tr],
                tr == fu.dtrack ? C_WHITE : C_GRAY);
    }
}

/* SHAPE and COLOR (Appendix F): each track a column, its three values as bars (a bipolar one from the middle), the
 * edited track lit, each lit as it sounds */
static void draw_dvals(int id0, int id1, int id2)
{
    const int32_t top = 8, h = 34;
    const int ids[3] = {id0, id1, id2};
    int tr, k;
    for (k = 0; k < 3; k++) {
        hline_dotted(top + k * (h + 4) + h / 2, 8, REG[ids[k]].lo < 0 ? C_LINE : C_BLACK);
    }
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t x = 6 + tr * 29;
        uint16_t c = tr == fu.dtrack ? C_WHITE : C_HI;
        float l = syn_dst.lvl[tr];
        for (k = 0; k < 3; k++) {
            int id = ids[k] + tr, v = pv(ES, id), y = top + k * (h + 4);
            cv_rect(x, y, 22, h, C_LINE);
            cv_rect(x + 1, y + 1, 20, h - 2, C_BLACK);
            if (REG[id].lo < 0) {        /* from the middle */
                int32_t d = v * (h / 2 - 2) / REG[id].hi;
                cv_rect(x + 3, d > 0 ? y + h / 2 - d : y + h / 2, 16, (d < 0 ? -d : d) + 1,
                        mix565(C_DIM, c, 0.5f + 0.5f * l));
            } else {
                int32_t d = v * (h - 4) / REG[id].hi;
                cv_rect(x + 3, y + h - 2 - d, 16, d, mix565(C_DIM, c, 0.5f + 0.5f * l));
            }
        }
        cv_text(x + (22 - text_w(&FONT_XS, DR_SHORT[tr])) / 2, top + 3 * (h + 4) + 2, &FONT_XS, DR_SHORT[tr],
                tr == fu.dtrack ? C_WHITE : C_GRAY);
    }
}

/* SEQ, SEQ DRUM and REC: the 8 tracks' steps as they play (an accent full, a hit smaller), the step playing, the
 * edited track lit; on REC the cursor; behind a fractal track, its fractal (Appendix K) */
static void draw_grid(int rec)
{
    const int32_t top = 14, rh = 15, lx = 54;
    int n = clampi(pv(ES, P_SSTEPS), 1, SYN_MAX_STEPS), tr, i, cur = syn_st[ed_slot].seq_playing ? syn_st[ed_slot].seq_step : -1;
    for (tr = 0; tr < SYN_TRACKS; tr++) {
        int32_t y = top + tr * rh, f = pv(ES, P_DFUNC0 + tr);
        char u[8];
        u[0] = f == DF_RECORD ? 'R' : f == DF_EUCLID ? 'E' : 'F';
        u[1] = 0;
        cv_text(2, y + 2, &FONT_T, SYN_TRACK_NAME[tr], tr == fu.dtrack ? C_WHITE : C_GRAY);
        cv_text(lx - 9, y + 2, &FONT_T, u, f == DF_RECORD ? C_DIM : C_AMB);
        if (tr == fu.dtrack)
            cv_rect(lx - 1, y, 240 - lx + 1, 1, C_LINE);
        for (i = 0; i < n; i++) {
            int32_t xa = lx + i * (240 - lx) / n, xb = lx + (i + 1) * (240 - lx) / n, v = syn_drum[tr][i];
            int32_t w = xb - xa - 2;
            uint16_t c = i == cur ? C_WHITE : tr == fu.dtrack ? C_HI : C_AMB;
            if (f >= DF_FRAC0 && !rec) {   /* the fractal at this track's step: how near it is to DENSITY */
                int32_t g = (dr_fv[tr][drum_at(ES, tr, i)] + 127) * (rh - 4) / 254;
                cv_rect(xa + 1, y + rh - 2 - g, w, g, C_LINE);
            }
            if (v == 2)
                cv_rect(xa + 1, y + 2, w, rh - 4, c);
            else if (v == 1)
                cv_rect(xa + 1 + w / 4, y + 4, w - w / 2 > 1 ? w - w / 2 : 1, rh - 8, c);
            else if (i % 4 == 0)
                cv_pset(xa + 1 + w / 2, y + rh / 2, C_DIM);
            else if (i == cur)
                cv_pset(xa + 1 + w / 2, y + rh / 2, C_GRAY);
        }
    }
    if (n > 16) {                        /* (Appendix N) the 16 steps the white keys play: a bar above them */
        int32_t a = drum_page(), b = a + 16 < n ? a + 16 : n;
        int32_t xa = lx + a * (240 - lx) / n, xb = lx + b * (240 - lx) / n;
        cv_rect(xa, top - 6, xb - xa - 1, 2, C_GRAY);
    }
    if (rec) {                           /* the cursor: its column, the edited track's step outlined */
        int32_t i = fu.rec_cur % n, xa = lx + i * (240 - lx) / n, xb = lx + (i + 1) * (240 - lx) / n;
        int32_t y = top + fu.dtrack * rh;
        cv_rect(xa, top - 3, xb - xa - 1, 2, C_WHITE);
        cv_rect(xa, y, xb - xa - 1, 1, C_WHITE);
        cv_rect(xa, y + rh - 1, xb - xa - 1, 1, C_WHITE);
        cv_rect(xa, y, 1, rh, C_WHITE);
        cv_rect(xb - 2, y, 1, rh, C_WHITE);
        if (fu.rec_armed) {
            const char *m = syn_st[ed_slot].seq_playing ? "REC" : "STEP REC";
            int32_t w = text_w(&FONT_XS, m);
            cv_rect(236 - w - 12, MAIN_H - 20, 8, 8, RGB(240, 60, 50));
            cv_text(236 - w, MAIN_H - 22, &FONT_XS, m, C_WHITE);
        }
    }
    {
        char t[48], u[16];
        t[0] = 0;
        t_cat(t, SYN_TRACK_NAME[fu.dtrack]);
        t_cat(t, ": ");
        int f = pv(ES, P_DFUNC0 + fu.dtrack);
        t_cat(t, SYN_DFUNC_NAME[f % DF_N]);
        if (f == DF_EUCLID) {            /* its hits; a fractal's ZOOM and X */
            t_cat(t, " ");
            t_int(u, drum_hits(ES, fu.dtrack));
            t_cat(t, u);
            t_cat(t, " HITS");
        } else if (f >= DF_FRAC0) {
            t_cat(t, " ZOOM ");
            t_int(u, pv(ES, P_DDENS0 + fu.dtrack));
            t_cat(t, u);
            t_cat(t, " X ");
            t_int(u, pv(ES, P_DX0 + fu.dtrack));
            t_cat(t, u);
            t_cat(t, " Y ");             /* (Appendix V) */
            t_int(u, pv(ES, P_DROT0 + fu.dtrack));
            t_cat(t, u);
        }
        cv_text(6, MAIN_H - 22, &FONT_XS, t, C_GRAY);
    }
}

static void draw_main_area(void)
{
    int p = fu.page, v = page_view(p);
    if (fu.rndall) {                     /* (Appendix N.5) ENV + GLO: the question, over any page */
        text_centre(14, &FONT_M, "RANDOMIZE", C_HI);
        text_centre(40, &FONT_M, "ALL PRESETS?", C_HI);
        text_centre(72, &FONT_S, "ARE YOU SURE YOU WANT TO", C_WHITE);
        text_centre(88, &FONT_S, "RANDOMIZE ALL PRESETS?", C_WHITE);
        text_centre(104, &FONT_XS, "EVERY SLOT: NEW SOUNDS, NAMES KEPT", C_GRAY);
        text_centre(124, &FONT_B, "PLAY FOR YES", C_AMB);
        text_centre(146, &FONT_S, "ANY OTHER KEY FOR NO", C_GRAY);
        return;
    }
    switch (p) {
    case PG_HOME:
    case PG_MIX1:                        /* (Appendix K: HOME2 LEVELS and HOME3 TUNING show the scope too) */
    case PG_MIX2:
    case PG_MACRO:                       /* (v3) and HOME4 MACROS */
        if (fu.remake) {                 /* SAVE held at power-on */
            text_centre(20, &FONT_M, "REMAKE PRESETS", C_HI);
            text_centre(52, &FONT_B, "ALL 32 OF EVERY SLOT", C_WHITE);
            text_centre(74, &FONT_S, "THE FACTORY SET: SAVED ONES GO", C_GRAY);   /* (Appendix R) */
            text_centre(108, &FONT_B, "PRESS SAVE TO REMAKE", C_AMB);
            text_centre(130, &FONT_S, "ANY OTHER BUTTON: KEEP THEM", C_GRAY);
            break;
        }
        draw_home();
        break;
    case PG_SAVE: draw_save(); break;
    case PG_REC:
        if (eng(ed_slot) == ENG_DRUMS)
            draw_grid(1);
        else
            draw_rec();
        break;
    case PG_FX1:                         /* (v3.1) a chain place: its effect's picture */
    case PG_FX2:
    case PG_FX3:
    case PG_FX4:
        switch (page_fx(p)) {
        case FX_FILTER: draw_filter(); break;
        case FX_DELAY: draw_delay(); break;
        case FX_CHORUS: draw_chorus(); break;
        case FX_DIST: draw_dist(); break;
        case FX_COMP: draw_comp(); break;
        case FX_REVERB: draw_reverb(); break;
        }
        break;
    case PG_MTX: draw_matrix(); break;
    case PG_ENV1: draw_env(P_ATK, P_DEC, P_SUS, P_REL); break;
    case PG_ENV2: draw_env(P_E2A, P_E2D, P_E2S, P_E2R); draw_unused(MS_ENV2, 0); break;
    case PG_ENV3: draw_env(P_E3A, P_E3D, P_E3S, P_E3R); draw_unused(MS_ENV3, 0); break;   /* (Appendix N) */
    case PG_GLO1: draw_glo(); break;
    case PG_GLO2: draw_slots(); break;
    case PG_GLO3: draw_glo3(); break;
    case PG_GLO4: draw_midi(); break;
    case PG_GLO5: draw_sync(); break;
    case PG_GLO6: draw_scope(4, MAIN_H - 8); break;   /* (Appendix S) the scope, larger */
    case PG_EDIT1:
    case PG_EDIT2:
    case PG_EDIT3:
    case PG_EDIT4:
        if (eng(ed_slot) == ENG_DRUMS && (p > PG_EDIT2 || fu.edit_view == V_OSC)) {
            if (p == PG_EDIT1)
                draw_kit();
            else if (p == PG_EDIT2)
                draw_dmix();
            else if (p == PG_EDIT3)
                draw_dvals(P_DSWP0, P_DBEND0, P_DSNAP0);
            else
                draw_dvals(P_DNOIS0, P_DATK0, P_DVEL0);
            break;
        }
        if (v >= 0)
            draw_view_area(v, 0);
        break;
    case PG_STRUM: draw_strum(); break;
    case PG_SONG: draw_song(); break;
    case PG_SONGS: draw_songs(); break;  /* (v3) */
    case PG_FXCH: draw_fxchain(); break;
    default:
        /* (T.3) SEQ COPY TO LIBRARY: the slot's sequence, as SEQ SETTINGS shows it */
        if (eng(ed_slot) == ENG_DRUMS && (p == PG_SEQ || p == PG_SEQ_SET || p == PG_SEQLIB)) {
            draw_grid(0);
            break;
        }
        if (v >= 0)
            draw_view_area(v, p == PG_ARP_SET || p == PG_SEQ_SET || p == PG_SEQLIB || p == PG_LFO1_SET ||
                              p == PG_LFO2_SET || p == PG_LFO3_SET);
        break;
    }
    draw_off_tag();
}

/* The main area in two halves (Appendix F: the canvas is half its height, the pool's 39 KB for slots 2 and 3's
 * oscillators): fn draws it all each time, clipped to the half; what a drawing remembers (a smoothed scale, the
 * scope's state) it updates in the first pass only (cv_pass2) */
static void main_halves(void (*fn)(void))
{
    int k;
    for (k = 0; k < 2; k++) {
        cv_begin(240, MAIN_H / 2, C_BLACK);
        cv_oy = -k * (MAIN_H / 2);
        cv_pass2 = (uint8_t)k;
        fn();
        cv_oy = 0;
        cv_blit(0, MAIN_Y + (uint32_t)(k * (MAIN_H / 2)));
    }
    cv_pass2 = 0;
}
static void draw_main(void) { main_halves(draw_main_area); }

/* control i's place in its range, 0..1 (0: it has none, e.g. a list of names or a SAVE cell) */
static int ctl_frac(int i, float *f)
{
    int c = page_ctl(i), v = page_view(fu.page);
    const fr_view_t *w = v >= 0 ? &ES->view[v] : 0;
    float x;
    if (c >= 0) {
        int id = ctl_param(c);
        if (REG[id].hi <= REG[id].lo)
            return 0;
        x = (float)(pv(ES, id) - REG[id].lo) / (float)(REG[id].hi - REG[id].lo);
    } else if (IS_SLEV(c)) {
        x = (float)(pv(&slot[SLEV_OF(c)], P_LEVEL) - REG[P_LEVEL].lo) / (float)(REG[P_LEVEL].hi - REG[P_LEVEL].lo);
    } else if (c == C_FXMIX && FX_MIX_ID[pv(ES, P_FX1 + fu.fxsel) % FX_N] >= 0) {   /* (v3) the effect's DRY/WET */
        int m = FX_MIX_ID[pv(ES, P_FX1 + fu.fxsel) % FX_N];
        x = (float)(pv(ES, m) - REG[m].lo) / (float)(REG[m].hi - REG[m].lo);
    } else if (IS_WIN(c) && w && w->func == FR_SKETCH && c != C_FUNC) {   /* the pen; SMOOTH */
        if (c == C_ZOOM)
            x = (float)(w->detail % FR_SK_N) / (float)(FR_SK_N - 1);
        else if (c == C_X)
            x = (float)fr_sk_get(w, w->detail % FR_SK_N) / (float)(FR_SK_LV - 1);
        else if (c == C_Y)
            x = (float)w->rsv * 0.5f;
        else
            return 0;
    } else if (IS_WIN(c) && w) {
        int is2d = fr_is2d(w->func);
        switch (c) {
        case C_ZOOM:
            if (fr_zoom_max(w->func) <= 0)   /* (STRING, CHAOS: no ZOOM) */
                return 0;
            {
                int lo = zoom_lo(v, w->func);
                x = f_clamp((float)(w->zoom - lo) / (float)(fr_zoom_max(w->func) - lo), 0.0f, 1.0f);
            }
            break;
        case C_X: x = is2d ? (fr_re_centre(w) + 2.0f) * 0.25f : (float)(w->x >> 8) * (1.0f / 16777216.0f); break;
        case C_Y: x = 0.5f + w->y * (is2d ? 0.25f : 0.5f); break;
        case C_MORPH: x = (float)w->morph * 0.001f; break;
        case C_MORPH2: x = (float)w->morph2 * 0.001f; break;
        case C_DETAIL:
            if (fr_is_basic(w->func))
                return 0;
            x = (float)w->detail * 0.01f;
            break;
        case C_EDGE:
            if (is2d)
                return 0;
            x = (float)w->edge / (float)(FR_NEDGE - 1);
            break;
        case C_FUNC:
            x = v == V_SEQ ? (pv(ES, P_SSRC) ? (float)FR_NWIN : (float)w->func) / (float)FR_NWIN
                : is_osc(v) ? (float)w->func / (float)(FR_NFUNC - 1)
                            : (float)w->func / (float)(FR_NWIN - 1);
            break;
        default: return 0;
        }
    } else if (c == C_MDEP) {
        x = (float)(ES->mtx[fu.mrow].depth + 100) * 0.005f;
    } else {
        return 0;
    }
    *f = f_clamp(x, 0.0f, 1.0f);
    return 1;
}

/* the footer: per knob, its name, its value (as large as fits) and a track: where the value sits in its range,
 * and, while the matrix moves it (section 3.2), where it is now (amber, from the set value's white tick) */
static int fx_page_idle(void)            /* (v3) an FX page whose effect is off: its values dimmed */
{
    return page_fx(fu.page) != FX_NONE && !fx_live(ES, page_fx(fu.page));
}

static void draw_foot(void)
{
    char u[16];
    int i, idle = fx_page_idle();
    uint32_t now = plat_ms();
    cv_begin(240, FOOT_H, C_BLACK);
    cv_rect(0, 0, 240, 1, C_LINE);
    for (i = 0; i < 4; i++) {
        int soon = page_ctl(i) == C_SOON, lit = fu.turned_at[i] && now - fu.turned_at[i] < LIT_MS;
        int id = ctl_id(page_ctl(i), page_view(fu.page)), modded = id >= 0 && mod_routed(ES, id);
        int32_t x = i * 60;
        float f;
        const felucca_font_t *vf;
        if (i)
            cv_rect(x, 4, 1, FOOT_H - 8, C_LINE);
        cv_text(x + 4, 1, &FONT_XS, ctl_name(i), soon ? C_DIM : modded ? C_AMB : C_GRAY);
        ctl_value(i, u);                 /* the large font if it fits the cell's 54 px, else smaller */
        vf = text_w(&FONT_M, u) <= 54 ? &FONT_M : text_w(&FONT_B, u) <= 54 ? &FONT_B : &FONT_XS;
        {
            int n = 0;
            while (u[n])
                n++;
            while (n > 1 && text_w(vf, u) > 55)
                u[--n] = 0;
        }
        cv_text(x + 4, vf == &FONT_M ? 11 : vf == &FONT_B ? 15 : 17, vf, u,
                soon ? C_DIM : lit ? C_WHITE : idle ? C_GRAY : C_HI);
        if (!soon && ctl_frac(i, &f)) {
            const int32_t tx = x + 4, tw = 52, ty = FOOT_H - 4;
            int32_t b = tx + (int32_t)(f * (float)(tw - 1));
            cv_rect(tx, ty, tw, 2, C_LINE);
            if (modded) {                /* the value now: the set one plus the matrix's offset */
                float g = f_clamp(f + mod_sum(ES, id), 0.0f, 1.0f);
                int32_t m = tx + (int32_t)(g * (float)(tw - 1));
                if (m >= b)
                    cv_rect(b, ty - 1, m - b + 1, 4, C_AMB);
                else
                    cv_rect(m, ty - 1, b - m + 1, 4, C_AMB);
                cv_rect(m - 1, ty - 3, 3, 6, C_AMB);
                cv_rect(b, ty - 3, 1, 6, C_WHITE);
            } else {
                cv_rect(tx, ty, b - tx + 1, 2, lit ? C_WHITE : C_GRAY);
            }
        }
    }
    cv_blit(0, FOOT_Y);
}
