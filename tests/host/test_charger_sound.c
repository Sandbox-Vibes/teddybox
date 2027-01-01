#include <stdio.h>
#include "charger_sound.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define MS 1000LL

static int64_t now = 5000 * MS, last;
static int n;

static void run(charger_sound_t *c, int ms, bool charger)
{
    for (int i = 0; i < ms / 20; i++)
    {
        now += 20 * MS;
        if (charger_sound_step(c, now, charger))
        {
            n++;
            last = now;
        }
    }
}

int main(void)
{
    /* switched on while on the charger, then taken off: silent */
    charger_sound_t c = {0};
    run(&c, 5000, true);
    run(&c, 5000, false);
    CHECK(n == 0);

    /* put on: after 1 s stable, once */
    int64_t on = now + 20 * MS;
    run(&c, 900, true);
    CHECK(n == 0);
    run(&c, 10000, true);
    CHECK(n == 1 && last - on == 1000 * MS);

    /* wobbling on the station: a short gap does not repeat it, nor does a
       short contact start it */
    run(&c, 500, false);
    run(&c, 3000, true);
    CHECK(n == 1);
    run(&c, 3000, false);
    run(&c, 500, true);
    run(&c, 3000, false);
    CHECK(n == 1);

    /* the next connect plays again */
    run(&c, 4000, true);
    CHECK(n == 2);

    printf("charger sound: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
