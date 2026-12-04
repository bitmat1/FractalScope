/* SPDX-License-Identifier: MPL-2.0 */
/* FRACTAL: a fractal synthesizer for the M-VAVE FM-1, on fm1-base.
 * This header is the app's half of the contract with the platform (fm1-base device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "FRACTAL"
#define APP_VERSION_STR "0.1"
#define APP_SPLASH_RGB RGB(90, 200, 255)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_TOUCH                        /* velocity from the keys (lib/touch.h) */
#define APP_CANVAS_PX (240u * 164u)      /* the largest strip drawn at once: the fractal view */
#define APP_OVERLOAD                     /* the render ran past 90 %: shed a voice */
void app_overload(void);

/* the store: the settings, and the panel calibration (the platform's) */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u}

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

/* the host simulator's checks */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
