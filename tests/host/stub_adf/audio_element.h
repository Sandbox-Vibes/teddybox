#pragma once
/* just enough of ESP-ADF's audio element for tb_opus_dec.c */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
typedef struct audio_element *audio_element_handle_t;
typedef int audio_element_err_t;
typedef enum
{
    AEL_STATE_INIT,
    AEL_STATE_PAUSED
} audio_element_state_t;
typedef struct
{
    esp_err_t (*open)(audio_element_handle_t);
    audio_element_err_t (*process)(audio_element_handle_t, char *, int);
    esp_err_t (*close)(audio_element_handle_t);
    esp_err_t (*destroy)(audio_element_handle_t);
    int buffer_len, task_stack, task_prio, task_core, out_rb_size;
    bool stack_in_ext;
    const char *tag;
} audio_element_cfg_t;
#define DEFAULT_AUDIO_ELEMENT_CONFIG() {0}
audio_element_handle_t audio_element_init(audio_element_cfg_t *cfg);
esp_err_t audio_element_setdata(audio_element_handle_t el, void *data);
void *audio_element_getdata(audio_element_handle_t el);
audio_element_state_t audio_element_get_state(audio_element_handle_t el);
esp_err_t audio_element_set_byte_pos(audio_element_handle_t el, int64_t pos);
esp_err_t audio_element_set_music_info(audio_element_handle_t el, int rate, int channels, int bits);
esp_err_t audio_element_report_info(audio_element_handle_t el);
int audio_element_input(audio_element_handle_t el, char *buf, int len);
int audio_element_output(audio_element_handle_t el, char *buf, int len);
