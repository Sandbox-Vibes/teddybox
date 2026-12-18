#pragma once
/* Charging light while the box is switched off: on the charging station the
   LED pulses dimmed orange, and turns dimmed green once the learned time for
   a full charge has passed. The battery cannot be measured on the station
   (the charger lifts the reading, flat for hours), so it is a time estimate. */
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

/* once after a charge ended: true, and whether it lasted the learned time
   for a full charge (discharge_rec.c starts a discharge from it) */
bool charge_take_ended(bool *full, int *minutes);

/* runs the light until something happens; until_timer_us = 0: no timer */
charge_display_result_t charge_display(uint64_t until_timer_us);
