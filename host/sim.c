/* SPDX-License-Identifier: MPL-2.0 */
/* FRACTAL's host harness: the real app.c and DSP against a simulated FM-1 (keys, buttons, encoders, MIDI, the store,
 * a 240x240 RGB565 screen, the audio interrupt), driven by a script. Writes screenshots (PPM) and recordings (WAV),
 * and checks values (expect) and the audio (no NaN, no silence where sound is expected, no hard clipping).
 *
 *   sim SCRIPT OUTDIR
 *
 * Script lines: frames N | key K down [VEL] | key K up | press NAME | hold NAME | release NAME | enc NAME D |
 *   midi on N V | midi off N | shot FILE | rec FILE | recstop [MIN_RMS] | expect WHAT VALUE | reboot | # comment */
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
static uint32_t sim_btn, sim_keys, sim_vel[NKEYS];
static int32_t sim_enc[NE];
static uint32_t midi_q[64], midi_qn;
static uint8_t store[2][4096];
static int store_len[2] = {-1, -1};
static uint32_t led_btn, led_keys, midi_out_count;

uint32_t plat_ms(void) { return (uint32_t)(sim_samples * 1000u / 44100u); }
uint32_t plat_buttons(void) { return sim_btn; }
int32_t plat_enc(int role)
{
    int32_t d = sim_enc[role];
    sim_enc[role] = 0;
    return d;
}
int plat_midi_in(uint32_t *pkt, int *port)
{
    uint32_t i;
    if (!midi_qn)
        return 0;
    *pkt = midi_q[0];
    *port = PORT_USB;
    for (i = 1; i < midi_qn; i++)
        midi_q[i - 1] = midi_q[i];
    midi_qn--;
    return 1;
}
void plat_midi_send(uint32_t pkt, uint32_t to)
{
    (void)pkt;
    (void)to;
    midi_out_count++;
}
int plat_store_load(uint32_t obj, void *dst, uint32_t max)
{
    if (obj > 1 || store_len[obj] < 0 || (uint32_t)store_len[obj] > max)
        return -1;
    memcpy(dst, store[obj], (size_t)store_len[obj]);
    return store_len[obj];
}
int plat_store_save(uint32_t obj, const void *src, uint32_t len)
{
    if (obj > 1 || len > sizeof store[0])
        return -8;
    memcpy(store[obj], src, len);
    store_len[obj] = (int)len;
    return 0;
}
void plat_leds(uint32_t buttons, uint32_t keys)
{
    led_btn = buttons;
    led_keys = keys;
}
void plat_glow(int on) { (void)on; }

/* touch (lib/touch.h): the keys and their velocities */
static void touch_on(int on) { (void)on; }
static void touch_poll(void) {}
static uint32_t touch_keys(void) { return sim_keys; }
static uint8_t touch_vel(uint32_t k) { return (uint8_t)sim_vel[k % NKEYS]; }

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
static const uint16_t PALETTES[5][5] = {
    {NEUTRALS, RGB(80, 220, 120), RGB(150, 255, 175)},
    {NEUTRALS, RGB(232, 136, 30), RGB(255, 184, 70)},
    {NEUTRALS, RGB(60, 180, 235), RGB(150, 225, 255)},
    {NEUTRALS, RGB(232, 76, 60), RGB(255, 132, 112)},
    {NEUTRALS, RGB(196, 196, 202), RGB(236, 236, 240)},
};
static uint16_t pal[5];
#define C_LINE pal[0]
#define C_DIM pal[1]
#define C_GRAY pal[2]
#define C_AMB pal[3]
#define C_HI pal[4]
static void palette_set(uint32_t i) { memcpy(pal, PALETTES[i % 5u], sizeof pal); }

static uint16_t fb[240 * 240];
#define CV_MAX (240u * 164u)
static uint16_t cv_px[CV_MAX];
static uint32_t cv_w, cv_h, cv_cuts;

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
        cv_pset(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        if (2 * e >= dy) {
            e += dy;
            x0 += sx;
        }
        if (2 * e <= dx) {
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
                int32_t px = x - f->pad + (int32_t)i, py = y + (int32_t)j;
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

int main(int argc, char **argv)
{
    FILE *sf;
    char line[256];
    int ln = 0;
    if (argc != 3) {
        fprintf(stderr, "usage: sim SCRIPT OUTDIR\n");
        return 2;
    }
    outdir = argv[2];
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
                char c[16] = "";
                sscanf(line, "%*s %*s %*s %15s", c);
                sim_vel[k] = c[0] ? (uint32_t)atoi(c) : 100u;
                sim_keys |= 1u << k;
            }
            frame();
        } else if (!strcmp(cmd, "press") || !strcmp(cmd, "hold") || !strcmp(cmd, "release")) {
            int i = lookup(BTN, NB, a);
            if (i < 0) {
                printf("line %d: no button %s\n", ln, a);
                failures++;
                continue;
            }
            if (cmd[0] != 'r')
                sim_btn |= 1u << i;
            if (cmd[0] != 'h') {
                if (cmd[0] == 'p')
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
            sim_enc[i] += atoi(b);
            frame();
        } else if (!strcmp(cmd, "midi")) {
            char c[16] = "0";
            sscanf(line, "%*s %*s %*s %15s", c);
            if (!strcmp(a, "on"))
                midi_q[midi_qn++ % 64] = 0x09u | 0x90u << 8 | (uint32_t)atoi(b) << 16 | (uint32_t)atoi(c) << 24;
            else
                midi_q[midi_qn++ % 64] = 0x08u | 0x80u << 8 | (uint32_t)atoi(b) << 16;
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
        } else if (!strcmp(cmd, "expect")) {
            int got = 0, want = atoi(b);
            if (!app_expect(a, &got)) {
                printf("line %d: no check %s\n", ln, a);
                failures++;
            } else if (got != want) {
                printf("FAIL line %d: %s is %d, expected %d\n", ln, a, got, want);
                failures++;
            }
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
