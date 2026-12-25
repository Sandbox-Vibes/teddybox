#pragma once
/*
 * The I2C bus of the box: DAC3100, LIS3DH and the board check share it.
 * Register access only, on ESP-IDF's I2C master driver.
 */
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* once at the start, before other tasks use the bus; again: no effect */
esp_err_t tb_i2c_init(int sda, int scl);

/* From any task, addr: 7 bit. ESP_FAIL when the part does not answer. */
esp_err_t tb_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val);
esp_err_t tb_i2c_read(uint8_t addr, uint8_t reg, uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
