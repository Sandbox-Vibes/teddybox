#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef uint32_t TickType_t;
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY 0xffffffff
#define pdTRUE 1
#define IRAM_ATTR
static inline void vTaskDelay(TickType_t t) { (void)t; }
typedef int BaseType_t;
#define pdFALSE 0
#define portYIELD_FROM_ISR(...) do {} while (0)
