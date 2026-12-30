#pragma once
#include "esp_err.h"
typedef struct { char version[32], project_name[32]; } esp_app_desc_t;
typedef struct { char label[17]; } esp_partition_t;
typedef int esp_ota_handle_t;
static inline const esp_partition_t *esp_ota_get_running_partition(void) { return NULL; }
static inline esp_err_t esp_ota_get_partition_description(const esp_partition_t *p, esp_app_desc_t *d) { (void)p, *d = (esp_app_desc_t){.version = "v0.0.0-sim"}; return ESP_OK; }
