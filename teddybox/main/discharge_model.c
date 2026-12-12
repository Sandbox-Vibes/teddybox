#include "discharge_model.h"

/* BASE CURVE: rest voltage in mV above BAT_CRITICAL (3600 mV by default,
   where the box switches off = 0 %) at 0, 10, ... 100 %, used until the box
   learned its own. 3 cell NiMH pack (50AA5S, 3.6 V): nearly flat around
   1.23-1.27 V per cell for most of its capacity, steep when full and when
   empty. Measured: the mean of seven full discharges of one box, each
   played through to critical (Dec 2026: 9.4 h at volume 40 %, 8.8 h at
   70 %, 8.8 h at 100 %, 12.1 h at 7 %, three of 9.1-9.8 h at a low volume),
   from the Home Assistant voltage against the time left (constant load, so
   the charge left falls with the time). The runs lay within 10-20 mV of
   each other; against them this curve is off by 3 points on average (the
   one before, {0, 55, 85, 109, 128, 151, 173, 203, 238, 324, 550} from the
   first three runs, by 4.4 and 3 points high on average; the box's learned
   one by 6.6 and 6 points high). An estimate from typical NiMH curves came
   before that ({0, 70, 100, 130, 150, 173, 200, 233, 275, 350, 550}). Each
   box still learns its own, weakly for now (see dis_learn_complete). To
   export a learned curve:
   setup page, System > Hardware > battery curve, "Export" gives this line
   (tests/host/test_discharge_model.c checks it). */
static const uint16_t default_mv[DIS_POINTS] = {0, 61, 95, 119, 139, 164, 191, 210, 243, 329, 550};

void dis_curve_default(dis_curve_t *c)
{
    for (int i = 0; i < DIS_POINTS; i++)
    {
        c->mv[i] = default_mv[i];
    }
    c->full_units = 0;
    c->learned = c->partial = 0;
}

int dis_percent(const dis_curve_t *c, unsigned above)
{
    if (above <= c->mv[0])
    {
        return 0;
    }
    for (int i = 1; i < DIS_POINTS; i++)
    {
        if (above < c->mv[i])
        {
            unsigned a = c->mv[i - 1], b = c->mv[i];
            return (int)((i - 1) * 10 + ((above - a) * 10 + (b - a) / 2) / (b - a));
        }
    }
    return 100;
}

/* voltage at time t from the samples (linear between them); false outside */
static bool at_time(const dis_sample_t *s, int n, uint32_t t, uint32_t total_end, unsigned *mv)
{
    for (int i = 1; i < n; i++)
    {
        if (t >= s[i - 1].t && t <= s[i].t)
        {
            uint32_t dt = s[i].t - s[i - 1].t;
            int dv = (int)s[i].above - (int)s[i - 1].above;
            *mv = (unsigned)((int)s[i - 1].above + (dt ? (int)((int64_t)dv * (t - s[i - 1].t) / dt) : 0));
            return true;
        }
    }
    (void)total_end;
    return false;
}

/* keeps the points rising, at least 5 mV apart, below the 100 % point */
static void tidy(dis_curve_t *c)
{
    c->mv[0] = 0;
    for (int i = 1; i < DIS_POINTS; i++)
    {
        if (c->mv[i] < c->mv[i - 1] + 5)
        {
            c->mv[i] = c->mv[i - 1] + 5;
        }
    }
}

/* moves each point the share num/den of the way to what was measured */
static int apply(dis_curve_t *c, const dis_sample_t *s, int n, uint32_t total, int num, int den)
{
    int used = 0;
    for (int p = 1; p < DIS_POINTS - 1; p++)
    {
        uint32_t t = (uint32_t)((uint64_t)total * (10 - p) / 10);
        unsigned mv;
        if (at_time(s, n, t, total, &mv))
        {
            c->mv[p] = (uint16_t)(((int)c->mv[p] * (den - num) + (int)mv * num + den / 2) / den);
            used++;
        }
    }
    tidy(c);
    return used;
}

/* samples that can say something: enough of them, enough time and voltage */
static bool usable(const dis_sample_t *s, int n, uint32_t span)
{
    if (n < 6 || span < 3600U * DIS_UNITS_IDLE / 2)
    {
        return false;
    }
    for (int i = 1; i < n; i++)
    {
        if (s[i].t < s[i - 1].t)
        {
            return false;
        }
    }
    return s[0].above >= s[n - 1].above + 100;
}

/* the discharge really started full */
static bool from_full(const dis_sample_t *s, int n)
{
    return n && s[0].above >= DIS_FULL_MIN_MV;
}

bool dis_learn_complete(dis_curve_t *c, const dis_sample_t *s, int n, uint32_t total)
{
    if (!usable(s, n, total) || total < s[n - 1].t || !from_full(s, n))
    {
        return false;
    }
    /* the end is critical itself */
    dis_sample_t all[DIS_MAX_SAMPLES + 1];
    int m = 0;
    for (int i = 0; i < n && m < DIS_MAX_SAMPLES; i++)
    {
        all[m++] = s[i];
    }
    all[m].t = total;
    all[m].above = 0;
    m++;
    /* each discharge counts an eighth. It was half for the first and a
       quarter later, but what the box learned ended up 10-20 mV below what
       the same discharges showed in Home Assistant (percent 6 points high on
       average, up to 20): the learning is biased, probably the few samples
       near the steep end joined by straight lines. Weak until that is fixed. */
    int den = 8;
    if (apply(c, all, m, total, 1, den) < 5)
    {
        return false;
    }
    c->full_units = c->full_units ? (uint32_t)(((uint64_t)c->full_units * 3 + total) / 4) : total;
    c->learned++;
    return true;
}

bool dis_learn_partial(dis_curve_t *c, const dis_sample_t *s, int n)
{
    if (!c->full_units || !usable(s, n, n ? s[n - 1].t : 0) || !from_full(s, n))
    {
        return false;
    }
    /* only the points the discharge reached, a 32nd of the way (weak, see
       dis_learn_complete) */
    if (apply(c, s, n, c->full_units, 1, 32) < 2)
    {
        return false;
    }
    c->partial++;
    return true;
}

void dis_avg_reset(dis_avg_t *a)
{
    a->sum = 0;
    a->t_first = a->t_last = 0;
    a->cnt = 0;
}

bool dis_avg_add(dis_avg_t *a, unsigned above, uint32_t t, unsigned *mean, uint32_t *t_mid)
{
    if (!a->cnt)
    {
        a->t_first = t;
    }
    a->sum += above;
    a->t_last = t;
    a->cnt++;
    if (a->cnt < DIS_AVG_N)
    {
        return false;
    }
    *mean = (a->sum + a->cnt / 2) / a->cnt;
    *t_mid = a->t_first + (a->t_last - a->t_first) / 2;
    dis_avg_reset(a);
    return true;
}

int dis_note(dis_sample_t *s, int n, uint16_t *step, uint16_t *last, unsigned above, uint32_t t)
{
    if (n && *last < above + *step)
    {
        return n;
    }
    if (n == DIS_MAX_SAMPLES)
    {
        /* full: keep every other one, take bigger steps from now on */
        for (int i = 0; i < DIS_MAX_SAMPLES / 2; i++)
        {
            s[i] = s[i * 2];
        }
        n = DIS_MAX_SAMPLES / 2;
        *step *= 2;
    }
    s[n].t = t;
    s[n].above = (uint16_t)above;
    *last = (uint16_t)above;
    return n + 1;
}
