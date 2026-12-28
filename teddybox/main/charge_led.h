#pragma once
/* Charging light while the box is switched off: on the charging station the
   LED shows dimmed orange, and turns dimmed green once the battery voltage
   shows the end of the charge (it drops a little, charge_model.h) or, if that
   is not seen, the learned time for a full charge has passed. The level itself
   cannot be measured on the station (the charger lifts the reading). */
#include <stdbool.h>
#include <stdint.h>

/* at the start of app_main (RTC memory) */
void charge_init(void);
/* the setting, kept in NVS so it is known before the SD card is up */
bool charge_led_enabled(void);
void charge_led_set_enabled(bool on);
/* battery test mode (NVS copy of the setting battery_test) */
bool charge_battery_test_enabled(void);
void charge_set_battery_test(bool on);
/* from a wake out of deep sleep (the box checks the station every 5 minutes
   there): notes the start and end of charging without the charging light */
void charge_station(bool on_station);
/* setup mode: the battery is under load, its readings do not count for "full" */
void charge_awake(void);
/* the clock of the charges in seconds: goes on in deep sleep and over a
   restart, starts again after a power loss */
int64_t charge_clock_s(void);
/* the box is on the charger, or was since then */
bool charge_since(int64_t t_s);
/* Lock after a critical shutdown (#173): an empty NiMH battery recovers a
   little at rest, and the box played on until it was critical again. The box
   starts again after 5 minutes on the station. In NVS, so it survives a
   power loss; a battery that is clearly charged (changed, or charged
   elsewhere) ends it, too. */
void charge_lock(void);
/* at a start, after charge_station() */
bool charge_locked(void);
/* locked and on the station: time until it can be unlocked, for the timer
   wake (each look at the ears starts the usual 5 minutes anew); else 0 */
uint64_t charge_lock_wake_us(void);
/* instead of the start: the LED blinks red three times */
void charge_lock_blink(void);
/* forget the learned duration of a full charge (new battery) */
void charge_reset_learned(void);
/* from the main loop: notes the battery level, start and end of charging,
   learns the duration of a full charge */
void charge_tick(void);

/* a battery percent, capped for an hour after a charge by what the charge can
   have added (a short top-up otherwise reads far too high, #120) */
int charge_limit_pct(int pct);

typedef enum
{
    CHARGE_DISPLAY_START,   /* an ear was pressed: start the box */
    CHARGE_DISPLAY_REMOVED, /* taken off the station: sleep */
    CHARGE_DISPLAY_TIMER,   /* the nightly update is due: sleep with a short timer */
} charge_display_result_t;

/* once after a charge ended: true, and whether it was full for sure, seen from
   the voltage (discharge_rec.c starts a discharge from it) */
bool charge_take_ended(bool *full, int *minutes);

/* runs the light until something happens; until_timer_us = 0: no timer */
charge_display_result_t charge_display(uint64_t until_timer_us);
