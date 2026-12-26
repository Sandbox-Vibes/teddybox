#pragma once
#include "esp_err.h"
typedef struct { char version[32], project_name[32]; } esp_app_desc_t;
typedef struct { int dummy; } esp_partition_t;
#define esp_ota_get_running_partition() NULL
#define esp_ota_get_partition_description(p, d) ((void)(p), (void)(d), ESP_OK)
