/* The tones against those of the original firmware: order, pitch,
   length and the time from start to start. */
#include <stdio.h>
#include <string.h>
#include "tones.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

typedef struct { int at, hz, ms, soft, fade; } want_t;
static const struct { tones_id_t id; int n; want_t t[4]; } orig[] = {
    {TONES_VOLUME_UP, 1, {{0, 800, 20, 0, 0}}},
    {TONES_VOLUME_MAX, 2, {{0, 1000, 20, 0, 0}, {50, 1000, 20, 0, 0}}},
    {TONES_VOLUME_DOWN, 1, {{0, 500, 20, 0, 0}}},
    {TONES_VOLUME_MIN, 2, {{0, 300, 20, 0, 0}, {50, 300, 20, 0, 0}}},
    {TONES_CHAPTER_PREV, 2, {{0, 587, 85, 0, 0}, {155, 440, 85, 0, 0}}},
    {TONES_CHAPTER_NEXT, 2, {{0, 587, 85, 0, 0}, {155, 784, 85, 0, 0}}},
    {TONES_WIND_BACK, 4, {{0, 932, 100, 1, 0}, {100, 880, 100, 1, 0}, {200, 831, 100, 1, 0}, {300, 784, 100, 1, 0}}},
    {TONES_WIND_FORWARD, 4, {{0, 784, 100, 1, 0}, {100, 831, 100, 1, 0}, {200, 880, 100, 1, 0}, {300, 932, 100, 1, 0}}},
    {TONES_CHARGER, 2, {{0, 587, 95, 0, 0}, {100, 880, 1470, 0, 1}}},
    {TONES_DOWNLOADED, 2, {{0, 659, 40, 0, 0}, {150, 523, 1050, 0, 1}}},
    {TONES_CONFIRM, 2, {{0, 880, 70, 0, 0}, {180, 440, 1200, 0, 1}}},
    /* TeddyBox's own */
    {TONES_SLEEP_ON, 3, {{0, 659, 150, 0, 0}, {200, 659, 150, 0, 0}, {400, 784, 900, 0, 1}}},
    {TONES_SLEEP_OFF, 3, {{0, 784, 90, 0, 0}, {120, 784, 90, 0, 0}, {240, 523, 200, 0, 0}}},
};

int main(void)
{
    const int64_t t0 = 7000000;
    tones_t t = {0};
    CHECK(!tones_active(&t) && tones_step(&t, t0) == TONES_ACT_NONE);

    for (unsigned k = 0; k < sizeof(orig) / sizeof(orig[0]); k++)
    {
        int n = 0;
        uint32_t fade = 0;
        tones_start(&t, orig[k].id, t0);
        int ms = 0;
        for (; ms < 5000 && tones_active(&t); ms += 5)
        {
            tones_action_t a = tones_step(&t, t0 + ms * 1000LL);
            if (a == TONES_ACT_START)
            {
                const want_t *w = &orig[k].t[n];
                CHECK(n < orig[k].n && ms == w->at && t.tone->hz == w->hz && t.tone->ms == w->ms);
                CHECK(!(t.tone->flags & TONES_SOFT) == !w->soft && !(t.tone->flags & TONES_FADE) == !w->fade);
                n++;
            }
            else if (a == TONES_ACT_FADE)
            {
                CHECK(n == orig[k].n && orig[k].t[n - 1].fade && t.fade_ms > fade && t.fade_ms < t.tone->ms);
                fade = t.fade_ms;
            }
        }
        const want_t *l = &orig[k].t[orig[k].n - 1];
        CHECK(n == orig[k].n && !tones_active(&t) && tones_length_ms(orig[k].id) == (uint32_t)(l->at + l->ms));
        CHECK(!l->fade || fade >= (uint32_t)l->ms - 5);
    }

    /* every id has tones, and none is longer than two seconds */
    for (int id = 0; id < TONES_COUNT; id++)
        CHECK(tones_length_ms(id) > 0 && tones_length_ms(id) < 2000);

    /* a new one replaces what still plays */
    tones_start(&t, TONES_CHARGER, t0);
    CHECK(tones_step(&t, t0) == TONES_ACT_START);
    tones_start(&t, TONES_VOLUME_UP, t0 + 20000);
    CHECK(tones_step(&t, t0 + 20000) == TONES_ACT_START && t.tone->hz == 800);
    CHECK(tones_step(&t, t0 + 30000) == TONES_ACT_NONE && !tones_active(&t));

    /* the loop was held up: a little late still plays, much later not */
    tones_start(&t, TONES_CHAPTER_NEXT, t0);
    CHECK(tones_step(&t, t0) == TONES_ACT_START);
    CHECK(tones_step(&t, t0 + 400000) == TONES_ACT_START && t.tone->hz == 784);
    tones_start(&t, TONES_CHAPTER_NEXT, t0);
    CHECK(tones_step(&t, t0) == TONES_ACT_START);
    CHECK(tones_step(&t, t0 + 3000000) == TONES_ACT_NONE && !tones_active(&t));

    /* requests of other tasks: the last one, once; nonsense plays nothing */
    CHECK(tones_take(false) == -1);
    tones_request(TONES_WIND_BACK);
    tones_request(TONES_CHAPTER_PREV);
    CHECK(tones_take(false) == TONES_CHAPTER_PREV && tones_take(false) == -1);
    /* a download that ends at the same moment does not replace the answer to
       a gesture, it comes after it */
    tones_request(TONES_CHAPTER_NEXT);
    tones_request(TONES_DOWNLOADED);
    CHECK(tones_take(false) == TONES_CHAPTER_NEXT);
    CHECK(tones_take(true) == -1);
    CHECK(tones_take(false) == TONES_DOWNLOADED && tones_take(false) == -1);
    tones_start(&t, TONES_COUNT, t0);
    CHECK(!tones_active(&t) && tones_length_ms(TONES_COUNT) == 0);

    printf("tones: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
