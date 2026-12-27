#pragma once
#include "esp_err.h"
#include "driver/gpio.h"
typedef int i2c_port_t;
#define I2C_NUM_0 0
#define I2C_MODE_MASTER 1
#ifndef GPIO_PULLUP_ENABLE
#define GPIO_PULLUP_ENABLE 1
#endif
typedef struct { int mode, sda_io_num, scl_io_num, sda_pullup_en, scl_pullup_en; struct { uint32_t clk_speed; } master; } i2c_config_t;
static inline esp_err_t get_i2c_pins(i2c_port_t port, i2c_config_t *cfg) { (void)port, (void)cfg; return ESP_OK; }
