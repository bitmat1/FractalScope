/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope's host harness: the real app.c and DSP against a simulated FM-1 (keys, buttons, encoders, MIDI, the store,
 * a 240x240 RGB565 screen, the audio interrupt), driven by a script. Writes screenshots (PPM) and recordings (WAV),
 * and checks values (expect) and the audio (no NaN, no silence where sound is expected, no hard clipping).
 *
 *   sim SCRIPT OUTDIR
 *
 * Script lines: frames N | key K down [VEL [PRESS]] | key K up | press NAME | long NAME | hold NAME | release NAME |
 *   enc NAME D [fast|slow] | midi on N V [CH] | midi off N [CH] | midi cc N V [CH] | midi pc N [CH] |
 *   midi clock N BPM | midi start | midi stop | midi cont | midi spp N | blip NAME K | msdrift 0|1 | shot FILE | rec FILE | recstop [MIN_RMS] | expect WHAT VALUE |
 *   atleast WHAT VALUE | atmost WHAT VALUE | reboot | v1store | v4store | v3store | v10store | intro | midiclear | jack in|out | battery RAW [CHARGING] |
 *   sysex F0 .. F7 | sysex_file FILE | sysex_log FILE|off | usb on|off | webdata FILE | # comment
 *
 * msdrift 1: plat_ms() moves on 1 ms at each call within a frame (time passing in a slow frame); 0: off.
 * blip NAME K: NAME held for one read of the buttons only, the Kth from now (a press quicker than a frame), then a
 * frame. press: down one frame, then up. long: down 36 frames (600 ms: past a 500 ms long press), then up.
 * enc NAME D: D detents read at once, in one frame. fast: one detent a frame (17 ms apart: an encoder spun quickly);
 * slow: one detent every 5 frames (83 ms apart: turned slowly).
 * expect: the app's checks (app_expect), and the harness's own: lit_NAME, dim_NAME, mid_NAME (a button's light; NAME as
 * for press, PLAYG for PLAY's green LED, or KEYn for key n's), red (PLAY's red), store_N (bytes in store object N,
 * -1 none), saves_N (times object N was written); MIDI out since the last midiclear: midi_ons (note-ons), midi_on_N
 * (note-ons of note N), midi_ch_N (note-ons on channel N), midi_distinct (different notes), midi_repeats (a note-on of
 * the same note as the one before), midi_rt_ticks, midi_rt_start, midi_rt_stop (MIDI clock out), midi_cc_N (CC N
 * messages out), midi_cc_last_N (CC N's last value out), midi_pc (the last Program Change out + 1; 0 none).
 * midi clock N BPM: N clock ticks at that tempo, stamped where they land (time passes between them: frames run). 
 * v1store: the settings object as v1 saved it (app_host_v1store). v4store: slot 2's first bank as Appendix F saved it
 * (app_host_v4store). v3store: slot 1's first bank as Appendix G .. M saved it, FRB3 (app_host_v3store). v10store:
 * slot 1's first bank as Appendix N saved it, version 10 (app_host_v10store).
 * (Appendix P) sysex: a frame from the computer (hex bytes), to app_sysex; sysex_file: each frame of OUTDIR/FILE in
 * turn; sysex_log: every frame the app sends from now on, appended raw to OUTDIR/FILE (sx_frames, sx_bytes count them);
 * usb off: no computer (plat_sysex_send fails, plat_usb_session 0), usb on: a new one. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "plat.h"
#include "app.h"                    /* first, as device/unity.c has it */
#include "host_font.h"

/* ---------------------------------------------------------------- platform */
static uint64_t sim_samples;             /* audio frames since the start: the clock */
static uint32_t sim_btn, sim_keys, sim_vel[NKEYS], sim_press[NKEYS];
static int32_t sim_enc[NE];
static uint32_t midi_q[64], midi_qn;
static uint32_t midi_qt[64], midi_t24;   /* (Appendix M) each message's time (plat_ticks24's units); the last read's */
static uint32_t rt_ticks, rt_start, rt_stop, cc_out_n[128], sim_pc_out;
static int cc_out_last[128];
#define SIM_OBJS 40                      /* store objects the harness keeps (the device: APP_STORE_MAP's) */
static uint8_t store[SIM_OBJS][PLAT_STORE_MAX];
static int store_len[SIM_OBJS];          /* -1: never written (main sets it) */
static uint32_t store_saves[SIM_OBJS];
static uint32_t led_btn, led_keys, led_dim_btn, led_dim_keys, led_mid_btn, led_mid_keys, midi_out_count;
static int led_glow, led_red;
static uint32_t mo_on[128], mo_ons, mo_repeats;   /* MIDI out note-ons since midiclear */
static uint32_t mo_ch[16];               /* ... on each channel */
static int mo_last = -1;

static uint32_t ms_drift, ms_calls;      /* msdrift: each plat_ms call in a frame 1 ms more than the last (a slow
                                          * frame on the FM-1: time passes while the app works) */
uint32_t plat_ms(void) { return (uint32_t)(sim_samples * 1000u / 44100u) + (ms_drift ? ms_calls++ : 0u); }
static uint32_t blip_btn, blip_left;     /* blip: a button held for one read only, blip_left reads from now */
uint32_t plat_buttons(void)
{
    uint32_t b = sim_btn;
    if (blip_left && !--blip_left)       /* (a press shorter than the app's frame: between two of its reads) */
        b |= blip_btn;
    return b;
}
int32_t plat_enc(int role)
{
    int32_t d = sim_enc[role];
    sim_enc[role] = 0;
    return d;
}
/* (Appendix P) SysEx out: each frame counted, and appended to the sysex_log file (raw, as a .syx) */
static uint32_t sx_frames_out, sx_bytes_out, sim_session = 1, sx_room = 384u;   /* (fm1-base's ring: 128 packets of 3) */
static FILE *sx_log;
int plat_sysex_send(const uint8_t *frame, uint32_t n)
{
    if (!sim_session)
        return -1;
    sx_frames_out++;
    sx_bytes_out += n;
    if (sx_log)
        fwrite(frame, 1, n, sx_log);
    return 0;
}
uint32_t plat_sysex_room(void) { return sim_session ? sx_room : 0u; }   /* (the computer reads at once) */
uint32_t plat_sysex_queued(void) { return 0u; }
uint32_t plat_usb_session(void) { return sim_session; }

int plat_midi_in(uint32_t *pkt, int *port)
{
    uint32_t i;
    if (!midi_qn)
        return 0;
    *pkt = midi_q[0];
    midi_t24 = midi_qt[0];
    *port = PORT_USB;
    for (i = 1; i < midi_qn; i++) {
        midi_q[i - 1] = midi_q[i];
        midi_qt[i - 1] = midi_qt[i];
    }
    midi_qn--;
    return 1;
}
uint32_t plat_midi_in_t24(void) { return midi_t24; }
int plat_midi_rt(uint32_t pkt)           /* (Appendix M) the clock out */
{
    uint32_t st = pkt >> 8 & 0xFFu;
    rt_ticks += st == 0xF8u;
    rt_start += st == 0xFAu;
    rt_stop += st == 0xFCu;
    return 1;
}
void plat_midi_send(uint32_t pkt, uint32_t to)
{
    (void)to;
    midi_out_count++;
    if ((pkt >> 12 & 0xFu) == 0xBu) {    /* a CC */
        cc_out_n[pkt >> 16 & 0x7Fu]++;
        cc_out_last[pkt >> 16 & 0x7Fu] = (int)(pkt >> 24 & 0x7Fu);
    }
    if ((pkt >> 12 & 0xFu) == 0xCu)
        sim_pc_out = (pkt >> 16 & 0x7Fu) + 1u;
    if ((pkt >> 12 & 0xFu) == 0x9u && (pkt >> 24 & 0x7Fu)) {   /* a note-on */
        int n = (int)(pkt >> 16 & 0x7Fu);
        mo_on[n]++;
        mo_ons++;
        mo_ch[pkt >> 8 & 0xFu]++;
        mo_repeats += n == mo_last;
        mo_last = n;
    }
}
int plat_store_load(uint32_t obj, void *dst, uint32_t max)
{
    if (obj >= SIM_OBJS || store_len[obj] < 0 || (uint32_t)store_len[obj] > max)
        return -1;
    memcpy(dst, store[obj], (size_t)store_len[obj]);
    return store_len[obj];
}
int plat_store_save(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= SIM_OBJS || len > PLAT_STORE_MAX)
        return -8;
    memcpy(store[obj], src, len);
    store_len[obj] = (int)len;
    store_saves[obj]++;
    return 0;
}
void plat_lights(uint32_t buttons, uint32_t keys, uint32_t dim_buttons, uint32_t dim_keys, int glow)
{
    led_btn = buttons;
    led_keys = keys;
    led_dim_btn = glow ? dim_buttons & ~buttons : 0;
    led_dim_keys = glow ? dim_keys & ~keys : 0;
    led_glow = glow;
}
void plat_lights_mid(uint32_t buttons, uint32_t keys)
{
    led_mid_btn = buttons;
    led_mid_keys = keys;
}
void plat_play_red(int red) { led_red = red; }
void plat_glow(int on) { led_glow = on; }
void plat_leds(uint32_t buttons, uint32_t keys)   /* the simple form: the unlit buttons glow if plat_glow(1) */
{
    plat_lights(buttons, keys, led_glow ? ((1u << NB) - 1u) : 0u, 0u, led_glow);
}
uint32_t plat_ticks24(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 24000000u + (uint64_t)ts.tv_nsec * 24u / 1000u);
}
uint32_t plat_xruns(void) { return 0; }
void plat_stats_enable(int on) { (void)on; }   /* (Appendix W: the device's debug stats; none here) */
static int sim_jack;                     /* "jack in" / "jack out": headphones in the jack */
int plat_headphones(void) { return sim_jack; }
static int32_t sim_batt = 620;           /* "battery RAW [CHARGING]": the battery's reading (ADC counts; 620 full) */
static int sim_chg;                      /* and plat_battery_charging (0 on the cell, 1 5 V, 2 charging) */
int32_t plat_battery_raw(void) { return sim_batt; }
int plat_battery_charging(void) { return sim_chg; }
const uint8_t *plat_chip_uid(void)
{
    static const uint8_t uid[16] = {0x46, 0x52, 0x41, 0x43, 0x54, 0x41, 0x4c, 0x01,
                                    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
    return uid;
}
int plat_dev_id(void) { return 0x5EED; }

/* touch (lib/touch.h): the keys and their velocities */
static void touch_on(int on) { (void)on; }
static void touch_poll(void) {}
static uint32_t touch_keys(void) { return sim_keys; }
static uint8_t touch_vel(uint32_t k) { return (uint8_t)sim_vel[k % NKEYS]; }
static uint8_t touch_pressure(uint32_t k) { return (uint8_t)sim_press[k % NKEYS]; }

/* the screen reader (announce.c): off */
#define ANN_NOW 1u
static int ann_on(void) { return 0; }
static void ann_say(const char *a, const char *b, uint32_t f) { (void)a; (void)b; (void)f; }
static void ann_tick(uint32_t now) { (void)now; }

/* ------------------------------------------------- the screen (gfx.c's API) */
#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define C_BLACK 0x0000u
#define C_WHITE 0xFFFFu
#define NEUTRALS RGB(34, 34, 40), RGB(74, 74, 82), RGB(150, 150, 158)
typedef struct {                         /* as gfx.c has it */
    const char *name;
    uint16_t c[5];
} palette_t;
static const palette_t PALETTES[] = {
    {"GREEN", {NEUTRALS, RGB(80, 220, 120), RGB(150, 255, 175)}},
    {"AMBER", {NEUTRALS, RGB(232, 136, 30), RGB(255, 184, 70)}},
    {"CYAN", {NEUTRALS, RGB(60, 180, 235), RGB(150, 225, 255)}},
    {"RED", {NEUTRALS, RGB(232, 76, 60), RGB(255, 132, 112)}},
    {"MONO", {NEUTRALS, RGB(196, 196, 202), RGB(236, 236, 240)}},
};
#define NPALETTES (sizeof(PALETTES) / sizeof(PALETTES[0]))
static uint16_t pal[5];
#define C_LINE pal[0]
#define C_DIM pal[1]
#define C_GRAY pal[2]
#define C_AMB pal[3]
#define C_HI pal[4]
static void palette_set(uint32_t i) { memcpy(pal, PALETTES[i % NPALETTES].c, sizeof pal); }

static uint16_t fb[240 * 240];
#define CV_MAX APP_CANVAS_PX             /* as gfx.c has it */
static uint16_t cv_px[CV_MAX];
static uint32_t cv_w, cv_h, cv_cuts;
static int32_t cv_oy;                    /* rows drawn shifted by this (gfx.c's: a canvas drawn in bands) */

static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{
    uint32_t i, j;
    for (j = y; j < y + h && j < 240; j++)
        for (i = x; i < x + w && i < 240; i++)
            fb[j * 240 + i] = c;
}
static void cv_begin(uint32_t w, uint32_t h, uint16_t bg)
{
    uint32_t i;
    if (w * h > CV_MAX) {
        h = CV_MAX / w;
        cv_cuts++;
    }
    cv_w = w;
    cv_h = h;
    cv_oy = 0;
    for (i = 0; i < w * h; i++)
        cv_px[i] = bg;
}
static void cv_blit(uint32_t x, uint32_t y)
{
    uint32_t i, j;
    for (j = 0; j < cv_h && y + j < 240; j++)
        for (i = 0; i < cv_w && x + i < 240; i++)
            fb[(y + j) * 240 + x + i] = cv_px[j * cv_w + i];
}
static inline void cv_pset(int32_t x, int32_t y, uint16_t c)
{
    y += cv_oy;
    if ((uint32_t)x < cv_w && (uint32_t)y < cv_h)
        cv_px[(uint32_t)y * cv_w + (uint32_t)x] = c;
}
static void cv_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    int32_t i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++)
            cv_pset(i, j, c);
}
static void cv_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)
{
    int32_t dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        int32_t e2 = 2 * e;              /* (both tests on the error before either step: else it can miss the end) */
        cv_pset(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        if (e2 >= dy) {
            e += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            e += dx;
            y0 += sy;
        }
    }
}
static uint16_t blend(uint16_t bg, uint16_t fg, uint32_t a)
{
    uint32_t r = ((fg >> 11) * a + (bg >> 11) * (255u - a)) / 255u;
    uint32_t g = (((fg >> 5) & 63u) * a + ((bg >> 5) & 63u) * (255u - a)) / 255u;
    uint32_t b = ((fg & 31u) * a + (bg & 31u) * (255u - a)) / 255u;
    return (uint16_t)(r << 11 | g << 5 | b);
}
static int32_t cv_text(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    for (; *s; s++) {
        uint32_t ch = (uint8_t)*s, gi, i, j;
        if (ch < f->first || ch > f->last)
            ch = '?';
        gi = ch - f->first;
        for (j = 0; j < f->h; j++)
            for (i = 0; i < f->w[gi]; i++) {
                uint32_t a = f->alpha[f->off[gi] + j * f->w[gi] + i];
                int32_t px = x - f->pad + (int32_t)i, py = y + (int32_t)j + cv_oy;
                if (a && (uint32_t)px < cv_w && (uint32_t)py < cv_h)
                    cv_px[py * (int32_t)cv_w + px] = blend(cv_px[py * (int32_t)cv_w + px], c, a);
            }
        x += f->adv[gi];
    }
    return x;
}
static int32_t text_w(const felucca_font_t *f, const char *s)
{
    int32_t w = 0;
    for (; *s; s++) {
        uint32_t ch = (uint8_t)*s;
        if (ch < f->first || ch > f->last)
            ch = '?';
        w += f->adv[ch - f->first];
    }
    return w;
}

