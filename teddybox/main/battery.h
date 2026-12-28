#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    BATTERY_UNKNOWN = 0,
    BATTERY_OK,
    BATTERY_LOW,
    BATTERY_CRITICAL,
} battery_state_t;

void battery_init(void);
/* one measurement; the I/O task calls it every BATTERY_POLL_MS */
#define BATTERY_POLL_MS 2000
void battery_poll(void);

/* filtered battery voltage in mV, 0 if not measured yet */
uint32_t battery_get_mv(void);
/* battery and station voltage now, also before battery_init (then one
   reading of its own); false if the ADC could not be read. running: the
   monitor's filtered reading while the box runs (with its load); may be NULL */
bool battery_probe(uint32_t *vbat, uint32_t *vchg, bool *running);
/* estimated voltage without the amplifier load (for the percentage), 0 if unknown (e.g. charging) */
uint32_t battery_get_rest_mv(void);
/* true if the charging station (9V input -> 5V buck) is present */
bool battery_is_charging(void);
battery_state_t battery_get_state(void);
const char *battery_state_name(battery_state_t state);
