#pragma once
#include "esp_err.h"
typedef struct { int mck_io_num, bck_io_num, ws_io_num, data_out_num, data_in_num; } board_i2s_pin_t;
static inline esp_err_t get_i2s_pins(int port, board_i2s_pin_t *p) { (void)port, (void)p; return ESP_OK; }
