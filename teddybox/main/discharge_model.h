#pragma once
/* Battery percent from a discharge curve learned on this box (pure
   functions, host test tests/host/test_discharge_model.c).

   The curve says how many mV above BAT_CRITICAL the rest voltage is at 0,
   10, ... 100 %. It is learned from discharges that started with a full
   charge: the box adds up its running time (playing counts more than idle,
   deep sleep almost nothing) and notes the rest voltage now and then. A
   discharge down to BAT_CRITICAL gives the whole curve and the "capacity" in
   these time units; a discharge that ends on the charger earlier gives the
   upper part once the capacity is known. */
#include <stdbool.h>
#include <stdint.h>

#define DIS_POINTS 11 /* 0, 10, ... 100 % */
#define DIS_MAX_SAMPLES 48
/* a discharge only counts as "from full" if the first rest voltage after the
   charge is at least this far above critical (3.90 V with 3.60 V): a charge
   the time estimate thought full but was not (seen: 3.86 V after a night,
   empty after 74 minutes) would teach a much too steep curve */
#define DIS_FULL_MIN_MV 300

/* time units per second (rough share of the current) */
#define DIS_UNITS_PLAY 100
#define DIS_UNITS_IDLE 60
#define DIS_UNITS_SLEEP 1

typedef struct
{
    uint16_t mv[DIS_POINTS]; /* above critical at i * 10 % */
    uint32_t full_units;     /* units from full to critical, 0 = not known */
    uint16_t learned;        /* discharges learned from (complete ones) */
    uint16_t partial;        /* partial ones */
} dis_curve_t;

typedef struct
{
    uint32_t t;     /* units since full */
    uint16_t above; /* rest voltage above critical, mV */
} dis_sample_t;

/* the curve used until one is learned (the fixed NiMH curve) */
void dis_curve_default(dis_curve_t *c);
/* percent for a rest voltage this far above critical */
int dis_percent(const dis_curve_t *c, unsigned above_mv);
/* a discharge from full down to critical: samples in time order, total =
   units when critical was reached; false if it is not usable */
bool dis_learn_complete(dis_curve_t *c, const dis_sample_t *s, int n, uint32_t total);
/* a discharge from full that ended on the charger; needs full_units */
bool dis_learn_partial(dis_curve_t *c, const dis_sample_t *s, int n);
