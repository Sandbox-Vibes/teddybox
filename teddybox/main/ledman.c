#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include <string.h>

#include "led.h"
#include "ledman.h"

static const char *TAG = "LEDMan";
static QueueHandle_t ledman_queue;

const State states[] = {
    {.name = "fade in",
     .seq = (const SequenceCommand[]){
         SET_COLOR(100, 100, 100),
         FADE(0, 0, 100, 300, 10),
         FADE(100, 0, 100, 300, 10),
         FADE(0, 100, 0, 800, 10),
         END()}},

    {.name = "on", .seq = (const SequenceCommand[]){SET_COLOR(0, 100, 0), END()}},
    {.name = "off", .seq = (const SequenceCommand[]){SET_COLOR(0, 0, 0), END()}},
    {.name = "fade off", .seq = (const SequenceCommand[]){FADE(0, 0, 0, 500, 10), END()}},

    {.name = "red", .seq = (const SequenceCommand[]){SET_COLOR(100, 0, 0), END()}},
    {.name = "green", .seq = (const SequenceCommand[]){SET_COLOR(0, 100, 0), END()}},
    {.name = "blue", .seq = (const SequenceCommand[]){SET_COLOR(0, 0, 100), END()}},
    {.name = "white", .seq = (const SequenceCommand[]){SET_COLOR(100, 100, 100), END()}},

    {.name = "fade green", .seq = (const SequenceCommand[]){FADE(0, 100, 0, 200, 10), END()}},

    {.name = "rose", .seq = (const SequenceCommand[]){SET_COLOR(100, 40, 40), END()}},

    {.name = "fadeblink red", .seq = (const SequenceCommand[]){SET_COLOR(100, 0, 0), DELAY(500), SET_COLOR(0, 0, 0), DELAY(500), LOOP()}},
    {.name = "fadeblink green", .seq = (const SequenceCommand[]){SET_COLOR(0, 100, 0), DELAY(500), SET_COLOR(0, 0, 0), DELAY(500), LOOP()}},
    {.name = "fadeblink blue", .seq = (const SequenceCommand[]){SET_COLOR(0, 0, 100), DELAY(500), SET_COLOR(0, 0, 0), DELAY(500), LOOP()}},

    {.name = "fadeblink blue-green", .seq = (const SequenceCommand[]){FADE(0, 0, 100, 200, 10), FADE(0, 100, 0, 200, 10), LOOP()}},
    {.name = "fadeblink blue-red", .seq = (const SequenceCommand[]){FADE(0, 0, 100, 200, 10), FADE(100, 0, 0, 200, 10), LOOP()}},

    {.name = "fadeblink blue-red slow", .seq = (const SequenceCommand[]){FADE(0, 0, 100, 800, 10), FADE(100, 0, 0, 800, 10), LOOP()}},
    {.name = "fadeblink blue-green slow", .seq = (const SequenceCommand[]){FADE(0, 0, 100, 1000, 10), FADE(0, 100, 0, 1000, 10), LOOP()}},

    /* as the original firmware: orange = battery low (steady) or an error
       (blinking), red = WiFi problem */
    {.name = "orange", .seq = (const SequenceCommand[]){FADE(100, 30, 0, 300, 10), END()}},
    {.name = "blink orange", .seq = (const SequenceCommand[]){SET_COLOR(100, 30, 0), DELAY(250), SET_COLOR(0, 0, 0), DELAY(250), LOOP()}},
    {.name = "fadeblink blue-orange", .seq = (const SequenceCommand[]){FADE(0, 0, 100, 200, 10), FADE(100, 30, 0, 200, 10), LOOP()}},
    {.name = "fadeblink blue-orange slow", .seq = (const SequenceCommand[]){FADE(0, 0, 100, 1000, 10), FADE(100, 30, 0, 1000, 10), LOOP()}},
    {.name = "pulse red", .seq = (const SequenceCommand[]){FADE(100, 0, 0, 1500, 10), FADE(10, 0, 0, 1500, 10), LOOP()}},
};

typedef struct
{
    const char *requestedState;
    const char *actualState;
} StateMapping;

