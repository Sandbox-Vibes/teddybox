#pragma once
#include <stdbool.h>
#include <stdint.h>

/* When the box plays the original firmware's sound for a connected charger
 * (#112): once the charger was there for a second, not when the box is
 * switched on while on it. The sound itself: TONES_CHARGER in tones.c.
 * No ESP-IDF in here, tested on the PC (tests/host/test_charger_sound.c). */
#define CHARGER_SOUND_STABLE_US 1000000LL /* charger input unchanged this long */

typedef struct
{
    bool known;           /* state at the start taken over, without a sound */
    bool last, connected; /* last reading, debounced state */
    int64_t changed;
} charger_sound_t;

/* call often; true once when the sound is to start */
bool charger_sound_step(charger_sound_t *c, int64_t now_us, bool charger);