/* ------------------------------------------------------------------ the app */
#include "../app/app.c"

/* ------------------------------------------------- (Appendix P) the web editor's data */
/* "webdata FILE": everything web/editor needs to show and edit a preset, from the app's own tables: the preset's
 * layout, every value (its range, default, and the text the screen shows for each of its values), the pages as
 * sections for each engine (the windows, the matrix, the steps and the drums' tracks spelled out), the functions,
 * the matrix's sources and destinations. Written as JavaScript (FRACTAL_DATA), for a <script> and for node. */
static FILE *wd;
static void wd_str(const char *s)
{
    fputc('"', wd);
    for (; s && *s; s++) {
        if ((unsigned char)*s < 0x20u) {   /* (the texts' separator: \x1f) */
            fprintf(wd, "\\u%04x", (unsigned char)*s);
            continue;
        }
        if (*s == '"' || *s == '\\')
            fputc('\\', wd);
        fputc(*s, wd);
    }
    fputc('"', wd);
}
#define WD_MAXT 400
static char *wd_tab[WD_MAXT];            /* the value texts, each table once: every value's, joined by \x1f */
static int wd_ntab;
static int wd_table(int id)              /* the index of id's table of texts */
{
    static char buf[64 * 1024];
    int v, k, n = 0;
    for (v = REG[id].lo; v <= REG[id].hi; v++) {
        char o[48] = "";
        par_fmt(id, v, o);
        n += snprintf(buf + n, sizeof buf - (size_t)n, "%s%s", v > REG[id].lo ? "\x1f" : "", o);
    }
    for (k = 0; k < wd_ntab; k++)
        if (!strcmp(wd_tab[k], buf))
            return k;
    wd_tab[wd_ntab] = strdup(buf);
    return wd_ntab++;
}
static int wd_hidden(int id)             /* not shown: retired, the engine, the matrix's own, the windows' (shown as
                                            windows), the LFOs' and ENV2's old switches (on by the matrix now) */
{
    const param_t *r = &REG[id];
    return t_eq(r->page, "OLD") || t_eq(r->page, "---") || id == P_ENGINE || r->scope == SC_VIRT ||
           r->scope == SC_ROW || r->scope == SC_VIEW || id == P_ENV2_ON || id == P_LFO1_ON || id == P_LFO2_ON ||
           id == P_SSRC;                 /* (the SEQ window's RECORD: its FUNCTION list) */
}
static const page_t *wd_page(int p, int e)   /* page p as engine e has it (0: not at all) */
{
    if (p == PG_SAVE)
        return 0;
    if (e != ENG_DRUMS)
        return &PG[p];
    if (p == PG_MIX1 || p == PG_MIX2 || p == PG_ARP || p == PG_ARP_SET || p == PG_STRUM || p == PG_ENV1 ||
        p == PG_ENV2 || p == PG_ENV3 || (is_opage(p) && p > PG_EDIT4))
        return 0;
    if (is_opage(p))
        return &PG_DRM[p - PG_EDIT1];
    if (p == PG_SEQ || p == PG_SEQ_SET)
        return &PG_DRM[4 + p - PG_SEQ];
    if (p == PG_REC)
        return &PG_DRM[6];
    return &PG[p];
}
static int wd_first;
static uint8_t wd_placed[NPARAM];
static void wd_item(const char *k, int a, int b)
{
    fprintf(wd, "%s{\"k\":\"%s\",\"a\":%d,\"b\":%d}", wd_first ? "" : ",", k, a, b);
    wd_first = 0;
}
static int wd_other(int id, int e)       /* a value not on a page, shown under MORE: engine e's own */
{
    const char *g = REG[id].page;
    if (!par_in_eng(id, e) || (id >= P_DX0 && id < P_DX0 + SYN_TRACKS && e != ENG_DRUMS))
        return 0;
    if (e != ENG_DRUMS)                  /* (slots 1-3: GLO1's SCALE and ROOT, not their own) */
        return id != P_SCALE && id != P_ROOT;
    return !(g[0] == 'E' && g[1] == 'N' && g[2] == 'V');   /* (DRUMS has no envelopes) */
}
static void wd_param(int id, int e)
{
    static const int16_t SYNCED[][3] = {{P_LRATE, P_LDIV, P_LSYNC}, {P_L2RATE, P_L2DIV, P_L2SYNC},
                                        {P_L3RATE, P_L3DIV, P_L3SYNC}, {P_DTIME, P_DDIV, P_DSYNC}};
    int k;
    (void)e;
    if (wd_hidden(id) || wd_placed[id])
        return;
    if (P_IS_DRUM(id) || (id >= P_DX0 && id < P_DX0 + SYN_TRACKS)) {   /* a track's: the eight tracks' together */
        int base = id - (id >= P_DX0 && id < P_DX0 + SYN_TRACKS ? id - P_DX0 : P_DTRACK(id));
        for (k = 0; k < SYN_TRACKS; k++)
            wd_placed[base + k] = 1;
        wd_item("tracks", base, 0);
        return;
    }
    wd_placed[id] = 1;
    for (k = 0; k < 4; k++)
        if (SYNCED[k][0] == id) {        /* its free value, shown while SYNC is off; the synced one while on */
            wd_item("p", id, -1 - SYNCED[k][2]);
            wd_placed[SYNCED[k][1]] = 1;
            wd_item("p", SYNCED[k][1], 1 + SYNCED[k][2]);
            return;
        }
    wd_item("p", id, 0);
}
static void wd_engine(int e)
{
    int g, p, i, k, nsec = 0;
    uint8_t win[NVIEW] = {0}, mtx = 0;
    memset(wd_placed, 0, sizeof wd_placed);
    fprintf(wd, "[");
    for (g = 0; g < NGROUP; g++)
        for (p = GROUP[g].first; p < GROUP[g].first + GROUP[g].n; p++) {
            const page_t *pg = wd_page(p, e);
            int v, glob_only = 1;
            char *sb = 0;
            size_t sl = 0;
            FILE *keep = wd;
            if (!pg)
                continue;
            v = pg->view == V_CTX ? V_OSC : pg->view;
            wd = open_memstream(&sb, &sl);   /* (the section, kept only if something new is on it) */
            fprintf(wd, "{\"t\":");
            wd_str(pg->title);
            fprintf(wd, ",\"s\":");
            wd_str(pg->sub ? pg->sub : v >= 0 ? VIEW_NAME[v] : "");
            fprintf(wd, ",\"sw\":%d,\"items\":[", page_switch(p));
            if (page_switch(p) >= 0)
                wd_placed[page_switch(p)] = 1;
            wd_first = 1;
            for (i = 0; i < 4; i++) {
                int c = pg->ctl[i];
                if (IS_WIN(c) && v >= 0 && !win[v]) {
                    win[v] = 1;
                    wd_item("win", V_PW[v], v);
                    glob_only = 0;
                } else if (c == C_OSC) {
                    wd_item("oscs", 0, 0);
                    for (k = 0; k < SYN_OSC; k++) {
                        wd_placed[P_OPIT[k]] = wd_placed[P_ODET[k]] = 1;
                        if (P_OMOD[k] >= 0)
                            wd_placed[P_OMOD[k]] = 1;
                    }
                    glob_only = 0;
                } else if (c == C_MROW && !mtx) {
                    mtx = 1;
                    wd_item("mtx", 0, 0);
                    glob_only = 0;
                } else if (c == C_RSTEP) {
                    wd_item(e == ENG_DRUMS ? "grid" : "steps", 0, 0);
                    glob_only = 0;
                } else if (c == C_DK5) {
                    glob_only = 0;           /* (Appendix V: a fractal's Y, its ROTATE: C_DK4's) */
                } else if (c == C_DK3 || c == C_DK4) {
                    wd_param(c == C_DK3 ? P_DDENS0 : P_DX0, e);
                    if (c == C_DK4)
                        wd_param(P_DROT0, e);
                    glob_only = 0;
                } else if (c >= 0 && c != P_OPIT1 && c != P_ODET1) {
                    wd_param(c, e);
                    glob_only &= REG[c].scope == SC_GLOBAL;
                }
            }
            fprintf(wd, "],\"g\":%d}", glob_only);
            fclose(wd);
            wd = keep;
            if (!wd_first) {             /* (an oscillator's SETTINGS: its window is shown already) */
                fprintf(wd, "%s\n%s", nsec ? "," : "", sb);
                nsec++;
            }
            free(sb);
        }
    fprintf(wd, ",\n{\"t\":\"MORE\",\"s\":\"\",\"sw\":-1,\"items\":[");
    wd_first = 1;
    for (i = 0; i < NPARAM; i++)
        if (REG[i].scope == SC_PRESET && wd_other(i, e))
            wd_param(i, e);
    fprintf(wd, "],\"g\":0}]");
}
static void web_data(const char *path)
{
    static const uint8_t ORD[] = {MS_OFF, MS_VEL, MS_KEY, MS_PRESS, MS_ENV1, MS_ENV2, MS_ENV3, MS_LFO1, MS_LFO2,
                                  MS_LFO3, MS_WHEEL, MS_RAND, MS_ARP, MS_SEQ1, MS_SEQ2};
    int i, k, e, tab[NPARAM];
    wd = fopen(path, "w");
    if (!wd)
        return;
    wd_ntab = 0;
    for (i = 0; i < NPARAM; i++)
        tab[i] = wd_table(i);
    fprintf(wd, "/* SPDX-License-Identifier: MPL-2.0 */\n/* FractalScope's tables for the web editor: made by the host harness "
                "(host/web_data.txt), never by hand */\nconst FRACTAL_DATA = {\n");
    fprintf(wd, "\"proto\":%u,\"preVersion\":%u,\"nparam\":%d,\"presetSize\":%u,\"nslots\":%d,\"npresets\":%d,"
                "\"nameMax\":%d,\"nrows\":%d,\"nsteps\":%d,\"nviews\":%d,\"viewBytes\":%d,\n",
            SX_PROTO, PRE_VERSION, NPARAM, (unsigned)sizeof(preset_t), NSLOTS, NPRESETS, PRE_NAME_MAX, PRE_ROWS,
            PRE_STEPS, PRE_NVIEW, PRE_VIEW_B);
    fprintf(wd, "\"off\":{\"magic\":%u,\"version\":%u,\"nvals\":%u,\"name\":%u,\"val\":%u,\"view\":%u,\"mtx\":%u,"
                "\"rec\":%u,\"crc\":%u},\n",
            (unsigned)offsetof(preset_t, magic), (unsigned)offsetof(preset_t, version),
            (unsigned)offsetof(preset_t, nvals), (unsigned)offsetof(preset_t, name),
            (unsigned)offsetof(preset_t, val), (unsigned)offsetof(preset_t, view),
            (unsigned)offsetof(preset_t, mtx), (unsigned)offsetof(preset_t, rec),
            (unsigned)offsetof(preset_t, crc));
    fprintf(wd, "\"magic\":%u,\"w5\":[", PRE_MAGIC);   /* LFO3's window: its 2-byte pieces at these IDs */
    for (i = 0; i < 9; i++)
        fprintf(wd, "%s%d", i ? "," : "", W5_ID[i]);
    fprintf(wd, "],\"ldiv\":{\"ver\":11,\"ids\":[%d,%d,%d],\"add\":%d}", P_LDIV, P_L2DIV, P_L3DIV, SYN_LDIV_OLD);
    fprintf(wd, ",\"pwLfo3\":%d,\"drums\":%d,\"slotEngine\":[", PW_LFO3, ENG_DRUMS);
    for (i = 0; i < NSLOTS; i++)
        fprintf(wd, "%s%d", i ? "," : "", SYN_ENGINE[i]);
    fprintf(wd, "],\"P\":{\"ENGINE\":%d,\"SSRC\":%d,\"LEVEL\":%d,\"STEPS\":%d,\"MD0\":%d,\"LATCH\":%d,"
            "\"KLOCK\":%d,\"SCALE_ON\":%d,\"OCT\":%d,\"MPC\":%d,\"MCH\":[%d,%d,%d,%d]},\n", P_ENGINE, P_SSRC,
            P_LEVEL, P_SSTEPS, P_MD0, P_LATCH, P_KLOCK, P_SCALE_ON, P_OCT, P_MPC, P_MCH1, P_MCH2, P_MCH3, P_MCHD);
    fprintf(wd, "\"pc\":{\"off\":%d,\"all\":%d,\"slot\":%d},\"trackGm\":[", PC_OFF, PC_128, PC_SLOT);
    for (k = 0; k < SYN_TRACKS; k++)
        fprintf(wd, "%s%d", k ? "," : "", SYN_TRACK_GM[k]);
    fprintf(wd, "],\n\"pages\":[");      /* (Appendix W) the pages' titles, for PERF's page */
    for (k = 0; k < NPAGE; k++) {
        char pt[24];
        snprintf(pt, sizeof pt, "%s%s%s", PG[k].title, PG[k].sub ? " " : "", PG[k].sub ? PG[k].sub : "");
        fprintf(wd, "%s", k ? "," : "");
        wd_str(pt);
    }
    fprintf(wd, "],\n");
    fprintf(wd, "\"texts\":[");
    for (k = 0; k < wd_ntab; k++) {
        fprintf(wd, "%s\n", k ? "," : "");
        wd_str(wd_tab[k]);
    }
    fprintf(wd, "],\n\"params\":[");
    for (i = 0; i < NPARAM; i++) {
        const param_t *r = &REG[i];
        fprintf(wd, "%s\n{\"id\":%d,\"n\":", i ? "," : "", i);
        wd_str(r->name);
        fprintf(wd, ",\"pg\":");
        wd_str(r->page);
        fprintf(wd, ",\"lo\":%d,\"hi\":%d,\"def\":%d,\"sc\":%d,\"t\":%d,\"x\":%d}", r->lo, r->hi, r->def, r->scope,
                tab[i], wd_hidden(i));
    }
    fprintf(wd, "],\n\"funcs\":[");
    for (i = 0; i < FR_NFUNC; i++) {
        fprintf(wd, "%s\n{\"n\":", i ? "," : "");
        wd_str(FR_NAME[i]);
        fprintf(wd, ",\"s\":");
        wd_str(FR_SHORT[i]);
        {
            fr_view_t w0;                /* (a 2-D window's X: the real axis's point at x = 0) */
            memset(&w0, 0, sizeof w0);
            w0.func = (uint8_t)i;
            fprintf(wd, ",\"re\":%g", (double)fr_re_centre(&w0));
        }
        fprintf(wd, ",\"d2\":%d,\"basic\":%d,\"live\":%d,\"zmin\":%d,\"zmax\":%d,\"lab\":[", fr_is2d(i),
                fr_is_basic(i), fr_is_live(i), fr_zoom_min(i), fr_zoom_max(i));
        for (k = 0; k < 4; k++) {
            fprintf(wd, "%s", k ? "," : "");
            wd_str(fr_ctl_name(i, k) ? fr_ctl_name(i, k) : "");
        }
        fprintf(wd, "],\"m\":[");
        wd_str(fr_morph_name(i, 0) ? fr_morph_name(i, 0) : "");
        fprintf(wd, ",");
        wd_str(fr_morph_name(i, 1) ? fr_morph_name(i, 1) : "");
        fprintf(wd, "]}");
    }
    fprintf(wd, "],\n\"nwin\":%d,\"chaos\":%d,\"sketch\":%d,\"edges\":[", FR_NWIN, FR_CHAOS, FR_SKETCH);
    for (i = 0; i < FR_NEDGE; i++) {
        fprintf(wd, "%s", i ? "," : "");
        wd_str(FR_EDGE_NAME[i]);
    }
    fprintf(wd, "],\"zoomPerOct\":%d,\"morphMax\":%d,\"detailMax\":%d,\n\"views\":[", FR_ZOOM_PER_OCT, FR_MORPH_MAX,
            FR_DETAIL_MAX);
    for (i = 0; i < NVIEW; i++) {
        fprintf(wd, "%s{\"v\":%d,\"pw\":%d,\"n\":", i ? "," : "", i, V_PW[i]);
        wd_str(VIEW_NAME[i]);
        fprintf(wd, ",\"kind\":\"%s\"}", is_osc(i) ? "osc" : is_lfo(i) ? "lfo" : i == V_SEQ ? "seq" : "arp");
    }
    fprintf(wd, "],\n\"sources\":[");
    for (i = 0; i < (int)sizeof ORD; i++) {
        fprintf(wd, "%s[%d,", i ? "," : "", ORD[i]);
        wd_str(SRC_NAME[ORD[i]]);
        fprintf(wd, "]");
    }
    fprintf(wd, "],\n\"tracks\":[");
    for (i = 0; i < SYN_TRACKS; i++) {
        fprintf(wd, "%s", i ? "," : "");
        wd_str(SYN_TRACK_NAME[i]);
    }
    fprintf(wd, "],\"omodes\":[");
    for (i = 0; i < OM_N; i++) {
        fprintf(wd, "%s", i ? "," : "");
        wd_str(SYN_OM_NAME[i]);
    }
    fprintf(wd, "],\"osc\":[");
    for (i = 0; i < SYN_OSC; i++)
        fprintf(wd, "%s[%d,%d,%d,%d,%d]", i ? "," : "", P_OLEV[i], P_OPIT[i], P_ODET[i], P_OMOD[i], V_PW[V_OSCN[i]]);
    fprintf(wd, "],\n\"dests\":[");
    for (e = 0; e < 2; e++) {
        dst_init(e == 0 ? ENG_FRACTAL : ENG_DRUMS);
        fprintf(wd, "%s[", e ? "," : "");
        for (i = 0; i < n_dst; i++) {
            char o[32];
            dst_label(dst_list[i], o);
            fprintf(wd, "%s[%d,", i ? "," : "", dst_list[i]);
            wd_str(o);
            fprintf(wd, "]");
        }
        fprintf(wd, "]");
    }
    dst_init(eng(ed_slot));
    fprintf(wd, "],\n\"sections\":[");
    wd_engine(ENG_FRACTAL);
    fprintf(wd, ",\n");
    wd_engine(ENG_DRUMS);
    fprintf(wd, "]\n};\nif (typeof module !== \"undefined\") module.exports = FRACTAL_DATA;\n");
    fclose(wd);
}

