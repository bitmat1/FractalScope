/* SPDX-License-Identifier: MPL-2.0 */
/* The host harness's stand-in for fm1-base's include/plat.h: only what FRACTAL uses, with the same names and values.
 * On the device the real plat.h is used (fm1-base). */
#pragma once
#include <stdint.h>

#define PLAT_HOST 1
#define PLAT_POOL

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
void plat_leds(uint32_t buttons, uint32_t keys);
void plat_glow(int on);
