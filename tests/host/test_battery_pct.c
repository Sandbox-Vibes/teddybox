/* battery_pct.c: the shown percent from jittering raw values */
#include <stdio.h>
#include <stdlib.h>
#include "battery_pct.h"

static int fails;
#define CHECK(what, ok) do { int _ok = (ok); printf("  %s %s\n", _ok ? "ok  " : "FAIL", what); fails += !_ok; } while (0)

/* raw as the box saw it: true value plus about +-4 points (30 mV of jitter
   in the middle of the curve) */
static int noisy(float truth) { return (int)(truth + (rand() % 9) - 4 + 0.5f); }

int main(void)
{
    srand(1);
    battery_pct_t s = {0};
    const float dt = 12; /* Home Assistant state every ~12 s */
    /* 2 h discharge 80 -> 60 %, samples every 12 s */
    int prev = battery_pct_update(&s, noisy(80), 0);
    int up = 0, worst = 0, spread_max = 0;
    int win_min = 1000, win_max = -1, n = 0;
    float truth = 80;
    for (int i = 1; i <= 600; i++)
    {
        truth = 80 - 20.0f * i / 600;
        int shown = battery_pct_update(&s, noisy(truth), dt);
        if (shown > prev && i * dt > BATTERY_PCT_WARMUP_S)
            up++;
        prev = shown;
        if (i > 10)
        {
            int e = abs(shown - (int)(truth + 0.5f));
            worst = e > worst ? e : worst;
        }
        if (i * dt <= BATTERY_PCT_WARMUP_S)
            continue; /* the first minute follows the raw value */
        win_min = shown < win_min ? shown : win_min;
        win_max = shown > win_max ? shown : win_max;
        if (++n == 50) /* 10 minutes */
        {
            spread_max = win_max - win_min > spread_max ? win_max - win_min : spread_max;
            win_min = 1000, win_max = -1, n = 0;
        }
    }
    printf("     worst error %d points, largest change within 10 min %d\n", worst, spread_max);
    CHECK("never rises while discharging", up == 0);
    CHECK("within 3 points of the truth", worst <= 3);
    CHECK("calm: at most 4 points within 10 minutes (falls ~1.7 itself)", spread_max <= 4);

    /* a long load ended: raw now 6 points higher and stays */
    int base = prev, t = 0, shown = prev;
    while (shown == base && t < 1200)
    {
        shown = battery_pct_update(&s, noisy(truth + 6), dt);
        t += (int)dt;
    }
    printf("     rose after %d s to %d (from %d)\n", t, shown, base);
    CHECK("rises after the higher value held for ~5 min", t >= 300 && t <= 420 && shown > base);

    /* a short spike up does not lift it */
    base = shown;
    for (int i = 0; i < 10; i++)
        shown = battery_pct_update(&s, base + 10, dt);
    for (int i = 0; i < 20; i++)
        shown = battery_pct_update(&s, base, dt);
    CHECK("short spike up (2 min) ignored", shown <= base);

    /* unknown (charging) starts over at the next value */
    CHECK("unknown gives -1", battery_pct_update(&s, -1, dt) == -1);
    CHECK("after unknown: the next raw value at once", battery_pct_update(&s, 95, dt) == 95);

    /* power on with a tonie (Home Assistant, beta.1): 52 for ~30 s while
       startup sound, WiFi and tonie start load the battery, then ~80 */
    battery_pct_t b = {0};
    const float bdt = 10;
    shown = battery_pct_update(&b, 52, 0);
    for (int i = 0; i < 3; i++)
        shown = battery_pct_update(&b, 52, bdt);
    for (int i = 0; i < 7; i++)
        shown = battery_pct_update(&b, 80 + (rand() % 9) - 4, bdt);
    printf("     after power on: %d at 100 s (raw 80 +-4)\n", shown);
    CHECK("power on: the low first value does not stick", shown >= 77 && shown <= 83);
    int lo = shown;
    for (int i = 0; i < 60; i++)
    {
        shown = battery_pct_update(&b, 80 + (rand() % 9) - 4, bdt);
        lo = shown < lo ? shown : lo;
    }
    CHECK("power on: then calm again (within 2 points over 10 min)", shown >= lo && shown - lo <= 2 && lo >= 76);

    /* power on with the value from before the sleep (HA, 15 Dec 06:27):
       shown 64 before, raw 12 for the first second, ~30 for 20 s, then 43 */
    battery_pct_t p = {0};
    battery_pct_set_prior(&p, 64);
    int first = battery_pct_update(&p, 12, 0), lowest = first;
    int seq[] = {30, 38, 43, 44, 43, 44, 43, 43, 44, 43, 43, 44, 43, 43};
    for (unsigned i = 0; i < sizeof(seq) / sizeof(seq[0]); i++)
    {
        shown = battery_pct_update(&p, seq[i], bdt);
        lowest = shown < lowest ? shown : lowest;
    }
    printf("     with prior 64: first %d, lowest %d, at 140 s %d (settled raw 43)\n", first, lowest, shown);
    CHECK("prior: the low start values are not shown", first == 64 && lowest >= 42);
    CHECK("prior: the settled value takes over", shown >= 42 && shown <= 45);
    CHECK("prior: unknown (charger) drops it", battery_pct_update(&p, -1, bdt) == -1 && !p.has_prior);
    CHECK("prior: next start without it shows raw", battery_pct_update(&p, 70, bdt) == 70);
    battery_pct_t q = {0};
    battery_pct_set_prior(&q, 150);
    CHECK("prior out of range ignored", battery_pct_update(&q, 50, 0) == 50);
    return fails != 0;
}