/* ---------------------------------------------------------------- the script */
static const char *const BTN[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                    "PLAY", "REC", "OCT-", "OCT+"};
static const char *const ENC[NE] = {"SELECT", "ALGO", "PRESET", "K1", "K2", "K3", "K4"};
static const char *outdir;
static FILE *wav;
static uint32_t wav_frames;
static double rec_sum2, rec_peak, render_ms, render_blocks;
static int failures;
static uint32_t rendered_to;
static int32_t blockbuf[2 * APP_BLOCK];

static void render_until(uint64_t t)
{
    while ((uint64_t)rendered_to + APP_BLOCK <= t) {
        uint32_t i;
        clock_t c0 = clock();
        app_render(blockbuf, APP_BLOCK, 3000u * 3000u >> 12);   /* MASTER at about 3/4 */
        for (i = 0; i < 20; i++)         /* (the clock out: the device sends each when due) */
            app_tick_fast();
        render_ms += (double)(clock() - c0) * 1000.0 / CLOCKS_PER_SEC;
        render_blocks++;
        rendered_to += APP_BLOCK;
        if (wav) {
            for (i = 0; i < 2 * APP_BLOCK; i++) {
                double s = (double)blockbuf[i] / 8388608.0;
                int16_t q = (int16_t)(s > 1 ? 32767 : s < -1 ? -32768 : s * 32767.0);
                if (s != s) {
                    printf("FAIL: NaN in the audio\n");
                    failures++;
                }
                rec_sum2 += s * s;
                if (s > rec_peak)
                    rec_peak = s;
                if (-s > rec_peak)
                    rec_peak = -s;
                fwrite(&q, 2, 1, wav);
            }
            wav_frames += APP_BLOCK;
        }
    }
}

