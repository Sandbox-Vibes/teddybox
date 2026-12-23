#include <stdio.h>
#include "charger_sound.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define MS 1000LL

static int64_t now = 5000 * MS, t1, t2, last_fade;
static int n1, n2, fades;
static uint32_t prev_fade;

static void run(charger_sound_t *c, int ms, bool charger)
{
    for (int i = 0; i < ms / 20; i++)
    {
        now += 20 * MS;
        switch (charger_sound_step(c, now, charger))
        {
        case CHARGER_SOUND_TONE1: n1++; t1 = now; prev_fade = 0; break;
        case CHARGER_SOUND_TONE2: n2++; t2 = now; break;
        case CHARGER_SOUND_FADE:
            fades++;
            last_fade = now;
            CHECK(c->fade_ms > prev_fade && c->fade_ms < CHARGER_SOUND_T2_MS);
            prev_fade = c->fade_ms;
            break;
        default: break;
        }
    }
}

int main(void)
{
    /* switched on while on the charger, then taken off: silent */
    charger_sound_t c = {0};
    run(&c, 5000, true);
    run(&c, 5000, false);
    CHECK(n1 == 0 && n2 == 0 && fades == 0);

    /* put on: after 1 s stable, both tones once, then nothing more */
    int64_t on = now + 20 * MS;
    run(&c, 900, true);
    CHECK(n1 == 0);
    run(&c, 10000, true);
    CHECK(n1 == 1 && n2 == 1 && t1 - on == 1000 * MS && t2 - t1 == 100 * MS);
    CHECK(fades == 73 && last_fade - t2 < CHARGER_SOUND_T2_MS * MS && !charger_sound_active(&c));

    /* wobbling on the station: a short gap does not repeat it, nor does a
       short contact start it */
    run(&c, 500, false);
    run(&c, 3000, true);
    CHECK(n1 == 1);
    run(&c, 3000, false);
    run(&c, 500, true);
    run(&c, 3000, false);
    CHECK(n1 == 1);

    /* another beep in between ends it; the next connect plays again */
    run(&c, 1300, true);
    CHECK(n1 == 2 && charger_sound_active(&c));
    charger_sound_stop(&c);
    int f = fades;
    run(&c, 3000, true);
    CHECK(fades == f && n1 == 2);
    run(&c, 2000, false);
    run(&c, 4000, true);
    CHECK(n1 == 3);

    printf("charger sound: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
