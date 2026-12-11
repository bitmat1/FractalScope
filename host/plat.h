/* SPDX-License-Identifier: MPL-2.0 */
/* The host harness's stand-in for fm1-base's include/plat.h: only what FractalScope uses, with the same names and values.
 * On the device the real plat.h is used (fm1-base). */
#pragma once
#include <stdint.h>

#define PLAT_HOST 1
#define PLAT_POOL
#define PLAT_RAM_CODE                    /* (the device: a function run from RAM, called through PLAT_FAR) */
#define PLAT_FAR(fn) (&(fn))

enum { B_FX, B_SEL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE, B_ARP, B_SEQ, B_PLAY, B_REC,
       B_OCTDN, B_OCTUP, NB };
enum { EN_SELECT, EN_ALGO, EN_PRESET, EN_K1, EN_K2, EN_K3, EN_K4, NE };
#define NKEYS 27

static inline int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

enum { PORT_USB, PORT_BLE, PORT_TRS, NPORTS };
#define TO_USB (1u << PORT_USB)

uint32_t plat_ms(void);
uint32_t plat_buttons(void);
int32_t plat_enc(int role);
int plat_midi_in(uint32_t *pkt, int *port);
void plat_midi_send(uint32_t pkt, uint32_t to);
int plat_store_load(uint32_t obj, void *dst, uint32_t max);
int plat_store_save(uint32_t obj, const void *src, uint32_t len);
int32_t plat_battery_raw(void);        /* (APP_BATTERY_RAW) the battery's reading, ADC counts; 0 not read yet */
int plat_battery_charging(void);       /* (APP_BATTERY_RAW) 0 on the cell, 1 5 V and not charging, 2 charging; -1 not read */
/* (Appendix P) SysEx to the computer over USB (the harness keeps each frame; sysex_log writes them to a file) */
int plat_sysex_send(const uint8_t *frame, uint32_t n);   /* 0 = sent; -1 = no computer */
uint32_t plat_sysex_room(void);
uint32_t plat_sysex_queued(void);        /* the bytes the ring takes now (0: no computer) */
uint32_t plat_usb_session(void);       /* 0: no computer; else a number for this connection */
void plat_leds(uint32_t buttons, uint32_t keys);
void plat_glow(int on);
/* lights: bright and dim buttons and keys (glow 0 dim off, 1 low, 2 high); bit NB = PLAY's green LED */
void plat_lights(uint32_t buttons, uint32_t keys, uint32_t dim_buttons, uint32_t dim_keys, int glow);
#define LED_PLAY_GREEN (1u << NB)
void plat_lights_mid(uint32_t buttons, uint32_t keys);   /* a third level, between dim and lit */
void plat_play_red(int red);

#define PLAT_STORE_MAX 3840u           /* bytes per store object */
#define PLAT_TICKS_PER_US 24u
uint32_t plat_ticks24(void);           /* a free-running 24 MHz count (host: the monotonic clock) */
uint32_t plat_xruns(void);             /* audio blocks missed since the start */
#define PLAT_STATS_APP 7u                /* (Appendix W) the debug stats: the app's bytes (the harness keeps none) */
void plat_stats_enable(int on);
void app_stats(uint8_t out[PLAT_STATS_APP]);
int app_stats_quiet(void);
const uint8_t *plat_chip_uid(void);    /* 16 bytes unique to the FM-1, 0 = unknown (host: a fixed ID) */
int plat_dev_id(void);                 /* 0..0xFFFF, -1 = no ID (host: fixed) */
