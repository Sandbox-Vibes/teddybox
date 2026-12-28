#pragma once
#include <stdbool.h>
/* charging light: when "full" is reached and how long a full charge takes
   (pure functions, host test tests/host/test_charge_model.c) */

/* minutes a full charge takes until one was learned: rather late than early */
/* tonies: an empty battery is full after about 3 h; with some margin */
/* The battery is NiMH (3 cells, 2000 mAh): charged with a constant current
   until the charger detects full. The smart plug showed the charge from empty
   (after a critical shutdown) at ~6 W for about 1.5 h, then below its 5 W
   threshold (trickle). The learned time grew to 480 min (#110), which also
   kept a charge of 154 min from counting as full, so the discharge after it
   was not learned as a full one. Bounds: about twice the measured time at most
   (two more charges from empty on 9/10 Dec: 90 and 93 min fast phase, #110).
   An overnight charge then learned 240 min (906 min on the station, read
   89 % afterwards), see charge_learn. */
#define CHARGE_FULL_MIN_DEFAULT 120
#define CHARGE_FULL_MIN_MIN 60
#define CHARGE_FULL_MIN_MAX 180

/* the stored learned minutes as used: a value outside the bounds is from an
   older firmware (480 min learned with the Li-ion assumption, #110) and counts
   as not learned (default), not as the maximum */
int charge_full_min_stored(int v);

/* minutes on the charger until the battery counts as full; start_pct < 0 =
   charge before unknown (counted as empty) */
int charge_needed_min(int start_pct, int full_min);

/* whether a finished charge counts as full (a discharge after it is learned
   as one from full): the time needed from start_pct has passed, and at least
   CHARGE_FULL_SESSION_MIN minutes in any case, since a start level read
   shortly after an earlier charge can be far too high (log 14: "from 100 %",
   full after 0 min) */
#define CHARGE_FULL_SESSION_MIN 30
int charge_ended_full(int start_pct, int dur_min, int full_min);

/* minutes until the charging light shows full by the time alone, never
   earlier than a charge counts as full */
int charge_light_full_min(int start_pct, int full_min);

/* new estimate of the minutes of a full charge from one finished charge:
   start_pct before, end_pct measured some time after taking it off (< 0 =
   unknown), dur_min on the charger. Charges that gained little are not used;
   one that ended (nearly) full only says it cannot take longer than that.
   One that stood on the charger at least the learned time and still reads
   below full says nothing about the charge rate either (the charger trickles
   once full; the reading afterwards is off): only shortens, like a full one. */
int charge_learn(int full_min, int start_pct, int end_pct, int dur_min);

/* What a charge can have added: start level plus the charged time's share of a
   full charge. Right after a charge a NiMH battery shows a raised voltage for a
   while, so the voltage-based percent reads far too high after a short top-up
   (0 % + 15 min read as 85 %, #120). Returns the cap in percent, or -1 for no
   cap (the charge counted as full, or the start level is unknown). */
int charge_cap_pct(int start_pct, int dur_min, int full_min, int full);

/* Lock after a critical shutdown (#173): whether a box that is on the station
   now, since start_s, has charged long enough to be used again. lock_s: when
   it was locked, a charge that was noted as going on since before does not
   count. 5 minutes; the box looks every 5 minutes there in deep sleep, and
   its clock comes a little early. */
#define CHARGE_UNLOCK_S (4 * 60 + 30)
int charge_unlocks(long long start_s, long long lock_s, long long now_s);

/* "full" from the battery voltage on the station (#110): NiMH peaks at the
   end of the fast charge and then falls a little (-dV). Measured 11/12 Dec in
   deep sleep: 4735 mV at 76-85 min, 4727 at 90, 4723 at 94; the plug showed
   the end of the fast phase at 86 min. Readings while the box runs vary by
   about +-9 mV (load), those are not used. */
#define CHARGE_DV_MV 8        /* below the peak of this charge */
#define CHARGE_DV_READINGS 3  /* in a row */
#define CHARGE_DV_MIN_READINGS 4
/* the station's voltage this far below the one at the peak: a weaker supply
   (USB port, #127) charges with less current, which lowers the battery
   voltage too. That is no end of the charge, the search for the peak starts
   over. A rise is none: at the end of the charge the load on the supply goes. */
#define CHARGE_DV_SUPPLY_MV 60
/* a reading this far above the one before: the voltage still climbs, e.g. after
   the contact was lost for a moment while the box slept. The ADC has steps of
   4 mV here, one of them is noise. */
#define CHARGE_DV_RISE_MV 5
/* more than this below the peak is no end of the charge either (measured: 8 to
   16 mV when it is seen, 28 mV two hours later), but less current from the
   supply: the search starts over. A supply that loses only a few percent
   cannot be told from the end of the charge. */
#define CHARGE_DV_MAX_MV 40
/* after the station was away for a moment "full" is not taken from the voltage
   for this long: a plug that goes off for a minute now and then (#127, 15 Dec)
   gives falling readings, too */
#define CHARGE_DV_QUIET_S (45 * 60)
typedef struct
{
    int peak_mv;  /* the highest value that three readings in a row reached: a
                     single high one is no peak (log 20: 4735 mV once at 18 min,
                     then 4727 for 20 min: "full" at 31 min, the charger ended
                     at 88) */
    int below;    /* readings in a row at least CHARGE_DV_MV below the peak */
    int readings; /* used readings (asleep) */
    int prev_mv, prev2_mv; /* the two readings before */
    int peak_chg_mv; /* station voltage at the peak */
} charge_dv_t;
void charge_dv_reset(charge_dv_t *s);
/* one reading of a running charge (battery and station voltage): true once
   "full" is seen. Readings taken while the box runs (running = true) are
   ignored. */
bool charge_dv_step(charge_dv_t *s, int mv, int chg_mv, int dur_min, bool running);
/* the time of a full charge from one that was seen full after full_at_min,
   starting at start_pct; -1 if it says nothing (start unknown or above 50 %) */
int charge_full_min_from_dv(int start_pct, int full_at_min);
