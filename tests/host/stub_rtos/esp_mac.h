#pragma once
#include <string.h>
#include "esp_err.h"
#define ESP_MAC_WIFI_STA 0
static inline esp_err_t esp_read_mac(unsigned char *mac, int type)
{
    (void)type;
    memcpy(mac, "\xA1\xB2\xC3\xD4\x3A\x7F", 6);
    return ESP_OK;
}
