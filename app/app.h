/* SPDX-License-Identifier: MPL-2.0 */
/* FractalScope: a fractal synthesizer for the M-VAVE FM-1, on fm1-base.
 * This header is the app's half of the contract with the platform (fm1-base device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "FRACTALSCOPE"
#define APP_VERSION_STR "3.1"          /* (v3: a clean break; nothing stored before v3 loads. 3.1: v3.0 presets convert) */
#define APP_SPLASH_RGB RGB(90, 200, 255)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_TOUCH                        /* velocity from the keys (lib/touch.h) */
#define APP_CANVAS_PX (240u * 82u)       /* the largest strip drawn at once: half the main area (main_halves) */
#define APP_SPLASH                       /* the boot screen: the intro's first frame (app.c) */
void app_splash(void);
#define APP_OVERLOAD                     /* the render ran past 90 %: shed a voice */
#define APP_BATTERY_RAW                  /* plat_battery_raw and plat_battery_charging: the header's battery gauge */
void app_overload(void);
#define APP_TICK_FAST                    /* (Appendix M) 10 kHz: MIDI clock out on time (plat_midi_rt) */
void app_tick_fast(void);
/* (Appendix W) the debug stats' 7 bytes (fm1.toml debug_stats; tools/fm1_remote.py stats reads them): the worst block
 * since the start (%), the main loop's stage then (0 IDLE 1 INPUT 2 MATRIX 3 TABLES 4 DRAW 5 STORE 6 SYSEX 7 OTHER 8
 * SAVER), its voices, its slow and fading oscillators, the hot blocks (over 80 %) since the start */
#define APP_STATS
#define APP_STATS_LAYOUT "worst% 1 stage 1 voices 1 slow 1 fade 1 hot 2"
#define APP_STATS_QUIET                  /* a snapshot waits for no sequence, ARP or note */

/* the store: the settings, the panel calibration (the platform's), then 32 preset banks of 4 presets, an A/B sector
 * pair apiece (docs/PLAN-V2.md Appendix F): slot 1's banks are objects 2..9, slot 2's 10..17 (0xBC000..0xDBFFF, just
 * below the panel's), slot 3's 18..25, slot 4's 26..29 (0xA4000..0xBBFFF) and 30..33 (0x9C000..0xA3FFF). Object
 * numbers are stored: never renumber. */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BANK0, OBJ_EBANK0 = OBJ_BANK0 + 16, OBJ_XBANK0 = OBJ_EBANK0 + 12,
       OBJ_SEQ0 = OBJ_XBANK0 + 4,        /* (Appendix T.2) the sequence library: slots 1-2's, then slots 3-4's */
       OBJ_NOBJ = OBJ_SEQ0 + 2 };
#define APP_STORE_MAP {0xFC000u, 0xDC000u, \
                       0xBC000u, 0xBE000u, 0xC0000u, 0xC2000u, 0xC4000u, 0xC6000u, 0xC8000u, 0xCA000u, \
                       0xCC000u, 0xCE000u, 0xD0000u, 0xD2000u, 0xD4000u, 0xD6000u, 0xD8000u, 0xDA000u, \
                       0xA4000u, 0xA6000u, 0xA8000u, 0xAA000u, 0xAC000u, 0xAE000u, 0xB0000u, 0xB2000u, \
                       0xB4000u, 0xB6000u, 0xB8000u, 0xBA000u, \
                       0x9C000u, 0x9E000u, 0xA0000u, 0xA2000u, \
                       0x98000u, 0x9A000u}   /* (Appendix T.2: the library, below the drums' banks) */
#define FM1B_ERASE_SLICED 1              /* a bank's erase in ~1 ms windows: the other slots keep sounding */

/* backup and restore over USB (fm1.toml backup = true; fm1-base tools/fm1_backup.py): the settings and the banks */
#define APP_BACKUP_OBJS {OBJ_SETTINGS, OBJ_BANK0, OBJ_BANK0 + 1, OBJ_BANK0 + 2, OBJ_BANK0 + 3, OBJ_BANK0 + 4, \
                         OBJ_BANK0 + 5, OBJ_BANK0 + 6, OBJ_BANK0 + 7, OBJ_BANK0 + 8, OBJ_BANK0 + 9, OBJ_BANK0 + 10, \
                         OBJ_BANK0 + 11, OBJ_BANK0 + 12, OBJ_BANK0 + 13, OBJ_BANK0 + 14, OBJ_BANK0 + 15, \
                         OBJ_EBANK0, OBJ_EBANK0 + 1, OBJ_EBANK0 + 2, OBJ_EBANK0 + 3, OBJ_EBANK0 + 4, OBJ_EBANK0 + 5, \
                         OBJ_EBANK0 + 6, OBJ_EBANK0 + 7, OBJ_EBANK0 + 8, OBJ_EBANK0 + 9, OBJ_EBANK0 + 10, \
                         OBJ_EBANK0 + 11, OBJ_XBANK0, OBJ_XBANK0 + 1, OBJ_XBANK0 + 2, OBJ_XBANK0 + 3, \
                         OBJ_SEQ0, OBJ_SEQ0 + 1}
#define APP_BACKUP_MAGIC 0x42435246u     /* "FRCB" */
#define APP_BACKUP_VERSION 4              /* 4 (v3): the v3 layouts (FRC3 settings, FRB5 banks). 3 (Appendix T.2): the
                                            sequence library's two objects at the end. 2: Appendix F's 32 banks */
#define APP_BACKUP_VERSION_MIN 4          /* (v3: a backup made before v3 is refused; its presets would not load) */
#define APP_BACKUP_WHAT "REPLACES ALL PRESETS"
#define APP_BACKUP_BUF fz_io             /* the bank buffer (app.c), lent to a restore */
int app_backup_playing(void);
void app_backup_flush(void);
void app_backup_hold(int on);
void app_backup_restored(void);

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
/* (Appendix P) presets to and from a computer as SysEx (F0 7D 46 52 ...: app.c's SysEx section) */
#define APP_SYSEX
int app_sysex(const uint8_t *p, uint32_t n);

/* the host simulator's checks */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
