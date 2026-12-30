/* QEMU test of our own pipeline (pb_pipe_own.c, CONFIG_TEDDYBOX_OWN_PIPELINE):
   real tasks, queues and decoder, the I2S driver is replaced (QEMU has none,
   see mkqpipe.sh for the --wrap options). PCM checksum to compare with
   celt_host_reference.c, a stop at random moments, a second start without a
   stop, stack and heap use. */
#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "pb_pipe.h"

static const char *TAG = "PIPETEST";
bool wifi_is_connected(void) { return false; }
extern const uint8_t music_start[] asm("_binary_music_ogg_start"), music_end[] asm("_binary_music_ogg_end");
static int failed;
#define CHECK(c) do { if (!(c)) { failed++; ESP_LOGE(TAG, "line %d: %s", __LINE__, #c); } } while (0)

/* --- I2S: 7 free buffers of 2048 bytes, one is sent every 10.7 ms */
#define BUF 2048
#define BUFS 7
static SemaphoreHandle_t room;
static i2s_event_callbacks_t cbs;
static size_t part;
static uint32_t hash, bytes, total;
static void sent(void *arg)
{
    i2s_event_data_t ev = {.size = BUF};
    cbs.on_sent(NULL, &ev, NULL);
    xSemaphoreGive(room);
}
esp_err_t __wrap_i2s_new_channel(const i2s_chan_config_t *c, i2s_chan_handle_t *tx, i2s_chan_handle_t *rx)
{
    room = xSemaphoreCreateCounting(BUFS, BUFS);
    *tx = (i2s_chan_handle_t)&room;
    return ESP_OK;
}
esp_err_t __wrap_i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t *c) { return ESP_OK; }
esp_err_t __wrap_i2s_channel_register_event_callback(i2s_chan_handle_t h, const i2s_event_callbacks_t *c, void *ctx)
{
    cbs = *c;
    return ESP_OK;
}
esp_err_t __wrap_i2s_channel_enable(i2s_chan_handle_t h)
{
    esp_timer_handle_t t;
    const esp_timer_create_args_t a = {.callback = sent, .name = "i2s"};
    ESP_ERROR_CHECK(esp_timer_create(&a, &t));
    return esp_timer_start_periodic(t, 10667);
}
esp_err_t __wrap_i2s_channel_write(i2s_chan_handle_t h, const void *src, size_t len, size_t *written, uint32_t ms)
{
    const uint8_t *p = src;
    *written = 0;
    while (len)
    {
        if (!part)
        {
            if (xSemaphoreTake(room, pdMS_TO_TICKS(ms)) != pdTRUE)
            {
                return ESP_ERR_TIMEOUT;
            }
            part = BUF;
        }
        size_t n = len < part ? len : part;
        for (size_t i = 0; i < n; i++)
        {
            hash = (hash ^ p[i]) * 16777619u;
        }
        bytes += n;
        part -= n;
        p += n;
        len -= n;
        *written += n;
    }
    return ESP_OK;
}

/* --- reader */
static size_t pos;
static atomic_bool may_read;
static int read_cb(void *ctx, char *buf, int len)
{
    CHECK(may_read);
    size_t left = music_end - music_start - pos;
    int n = (size_t)len < left ? len : (int)left;
    if (!n)
    {
        return PB_PIPE_READ_DONE;
    }
    if (esp_random() % 50 == 0)
    {
        vTaskDelay(1);
        return PB_PIPE_READ_AGAIN;
    }
    memcpy(buf, music_start + pos, n);
    pos += n;
    CHECK(may_read);
    return n;
}

static void start(void)
{
    pos = 0;
    hash = 2166136261u;
    bytes = 0;
    may_read = true;
    pb_pipe_discard_events();
    CHECK(pb_pipe_run() == ESP_OK);
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    CHECK(pb_pipe_init(NULL, read_cb, NULL) == ESP_OK);
    ESP_LOGI(TAG, "init takes %u bytes", (unsigned)(before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);

    /* to the end */
    pb_pipe_event_type_t seen[4];
    int n = 0;
    start();
    int64_t t0 = esp_timer_get_time();
    uint32_t pcm_hash = 0, pcm = 0;
    while (n < 3 && esp_timer_get_time() - t0 < 60000000)
    {
        pb_pipe_event_t ev;
        if (pb_pipe_get_event(&ev))
        {
            CHECK(ev.output);
            seen[n++] = ev.type;
        }
        pb_pipe_level_t l;
        CHECK(pb_pipe_level(&l) && l.fill >= 0 && l.fill <= 20480);
        vTaskDelay(1);
    }
    CHECK(n == 3 && seen[0] == PB_PIPE_EV_RUNNING && seen[1] == PB_PIPE_EV_FORMAT && seen[2] == PB_PIPE_EV_FINISHED);
    pb_pipe_level_t l;
    pb_pipe_level(&l);
    CHECK(l.byte_pos + l.fill == bytes);
    pcm = bytes - 20480;
    pcm_hash = hash;
    /* the reference's hash needs the same zeros: h = h * 16777619 each */
    total = 20480;
    ESP_LOGI(TAG, "PCM %u bytes, silence %u, hash with silence %08x", (unsigned)pcm, (unsigned)total,
             (unsigned)pcm_hash);
    ESP_LOGI(TAG, "decoder buffers %u bytes, stack left %u",
             (unsigned)(before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("dec")));

    /* stop at random moments, at once started again */
    int64_t longest = 0;
    size_t heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    for (int i = 0; i < 300; i++)
    {
        start();
        int d = esp_random() % 12;
        if (d)
        {
            vTaskDelay(d);
        }
        int64_t t = esp_timer_get_time();
        pb_pipe_stop();
        t = esp_timer_get_time() - t;
        longest = t > longest ? t : longest;
        may_read = false;
        CHECK(!pb_pipe_busy());
        pb_pipe_event_t ev;
        CHECK(!pb_pipe_get_event(&ev));
    }
    ESP_LOGI(TAG, "300 stops, longest %d ms", (int)(longest / 1000));
    CHECK(heap == heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    /* started twice: refused, the first one goes on until it is stopped */
    start();
    CHECK(pb_pipe_busy());
    CHECK(pb_pipe_run() == ESP_ERR_INVALID_STATE);
    pb_pipe_stop();
    pb_pipe_stop();
    CHECK(!pb_pipe_busy());
    ESP_LOGI(TAG, "stack left %u", (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("dec")));
    if (failed)
    {
        ESP_LOGE(TAG, "RESULT FAIL (%d failed)", failed);
    }
    else
    {
        ESP_LOGI(TAG, "RESULT OK");
    }
    while (1)
    {
        vTaskDelay(1000);
    }
}
