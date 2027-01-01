#pragma once
#define vTaskDelay(t) ((void)(t))
#define vTaskDelete(t) ((void)(t))
#define uxTaskGetStackHighWaterMark(t) 0
#define xTaskCreate(fn, name, stack, arg, prio, out) ((fn)(arg), pdPASS)
