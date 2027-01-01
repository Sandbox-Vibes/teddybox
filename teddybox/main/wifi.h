
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"


void wifi_init(void);
/* stored networks, newest first (setup mode connects to the home network with them) */
#include "esp_wifi_types.h"
int wifi_stored_networks(wifi_config_t *out, int max);
void wifi_save_nvs(void);
void wifi_load_nvs(void);
bool wifi_is_connected(void);
/* counts the connections: another value = maybe another network */
uint32_t wifi_generation(void);
/* stores a network in the original firmware's format (NVS TB_WIFI), tried first on next boot */
esp_err_t wifi_store_credentials(const char *ssid, const char *password);
/* SSID of the most recently stored network, "" if none */
void wifi_get_last_ssid(char *ssid, size_t size);
