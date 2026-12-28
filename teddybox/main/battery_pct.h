#pragma once
#include <stdbool.h>
#include <stdint.h>

/*
 * The battery percent shown (Home Assistant, teddyCloud plugin) from the raw
 * one. The raw percent follows the load-compensated voltage, which jitters by
 * about 30 mV under load; in the flat middle of the curve (3.5 mV per point)
 * that made the display jump by 8-9 points within 10 minutes in every test
 * run. Shown instead: an average over about 2 minutes that only falls while
 * the box discharges; it rises only when the average stays at least 3 points
 * higher for 5 minutes (e.g. after a long load ended). Unknown (-1, e.g.
 * while charging) starts over. The first 90 s after a start it follows the
 * raw value both ways: right after power on the startup sound, WiFi and the
 * tonie start load the battery and the raw value read up to 30 points low for
 * about 30 s; that first value must not stick. Raw for 45 s, then a short
 * average of the settled readings becomes the start of the average. The
 * learning of the curve uses the raw values.
 *
 * Those first 45 s still showed the low raw value at every power on (Home
 * Assistant, 14/15 Dec: the voltage read 40-120 mV low for 10-30 s, the
 * percent fell by 10-50 points and climbed back). With a prior, the value
 * shown before the box went to sleep, that value is shown for those 45 s
 * instead; the settled average takes over after them.
 */
typedef struct
{
    bool valid;
    float avg;
    int shown;
    float up_for_s;
    float age_s;
    bool has_prior;
    int prior;
} battery_pct_t;

#define BATTERY_PCT_TAU_S 120.0f
#define BATTERY_PCT_UP_MIN 3
#define BATTERY_PCT_UP_HOLD_S 300.0f
#define BATTERY_PCT_WARMUP_S 90.0f
#define BATTERY_PCT_WARMUP_RAW_S 45.0f
#define BATTERY_PCT_WARMUP_TAU_S 20.0f
#define BATTERY_PCT_WARMUP_GAP_S 10.0f

/* The value last shown, kept in memory that survives deep sleep and a restart
   (#171: RTC_DATA_ATTR is set back by a restart, the percent fell from 66 to
   23 for 30 s after setup mode). After a power loss or a new firmware there is
   anything in it, hence the check value. t_s: charge_clock_s(). */
typedef struct
{
    uint32_t magic;
    int32_t pct;
    int64_t t_s;
    uint32_t check;
} battery_pct_kept_t;
void battery_pct_keep(battery_pct_kept_t *k, int pct, int64_t t_s);
void battery_pct_forget(battery_pct_kept_t *k);
/* the kept value and its time, or -1: none, or not from before now_s */
int battery_pct_kept(const battery_pct_kept_t *k, int64_t now_s, int64_t *t_s);

/* the value shown before sleeping (0-100), before the first update; a
   value out of range is ignored */
void battery_pct_set_prior(battery_pct_t *s, int pct);

/* raw: 0-100 or -1 (unknown); dt_s: seconds since the last call */
int battery_pct_update(battery_pct_t *s, int raw, float dt_s);
