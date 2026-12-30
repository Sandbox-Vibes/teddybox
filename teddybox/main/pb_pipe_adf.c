/* The ESP-ADF audio pipeline behind pb_pipe.h (sdkconfig.adf-pipeline): decoder element,
   PCM ring buffer, I2S element */
#include "sdkconfig.h"
#if !CONFIG_TEDDYBOX_OWN_PIPELINE
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "audio_common.h"
#include "audio_element.h"
#include "audio_event_iface.h"
#include "audio_mem.h"
#include "audio_pipeline.h"
#include "i2s_stream.h"
#include "opus_decoder.h"
#include "periph_sdcard.h"
#include "ringbuf.h"
#include "pb_pipe.h"
#include "pipeline_reset.h"
#include "settings.h"
#include "tb_opus_dec.h"

static const char *TAG = "PB";

static audio_pipeline_handle_t pipeline;
static audio_element_handle_t i2s_stream_writer, music_decoder;
static audio_event_iface_handle_t evt;
static pb_pipe_read_t read_cb;

_Static_assert(PB_PIPE_READ_DONE == AEL_IO_DONE && PB_PIPE_READ_AGAIN == AEL_IO_TIMEOUT, "read results differ");

static int adf_read(audio_element_handle_t self, char *buffer, int len, TickType_t ticks_to_wait, void *context)
{
    return read_cb(context, buffer, len);
}

esp_err_t pb_pipe_init(esp_periph_set_handle_t set, pb_pipe_read_t read, void *ctx)
{
    read_cb = read;
    audio_pipeline_cfg_t pipeline_cfg = DEFAULT_AUDIO_PIPELINE_CONFIG();
    pipeline = audio_pipeline_init(&pipeline_cfg);
    mem_assert(pipeline);

    i2s_stream_cfg_t i2s_cfg = I2S_STREAM_CFG_DEFAULT();
    i2s_cfg.type = AUDIO_STREAM_WRITER;
    /* DMA buffering: 4 x 512 frames */
    i2s_cfg.chan_cfg.dma_desc_num = 4;
    i2s_cfg.chan_cfg.dma_frame_num = 512;

    i2s_stream_writer = i2s_stream_init(&i2s_cfg);

    opus_decoder_cfg_t opus_dec_cfg = DEFAULT_OPUS_DECODER_CONFIG();
    opus_dec_cfg.stack_in_ext = false;
    /* was 200, which FreeRTOS clamped to the highest priority; IDF 5 asserts instead */
    opus_dec_cfg.task_prio = configMAX_PRIORITIES - 1;
    /* PCM between decoder and I2S: 4096 bytes were only 21 ms at 48 kHz stereo,
       an SD access that took longer while a download wrote was audible */
    opus_dec_cfg.out_rb_size = 8 * 1024;
    /* core 0 has WiFi, lwIP, esp_timer and the I2S output: the decoder on the
       mostly idle core 1 does not delay the output */
    opus_dec_cfg.task_core = 1;
    if (settings_get()->decoder_celt)
    {
        music_decoder = tb_opus_dec_init(opus_dec_cfg.task_core, opus_dec_cfg.task_prio);
    }
    else
    {
        music_decoder = decoder_opus_init(&opus_dec_cfg);
    }

    audio_pipeline_register(pipeline, music_decoder, "dec");
    audio_pipeline_register(pipeline, i2s_stream_writer, "i2s");

    const char *link_tag[2] = {"dec", "i2s"};
    audio_pipeline_link(pipeline, &link_tag[0], 2);
    audio_element_set_read_cb(music_decoder, &adf_read, ctx);

    ESP_LOGI(TAG, "Set up  event listener");
    audio_event_iface_cfg_t evt_cfg = AUDIO_EVENT_IFACE_DEFAULT_CFG();
    evt = audio_event_iface_init(&evt_cfg);

    audio_pipeline_set_listener(pipeline, evt);
    audio_event_iface_set_listener(esp_periph_set_get_event_iface(set), evt);
    return ESP_OK;
}

esp_err_t pb_pipe_run(void)
{
    esp_err_t err = audio_pipeline_run(pipeline);
    if (err == ESP_OK)
    {
        audio_pipeline_resume(pipeline);
    }
    return err;
}

void pb_pipe_stop(void)
{
    audio_pipeline_pause(pipeline);
    audio_pipeline_stop(pipeline);
    audio_pipeline_wait_for_stop(pipeline);
    audio_pipeline_terminate(pipeline);
    audio_event_iface_discard(evt);
}

bool pb_pipe_busy(void)
{
    return false; /* as before: only the events tell */
}

void pb_pipe_reset_failed(void)
{
    pipeline_reset_after_fail(pipeline);
    audio_event_iface_discard(evt);
}

