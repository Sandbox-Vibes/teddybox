/* charging light: time until "full" and learning the duration of a full charge */
#include <stdio.h>
#include "charge_model.h"

static int fails;
#define CHECK(what, cond) do { int ok_ = (cond); fails += !ok_; printf("%s %s\n", ok_ ? "ok  " : "FAIL", what); } while (0)

int main(void)
{
    CHECK("empty: the whole learned time", charge_needed_min(0, 480) == 480);
    CHECK("unknown start counts as empty", charge_needed_min(-1, 480) == 480);
    CHECK("half full: half the time", charge_needed_min(50, 480) == 240);
    CHECK("full: no time", charge_needed_min(100, 480) == 0);
    CHECK("learned time is clamped", charge_needed_min(0, 30) == CHARGE_FULL_MIN_MIN);

    /* 20 % -> 80 % in 300 min: 500 min for 100 %, moved half way from 480 */
    CHECK("not full at the end: half way to the estimate", charge_learn(480, 20, 80, 300) == 490);
    /* full at the end after 600 min from 10 %: it may have stood full, no longer than... */
    CHECK("full at the end, slower than learned: unchanged", charge_learn(480, 10, 100, 600) == 480);
    /* 10 % -> 100 % in 270 min: 300 min estimate, shortens */
    CHECK("full at the end, faster: shortens", charge_learn(480, 10, 100, 270) == 390);
    CHECK("little gained: unchanged", charge_learn(480, 60, 70, 60) == 480);
    CHECK("start unknown: unchanged", charge_learn(480, -1, 90, 300) == 480);
    CHECK("end unknown: unchanged", charge_learn(480, 20, -1, 300) == 480);
    CHECK("a few minutes: unchanged", charge_learn(480, 20, 50, 5) == 480);
    CHECK("estimate stays within the limits", charge_learn(1200, 0, 50, 1200) == CHARGE_FULL_MIN_MAX);
    printf("charge_model: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
