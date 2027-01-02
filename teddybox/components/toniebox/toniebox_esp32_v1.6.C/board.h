/*
 * ESPRESSIF MIT License
 *
 * Copyright (c) 2022 <ESPRESSIF SYSTEMS (SHANGHAI) CO., LTD>
 *
 * Permission is hereby granted for use on all ESPRESSIF SYSTEMS products, in which case,
 * it is free of charge, to any person obtaining a copy of this software and associated
 * documentation files (the "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the Software is furnished
 * to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies or
 * substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 */

#ifndef _AUDIO_BOARD_H_
#define _AUDIO_BOARD_H_

#include "board_def.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "lis3dh.h"
#include "trf7962a.h"
#include "led.h"
#include "sdcard.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Audio board handle
 */
struct audio_board_handle {
    lis3dh_t lis3dh;
    trf7962a_t trf7962a;
    spi_host_device_t spi_dev;
};

typedef struct audio_board_handle *audio_board_handle_t;

/**
 * @brief Initialize audio board
 *
 * @return The audio board handle
 */
audio_board_handle_t audio_board_init(void);

/* after board and SD init: true if SD card, DAC, accelerometer and NFC chip
   answered; otherwise the failed parts are named in "failed" */
bool audio_board_selftest(char *failed, size_t size);

/* "LIS3DH", or the unsupported part found instead ("MMA8451", "LIS3DH at 0x18", "none") */
const char *audio_board_accel_part(void);

/* what works on this board, for the setup page */
void audio_board_hw_status(bool *sd, bool *dac, bool *accel, bool *nfc);

/**
 * @brief Query audio_board_handle
 *
 * @return The audio board handle
 */
audio_board_handle_t audio_board_get_handle(void);


trf7962a_t audio_board_get_trf(void);

bool audio_board_ear_big(void);
bool audio_board_ear_small(void);
bool board_headset_irq(void);
void audio_board_power(bool state);
void audio_board_poweroff(void);
/* what woke the box from deep sleep, with the line and ear levels right
   after the wake ("" after a reset) */
const char *audio_board_wake_info(void);
/* charger state from the battery monitor, for the wake sources of the next sleep */
void audio_board_set_charger(bool present);
/* deep sleep with the right wake sources (wake line, or ears while on the charger) */
void audio_board_deep_sleep(void);
/* call first in app_main: a timer wake (charger check) goes straight back to
   sleep unless stay_awake_on_timer (nightly update due) */
/* stay_awake_on_timer: a timer wake is a due nightly update; must_start:
   never go straight back to sleep (a new firmware on probation has to run
   until it confirms itself, a sleep before that rolls it back) */
bool audio_board_sleep_check(bool stay_awake_on_timer, bool must_start);

/* charging light (main/charge_led.c): true from audio_board_sleep_check means
   "on the station, show it" instead of sleeping */
void audio_board_set_charge_display(bool on);
/* battery test: start instead of sleeping once the station loses power */
void audio_board_set_battery_test(bool on);
/* this start came from the battery test (the station lost power) */
bool audio_board_battery_test_started(void);
bool audio_board_charger_present(void);
bool audio_board_ears_pressed(void);
/* back to deep sleep with the peripherals off (after the charging light) */
void audio_board_sleep_again(void);
/* the same at any start, also after a reset with the peripherals on */
void audio_board_sleep_unstarted(void);
/* additional timer wake for the next deep sleep (0 = none) */
void audio_board_set_timer_wakeup(uint64_t us);

#ifdef __cplusplus
}
#endif

#endif
