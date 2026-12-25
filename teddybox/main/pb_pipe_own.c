/* Our own audio pipeline on the box, see audio_pipe.h (#115). One task for
   everything, created once: a start needs no new stack and cannot fail for
   lack of one, only the decoder buffers come with the first file. */
#include "sdkconfig.h"
#if CONFIG_TEDDYBOX_OWN_PIPELINE
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "board_pins_config.h"
#include "audio_pipe.h"
#include "celt_stream.h"
#include "pb_pipe.h"
#include "settings.h"
#include "tb_opus_dec.h" /* TB_OPUS_TASK_STACK */

static const char *TAG = "PIPE";

/* 10 x 512 frames, 107 ms: as much as the ESP-ADF pipeline holds (DMA 43 ms,
   PCM ring buffer 43 ms, copy buffer of its I2S task 19 ms). With 8 (85 ms)
   the box had a gap of 25 ms while the SD card wrote a download slowly. */
#define DMA_DESC 10
#define DMA_FRAMES 512
#define FRAME_BYTES 4
#define DMA_BYTES (DMA_DESC * DMA_FRAMES * FRAME_BYTES)
#define RATE 48000
#define IN_BUF 2048
#define WRITE_WAIT_MS 100

static i2s_chan_handle_t tx;
static TaskHandle_t task;
static QueueHandle_t events;
static SemaphoreHandle_t idle; /* there while the task plays nothing */
static celt_stream_t *celt;
static char in_buf[IN_BUF];
static audio_pipe_t s_pipe;
static pb_pipe_read_t read_cb;
static void *read_ctx;

static portMUX_TYPE level_lock = portMUX_INITIALIZER_UNLOCKED;
static int32_t level;
static uint32_t sent; /* bytes of ours that left the DMA since the start, wraps after 6 h */

_Static_assert(PB_PIPE_READ_DONE == AUDIO_PIPE_READ_DONE && PB_PIPE_READ_AGAIN == AUDIO_PIPE_READ_AGAIN,
               "read results differ");

static bool on_sent(i2s_chan_handle_t handle, i2s_event_data_t *event, void *ctx)
{
    portENTER_CRITICAL_ISR(&level_lock);
    sent += level < (int32_t)event->size ? level : (int32_t)event->size;
    level = audio_pipe_level_add(level, -(int32_t)event->size, DMA_BYTES);
    portEXIT_CRITICAL_ISR(&level_lock);
    return false;
}

static int op_read(void *ctx, char *buf, int len)
{
    return read_cb(read_ctx, buf, len);
}

static bool op_dec_open(void *ctx)
{
    return celt_stream_open(celt);
}

static void op_dec_feed(void *ctx, const char *data, int len)
{
    celt_stream_feed(celt, (const uint8_t *)data, len);
}

static bool on_pcm(void *ctx, const int16_t *pcm, int bytes)
{
    return audio_pipe_output(&s_pipe, (const char *)pcm, bytes);
}

static int op_write(void *ctx, const char *pcm, int len)
{
    /* at most one DMA buffer: the level stays exact and a stop is quick */
    if (len > DMA_FRAMES * FRAME_BYTES)
    {
        len = DMA_FRAMES * FRAME_BYTES;
    }
    size_t written = 0;
    esp_err_t err = i2s_channel_write(tx, pcm, len, &written, WRITE_WAIT_MS);
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT)
    {
        ESP_LOGE(TAG, "I2S: %s", esp_err_to_name(err));
        return -1;
    }
    portENTER_CRITICAL(&level_lock);
    level = audio_pipe_level_add(level, written, DMA_BYTES);
    portEXIT_CRITICAL(&level_lock);
    return written;
}

static void op_event(void *ctx, audio_pipe_event_t ev)
{
    if (xQueueSend(events, &ev, pdMS_TO_TICKS(100)) != pdTRUE)
    {
        ESP_LOGE(TAG, "Event %d lost", ev);
    }
}

static void pipe_task(void *arg)
{
    while (true)
    {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        audio_pipe_run(&s_pipe);
        xSemaphoreGive(idle);
    }
}

static esp_err_t output_init(void)
{
    board_i2s_pin_t pins = {0};
    get_i2s_pins(I2S_NUM_0, &pins);
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.dma_desc_num = DMA_DESC;
    chan.dma_frame_num = DMA_FRAMES;
    /* silence when no PCM comes; the clock keeps running, the DAC's PLL
       needs it */
    chan.auto_clear = true;
    i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = pins.mck_io_num,
                .bclk = pins.bck_io_num,
                .ws = pins.ws_io_num,
                .dout = pins.data_out_num,
                .din = pins.data_in_num,
            },
    };
    const i2s_event_callbacks_t cbs = {.on_sent = on_sent};
    esp_err_t err = i2s_new_channel(&chan, &tx, NULL);
    if (err == ESP_OK)
    {
        err = i2s_channel_init_std_mode(tx, &std);
    }
    if (err == ESP_OK)
    {
        err = i2s_channel_register_event_callback(tx, &cbs, NULL);
    }
    if (err == ESP_OK)
    {
        err = i2s_channel_enable(tx);
    }
    return err;
}

