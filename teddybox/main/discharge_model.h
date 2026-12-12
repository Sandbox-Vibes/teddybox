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

/* Taking samples. The rest voltage is averaged over DIS_AVG_N readings
   (2 s apart while awake, so 2 minutes) and a sample is noted when that
   average fell another step (15 mV at first). Noting the raw reading the
   first time it was a step lower took the downward dips of its noise: on
   seven real discharges (Home Assistant voltage) that learned the curve
   15 mV too low on average (percent about 6 points high); with averages of
   2 minutes 0.1 mV (tests/host/test_discharge_model.c has a synthetic case). */
#define DIS_AVG_N 60
typedef struct
{
    uint32_t sum;     /* mV above critical */
    uint32_t t_first; /* units at the first reading */
    uint32_t t_last;
    uint16_t cnt;
} dis_avg_t;
void dis_avg_reset(dis_avg_t *a);
/* adds a reading at units t; true when the window is full: *mean and *t_mid
   (units in its middle) are set and the window starts again */
bool dis_avg_add(dis_avg_t *a, unsigned above, uint32_t t, unsigned *mean, uint32_t *t_mid);
/* notes a sample if above fell at least *step below *last (always the first
   one); when DIS_MAX_SAMPLES are full every other one is kept and the step
   doubles. Returns the new count. */
int dis_note(dis_sample_t *s, int n, uint16_t *step, uint16_t *last, unsigned above, uint32_t t);

/* the curve used until one is learned (the fixed NiMH curve) */
void dis_curve_default(dis_curve_t *c);
/* percent for a rest voltage this far above critical */
int dis_percent(const dis_curve_t *c, unsigned above_mv);
/* a discharge from full down to critical: samples in time order, total =
   units when critical was reached; false if it is not usable */
bool dis_learn_complete(dis_curve_t *c, const dis_sample_t *s, int n, uint32_t total);
/* a discharge from full that ended on the charger; needs full_units */
bool dis_learn_partial(dis_curve_t *c, const dis_sample_t *s, int n);
