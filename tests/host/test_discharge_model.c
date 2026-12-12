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
    CHECK("default: 61 mV = 10 %", dis_percent(&c, 61) == 10);
    CHECK("default: 120 mV ~ 30 %", abs(dis_percent(&c, 120) - 30) <= 1);
    CHECK("default: 0 and above 550", dis_percent(&c, 0) == 0 && dis_percent(&c, 600) == 100);

    dis_sample_t s[DIS_MAX_SAMPLES];
    const uint32_t total = 10 * 3600 * DIS_UNITS_IDLE; /* 10 h idle-equivalent */
    int n = discharge(s, total, 100, 0);
    CHECK("partial before any complete one: not used", !dis_learn_partial(&c, s, n));

    dis_curve_t c0 = c;
    CHECK("complete discharge learned", dis_learn_complete(&c, s, n, total));
    /* an eighth of the way (weak until the learning bias is fixed) */
    int moved = 0, wrong = 0;
    for (int p = 1; p < 10; p++)
    {
        int gap0 = abs((int)c0.mv[p] - (int)truth[p]), gap1 = abs((int)c.mv[p] - (int)truth[p]);
        moved += gap1 < gap0;
        wrong += gap1 > gap0 || (gap0 > 16 && gap0 - gap1 > gap0 / 4);
    }
    CHECK("one discharge moves the points a little towards the truth", moved >= 5 && !wrong);
    for (int k = 0; k < 19; k++)
        dis_learn_complete(&c, s, n, total);
    int err = 0;
    for (int p = 1; p < 10; p++)
    {
        int d = abs(dis_percent(&c, truth[p]) - p * 10);
        err = d > err ? d : err;
    }
    printf("     after 20 discharges: largest error %d %%\n", err);
    /* with an eighth per discharge the curve gets there slowly; 20 runs leave
       about 7 % of the gap to this synthetic box (whose 10 % point is 29 mV
       above the base) plus the error of the samples themselves (4 % before) */
    CHECK("after 20 discharges within 5 %", err <= 5);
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
    CHECK("nothing learned stays default", e.learned == 0 && e.mv[5] == 164);
    /* noise (log 17: about +-9 mV): the old way of sampling (the raw reading
       the first time it was a step lower) learns the curve low, samples from
       2 minute averages do not. 10 h at 2 s per reading, the made-up battery,
       gaussian-ish noise of sd 4.5 mV, learned 40 times to settle. */
    {
        const uint32_t steps = 10 * 3600 / 2, upr = 2 * DIS_UNITS_PLAY;
        uint32_t seed = 12345;
        for (int way = 0; way < 2; way++)
        {
            dis_sample_t ss[DIS_MAX_SAMPLES];
            int nn = 0;
            uint16_t step = 15, last = 0;
            dis_avg_t avg;
            dis_avg_reset(&avg);
            seed = 12345;
            for (uint32_t k = 0; k <= steps; k++)
            {
                double pct = 100.0 - 100.0 * k / steps;
                int noise = 0;
                for (int j = 0; j < 4; j++)
                {
                    seed = seed * 1103515245u + 12345u;
                    noise += (int)((seed >> 16) % 9) - 4; /* sum of 4: sd ~4.5 mV */
                }
                int mv = (int)true_mv(pct) + noise;
                unsigned above = mv > 0 ? (unsigned)mv : 0;
                unsigned mean;
                uint32_t tm;
                if (way == 0)
                {
                    nn = dis_note(ss, nn, &step, &last, above, k * upr);
                }
                else if (dis_avg_add(&avg, above, k * upr, &mean, &tm))
                {
                    nn = dis_note(ss, nn, &step, &last, mean, tm);
                }
            }
            dis_curve_t lc;
            dis_curve_default(&lc);
            for (int r = 0; r < 40; r++)
            {
                dis_learn_complete(&lc, ss, nn, steps * upr);
            }
            int bias = 0;
            for (int p = 1; p < 10; p++)
            {
                bias += (int)lc.mv[p] - (int)truth[p];
            }
            bias /= 9;
            printf("     %s: %d samples, learned %d mV off on average\n", way ? "2 min averages" : "raw first dips", nn, bias);
            if (way == 0)
            {
                CHECK("noise: raw first dips learn the curve low (the bug)", bias <= -5);
            }
            else
            {
                CHECK("noise: samples from 2 minute averages within 2 mV", abs(bias) <= 2);
            }
        }
    }
    printf("discharge_model: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
