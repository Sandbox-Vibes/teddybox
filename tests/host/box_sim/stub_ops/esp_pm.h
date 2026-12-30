#pragma once
#include <stdbool.h>
typedef struct { int max_freq_mhz, min_freq_mhz; bool light_sleep_enable; } esp_pm_config_t;
#define esp_pm_configure(c) ((void)(c), ESP_OK)
