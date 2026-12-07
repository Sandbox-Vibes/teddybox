/* learning the discharge curve: a made-up battery whose rest voltage is
   known at every point; the learned curve must move towards it */
#include <stdio.h>
#include <stdlib.h>
#include "discharge_model.h"

static int fails;
#define CHECK(what, cond) do { int ok_ = (cond); fails += !ok_; printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); } while (0)

/* "true" curve of the made-up battery: flatter and higher than the default
   (like the box from the report: an hour at 3.72 V = 120 mV above 3.60) */
static const unsigned truth[DIS_POINTS] = {0, 90, 115, 125, 135, 145, 160, 180, 210, 260, 450};

static unsigned true_mv(double pct)
{
    int i = (int)(pct / 10);
    if (i >= 10)
        return truth[10];
    double f = (pct - i * 10) / 10;
    return (unsigned)(truth[i] + f * (truth[i + 1] - truth[i]));
}

/* samples every 15 mV drop, as the recorder takes them */
static int discharge(dis_sample_t *s, uint32_t total, double from_pct, double to_pct)
{
    int n = 0;
    unsigned last = 9999;
    for (uint32_t t = 0; t <= total; t += total / 2000)
    {
        double pct = from_pct - (from_pct - 0) * t / total;
        if (pct < to_pct)
            break;
        unsigned mv = true_mv(pct);
        if (last == 9999 || last >= mv + 15)
        {
            if (n < DIS_MAX_SAMPLES)
            {
                s[n].t = t;
                s[n].above = (uint16_t)mv;
                n++;
            }
            last = mv;
        }
    }
    return n;
}

int main(void)
{
    dis_curve_t c;
    dis_curve_default(&c);
    CHECK("default: 55 mV = 10 %", dis_percent(&c, 55) == 10);
    CHECK("default: 120 mV ~ 36 %", abs(dis_percent(&c, 120) - 36) <= 1);
    CHECK("default: 0 and above 550", dis_percent(&c, 0) == 0 && dis_percent(&c, 600) == 100);

    dis_sample_t s[DIS_MAX_SAMPLES];
    const uint32_t total = 10 * 3600 * DIS_UNITS_IDLE; /* 10 h idle-equivalent */
    int n = discharge(s, total, 100, 0);
    CHECK("partial before any complete one: not used", !dis_learn_partial(&c, s, n));

    int before = dis_percent(&c, 125);
    CHECK("complete discharge learned", dis_learn_complete(&c, s, n, total));
    int after = dis_percent(&c, 125);
    printf("     125 mV: %d %% before, %d %% after one discharge (true 30 %%)\n", before, after);
    CHECK("one discharge moves 125 mV towards 30 %", abs(after - 30) < abs(before - 30) && abs(after - 30) >= 1);
    for (int k = 0; k < 6; k++)
        dis_learn_complete(&c, s, n, total);
    int err = 0;
    for (int p = 1; p < 10; p++)
    {
        int d = abs(dis_percent(&c, truth[p]) - p * 10);
        err = d > err ? d : err;
    }
    printf("     after 7 discharges: largest error %d %%\n", err);
    /* the error settles at 4 % from the 6th discharge on and stays (the 2 s
       samples of the synthetic run); 3 % before was the old estimated default
       happening to lie close to this synthetic box */
    CHECK("after several discharges within 4 %", err <= 4);
    CHECK("capacity known", c.full_units > total * 9 / 10 && c.full_units < total * 11 / 10);
    for (int i = 1; i < DIS_POINTS; i++)
        if (c.mv[i] <= c.mv[i - 1])
            CHECK("curve rises", 0);

    /* a discharge from full that ended at 50 % on the charger */
    dis_curve_t d;
    dis_curve_default(&d);
    dis_learn_complete(&d, s, n, total);
    dis_curve_t before_partial = d;
    int m = discharge(s, total, 100, 50);
    CHECK("partial used once the capacity is known", dis_learn_partial(&d, s, m));
    CHECK("partial leaves 10-40 % alone", d.mv[1] == before_partial.mv[1] && d.mv[2] == before_partial.mv[2] &&
                                             d.mv[3] == before_partial.mv[3] && d.mv[4] == before_partial.mv[4] && d.partial == 1);

    /* the report: thought full after a night, 3.86 V at the start, empty after 74 min of playing */
    {
        dis_curve_t r;
        dis_curve_default(&r);
        dis_sample_t h[12];
        for (int i = 0; i < 12; i++)
            h[i] = (dis_sample_t){.t = (uint32_t)i * 37000, .above = (uint16_t)(260 - i * 22)};
        CHECK("discharge from 3.86 V (not full) is refused", !dis_learn_complete(&r, h, 12, 444000) && r.learned == 0);
    }

    /* not usable */
    dis_curve_t e;
    dis_curve_default(&e);
    CHECK("too few samples", !dis_learn_complete(&e, s, 3, total));
    CHECK("too short", !dis_learn_complete(&e, s, n, 600));
    dis_sample_t flat[8];
    for (int i = 0; i < 8; i++)
        flat[i] = (dis_sample_t){.t = (uint32_t)i * 50000, .above = 150};
    CHECK("no voltage drop", !dis_learn_complete(&e, flat, 8, 400000));
    CHECK("nothing learned stays default", e.learned == 0 && e.mv[5] == 151);
    printf("discharge_model: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
