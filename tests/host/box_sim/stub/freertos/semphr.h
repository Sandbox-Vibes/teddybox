#pragma once
#include "freertos/FreeRTOS.h"
#define xSemaphoreCreateBinary() sim_queue_new(1, 0, 0)
#define xSemaphoreCreateMutex() sim_queue_new(1, 0, 1)
#define xSemaphoreCreateBinaryStatic(b) sim_queue_init(b, 1, 0, 0)
#define xSemaphoreCreateMutexStatic(b) sim_queue_init(b, 1, 0, 1)
#define vSemaphoreDelete(s) sim_queue_delete(s)
#define xSemaphoreGive(s) sim_queue_put(s, NULL, 0)
#define xSemaphoreTake(s, t) sim_queue_get(s, NULL, t, true)
#define uxSemaphoreGetCount(s) sim_queue_count(s)
