#pragma once
/* what pb_pipe_own.c uses of ESP-IDF's I2S driver */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define esp_err_to_name(e) ((void)(e), "error")
typedef struct { int id, role, dma_desc_num, dma_frame_num; bool auto_clear; } i2s_chan_config_t;
typedef struct { int clk_cfg, slot_cfg; struct { int mclk, bclk, ws, dout, din; } gpio_cfg; } i2s_std_config_t;
typedef struct { size_t size; } i2s_event_data_t;
typedef void *i2s_chan_handle_t;
typedef struct { bool (*on_sent)(i2s_chan_handle_t, i2s_event_data_t *, void *); } i2s_event_callbacks_t;
#define GPIO_NUM_10 10
#define GPIO_NUM_11 11
#define GPIO_NUM_12 12
#define I2S_NUM_0 0
#define I2S_ROLE_MASTER 0
#define I2S_GPIO_UNUSED (-1)
#define I2S_DATA_BIT_WIDTH_16BIT 16
#define I2S_SLOT_MODE_STEREO 2
#define I2S_CHANNEL_DEFAULT_CONFIG(i, r) {.id = (i), .role = (r)}
#define I2S_STD_CLK_DEFAULT_CONFIG(rate) (rate)
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(b, m) (m)
esp_err_t i2s_new_channel(const i2s_chan_config_t *c, i2s_chan_handle_t *tx, i2s_chan_handle_t *rx);
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t *c);
esp_err_t i2s_channel_register_event_callback(i2s_chan_handle_t h, const i2s_event_callbacks_t *c, void *ctx);
esp_err_t i2s_channel_enable(i2s_chan_handle_t h);
esp_err_t i2s_channel_write(i2s_chan_handle_t h, const void *src, size_t size, size_t *written, uint32_t ms);
