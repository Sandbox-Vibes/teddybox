#pragma once
/* charging light: when "full" is reached and how long a full charge takes
   (pure functions, host test tests/host/test_charge_model.c) */

/* minutes a full charge takes until one was learned: rather late than early */
/* tonies: an empty battery is full after about 3 h; with some margin */
#define CHARGE_FULL_MIN_DEFAULT 240
#define CHARGE_FULL_MIN_MIN 120
#define CHARGE_FULL_MIN_MAX 1200

/* minutes on the charger until the battery counts as full; start_pct < 0 =
   charge before unknown (counted as empty) */
int charge_needed_min(int start_pct, int full_min);

/* new estimate of the minutes of a full charge from one finished charge:
   start_pct before, end_pct measured some time after taking it off (< 0 =
   unknown), dur_min on the charger. Charges that gained little are not used;
   one that ended (nearly) full only says it cannot take longer than that. */
int charge_learn(int full_min, int start_pct, int end_pct, int dur_min);
