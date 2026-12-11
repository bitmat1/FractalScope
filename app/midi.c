/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: MIDI CC in and out, Program Change (Appendix M).
 * (Part of app.c's unity build, which includes the parts in order: each sees the ones before it.) */
/* ============================================================ MIDI CC (Appendix M) */
/* the fixed map: a CC sets its value as if the knob were turned to that place in its range */
static const struct { uint8_t cc; int16_t id; } CC_MAP[] = {
    {5, P_GLIDE}, {7, P_LEVEL}, {10, P_PAN}, {71, P_RES}, {72, P_REL}, {73, P_ATK}, {74, P_CUT}, {75, P_DEC},
    {76, P_LRATE}, {77, P_L2RATE}, {78, P_L3RATE}, {91, P_RVSEND}, {92, P_DMIX}, {93, P_CMIX}, {94, P_XAMT},
    {114, P_MOD1}, {115, P_MOD2}, {116, P_MOD3}, {117, P_MOD4}};   /* (v3: 114-117 the macros, OSC4's before) */
#define NCC_MAP ((int)(sizeof CC_MAP / sizeof CC_MAP[0]))
#define CC_K0 20                         /* CC 20..23: K1..K4 of the page shown (the edited slot's) */
#define CC_WIN0 102                      /* CC 102..113: OSC1..OSC3's ZOOM, X, Y, MORPH (slots 1-3) */
static const uint8_t OSCV[SYN_OSC] = {V_OSC, V_OSC2, V_OSC3};

static int cc_id(const slot_t *sl, int id)   /* a synced LFO's RATE: its division, as the knob turns it */
{
    if (id == P_LRATE && pv(sl, P_LSYNC))
        return P_LDIV;
    if (id == P_L2RATE && pv(sl, P_L2SYNC))
        return P_L2DIV;
    if (id == P_L3RATE && pv(sl, P_L3SYNC))   /* (Appendix O) */
        return P_L3DIV;
    return id;
}
static int cc_to(int id, int v) { return REG[id].lo + (v * (REG[id].hi - REG[id].lo) + 63) / 127; }
static int cc_from(int id, int x)
{
    int r = REG[id].hi - REG[id].lo;
    return r > 0 ? clampi(((x - REG[id].lo) * 127 + r / 2) / r, 0, 127) : 0;
}

static int win_what(int c)               /* a window control as the CCs number it: 0 ZOOM, 1 X, 2 Y, 3 MORPH (-1) */
{
    return c == C_ZOOM ? 0 : c == C_X ? 1 : c == C_Y ? 2 : c == C_MORPH ? 3 : -1;
}

static void cc_win_set(fr_view_t *w, int what, int v)   /* v 0..127 across the value's range */
{
    switch (what) {
    case 0: w->zoom = (int16_t)(v * fr_zoom_max(w->func) / 127); break;
    case 1: w->x = (uint32_t)v << 25; break;   /* (the whole period; the 2-D pan range) */
    case 2: w->y = (float)(v - 64) * (fr_is2d(w->func) ? 1.5f : 2.0f) * (1.0f / 64.0f); break;
    default: w->morph = (uint16_t)(v * FR_MORPH_MAX / 127); break;
    }
}

static int cc_win_get(const fr_view_t *w, int what)
{
    int zm = fr_zoom_max(w->func);
    switch (what) {
    case 0: return zm > 0 ? clampi(w->zoom * 127 / zm, 0, 127) : 0;
    case 1: return (int)(w->x >> 25);
    case 2: return clampi(64 + (int)(w->y * 64.0f / (fr_is2d(w->func) ? 1.5f : 2.0f)), 0, 127);
    default: return clampi(w->morph * 127 / FR_MORPH_MAX, 0, 127);
    }
}

static void cc_send(int s, uint32_t cc, int v)   /* CC OUT (CC on IN + OUT): on the slot's channel, over USB */
{
    if (glob[P_MCC] == CC_INOUT)
        plat_midi_send(0x0Bu | (0xB0u | mch_out(s)) << 8 | cc << 16 | (uint32_t)(v & 127) << 24, TO_USB);
}

static void cc_out_param(int id, int x)  /* a knob turned a value of the fixed map */
{
    int i;
    for (i = 0; i < NCC_MAP; i++)
        if (cc_id(ES, CC_MAP[i].id) == id)
            cc_send(ed_slot, CC_MAP[i].cc, cc_from(id, x));
}

static void cc_out_win(int v, int c, const fr_view_t *w)   /* ... or an oscillator's ZOOM, X, Y or MORPH */
{
    int o, what = win_what(c);
    if (what < 0 || !hyb(ed_slot) || w->func == FR_SKETCH)
        return;
    for (o = 0; o < SYN_OSC; o++)
        if (OSCV[o] == v)
            cc_send(ed_slot, (uint32_t)(CC_WIN0 + 4 * o + what), cc_win_get(w, what));
}

static void cc_apply(int s, int cc, int v)   /* a CC for slot s (main loop) */
{
    slot_t *sl = &slot[s];
    uint8_t keep = ed_slot;
    int i, id = -1, wv = -1, what = -1;
    for (i = 0; i < NCC_MAP; i++)
        if (CC_MAP[i].cc == cc)
            id = cc_id(sl, CC_MAP[i].id);
    if (cc >= CC_K0 && cc < CC_K0 + 4 && s == ed_slot) {   /* the knobs on screen: a value, or a window's */
        int c = page_ctl(cc - CC_K0);
        if (c >= 0)
            id = ctl_param(c);
        else if (win_what(c) >= 0 && page_view(fu.page) >= 0) {
            wv = page_view(fu.page);
            what = win_what(c);
        }
    }
    if (cc >= CC_WIN0 && cc < CC_WIN0 + 4 * SYN_OSC && hyb(s)) {
        wv = OSCV[(cc - CC_WIN0) / 4];
        what = (cc - CC_WIN0) % 4;
    }
    ed_slot = (uint8_t)s;                /* (param_changed and view_changed act on the edited slot) */
    if (wv >= 0 && sl->view[wv].func != FR_SKETCH) {
        cc_win_set(&sl->view[wv], what, v);
        view_changed(wv);
    }
    if (id >= 0 && par_in_eng(id, eng(s))) {
        int x = cc_to(id, v);
        if (x != pv(sl, id)) {
            pset(sl, id, x);
            param_changed(id);
        }
    }
    ed_slot = keep;
}

static void pc_out(int s)                /* (PROGRAM on, Appendix Q) the preset slot s just loaded, as a Program
                                            Change on its channel: 128, s * 32 + preset - 1; SLOT, preset - 1 */
{
    uint32_t n = (uint32_t)(slot[s].preset - 1) & 31u;
    if (glob[P_MPC] == PC_OFF)
        return;
    if (glob[P_MPC] == PC_128)
        n += (uint32_t)s * NPRESETS;
    plat_midi_send(0x0Cu | (0xC0u | mch_out(s)) << 8 | (n & 127u) << 16, TO_USB);
}

static void slot_edit(int s)             /* the edited slot: its engine, colour, pages and destinations (ALGO) */
{
    char t[24] = "SLOT ", u[8];
    int k;
    for (k = 0; k < SYN_NLFO; k++)       /* (the slot left: its LFOs only while a row reads them, not for a page) */
        syn_par[ed_slot].lfo_on[k] = row_uses(ES, k == 0 ? MS_LFO1 : k == 1 ? MS_LFO2 : MS_LFO3);
    ed_slot = (uint8_t)s;
    slot_palette(ed_slot);
    dst_init(eng(ed_slot));
    if (!pg_ok(fu.page))
        go_page(PG_HOME);
    if (fu.page == PG_SEQLIB) {          /* (T.3) SEQ COPY TO LIBRARY: SOURCE the new slot's own preset's */
        fu.sl_place = (uint8_t)((ES->preset - 1) % NPRESETS);
        fu.sl_arm = 0;
    }
    fu.mrow = fu.mtop = 0;
    t_int(u, ed_slot + 1);
    t_cat(t, u);
    app_say(t, SYN_ENGINE_NAME[eng(ed_slot)]);
    fu.pre_pending = 0;
    settings_touch();
    fu.redraw |= RD_ALL;
}

static void cc_frame(void)               /* the CCs and Program Changes that came in */
{
    while (cc_qr != cc_qw) {
        uint32_t e = cc_q[cc_qr % CC_Q];
        int s = (int)(e >> 24) % NSLOTS, n = (int)(e >> 8 & 0x7Fu);
        cc_qr++;
        if (e >> 16 & 1u) {              /* Program Change n: preset n + 1 (of 32), at once; on 128, slot n / 32's
                                            (Appendix Q), which becomes the edited slot. Not sent back */
            char t[16] = "PROGRAM ", u[8];
            if (glob[P_MPC] == PC_128) {
                s = n / NPRESETS % NSLOTS;
                if (s != ed_slot)
                    slot_edit(s);
            }
            slot_from_preset(s, n % NPRESETS + 1);
            slot_loaded(s);
            settings_touch();
            if (s == ed_slot) {
                fu.pre_pending = 0;
                t_int(u, n % NPRESETS + 1);
                t_cat(t, u);
                app_say(t, ES->name);
            }
        } else {
            cc_apply(s, n, (int)(e & 0x7Fu));
        }
    }
}
