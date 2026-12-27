#pragma once
#include <string.h>
#define ESP_MAC_WIFI_STA 0
#define esp_read_mac(mac, type) memcpy(mac, "\x02\0\0\0\0\1", 6)
