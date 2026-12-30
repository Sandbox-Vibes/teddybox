#pragma once
#include <stdint.h>
#include "driver/i2c.h"
typedef void *i2c_bus_handle_t;
i2c_bus_handle_t i2c_bus_create(i2c_port_t port, i2c_config_t *cfg);
esp_err_t i2c_bus_write_bytes(i2c_bus_handle_t bus, int addr, uint8_t *reg, int reg_len, uint8_t *data, int len);
esp_err_t i2c_bus_read_bytes(i2c_bus_handle_t bus, int addr, uint8_t *reg, int reg_len, uint8_t *out, int len);
