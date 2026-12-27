#pragma once
#include "esp_err.h"
#include_next "esp_wifi.h"
typedef struct { int rssi; } wifi_ap_record_t;
#define esp_wifi_sta_get_ap_info(a) ((a)->rssi = -60, ESP_OK)
