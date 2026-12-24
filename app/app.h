/* SPDX-License-Identifier: MPL-2.0 */
/* MuseFM — Fase 1: spike BLE GATT Muse 2 <-> FM-1.
 * The app half of the contract with the platform (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "MUSEFM"
#define APP_SPLASH                    /* the platform calls app_splash() at boot: images/screen.png */
#define APP_SPLASH_MS 2200u           /* how long the boot image stays before the live UI draws */
#define APP_SPLASH_RGB RGB(60, 180, 235)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_BLE_AT_BOOT 1                /* Bluetooth starts at power-on */

/* Select the Muse 2 GATT client in bt/ble/ble_gattc.c (bt/ble/ble_muse_gattc.c) and let the
 * scanner list the Muse 2 (service 0xFE8D or a "Muse..." local name). The macro is visible
 * to the platform because unity.c includes app.h before radio.c/bt_own.c. */
#define BLE_MUSE_CLIENT 1

/* Default preset p51 on Muse 2: 4 EEG channels + ACC + PPG (optical heart rate), no AUX.
 * Comment this out to use p21 (EEG + ACC, no PPG / no heart rate). */
#define MUSE_PRESET_51 1
#ifdef MUSE_PRESET_51
#define MUSE_PRESET_NAME "P51"
#else
#define MUSE_PRESET_NAME "P21"
#endif

/* The store: the app's objects, the panel calibration (the platform's) and Bluetooth's address and pairing
 * among them, and their flash offsets. */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BLE, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u}

/* Platform hooks added by the Muse GATT client (device/bt_own_central.c, own stack only).
 * The host simulator builds its own synthetic packets in app.c instead. */
#ifndef PLAT_HOST
int plat_muse_pop(uint8_t *ch, uint8_t data[20], uint8_t *len);
void plat_muse_stats(uint32_t rx[9], uint32_t *dropped);
int plat_muse_fail(uint32_t *code);
#endif

/* the contract: the platform calls these */
void app_splash(void);                   /* the first screen at boot: images/screen.png (RLE, 240x240) */
void app_init(void);                     /* boot: the engine, then the saved settings (or defaults) */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);   /* audio interrupt: n stereo frames, 24-bit */
void app_panic(void);                    /* silence now (before an update rewrites the flash) */
void app_ui_init(void);                  /* the first screen, after the splash */
void app_frame(void);                    /* the UI: input and a redraw, about 60 times a second */
void app_input_only(void);               /* between frames: input only */
void app_say(const char *a, const char *b);   /* a short message on the screen and to a screen reader */

/* the host simulator's checks (host/plat_host.c "expect") */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);

/* development readout over USB-MIDI (fm1_remote.py log): last 32 s of smoothed DSP values */
#define APP_LOG
void app_log(void (*line)(const char *t));
