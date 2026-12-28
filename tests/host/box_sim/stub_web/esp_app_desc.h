#pragma once
#include "esp_ota_ops.h"
static inline const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t d = {.version = "v0.0.0-sim"};
    return &d;
}
