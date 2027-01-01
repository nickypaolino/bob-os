/* h1 on the FM-1: the app's half of fm1-base's contract (device/unity.c includes this, then app.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "h1"
#define APP_SPLASH                       /* no paper splash: the screen stays the bezel's black until the */
void app_splash(void);                   /* instrument comes up */
#define APP_SPLASH_RGB RGB(0, 0, 0)
#ifndef PLAT_HOST
#define APP_SYS_TEXT                     /* own compact 3x5 system font for boot/crash/update: saves ~17.5 KB Flash */
#define APP_TICK                         /* 1 kHz TIMER5 sigma-delta button LED brightness shaping */
void app_tick(void);
#endif
#ifndef FM1B_ERASE_SLICED
#define FM1B_ERASE_SLICED 1              /* ~1 ms IRQ-yielding 4 KB erase windows (0.2 ms under USB audio): smooth LED PWM */
#endif
/* the platform's own canvas (its update, crash and safe-mode screens draw text a strip at a time): a strip of
 * 16 rows holds a line of its text (14; the calibration's big names, 26, take two), and the rest is free memory */
#define APP_CANVAS_PX (240u * 16u)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms */
#define APP_USB_HOST_NAME                /* the USB host reads a keyboard's name, to show when it connects */

/* the store: the saved state, the platform's panel calibration and the loop recorder's loop. Each object is an
 * A/B pair of 4 KiB sectors, written by the platform's storage (CRC, a torn write leaves the copy before in
 * charge) through felucca-bsp's flash driver, which knows both chips the FM-1 has shipped with (P25Q80H and
 * UC25HQ80). The loop's pair, 0xDE000..0xDFFFF, is the top of the data area the platform gives apps
 * (0x97000..0xDFFFF): nowhere near the boot loader, the app, the panel's calibration (0xDC000) or the
 * update's staging (0xE0000 up). The numbers are written in the records: never renumber them. */
/* The sequencer's songs (core/seq.h): eight objects (two slots, two banks, two parts), a pair each, at
 * 0x98000..0xA7FFF. That is in the data area, clear of the app (below 0x93000), the loop's ring (0xC8000 up), the
 * panel's calibration and the loop. The app's own build has no resources or samples there. [HW-UNPROVEN that no other
 * firmware the unit is given keeps something there: another one may also overwrite the songs.] */
#define SEQ_STORE_LO 0xBA000u
#define SEQ_STORE_N 16u
#define SEQ_STORE_HI (SEQ_STORE_LO + SEQ_STORE_N * 0x2000u)
#define BLE_STORE_ADDR 0xDA000u
enum { OBJ_STATE, OBJ_PANEL, OBJ_LOOP, OBJ_SEQ, OBJ_BLE = OBJ_SEQ + SEQ_STORE_N, OBJ_NOBJ };
#define OBJ_UPRESET OBJ_LOOP
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u, \
                       0xBA000u, 0xBC000u, 0xBE000u, 0xC0000u, 0xC2000u, 0xC4000u, 0xC6000u, 0xC8000u, \
                       0xCA000u, 0xCC000u, 0xCE000u, 0xD0000u, 0xD2000u, 0xD4000u, 0xD6000u, 0xD8000u, \
                       BLE_STORE_ADDR}

int app_ble_at_boot(void);
#define APP_BLE_AT_BOOT (app_ble_at_boot())

#ifdef PLAT_HOST                         /* the host simulator's script: "badstart" (app.c) */
#define APP_HOST_CMD
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d);
#endif

/* SysEx from the computer: the loop asked for as a .mid's makings (app.c, export) */
#define APP_SYSEX
int app_sysex(const uint8_t *p, uint32_t n);

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
