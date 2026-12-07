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
        if (shown > prev)
            up++;
        prev = shown;
        if (i > 10)
        {
            int e = abs(shown - (int)(truth + 0.5f));
            worst = e > worst ? e : worst;
        }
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
    CHECK("calm: at most 3 points within 10 minutes (falls ~1.7)", spread_max <= 3);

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
    return fails != 0;
}
