#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The original firmware's sound when the charger is connected (#112), read
 * from the disassembly, see docs/original-firmware.md: two tones of the DAC's
 * beep generator, the second one fades out. No ESP-IDF in here, tested on
 * the PC (tests/host/test_charger_sound.c). */
#define CHARGER_SOUND_STABLE_US 1000000LL /* charger input unchanged this long */
#define CHARGER_SOUND_F1_HZ 587
#define CHARGER_SOUND_T1_MS 95
#define CHARGER_SOUND_START2_MS 100 /* second tone, from the start of the first */
#define CHARGER_SOUND_F2_HZ 880
#define CHARGER_SOUND_T2_MS 1470
#define CHARGER_SOUND_TOTAL_MS (CHARGER_SOUND_START2_MS + CHARGER_SOUND_T2_MS)

typedef enum
{
    CHARGER_SOUND_NONE,
    CHARGER_SOUND_TONE1, /* start the first tone */
    CHARGER_SOUND_TONE2, /* start the second tone */
    CHARGER_SOUND_FADE,  /* second tone runs: set its level for fade_ms */
} charger_sound_action_t;

typedef struct
{
    bool known;           /* state at the start taken over, without a sound */
    bool last, connected; /* last reading, debounced state */
    int64_t changed;
    int64_t start;        /* of the first tone, 0 = not playing */
    bool second;
    uint32_t fade_ms;     /* time since the start of the second tone */
} charger_sound_t;

/* call often (every 20 ms while charger_sound_active) */
charger_sound_action_t charger_sound_step(charger_sound_t *c, int64_t now_us, bool charger);
static inline bool charger_sound_active(const charger_sound_t *c) { return c->start != 0; }
/* another beep took over the generator */
static inline void charger_sound_stop(charger_sound_t *c) { c->start = 0; }
