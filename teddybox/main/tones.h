#pragma once
/*
 * The short tones of the DAC's beep generator (not the system sounds, those
 * are files): what the original firmware plays for the ears, chapters,
 * winding, the charger and a finished download, read from its disassembly
 * (docs/original-firmware.md, #112, #214). The main loop plays them, other
 * tasks ask with tones_request(). No ESP-IDF in here, tested on the PC
 * (tests/host/test_tones.c).
 */
#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    TONES_VOLUME_UP,
    TONES_VOLUME_MAX, /* the ear cannot go further */
    TONES_VOLUME_DOWN,
    TONES_VOLUME_MIN,
    TONES_CHAPTER_NEXT,
    TONES_CHAPTER_PREV,
    TONES_WIND_FORWARD, /* once per step */
    TONES_WIND_BACK,
    TONES_CHARGER,
    TONES_DOWNLOADED, /* the figure that plays is on the card completely */
    TONES_CONFIRM,    /* a long gesture was accepted: restart, other firmware */
    /* TeddyBox only */
    TONES_SLEEP_ON,
    TONES_SLEEP_OFF,
    TONES_COUNT
} tones_id_t;

#define TONES_SOFT 1 /* three volume steps lower */
#define TONES_FADE 2 /* fades out over its length */

typedef struct
{
    uint16_t wait_ms; /* from the start of the tone before */
    uint16_t hz;
    uint16_t ms;
    uint8_t flags;
} tones_tone_t;

typedef struct
{
    const tones_tone_t *tone; /* the one that plays or comes next, NULL = nothing to do */
    int left;                 /* tones from there on */
    bool started;
    int64_t since_us;         /* start of the tone before, or of this one once started */
    uint32_t fade_ms;         /* for TONES_ACT_FADE: time since its start */
} tones_t;

typedef enum
{
    TONES_ACT_NONE,
    TONES_ACT_START, /* start t->tone */
    TONES_ACT_FADE,  /* t->tone runs: set its level for fade_ms */
} tones_action_t;

/* replaces what still plays */
void tones_start(tones_t *t, tones_id_t id, int64_t now_us);
/* call every 10 ms while tones_active() */
tones_action_t tones_step(tones_t *t, int64_t now_us);
static inline bool tones_active(const tones_t *t) { return t->tone != 0; }
/* from the first start to the end of the last tone */
uint32_t tones_length_ms(tones_id_t id);

/* from any task; the last request counts, TONES_DOWNLOADED waits for the others */
void tones_request(tones_id_t id);
/* for the main loop: the id, or -1; busy: another tone still plays */
int tones_take(bool busy);