esp_err_t pb_pipe_init(esp_periph_set_handle_t set, pb_pipe_read_t read, void *ctx)
{
    if (!settings_get()->decoder_celt)
    {
        ESP_LOGW(TAG, "decoder = adf is not part of this build, using celt");
    }
    read_cb = read;
    read_ctx = ctx;
    s_pipe = (audio_pipe_t){
        .ops =
            {
                .read = op_read,
                .dec_open = op_dec_open,
                .dec_feed = op_dec_feed,
                .write = op_write,
                .event = op_event,
            },
        .in_buf = in_buf,
        .in_len = sizeof(in_buf),
        .drain = DMA_BYTES,
    };
    esp_err_t err = output_init();
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "I2S output: %s", esp_err_to_name(err));
        return err;
    }
    events = xQueueCreate(8, sizeof(audio_pipe_event_t));
    idle = xSemaphoreCreateBinary();
    celt = celt_stream_create(on_pcm, NULL);
    if (!events || !idle || !celt)
    {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreGive(idle);
    /* core 0 has WiFi, lwIP and esp_timer, see README "Opus decoder and CPU
       clock"; named "dec" for the load log in playback.c */
    if (xTaskCreatePinnedToCore(pipe_task, "dec", TB_OPUS_TASK_STACK, NULL, configMAX_PRIORITIES - 1, &task, 1) !=
        pdPASS)
    {
        task = NULL;
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Own pipeline: DMA %d bytes, decoder state %d bytes", DMA_BYTES, celt_stream_state_size());
    return ESP_OK;
}

esp_err_t pb_pipe_run(void)
{
    /* right after FINISHED the task may need another moment */
    if (!task || xSemaphoreTake(idle, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        return ESP_ERR_INVALID_STATE;
    }
    audio_pipe_prepare(&s_pipe);
    portENTER_CRITICAL(&level_lock);
    sent = 0;
    portEXIT_CRITICAL(&level_lock);
    xTaskNotifyGive(task);
    return ESP_OK;
}

void pb_pipe_stop(void)
{
    if (!task)
    {
        return;
    }
    audio_pipe_request_stop(&s_pipe);
    /* no way around waiting: the caller closes the file next. The reader is
       bounded (PB_DL_WAIT_MAX_MS, SD retries). */
    while (xSemaphoreTake(idle, pdMS_TO_TICKS(5000)) != pdTRUE)
    {
        ESP_LOGW(TAG, "Still waiting for the reader to stop");
    }
    xSemaphoreGive(idle);
    pb_pipe_discard_events();
}

bool pb_pipe_busy(void)
{
    return idle && uxSemaphoreGetCount(idle) == 0;
}

void pb_pipe_reset_failed(void)
{
    pb_pipe_discard_events();
}

void pb_pipe_reset_finished(void)
{
}

void pb_pipe_discard_events(void)
{
    if (events)
    {
        xQueueReset(events);
    }
}

bool pb_pipe_get_event(pb_pipe_event_t *ev)
{
    audio_pipe_event_t e;
    if (!events || xQueueReceive(events, &e, 0) != pdTRUE)
    {
        return false;
    }
    *ev = (pb_pipe_event_t){.type = PB_PIPE_EV_OTHER, .output = true, .code = e};
    switch (e)
    {
    case AUDIO_PIPE_EV_RUNNING:
        ev->type = PB_PIPE_EV_RUNNING;
        break;
    case AUDIO_PIPE_EV_FORMAT:
        ev->type = PB_PIPE_EV_FORMAT;
        break;
    case AUDIO_PIPE_EV_ERROR:
        ev->type = PB_PIPE_EV_ERROR;
        break;
    case AUDIO_PIPE_EV_FINISHED:
        ev->type = PB_PIPE_EV_FINISHED;
        break;
    }
    return true;
}

void pb_pipe_apply_format(void)
{
    /* always 48 kHz stereo: libopus decodes everything to that */
}

int pb_pipe_task_reserve(void)
{
    return 0; /* the task stays */
}

bool pb_pipe_ready(void)
{
    return task != NULL;
}

bool pb_pipe_level(pb_pipe_level_t *l)
{
    if (!task)
    {
        return false;
    }
    *l = (pb_pipe_level_t){.sample_rate = RATE, .channels = 2, .bits = 16};
    portENTER_CRITICAL(&level_lock);
    l->fill = level;
    /* what left the DMA, not what was written: a late decoder looked like a
       late output as long as the DMA had data (log 22) */
    l->byte_pos = sent;
    portEXIT_CRITICAL(&level_lock);
    return true;
}
#endif
