/*
 * TEST BUILD ONLY (#112): variants of the original "pling pling" when the
 * charger is connected, one variant per connect, in turn. Not for a release.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "dac3100.h"
#include "playback.h"
#include "charger_pling.h"

static const char *TAG = "Pling";

typedef struct
{
    const char *name;
    uint16_t f1, f2; /* Hz */
    uint16_t ms;     /* per tone */
    uint16_t gap_ms;
    uint8_t steps;   /* 1: constant; >1: fades in steps of 6 dB */
} pling_t;

static const pling_t variants[] = {
    {"1000->800 Hz, 200 ms, gap 60 ms", 1000, 800, 200, 60, 1},
    {"1000->800 Hz, 150 ms, gap 60 ms", 1000, 800, 150, 60, 1},
    {"1000->800 Hz, 250 ms, gap 60 ms", 1000, 800, 250, 60, 1},
    {"1000->800 Hz, 200 ms, gap 150 ms", 1000, 800, 200, 150, 1},
};
#define N_VARIANTS (sizeof(variants) / sizeof(variants[0]))

static volatile bool busy;

static void tone(uint16_t f, uint16_t ms, uint8_t steps)
{
    uint16_t step_ms = ms / steps;
    for (uint8_t i = 0; i < steps; i++)
    {
        dac3100_tone(f, step_ms, (uint8_t)(i * 6));
        vTaskDelay(pdMS_TO_TICKS(step_ms));
    }
}

static void pling_task(void *arg)
{
    const pling_t *v = arg;
    dac3100_set_mute(false);
    tone(v->f1, v->ms, v->steps);
    vTaskDelay(pdMS_TO_TICKS(v->gap_ms));
    tone(v->f2, v->ms, v->steps);
    vTaskDelay(pdMS_TO_TICKS(100));
    dac3100_set_mute(!pb_is_playing());
    busy = false;
    vTaskDelete(NULL);
}

void charger_pling(void)
{
    static unsigned next;
    if (busy)
    {
        return;
    }
    const pling_t *v = &variants[next % N_VARIANTS];
    ESP_LOGW(TAG, "Variant %u of %u: %s", (unsigned)(next % N_VARIANTS) + 1, (unsigned)N_VARIANTS, v->name);
    next++;
    busy = true;
    if (xTaskCreate(pling_task, "pling", 2560, (void *)v, 5, NULL) != pdPASS)
    {
        busy = false;
    }
}
