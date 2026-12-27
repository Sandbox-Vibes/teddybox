#pragma once
/* the little of ESP-ADF that the box's code still uses */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
typedef struct { int unused; } audio_hal_codec_config_t;
typedef struct { int unused; } audio_hal_codec_i2s_iface_t;
typedef enum { AUDIO_HAL_CODEC_MODE_DECODE = 2 } audio_hal_codec_mode_t;
typedef enum { AUDIO_HAL_CTRL_STOP, AUDIO_HAL_CTRL_START } audio_hal_ctrl_t;
typedef struct
{
    esp_err_t (*audio_codec_initialize)(audio_hal_codec_config_t *);
    esp_err_t (*audio_codec_deinitialize)(void);
    esp_err_t (*audio_codec_ctrl)(audio_hal_codec_mode_t, audio_hal_ctrl_t);
    esp_err_t (*audio_codec_config_iface)(audio_hal_codec_mode_t, audio_hal_codec_i2s_iface_t *);
    esp_err_t (*audio_codec_set_mute)(bool);
    esp_err_t (*audio_codec_set_volume)(int);
    esp_err_t (*audio_codec_get_volume)(int *);
} audio_hal_func_t;
typedef const audio_hal_func_t *audio_hal_handle_t;
static inline esp_err_t audio_hal_ctrl_codec(audio_hal_handle_t h, audio_hal_codec_mode_t m, audio_hal_ctrl_t c) { return h->audio_codec_ctrl(m, c); }
static inline esp_err_t audio_hal_set_volume(audio_hal_handle_t h, int v) { return h->audio_codec_set_volume(v); }
