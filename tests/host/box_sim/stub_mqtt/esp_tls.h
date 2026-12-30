#pragma once
#include_next "esp_tls.h"
typedef int esp_tls_proto_ver_t, esp_tls_addr_family_t;
typedef struct psk_key_hint psk_hint_key_t;
#include "esp_transport.h"
#define esp_tls_get_and_clear_last_error(h, code, flags) ((void)(h), (void)(code), (void)(flags), ESP_FAIL)
