#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef struct { struct { uint32_t addr; } ip; } esp_netif_ip_info_t;
typedef struct esp_netif esp_netif_t;
#define esp_netif_get_handle_from_ifkey(k) ((esp_netif_t *)1)
#define esp_netif_get_ip_info(n, i) ((void)(n), (i)->ip.addr = 0x0100007F, ESP_OK)
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(a) (int)((a)->addr & 255), (int)((a)->addr >> 8 & 255), (int)((a)->addr >> 16 & 255), (int)((a)->addr >> 24)