void pb_pipe_reset_finished(void)
{
    audio_pipeline_reset_ringbuffer(pipeline);
    audio_pipeline_reset_elements(pipeline);
    audio_pipeline_change_state(pipeline, AEL_STATE_INIT);
}

void pb_pipe_discard_events(void)
{
    audio_event_iface_discard(evt);
}

static void sdcard_event(int cmd)
{
    switch (cmd)
    {
    case SDCARD_STATUS_UNKNOWN:
        ESP_LOGI(TAG, "SDCARD_STATUS_UNKNOWN");
        break;
    case SDCARD_STATUS_CARD_DETECT_CHANGE:
        ESP_LOGI(TAG, "SDCARD_STATUS_CARD_DETECT_CHANGE");
        break;
    case SDCARD_STATUS_MOUNTED:
        ESP_LOGI(TAG, "SDCARD_STATUS_MOUNTED");
        break;
    case SDCARD_STATUS_UNMOUNTED:
        ESP_LOGI(TAG, "SDCARD_STATUS_UNMOUNTED");
        break;
    case SDCARD_STATUS_MOUNT_ERROR:
        ESP_LOGI(TAG, "SDCARD_STATUS_MOUNT_ERROR");
        break;
    case SDCARD_STATUS_UNMOUNT_ERROR:
        ESP_LOGI(TAG, "SDCARD_STATUS_UNMOUNT_ERROR");
        break;
    }
}

/* takes one message; false: none, or none for the playback */
bool pb_pipe_get_event(pb_pipe_event_t *ev)
{
    audio_event_iface_msg_t msg;
    if (audio_event_iface_listen(evt, &msg, 0) != ESP_OK)
    {
        return false;
    }
    if (msg.source_type == PERIPH_ID_SDCARD)
    {
        sdcard_event(msg.cmd);
        return false;
    }
    if (msg.source_type != AUDIO_ELEMENT_TYPE_ELEMENT)
    {
        ESP_LOGI(TAG, "[ * ] Receive info from %d", msg.source_type);
        return false;
    }
    *ev = (pb_pipe_event_t){
        .type = PB_PIPE_EV_OTHER, .output = msg.source == (void *)i2s_stream_writer, .code = (int)msg.data};
    if (msg.cmd == AEL_MSG_CMD_REPORT_MUSIC_INFO)
    {
        ev->type = PB_PIPE_EV_FORMAT;
        return true;
    }
    if (msg.cmd != AEL_MSG_CMD_REPORT_STATUS)
    {
        return false;
    }
    switch ((int)msg.data)
    {
    case AEL_STATUS_STATE_PAUSED:
        ev->type = PB_PIPE_EV_PAUSED;
        break;
    case AEL_STATUS_STATE_RUNNING:
        ev->type = PB_PIPE_EV_RUNNING;
        break;
    case AEL_STATUS_STATE_STOPPED:
        ev->type = PB_PIPE_EV_STOPPED;
        break;
    case AEL_STATUS_STATE_FINISHED:
        ev->type = PB_PIPE_EV_FINISHED;
        break;
    case AEL_STATUS_ERROR_PROCESS:
    case AEL_STATUS_ERROR_OPEN:
        ev->type = PB_PIPE_EV_ERROR;
        break;
    }
    return true;
}

void pb_pipe_apply_format(void)
{
    audio_element_info_t music_info = {0};
    if (audio_element_getinfo(music_decoder, &music_info) != ESP_OK)
    {
        return;
    }
    ESP_LOGI(TAG, "[ * ] Receive music info from decoder, sample_rates=%d, bits=%d, ch=%d", music_info.sample_rates,
             music_info.bits, music_info.channels);
    audio_element_setinfo(i2s_stream_writer, &music_info);
    if (i2s_stream_set_clk(i2s_stream_writer, music_info.sample_rates, music_info.bits, music_info.channels) != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to set I²S rate");
    }
}

int pb_pipe_task_reserve(void)
{
    return settings_get()->decoder_celt ? TB_OPUS_TASK_STACK : 0;
}

bool pb_pipe_ready(void)
{
    return i2s_stream_writer != NULL;
}

bool pb_pipe_level(pb_pipe_level_t *level)
{
    ringbuf_handle_t rb = i2s_stream_writer ? audio_element_get_input_ringbuf(i2s_stream_writer) : NULL;
    if (!rb)
    {
        return false;
    }
    audio_element_info_t info = {0};
    audio_element_getinfo(i2s_stream_writer, &info);
    *level = (pb_pipe_level_t){.fill = rb_bytes_filled(rb),
                               .byte_pos = info.byte_pos,
                               .sample_rate = info.sample_rates,
                               .channels = info.channels,
                               .bits = info.bits};
    return true;
}
#endif
