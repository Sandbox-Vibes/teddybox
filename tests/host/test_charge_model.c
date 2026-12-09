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

    /* 20 % -> 80 % in 120 min: 200 min for 100 %, moved half way from 120 */
    CHECK("not full at the end: half way to the estimate", charge_learn(120, 20, 80, 120) == 160);
    CHECK("full at the end, slower than learned: unchanged", charge_learn(120, 10, 100, 300) == 120);
    /* 10 % -> 100 % in 90 min: 100 min estimate, shortens */
    CHECK("full at the end, faster: shortens", charge_learn(120, 10, 100, 90) == 110);
    CHECK("little gained: unchanged", charge_learn(120, 60, 70, 60) == 120);
    CHECK("start unknown: unchanged", charge_learn(120, -1, 90, 100) == 120);
    CHECK("end unknown: unchanged", charge_learn(120, 20, -1, 100) == 120);
    CHECK("a few minutes: unchanged", charge_learn(120, 20, 50, 5) == 120);
    CHECK("estimate stays within the limits", charge_learn(240, 0, 20, 1200) == CHARGE_FULL_MIN_MAX);
    CHECK("a too low reading after the charge cannot push it past the maximum", charge_learn(480, 55, 75, 154) == CHARGE_FULL_MIN_MAX);
    printf("charge_model: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
