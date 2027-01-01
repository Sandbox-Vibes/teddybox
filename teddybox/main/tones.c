#include "tones.h"
#include <stddef.h>

/* when the loop was held up this long, the rest is dropped: a tone long after
   its reason only confuses */
#define TONES_LATE_US 300000LL

#define SEQ(...) {(const tones_tone_t[]){__VA_ARGS__}, sizeof((const tones_tone_t[]){__VA_ARGS__}) / sizeof(tones_tone_t)}

static const struct
{
    const tones_tone_t *tones;
    int count;
} table[TONES_COUNT] = {
    [TONES_VOLUME_UP] = SEQ({0, 800, 20, 0}),
    [TONES_VOLUME_MAX] = SEQ({0, 1000, 20, 0}, {50, 1000, 20, 0}),
    [TONES_VOLUME_DOWN] = SEQ({0, 500, 20, 0}),
    [TONES_VOLUME_MIN] = SEQ({0, 300, 20, 0}, {50, 300, 20, 0}),
    [TONES_CHAPTER_NEXT] = SEQ({0, 587, 85, 0}, {155, 784, 85, 0}),
    [TONES_CHAPTER_PREV] = SEQ({0, 587, 85, 0}, {155, 440, 85, 0}),
    [TONES_WIND_FORWARD] = SEQ({0, 784, 100, TONES_SOFT}, {100, 831, 100, TONES_SOFT}, {100, 880, 100, TONES_SOFT}, {100, 932, 100, TONES_SOFT}),
    [TONES_WIND_BACK] = SEQ({0, 932, 100, TONES_SOFT}, {100, 880, 100, TONES_SOFT}, {100, 831, 100, TONES_SOFT}, {100, 784, 100, TONES_SOFT}),
    [TONES_CHARGER] = SEQ({0, 587, 95, 0}, {100, 880, 1470, TONES_FADE}),
    [TONES_DOWNLOADED] = SEQ({0, 659, 40, 0}, {150, 523, 1050, TONES_FADE}),
    [TONES_CONFIRM] = SEQ({0, 880, 70, 0}, {180, 440, 1200, TONES_FADE}),
    /* the first notes of Brahms' lullaby, so that it explains itself */
    [TONES_SLEEP_ON] = SEQ({0, 659, 150, 0}, {200, 659, 150, 0}, {200, 784, 900, TONES_FADE}),
    [TONES_SLEEP_OFF] = SEQ({0, 784, 90, 0}, {120, 784, 90, 0}, {120, 523, 200, 0}),
};

void tones_start(tones_t *t, tones_id_t id, int64_t now_us)
{
    if ((unsigned)id >= TONES_COUNT)
    {
        return;
    }
    t->tone = table[id].tones;
    t->left = table[id].count;
    t->started = false;
    t->since_us = now_us;
}

tones_action_t tones_step(tones_t *t, int64_t now_us)
{
    if (!t->tone)
    {
        return TONES_ACT_NONE;
    }
    if (t->started && t->left > 1)
    {
        /* the next one's time counts from the start of this one */
        t->tone++;
        t->left--;
        t->started = false;
    }
    int64_t us = now_us - t->since_us;
    if (!t->started)
    {
        int64_t late = us - t->tone->wait_ms * 1000LL;
        if (late < 0)
        {
            return TONES_ACT_NONE;
        }
        if (late > TONES_LATE_US)
        {
            t->tone = NULL;
            return TONES_ACT_NONE;
        }
        t->started = true;
        t->since_us = now_us;
        return TONES_ACT_START;
    }
    /* the last tone; the generator ends it by itself */
    if (!(t->tone->flags & TONES_FADE) || us >= t->tone->ms * 1000LL)
    {
        t->tone = NULL;
        return TONES_ACT_NONE;
    }
    t->fade_ms = (uint32_t)(us / 1000);
    return TONES_ACT_FADE;
}

uint32_t tones_length_ms(tones_id_t id)
{
    if ((unsigned)id >= TONES_COUNT)
    {
        return 0;
    }
    uint32_t ms = 0;
    for (int i = 0; i < table[id].count; i++)
    {
        ms += table[id].tones[i].wait_ms;
    }
    return ms + table[id].tones[table[id].count - 1].ms;
}

static int request = -1;
/* on its own: it comes at any time and must not replace the answer to a gesture */
static int downloaded;

void tones_request(tones_id_t id)
{
    if (id == TONES_DOWNLOADED)
    {
        __atomic_store_n(&downloaded, 1, __ATOMIC_SEQ_CST);
        return;
    }
    __atomic_store_n(&request, (int)id, __ATOMIC_SEQ_CST);
}

int tones_take(bool busy)
{
    int id = __atomic_exchange_n(&request, -1, __ATOMIC_SEQ_CST);
    if (id < 0 && !busy && __atomic_exchange_n(&downloaded, 0, __ATOMIC_SEQ_CST))
    {
        id = TONES_DOWNLOADED;
    }
    return id;
}
