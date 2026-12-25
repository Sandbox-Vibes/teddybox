/* Ogg/Opus decoder element for ESP-ADF with the CELT-only libopus, see
   tb_opus_dec.h; the decoding is in celt_stream.c */
#include "esp_log.h"
#include "audio_element.h"
#include "audio_mem.h"
#include "celt_stream.h"
#include "tb_opus_dec.h"

static const char *TAG = "CELT";

#define IN_BUF 2048
#define TASK_STACK TB_OPUS_TASK_STACK

typedef struct
{
    celt_stream_t *stream;
    bool info_reported;
    int out_error;
} tb_opus_t;

void tb_opus_dec_stats(uint64_t *decode_us, uint64_t *samples)
{
    celt_stream_stats(decode_us, samples);
}

static bool on_pcm(void *ctx, const int16_t *pcm, int bytes)
{
    audio_element_handle_t self = (audio_element_handle_t)ctx;
    tb_opus_t *o = (tb_opus_t *)audio_element_getdata(self);
    if (!o->info_reported)
    {
        audio_element_set_music_info(self, 48000, 2, 16);
        audio_element_report_info(self);
        o->info_reported = true;
    }
    int w = audio_element_output(self, (char *)pcm, bytes);
    if (w < 0)
    {
        o->out_error = w;
        return false;
    }
    return true;
}

static esp_err_t tb_open(audio_element_handle_t self)
{
    tb_opus_t *o = (tb_opus_t *)audio_element_getdata(self);
    if (!o->stream)
    {
        o->stream = celt_stream_create(on_pcm, self);
    }
    if (!o->stream || !celt_stream_open(o->stream))
    {
        return ESP_FAIL;
    }
    o->info_reported = false;
    o->out_error = 0;
    return ESP_OK;
}

static esp_err_t tb_close(audio_element_handle_t self)
{
    /* the decoder buffers (state, Ogg packet, PCM: about 26 KB) stay from
       the first tonie on: freed and taken again for every file, they had to
       be found again between the pieces a download leaves in the heap */
    if (AEL_STATE_PAUSED != audio_element_get_state(self))
    {
        audio_element_set_byte_pos(self, 0);
    }
    return ESP_OK;
}

static audio_element_err_t tb_process(audio_element_handle_t self, char *in_buffer, int in_len)
{
    tb_opus_t *o = (tb_opus_t *)audio_element_getdata(self);
    int r = audio_element_input(self, in_buffer, in_len);
    if (r <= 0)
    {
        return r;
    }
    celt_stream_feed(o->stream, (const uint8_t *)in_buffer, r);
    if (o->out_error)
    {
        return o->out_error;
    }
    return r;
}

static esp_err_t tb_destroy(audio_element_handle_t self)
{
    tb_opus_t *o = (tb_opus_t *)audio_element_getdata(self);
    celt_stream_destroy(o->stream);
    audio_free(o);
    return ESP_OK;
}

audio_element_handle_t tb_opus_dec_init(int task_core, int task_prio)
{
    tb_opus_t *o = audio_calloc(1, sizeof(tb_opus_t));
    if (!o)
    {
        return NULL;
    }
    audio_element_cfg_t cfg = DEFAULT_AUDIO_ELEMENT_CONFIG();
    cfg.open = tb_open;
    cfg.close = tb_close;
    cfg.process = tb_process;
    cfg.destroy = tb_destroy;
    cfg.task_stack = TASK_STACK;
    cfg.task_prio = task_prio;
    cfg.task_core = task_core;
    cfg.stack_in_ext = false;
    cfg.buffer_len = IN_BUF;
    cfg.out_rb_size = 8 * 1024;
    cfg.tag = "dec";
    audio_element_handle_t el = audio_element_init(&cfg);
    if (!el)
    {
        audio_free(o);
        return NULL;
    }
    audio_element_setdata(el, o);
    ESP_LOGI(TAG, "CELT decoder (libopus 1.5.2 fixed point, state %d bytes)", celt_stream_state_size());
    return el;
}
