/* QEMU test of playback.c with our own pipeline: requests that come close
   together. After power on with a figure on the box, its two requests (play,
   play with token) wait for the start jingle and are then handled right after
   each other: the second one must not start the figure again (log 21: file
   closed under the reader, the gate of mempeak.c never given back, every
   later start waited for it or failed). I2S, DAC and LED are replaced. */
#include <string.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "mempeak.h"
#include "playback.h"
#include "settings.h"

static const char *TAG = "PLAYTEST";
bool wifi_is_connected(void) { return false; }
/* music.ogg as a TAF file, see mkqplay.sh */
extern const uint8_t taf_start[] asm("_binary_music_ogg_start"), taf_end[] asm("_binary_music_ogg_end");
static int failed;
#define CHECK(c) do { if (!(c)) { failed++; ESP_LOGE(TAG, "line %d: %s", __LINE__, #c); } } while (0)

uint8_t __wrap_dac3100_headset_detected(void) { return 0; }
int __wrap_dac3100_set_output(int output) { return 0; }
int __wrap_dac3100_set_mute(bool mute) { return 0; }
bool __wrap_board_headset_irq(void) { return false; }
esp_err_t __wrap_ledman_change(const char *name) { return ESP_OK; }

/* --- I2S: 7 free buffers of 2048 bytes, one is sent every 10.7 ms */
#define BUF 2048
#define BUFS 7
static SemaphoreHandle_t room;
static i2s_event_callbacks_t cbs;
static size_t part;
static volatile uint32_t bytes;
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
        bytes += n;
        part -= n;
        p += n;
        len -= n;
        *written += n;
    }
    return ESP_OK;
}

#define UID 0xE004035000000001ULL
static const uint8_t no_token[32];

/* plays within 2 s, goes on, and the memory gate is free again */
static void check_plays(void)
{
    int64_t t = esp_timer_get_time();
    while (!(pb_is_playing() && !mempeak_busy()) && esp_timer_get_time() - t < 2000000)
    {
        vTaskDelay(1);
    }
    CHECK(pb_is_playing());
    CHECK(!mempeak_busy());
    vTaskDelay(pdMS_TO_TICKS(300));
    uint32_t b = bytes;
    vTaskDelay(pdMS_TO_TICKS(300));
    CHECK(bytes - b > 192 * 200);
    CHECK(!mempeak_busy());
}

static void check_stops(void)
{
    pb_stop();
    int64_t t = esp_timer_get_time();
    while (pb_is_busy() && esp_timer_get_time() - t < 2000000)
    {
        vTaskDelay(1);
    }
    CHECK(!pb_is_busy());
}

static void gate_task(void *arg)
{
    bool taken = mempeak_enter("test", 1000);
    vTaskDelay(pdMS_TO_TICKS(200));
    mempeak_leave(taken);
    vTaskDelete(NULL);
}

void app_main(void)
{
    const esp_vfs_fat_mount_config_t mc = {.max_files = 6, .format_if_mount_failed = true};
    wl_handle_t wl;
    ESP_ERROR_CHECK(esp_vfs_fat_spiflash_mount_rw_wl("/sdcard", "assets", &mc, &wl));
    settings_init();
    char *name = pb_build_filename(UID);
    mkdir("/sdcard/CONTENT", 0777);
    char *slash = strrchr(name, '/');
    *slash = 0;
    mkdir(name, 0777);
    *slash = '/';
    FILE *f = fopen(name, "wb");
    CHECK(f && fwrite(taf_start, 1, taf_end - taf_start, f) == (size_t)(taf_end - taf_start));
    fclose(f);

    pb_init(NULL);
    vTaskDelay(pdMS_TO_TICKS(300));

    for (int i = 0; i < 12; i++)
    {
        ESP_LOGI(TAG, "round %d", i);
        /* the file is only 8 s long: from the start again */
        pb_set_last(0, 0, 0);
        if (i % 3 == 1)
        {
            /* a TLS handshake holds the gate meanwhile, as in log 21 */
            xTaskCreate(gate_task, "gate", 3072, NULL, 5, NULL);
            vTaskDelay(2);
        }
        pb_play_content(UID);
        if (i % 3 == 2)
        {
            vTaskDelay(esp_random() % 10);
        }
        pb_play_content_token(UID, no_token);
        check_plays();
        if (i % 4 == 3)
        {
            /* figure taken off and put back at once */
            pb_stop();
            pb_play_content(UID);
            pb_play_content_token(UID, no_token);
            check_plays();
        }
        check_stops();
    }
    ESP_LOGI(TAG, "RESULT %s (%d failed)", failed ? "FAIL" : "OK", failed);
    while (1)
    {
        vTaskDelay(1000);
    }
}
