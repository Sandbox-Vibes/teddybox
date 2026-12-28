#pragma once
#include <stddef.h>
#include "../../lock_sim/stub/nvs.h"
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *v, size_t *n);
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *v, size_t n);
