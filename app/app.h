/* SPDX-License-Identifier: MPL-2.0 */
/* FLORA: a chord machine for the M-VAVE FM-1, on fm1-base. The app's half of the contract with the platform. */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "FLORA"
#define FLORA_VERSION "0.6.2"              /* shown at start and on GLOBAL; CHANGELOG.md; a new one: a release */
#define APP_SPLASH_RGB RGB(214, 120, 200)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_DIM_LEVELS                   /* plat_dim_ns: PANEL's dim lights at eight levels */
#define APP_TICK_FAST                    /* app_tick_fast: MIDI clock out on time */

/* the store: the settings (with the eight sounds as edited), the panel calibration (the platform's) */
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
void app_tick_fast(void);

/* the host simulator's checks (host/plat_host.c "expect") */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
