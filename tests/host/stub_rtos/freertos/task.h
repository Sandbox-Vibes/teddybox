#pragma once
#include <unistd.h>
#include "freertos/FreeRTOS.h"
static inline void vTaskDelay(TickType_t t)
{
    usleep(t * 1000);
}