/* what a requested state looks like depending on the box (ledman.h) */
static const StateMapping *stateMappings[LED_SYSTEM_COUNT] = {
    [LED_SYSTEM_NORMAL] = (const StateMapping[]){
        {"off", "off"},
        {"poweroff", "fade off"},
        {"idle", "fade green"},
        {"checking", "fadeblink blue-green"},
        {"playing", "green"},
        {"playing download", "fadeblink blue-green slow"},
        {"failed", "blink orange"},
        {NULL, NULL}},
    /* no WiFi for a while: idle pulses red; what plays stays green */
    [LED_SYSTEM_OFFLINE] = (const StateMapping[]){
        {"off", "off"},
        {"poweroff", "fade off"},
        {"idle", "pulse red"},
        {"checking", "fadeblink blue-green"},
        {"playing", "green"},
        {"playing download", "fadeblink blue-green slow"},
        {"failed", "blink orange"},
        {NULL, NULL}},
    /* battery low: orange instead of green */
    [LED_SYSTEM_LOWBATT] = (const StateMapping[]){
        {"off", "off"},
        {"poweroff", "fade off"},
        {"idle", "orange"},
        {"checking", "fadeblink blue-orange"},
        {"playing", "orange"},
        {"playing download", "fadeblink blue-orange slow"},
        {"failed", "blink orange"},
        {NULL, NULL}},
    /* battery empty: red during the announcement, until the box is off */
    [LED_SYSTEM_EMPTY] = (const StateMapping[]){
        {"off", "off"},
        {"poweroff", "fade off"},
        {"idle", "red"},
        {"checking", "red"},
        {"playing", "red"},
        {"playing download", "red"},
        {"failed", "red"},
        {NULL, NULL}}};

static volatile led_system_t current_system_state = LED_SYSTEM_NORMAL;
/* the last requested state (string literals), shown again when the system state changes */
static const char *volatile last_requested;

static bool ledman_sleep(uint32_t delay)
{
    const char *peek_state;
    if (xQueuePeek(ledman_queue, &peek_state, delay / portTICK_PERIOD_MS))
    {
        return true;
    }

    return false;
}

static void ledman_execute(const SequenceCommand *sequence)
{
    static float current_r = 0;
    static float current_g = 0;
    static float current_b = 0;

    int pos = 0;
    while (1)
    {
        SequenceCommand cmd = sequence[pos];
        pos++;

        switch (cmd.type)
        {
        case COMMAND_LOOP:
        {
            pos = 0;
            continue;
        }

        case COMMAND_END:
        {
            return;
        }

        case COMMAND_SET_COLOR:
        {
            current_r = cmd.color.r;
            current_g = cmd.color.g;
            current_b = cmd.color.b;
            led_set_rgb(current_r, current_g, current_b);
            break;
        }

        case COMMAND_DELAY:
        {
            if (ledman_sleep(cmd.delay.ms))
            {
                return;
            }
            break;
        }

        case COMMAND_FADE:
        {
            float target_r = cmd.fade.r;
            float target_g = cmd.fade.g;
            float target_b = cmd.fade.b;
            uint32_t duration = cmd.fade.duration;
            uint32_t step_duration = cmd.fade.step;
            uint32_t steps_per_transition = duration / step_duration;

            for (uint32_t i = 0; i <= steps_per_transition; i++)
            {
                float r = current_r + (target_r - current_r) * i / steps_per_transition;
                float g = current_g + (target_g - current_g) * i / steps_per_transition;
                float b = current_b + (target_b - current_b) * i / steps_per_transition;
                led_set_rgb(r, g, b);
                if (ledman_sleep(step_duration))
                {
                    return;
                }
            }

            current_r = target_r;
            current_g = target_g;
            current_b = target_b;
            break;
        }
        }
    }
}

void ledman_change(const char *requestedState)
{
    last_requested = requestedState;
    const char *actualState = requestedState;
    const StateMapping *currentMappings = stateMappings[current_system_state];

    for (int i = 0; currentMappings[i].requestedState != NULL; ++i)
    {
        if (strcmp(requestedState, currentMappings[i].requestedState) == 0)
        {
            actualState = currentMappings[i].actualState;
            break;
        }
    }

    xQueueSend(ledman_queue, &actualState, portMAX_DELAY);
}

void ledman_set_system(led_system_t sys)
{
    if (sys == current_system_state || sys >= LED_SYSTEM_COUNT)
    {
        return;
    }
    ESP_LOGI(TAG, "LED: %s",
             sys == LED_SYSTEM_EMPTY     ? "battery empty"
             : sys == LED_SYSTEM_LOWBATT ? "battery low"
             : sys == LED_SYSTEM_OFFLINE ? "no WiFi"
                                         : "normal");
    current_system_state = sys;
    if (last_requested && ledman_queue)
    {
        ledman_change(last_requested);
    }
}

void ledman_task(void *arg)
{
    const char *current_state;

    while (1)
    {
        if (xQueueReceive(ledman_queue, &current_state, portMAX_DELAY))
        {
            for (size_t i = 0; i < sizeof(states) / sizeof(State); ++i)
            {
                if (strcmp(current_state, states[i].name) == 0)
                {
                    ledman_execute(states[i].seq);
                    break;
                }
            }
        }
    }
}

void ledman_init()
{
    esp_log_level_set(TAG, ESP_LOG_INFO);

    ledman_queue = xQueueCreate(10, sizeof(char *));
    xTaskCreate(ledman_task, "ledman_task", 2048, NULL, 5, NULL);

    ledman_change("fade in");
}
