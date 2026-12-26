#pragma once
#include "freertos/FreeRTOS.h"
#define xQueueCreate(len, size) sim_queue_new(len, size, 0)
#define xQueueSend(q, item, t) sim_queue_put(q, item, t)
#define xQueueReceive(q, item, t) sim_queue_get(q, item, t, true)
#define xQueuePeek(q, item, t) sim_queue_get(q, item, t, false)
#define xQueueReset(q) sim_queue_reset(q)
