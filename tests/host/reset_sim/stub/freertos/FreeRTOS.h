#pragma once
/* the task runs at once and to its end: a power failure in it ends the process */
#include <stdint.h>
typedef int BaseType_t;
typedef int *SemaphoreHandle_t;
#define pdPASS 1
#define portMAX_DELAY 0xFFFFFFFFu
