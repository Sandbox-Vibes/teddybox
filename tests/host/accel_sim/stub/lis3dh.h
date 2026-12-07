#pragma once
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
typedef struct lis3dh_s *lis3dh_t;
struct lis3dh_s { esp_err_t (*fetch)(lis3dh_t, float *); };
esp_err_t lis3dh_get_reg(lis3dh_t, uint8_t, uint8_t *);
esp_err_t lis3dh_setup_click(lis3dh_t, int);
esp_err_t lis3dh_read_burst(lis3dh_t, uint8_t, uint8_t *, int);