static void frame(void)
{
    sim_samples += 735;                  /* 60 frames a second */
    render_until(sim_samples);
    ms_calls = 0;
    app_frame();
}

static void wav_header(FILE *f, uint32_t frames)
{
    uint32_t data = frames * 4u, v;
    uint16_t s;
    fwrite("RIFF", 1, 4, f);
    v = 36u + data;
    fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    v = 16;
    fwrite(&v, 4, 1, f);
    s = 1;
    fwrite(&s, 2, 1, f);
    s = 2;
    fwrite(&s, 2, 1, f);
    v = 44100;
    fwrite(&v, 4, 1, f);
    v = 44100 * 4;
    fwrite(&v, 4, 1, f);
    s = 4;
    fwrite(&s, 2, 1, f);
    s = 16;
    fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&data, 4, 1, f);
}

static void shot(const char *name)
{
    char path[512];
    FILE *f;
    int i;
    snprintf(path, sizeof path, "%s/%s.ppm", outdir, name);
    f = fopen(path, "wb");
    if (!f) {
        printf("FAIL: cannot write %s\n", path);
        failures++;
        return;
    }
    fprintf(f, "P6\n240 240\n255\n");
    for (i = 0; i < 240 * 240; i++) {
        uint16_t c = fb[i];
        uint8_t rgb[3] = {(uint8_t)((c >> 11) << 3 | (c >> 13)), (uint8_t)(((c >> 5) & 63) << 2 | ((c >> 9) & 3)),
                          (uint8_t)((c & 31) << 3 | ((c >> 2) & 7))};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static int lookup(const char *const *names, int n, const char *s)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(names[i], s))
            return i;
    return -1;
}

