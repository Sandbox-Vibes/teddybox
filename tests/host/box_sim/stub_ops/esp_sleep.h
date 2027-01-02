#pragma once
/* the real one brings these too */
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
typedef enum { ESP_SLEEP_WAKEUP_UNDEFINED, ESP_SLEEP_WAKEUP_EXT0, ESP_SLEEP_WAKEUP_EXT1, ESP_SLEEP_WAKEUP_TIMER } esp_sleep_wakeup_cause_t;
#include <stdint.h>
#ifndef BIT
#define BIT(n) (1u << (n))
#endif
uint32_t esp_sleep_get_wakeup_causes(void);
