#pragma once
#include <stdint.h>
#include <stdbool.h>
/* the IRQ line only fills this queue, nobody waits for it */
typedef void *QueueHandle_t;
#define xQueueCreate(n, size) ((QueueHandle_t)1)
#define xQueueReceive(q, d, wait) ((void)(d), 0)
#define xQueueSendFromISR(q, d, w) ((void)(d))
int64_t esp_timer_get_time(void);