static int sim_expect(const char *what, int *got)   /* the harness's own checks: lights and the store */
{
    int i;
    if (!strncmp(what, "lit_", 4) || !strncmp(what, "dim_", 4) || !strncmp(what, "mid_", 4)) {
        uint32_t bits = what[0] == 'l' ? led_btn : what[0] == 'd' ? led_dim_btn : led_mid_btn;
        if (!strncmp(what + 4, "KEY", 3)) {   /* lit_KEYn: key n's light */
            bits = what[0] == 'l' ? led_keys : what[0] == 'd' ? led_dim_keys : led_mid_keys;
            *got = (int)(bits >> (atoi(what + 7) & 31) & 1u);
            return 1;
        }
        i = !strcmp(what + 4, "PLAYG") ? NB : lookup(BTN, NB, what + 4);
        if (i < 0)
            return 0;
        *got = (int)(bits >> i & 1u);
        return 1;
    }
    if (!strcmp(what, "sx_frames")) {    /* (Appendix P) SysEx frames the app sent; their bytes */
        *got = (int)sx_frames_out;
        return 1;
    }
    if (!strcmp(what, "sx_bytes")) {
        *got = (int)sx_bytes_out;
        return 1;
    }
    if (!strcmp(what, "red")) {
        *got = led_red;
        return 1;
    }
    if (!strncmp(what, "midi_", 5)) {
        if (!strcmp(what, "midi_ons"))
            *got = (int)mo_ons;
        else if (!strcmp(what, "midi_repeats"))
            *got = (int)mo_repeats;
        else if (!strcmp(what, "midi_distinct"))
            for (*got = 0, i = 0; i < 128; i++)
                *got += mo_on[i] != 0;
        else if (!strncmp(what, "midi_ch_", 8))   /* midi_ch_N: note-ons on channel N (1..16) */
            *got = (int)mo_ch[(atoi(what + 8) - 1) & 15];
        else if (!strncmp(what, "midi_on_", 8))
            *got = (int)mo_on[atoi(what + 8) & 127];
        else if (!strcmp(what, "midi_rt_ticks"))
            *got = (int)rt_ticks;
        else if (!strcmp(what, "midi_rt_start"))
            *got = (int)rt_start;
        else if (!strcmp(what, "midi_rt_stop"))
            *got = (int)rt_stop;
        else if (!strncmp(what, "midi_cc_last_", 13))
            *got = cc_out_last[atoi(what + 13) & 127];
        else if (!strncmp(what, "midi_cc_", 8))
            *got = (int)cc_out_n[atoi(what + 8) & 127];
        else if (!strcmp(what, "midi_pc"))
            *got = (int)sim_pc_out;
        else
            return 0;
        return 1;
    }
    if (!strncmp(what, "store_", 6) || !strncmp(what, "saves_", 6)) {
        i = atoi(what + 6);
        if (i < 0 || i >= SIM_OBJS)
            return 0;
        *got = what[1] == 't' ? store_len[i] : (int)store_saves[i];
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    FILE *sf;
    char line[4096];
    int ln = 0;
    if (argc != 3) {
        fprintf(stderr, "usage: sim SCRIPT OUTDIR\n");
        return 2;
    }
    outdir = argv[2];
    for (ln = 0; ln < SIM_OBJS; ln++)
        store_len[ln] = -1;
    ln = 0;
    sf = fopen(argv[1], "r");
    if (!sf) {
        perror(argv[1]);
        return 2;
    }
    app_init();
    app_ui_init();
    while (fgets(line, sizeof line, sf)) {
        char cmd[32] = "", a[64] = "", b[64] = "";
        int n;
        ln++;
        if (line[0] == '#' || sscanf(line, "%31s %63s %63s", cmd, a, b) < 1)
            continue;
        if (!strcmp(cmd, "frames")) {
            for (n = atoi(a); n > 0; n--)
                frame();
        } else if (!strcmp(cmd, "key")) {
            int k = atoi(a) % NKEYS;
            if (!strcmp(b, "up")) {
                sim_keys &= ~(1u << k);
            } else {
                char c[16] = "", pr[16] = "";
                sscanf(line, "%*s %*s %*s %15s %15s", c, pr);
                sim_vel[k] = c[0] ? (uint32_t)atoi(c) : 100u;
                sim_press[k] = pr[0] ? (uint32_t)atoi(pr) : 0u;   /* "key K down VEL PRESS" */
                sim_keys |= 1u << k;
            }
            frame();
        } else if (!strcmp(cmd, "msdrift")) {
            ms_drift = (uint32_t)atoi(a);
        } else if (!strcmp(cmd, "blip")) {
            int i = lookup(BTN, NB, a);
            if (i < 0 || atoi(b) < 1) {
                printf("line %d: blip %s %s?\n", ln, a, b);
                failures++;
                continue;
            }
            blip_btn = 1u << i;
            blip_left = (uint32_t)atoi(b);
            frame();
            frame();
        } else if (!strcmp(cmd, "press") || !strcmp(cmd, "long") || !strcmp(cmd, "hold") ||
                   !strcmp(cmd, "release")) {
            int i = lookup(BTN, NB, a);
            if (i < 0) {
                printf("line %d: no button %s\n", ln, a);
                failures++;
                continue;
            }
            if (cmd[0] != 'r')
                sim_btn |= 1u << i;
            if (cmd[0] != 'h') {
                for (n = cmd[0] == 'p' ? 1 : cmd[0] == 'l' ? 36 : 0; n > 0; n--)
                    frame();
                sim_btn &= ~(1u << i);
            }
            frame();
        } else if (!strcmp(cmd, "enc")) {
            int i = lookup(ENC, NE, a);
            if (i < 0) {
                printf("line %d: no encoder %s\n", ln, a);
                failures++;
                continue;
            }
            {
                char c[16] = "";
                int d = atoi(b), step = d < 0 ? -1 : 1, gap = 0;
                sscanf(line, "%*s %*s %*s %15s", c);
                if (!strcmp(c, "fast"))
                    gap = 1;
                else if (!strcmp(c, "slow"))
                    gap = 5;
                else if (c[0]) {
                    printf("line %d: enc speed %s (fast or slow)\n", ln, c);
                    failures++;
                }
                if (!gap) {
                    sim_enc[i] += d;
                    frame();
                } else {
                    for (; d; d -= step) {
                        sim_enc[i] += step;
                        for (n = gap; n > 0; n--)
                            frame();
                    }
                }
            }
        } else if (!strcmp(cmd, "midi")) {
            char c[16] = "0", e[16] = "1";   /* (the channel, 1..16: the last argument, 1 if none) */
            uint32_t ch;
            if (!strcmp(a, "on") || !strcmp(a, "cc") || !strcmp(a, "clock"))
                sscanf(line, "%*s %*s %*s %15s %15s", c, e);
            else
                sscanf(line, "%*s %*s %*s %15s", e);
            ch = (uint32_t)(atoi(e) - 1) & 15u;
            if (!strcmp(a, "clock")) {   /* (Appendix M) N ticks at BPM, time passing between them */
                int k, nt = atoi(b);
                double bpm = atof(c) > 0 ? atof(c) : 120.0, iv = 44100.0 * 60.0 / (bpm * 24.0), at = (double)sim_samples;
                uint64_t fr = sim_samples;
                for (k = 0; k < nt; k++) {
                    midi_qt[midi_qn % 64] = (uint32_t)(uint64_t)(at * 24000000.0 / 44100.0);
                    midi_q[midi_qn++ % 64] = 0x0Fu | 0xF8u << 8;
                    at += iv;
                    sim_samples = (uint64_t)at;
                    render_until(sim_samples);
                    if (sim_samples >= fr + 735u) {   /* (the main loop's frames meanwhile) */
                        fr = sim_samples;
                        app_frame();
                    }
                }
                frame();
                continue;
            }
            midi_qt[midi_qn % 64] = (uint32_t)(sim_samples * 24000000u / 44100u);
            if (!strcmp(a, "on"))
                midi_q[midi_qn++ % 64] = 0x09u | (0x90u | ch) << 8 | (uint32_t)atoi(b) << 16 | (uint32_t)atoi(c) << 24;
            else if (!strcmp(a, "cc"))
                midi_q[midi_qn++ % 64] = 0x0Bu | (0xB0u | ch) << 8 | (uint32_t)atoi(b) << 16 | (uint32_t)atoi(c) << 24;
            else if (!strcmp(a, "pc"))
                midi_q[midi_qn++ % 64] = 0x0Cu | (0xC0u | ch) << 8 | (uint32_t)atoi(b) << 16;
            else if (!strcmp(a, "start") || !strcmp(a, "stop") || !strcmp(a, "cont"))
                midi_q[midi_qn++ % 64] = 0x0Fu | (a[1] == 't' && a[2] == 'a' ? 0xFAu : a[1] == 't' ? 0xFCu : 0xFBu) << 8;
            else if (!strcmp(a, "spp"))
                midi_q[midi_qn++ % 64] = 0x03u | 0xF2u << 8 | (uint32_t)(atoi(b) & 127) << 16 |
                                         (uint32_t)(atoi(b) >> 7 & 127) << 24;
            else
                midi_q[midi_qn++ % 64] = 0x08u | (0x80u | ch) << 8 | (uint32_t)atoi(b) << 16;
            frame();
        } else if (!strcmp(cmd, "shot")) {
            shot(a);
        } else if (!strcmp(cmd, "rec")) {
            char path[512];
            snprintf(path, sizeof path, "%s/%s.wav", outdir, a);
            wav = fopen(path, "wb");
            wav_header(wav, 0);
            wav_frames = 0;
            rec_sum2 = rec_peak = 0;
        } else if (!strcmp(cmd, "recstop")) {
            double rms = wav_frames ? (rec_sum2 / (2.0 * wav_frames)) : 0;
            double min_rms = b[0] || a[0] ? atof(a) : 0.0;
            rms = rms > 0 ? __builtin_sqrt(rms) : 0;
            if (wav) {
                fseek(wav, 0, SEEK_SET);
                wav_header(wav, wav_frames);
                fclose(wav);
                wav = 0;
            }
            printf("  audio: %.2f s, rms %.4f, peak %.4f\n", wav_frames / 44100.0, rms, rec_peak);
            if (rms < min_rms) {
                printf("FAIL line %d: audio rms %.4f below %.4f\n", ln, rms, min_rms);
                failures++;
            }
            if (rec_peak >= 0.999) {
                printf("FAIL line %d: audio clips (peak %.4f)\n", ln, rec_peak);
                failures++;
            }
        } else if (!strcmp(cmd, "expect") || !strcmp(cmd, "atleast") || !strcmp(cmd, "atmost")) {
            int got = 0, want = atoi(b), ok;
            if (!sim_expect(a, &got) && !app_expect(a, &got)) {
                printf("line %d: no check %s\n", ln, a);
                failures++;
                continue;
            }
            ok = cmd[1] == 'x' ? got == want : cmd[1] == 't' && cmd[2] == 'l' ? got >= want : got <= want;
            if (!ok) {
                printf("FAIL line %d: %s is %d, expected %s %d\n", ln, a, got,
                       cmd[1] == 'x' ? "" : cmd[2] == 'l' ? "at least" : "at most", want);
                failures++;
            }
        } else if (!strcmp(cmd, "midiclear")) {
            memset(mo_on, 0, sizeof mo_on);
            mo_ons = mo_repeats = 0;
            memset(mo_ch, 0, sizeof mo_ch);
            mo_last = -1;
            rt_ticks = rt_start = rt_stop = sim_pc_out = 0;
            memset(cc_out_n, 0, sizeof cc_out_n);
        } else if (!strcmp(cmd, "battery")) {
            sim_batt = atoi(a);
            sim_chg = atoi(b);
        } else if (!strcmp(cmd, "jack")) {
            sim_jack = !strcmp(a, "in");
        } else if (!strcmp(cmd, "intro")) {
            app_host_intro();
        } else if (!strcmp(cmd, "v1store")) {
            app_host_v1store();
        } else if (!strcmp(cmd, "v4store")) {
            app_host_v4store();
        } else if (!strcmp(cmd, "v3store")) {
            app_host_v3store();
        } else if (!strcmp(cmd, "v10store")) {
            app_host_v10store();
        } else if (!strcmp(cmd, "sysex")) {   /* sysex F0 .. F7 (hex bytes): one frame to the app */
            uint8_t f[700];
            unsigned v;
            int k = 0, off = 0, m;
            const char *q = line + 5;
            while (k < (int)sizeof f && sscanf(q + off, "%x%n", &v, &m) == 1) {
                f[k++] = (uint8_t)v;
                off += m;
            }
            if (k < 2 || f[0] != 0xF0u || f[k - 1] != 0xF7u || !app_sysex(f + 1, (uint32_t)k - 2u)) {
                printf("FAIL line %d: sysex not taken\n", ln);
                failures++;
            }
        } else if (!strcmp(cmd, "sysex_file")) {   /* every frame of a .syx file (OUTDIR/FILE), one after another */
            char path[512];
            FILE *f;
            static uint8_t buf[1 << 20];
            size_t len, i, st = 0;
            snprintf(path, sizeof path, "%s/%s", outdir, a);
            f = fopen(path, "rb");
            len = f ? fread(buf, 1, sizeof buf, f) : 0;
            if (f)
                fclose(f);
            if (!len) {
                printf("FAIL line %d: no frames in %s\n", ln, path);
                failures++;
            }
            for (i = 0; i < len; i++) {
                if (buf[i] == 0xF0u)
                    st = i;
                else if (buf[i] == 0xF7u)
                    app_sysex(buf + st + 1, (uint32_t)(i - st - 1));
            }
        } else if (!strcmp(cmd, "sysex_log")) {   /* sysex_log FILE: the app's frames from now on, to OUTDIR/FILE;
                                                     off: stop */
            if (sx_log)
                fclose(sx_log);
            sx_log = 0;
            if (strcmp(a, "off")) {
                char path[512];
                snprintf(path, sizeof path, "%s/%s", outdir, a);
                sx_log = fopen(path, "wb");
            }
        } else if (!strcmp(cmd, "webdata")) {   /* (Appendix P) webdata FILE: the web editor's tables, to OUTDIR/FILE */
            char path[512];
            snprintf(path, sizeof path, "%s/%s", outdir, a);
            web_data(path);
        } else if (!strcmp(cmd, "usb")) {   /* usb on|off: a computer connected (a new session) or not */
            static uint32_t sess = 1;
            sim_session = !strcmp(a, "on") ? ++sess : 0u;
        } else if (!strcmp(cmd, "reboot")) {
            app_panic();
            memset(&fu, 0, sizeof fu);
            app_init();
            app_ui_init();
        } else {
            printf("line %d: unknown command %s\n", ln, cmd);
            failures++;
        }
    }
    fclose(sf);
    if (cv_cuts) {
        printf("FAIL: %u canvases taller than APP_CANVAS_PX\n", cv_cuts);
        failures++;
    }
    printf("  render: %.0f blocks, %.3f ms a block on this machine (the budget on the FM-1: 5.8 ms); midi out %u\n",
           render_blocks, render_blocks ? render_ms / render_blocks : 0.0, midi_out_count);
    printf("%s\n", failures ? "FAILED" : "OK");
    return failures ? 1 : 0;
}
