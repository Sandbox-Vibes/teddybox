/* charging light: time until "full" and learning the duration of a full charge */
#include <stdio.h>
#include "charge_model.h"

static int fails;
#define CHECK(what, cond) do { int ok_ = (cond); fails += !ok_; printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); } while (0)

int main(void)
{
    CHECK("empty: the whole learned time", charge_needed_min(0, 180) == 180);
    CHECK("unknown start counts as empty", charge_needed_min(-1, 180) == 180);
    CHECK("half full: half the time", charge_needed_min(50, 180) == 90);
    CHECK("full: no time", charge_needed_min(100, 180) == 0);
    CHECK("learned time is clamped (low)", charge_needed_min(0, 30) == CHARGE_FULL_MIN_MIN);
    /* a value learned before the bounds changed (#110) */
    CHECK("stored 480 min counts as the maximum", charge_needed_min(0, 480) == CHARGE_FULL_MIN_MAX);
    CHECK("the case of #110: 154 min from 55 % counts as full", 154 >= charge_needed_min(55, 480));

    /* 20 % -> 80 % in 100 min: 166 min for 100 %, moved half way from 120 */
    CHECK("not full at the end: half way to the estimate", charge_learn(120, 20, 80, 100) == 143);
    /* log 17: overnight, 906 min on the station from 0 %, read 89 % afterwards */
    CHECK("long on the station, reads below full: unchanged", charge_learn(120, 0, 89, 906) == 120);
    CHECK("below full before the learned time: half way", charge_learn(180, 0, 90, 135) == 165);
    CHECK("full at the end, slower than learned: unchanged", charge_learn(120, 10, 100, 300) == 120);
    /* 10 % -> 100 % in 90 min: 100 min estimate, shortens */
    CHECK("full at the end, faster: shortens", charge_learn(120, 10, 100, 90) == 110);
    CHECK("little gained: unchanged", charge_learn(120, 60, 70, 60) == 120);
    CHECK("start unknown: unchanged", charge_learn(120, -1, 90, 100) == 120);
    CHECK("end unknown: unchanged", charge_learn(120, 20, -1, 100) == 120);
    CHECK("a few minutes: unchanged", charge_learn(120, 20, 50, 5) == 120);
    CHECK("estimate stays within the limits", charge_learn(240, 0, 20, 1200) == CHARGE_FULL_MIN_MAX);
    CHECK("a too low reading after the charge cannot push it past the maximum", charge_learn(480, 55, 75, 154) == CHARGE_FULL_MIN_MAX);
    /* cap after a charge (#120) */
    CHECK("cap: 15 min from 0 % with 120 min full: 12 %", charge_cap_pct(0, 15, 120, 0) == 12);
    CHECK("cap: from 55 %, 30 min: 80 %", charge_cap_pct(55, 30, 120, 0) == 80);
    CHECK("cap: never above 100", charge_cap_pct(90, 60, 120, 0) == 100);
    CHECK("cap: none after a full charge", charge_cap_pct(0, 200, 120, 1) == -1);
    CHECK("cap: none with an unknown start", charge_cap_pct(-1, 15, 120, 0) == -1);
    CHECK("cap: a stored 480 min counts as the maximum", charge_cap_pct(0, 24, 480, 0) == 13);
    /* stored value from an older firmware (log 13: "full in about 240 min") */
    CHECK("stored 480 min counts as not learned", charge_full_min_stored(480) == CHARGE_FULL_MIN_DEFAULT);
    CHECK("stored 30 min counts as not learned", charge_full_min_stored(30) == CHARGE_FULL_MIN_DEFAULT);
    CHECK("stored 95 min is used", charge_full_min_stored(95) == 95);
    CHECK("stored 240 min (learned overnight, log 17) counts as not learned", charge_full_min_stored(240) == CHARGE_FULL_MIN_DEFAULT);
    CHECK("stored 180 min is used", charge_full_min_stored(180) == 180);
    /* when a charge counts as full (log 14) */
    CHECK("full: from 0 % after 120 min", charge_ended_full(0, 120, 120));
    CHECK("not full: from 0 % after 60 min", !charge_ended_full(0, 60, 120));
    CHECK("not full: \"from 100 %\" after 20 min", !charge_ended_full(100, 20, 120));
    CHECK("full: from 100 % after 30 min", charge_ended_full(100, 30, 120));
    CHECK("full: from 80 % after 30 min", charge_ended_full(80, 30, 120));
    /* "full" from -dV: the charge of 11/12 Dec (asleep on the station) */
    {
        static const int min[] = {4, 9, 13, 18, 22, 27, 31, 36, 40, 45, 49, 54, 58, 63, 67, 72, 76, 81, 85, 90, 94, 99, 103, 108};
        static const int mv[] = {4658, 4670, 4727, 4723, 4727, 4727, 4727, 4727, 4727, 4727, 4727, 4731,
                                 4731, 4731, 4731, 4731, 4735, 4735, 4735, 4727, 4723, 4723, 4723, 4719};
        charge_dv_t dv;
        charge_dv_reset(&dv);
        int at = -1;
        for (unsigned i = 0; i < sizeof(min) / sizeof(min[0]) && at < 0; i++)
        {
            if (charge_dv_step(&dv, mv[i], 5003, min[i], false))
            {
                at = min[i];
            }
        }
        CHECK("-dV: the charge of 11/12 Dec is full at 99 min (plug: 86)", at == 99);
    }
    {
        /* log 20 (12 Dec): setup mode at first, then one high reading at 18
           min and 4727 for 20 min; the plug showed the end at 88 min.
           The reading at 99 min was not noted, taken as unchanged */
        static const int min[] = {4, 9, 13, 18, 22, 27, 31, 36, 40, 45, 49, 54, 58, 63, 67, 72, 76, 81, 85, 90, 94, 99};
        static const int mv[] = {4662, 4674, 4666, 4735, 4727, 4727, 4727, 4727, 4731, 4731, 4731,
                                 4731, 4735, 4731, 4731, 4731, 4735, 4735, 4735, 4727, 4723, 4723};
        charge_dv_t dv;
        charge_dv_reset(&dv);
        int at = -1;
        for (unsigned i = 0; i < sizeof(min) / sizeof(min[0]) && at < 0; i++)
        {
            if (charge_dv_step(&dv, mv[i], 5003, min[i], false))
            {
                at = min[i];
            }
        }
        printf("     log 20: full at %d min\n", at);
        CHECK("-dV: one high reading is no peak (log 20: not at 31 min, at 99)", at == 99);
        CHECK("-dV: charge time from it", charge_full_min_from_dv(0, at) == 99);
    }
    {
        /* a full battery, box running on the station (log 17): +-9 mV, ignored */
        static const int mv[] = {4680, 4682, 4684, 4687, 4684, 4681, 4686, 4683, 4686, 4681, 4679, 4684, 4679};
        charge_dv_t dv;
        charge_dv_reset(&dv);
        bool full = false;
        for (unsigned i = 0; i < sizeof(mv) / sizeof(mv[0]); i++)
        {
            full |= charge_dv_step(&dv, mv[i], 5003, 112 + 5 * (int)i, true);
        }
        CHECK("-dV: readings while running are not used", !full && dv.readings == 0);
        /* the same asleep: 8 mV below the peak once, not three times in a row */
        charge_dv_reset(&dv);
        full = false;
        for (unsigned i = 0; i < sizeof(mv) / sizeof(mv[0]); i++)
        {
            full |= charge_dv_step(&dv, mv[i], 5003, 112 + 5 * (int)i, false);
        }
        CHECK("-dV: noise of one reading is not full", !full);
    }
    {
        /* nearly full at the start: the drop comes early, full only after 30 min */
        charge_dv_t dv;
        charge_dv_reset(&dv);
        static const int mv[] = {4740, 4744, 4740, 4732, 4731, 4730};
        int at = -1;
        for (int i = 0; i < 6; i++)
        {
            at = charge_dv_step(&dv, mv[i], 5003, 5 + 5 * i, false) && at < 0 ? 5 + 5 * i : at;
        }
        CHECK("-dV: not before 30 min", at == 30);
        CHECK("-dV: a start above 50 % says nothing about the charge time", charge_full_min_from_dv(80, 30) == -1);
        CHECK("-dV: from 30 % after 70 min: 100 min", charge_full_min_from_dv(30, 70) == 100);
    }
    {
        /* log 22 (13 Dec), the end of it; the contact lost for a moment while
           asleep; a weaker supply; a weak one that recovers at the end */
        static const struct { const char *what; int full, n, mv[14], chg[14]; } c[] = {
            {"-dV: log 22", 1, 9, {4723, 4727, 4727, 4731, 4731, 4731, 4723, 4715, 4715}, {0}},
            {"-dV: contact lost for a moment is not full", 0, 12, {4723, 4727, 4727, 4727, 4727, 4697, 4717, 4724, 4727, 4727, 4731, 4731}, {0}},
            {"-dV: contact lost for longer is not full", 0, 12, {4723, 4727, 4727, 4727, 4727, 4627, 4692, 4715, 4723, 4727, 4727, 4731}, {0}},
            {"-dV: a weaker supply is not full", 0, 12, {4723, 4727, 4727, 4727, 4727, 4703, 4703, 4703, 4703, 4703, 4707, 4707},
             {5003, 5003, 5003, 5003, 5003, 4600, 4600, 4600, 4600, 4600, 4600, 4600}},
            {"-dV: the supply recovers at the end: full", 1, 10, {4703, 4707, 4707, 4707, 4707, 4711, 4711, 4699, 4695, 4695},
             {4600, 4600, 4600, 4600, 4600, 4600, 4600, 5003, 5003, 5003}},
        };
        for (unsigned k = 0; k < sizeof(c) / sizeof(c[0]); k++)
        {
            charge_dv_t dv;
            charge_dv_reset(&dv);
            bool full = false;
            for (int i = 0; i < c[k].n; i++)
            {
                full |= charge_dv_step(&dv, c[k].mv[i], c[k].chg[i] ? c[k].chg[i] : 5003, 50 + 5 * i, false);
            }
            CHECK(c[k].what, full == c[k].full);
        }
    }
    CHECK("light: from 100 % not before 30 min", charge_light_full_min(100, 120) == 30);
    CHECK("light: from 50 % half the time", charge_light_full_min(50, 120) == 60);
    printf("charge_model: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
