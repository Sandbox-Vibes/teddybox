/* QEMU test of playback.c with our own pipeline: requests that come close
   together. After power on with a figure on the box, its two requests (play,
   play with token) wait for the start jingle and are then handled right after
   each other: the second one must not start the figure again (log 21: file
   closed under the reader, the gate of mempeak.c never given back, every
   later start waited for it or failed). Then a figure played to its end and
   started again, played while it downloads, and a live stream that stalls,
   ends and is requested again. I2S, DAC, LED and the download are replaced. */
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "cloud.h"
#include "mempeak.h"
#include "nfc.h"
#include "playback.h"
#include "settings.h"

static const char *TAG = "PLAYTEST";
bool wifi_is_connected(void) { return false; }
/* music.ogg as a TAF file, see mkqplay.sh */
extern const uint8_t taf_start[] asm("_binary_music_ogg_start"), taf_end[] asm("_binary_music_ogg_end");
/* the same audio, its header announces the length of a teddyCloud stream */
extern const uint8_t live_start[] asm("_binary_speech_ogg_start"), live_end[] asm("_binary_speech_ogg_end");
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

static void wait_plays(int max_ms)
{
    int64_t t = esp_timer_get_time();
    while (!pb_is_playing() && esp_timer_get_time() - t < max_ms * 1000LL)
    {
        vTaskDelay(1);
    }
}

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
    /* 192 bytes per ms; the emulated flash stops everything for up to 140 ms
       when the download writes to it */
    vTaskDelay(pdMS_TO_TICKS(600));
    CHECK(bytes - b > 192 * 400);
    CHECK(!mempeak_busy());
}

static void check_stops(int max_ms)
{
    pb_stop();
    int64_t t = esp_timer_get_time();
    while (pb_is_busy() && esp_timer_get_time() - t < max_ms * 1000LL)
    {
        vTaskDelay(1);
    }
    CHECK(!pb_is_busy());
}

/* --- download: a task writes the file as the cloud task does */
static uint64_t placed;
uint64_t __wrap_nfc_get_current_uid(void) { return placed; }
bool __wrap_cloud_is_enabled(void) { return true; }
bool __wrap_cloud_is_ready(void) { return true; }

static struct
{
    const uint8_t *data;
    size_t len;
    bool stream;
    int block_ms;       /* time per 4096 bytes */
    size_t stall_at;    /* nothing comes for stall_ms at this position */
    int stall_ms;
} src;
static int downloads;

static void download_task(void *arg)
{
    cloud_content_req_t *r = arg;
    bool stalled = false;
    while (r->received < src.len && !r->abort)
    {
        if (src.stall_ms && !stalled && r->received >= src.stall_at)
        {
            stalled = true;
            for (int ms = 0; ms < src.stall_ms && !r->abort; ms += 50)
            {
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
        size_t n = src.len - r->received < 4096 ? src.len - r->received : 4096;
        xSemaphoreTake(r->file_sem, portMAX_DELAY);
        fseek(r->handle, r->received, SEEK_SET);
        CHECK(fwrite(src.data + r->received, 1, n, r->handle) == n);
        fflush(r->handle);
        r->received += n;
        xSemaphoreGive(r->file_sem);
        r->state = CC_STATE_RECEIVING;
        vTaskDelay(pdMS_TO_TICKS(src.block_ms));
    }
    r->end_us = esp_timer_get_time();
    r->state = r->abort ? CC_STATE_ABORTED : CC_STATE_FINISHED;
    r->done = true;
    vTaskDelete(NULL);
}

cloud_content_req_t *__wrap_cloud_content_download(uint64_t uid, const uint8_t *token)
{
    cloud_content_req_t *r = calloc(1, sizeof(*r));
    r->nfc_uid = uid;
    r->filename = pb_build_filename(uid);
    r->tmpname = malloc(strlen(r->filename) + 5);
    sprintf(r->tmpname, "%s.tmp", r->filename);
    r->is_stream = src.stream;
    r->content_length = src.stream ? 0x7fffffff : src.len;
    r->file_sem = xSemaphoreCreateMutex();
    r->update_sem = xSemaphoreCreateBinary();
    r->handle = fopen(r->tmpname, "w+b");
    CHECK(r->handle);
    r->state = CC_STATE_CONNECTING;
    downloads++;
    xTaskCreate(download_task, "download", 4096, r, 5, NULL);
    return r;
}

/* the playback ends on its own within max_ms */
static void check_ends(int max_ms)
{
    int64_t t = esp_timer_get_time();
    while (pb_is_busy() && esp_timer_get_time() - t < max_ms * 1000LL)
    {
        vTaskDelay(1);
    }
    CHECK(!pb_is_busy());
    CHECK(!mempeak_busy());
}

static uint32_t last_position(void)
{
    uint64_t uid;
    uint32_t pos, id;
    pb_get_last(&uid, &pos, &id);
    return pos;
}

#define FULL_PCM 1543200 /* bytes of music.ogg, see mkqpipe.sh */
/* the whole file, not more than the zeros at the end on top */
static void check_full(uint32_t from)
{
    uint32_t n = bytes - from;
    ESP_LOGI(TAG, "played %u bytes", (unsigned)n);
    CHECK(n >= FULL_PCM && n <= FULL_PCM + 32768);
}

static void test_end(void)
{
    ESP_LOGI(TAG, "played to the end, three times");
    pb_set_last(0, 0, 0);
    for (int i = 0; i < 3; i++)
    {
        uint32_t b = bytes;
        pb_play_content(UID);
        pb_play_content_token(UID, no_token);
        check_plays();
        check_ends(12000);
        /* the last position is the start again, so every round is complete */
        check_full(b);
        CHECK(last_position() == 0);
    }
}

static void test_download(void)
{
    ESP_LOGI(TAG, "played while it downloads");
    char *name = pb_build_filename(UID);
    unlink(name);
    pb_set_last(0, 0, 0);
    /* not faster: the emulated flash stops the whole chip while it writes */
    src = (typeof(src)){.data = taf_start, .len = taf_end - taf_start, .block_ms = 120};
    placed = UID;
    uint32_t b = bytes;
    downloads = 0;
    pb_play_content(UID);
    pb_play_content_token(UID, no_token);
    wait_plays(10000);
    check_plays();
    check_ends(12000);
    check_full(b);
    CHECK(downloads == 1);
    /* renamed right after the end */
    vTaskDelay(pdMS_TO_TICKS(1000));
    struct stat st;
    CHECK(stat(name, &st) == 0 && st.st_size == src.len);
    /* now from the card */
    b = bytes;
    pb_play_content(UID);
    check_plays();
    check_ends(12000);
    check_full(b);
    CHECK(downloads == 1);
    free(name);
}

static void test_stream(void)
{
    ESP_LOGI(TAG, "live stream");
    char *name = pb_build_filename(UID);
    unlink(name);
    pb_set_last(0, 0, 0);
    /* 4096 bytes play about 210 ms, the playback starts 20 blocks behind:
       7 s without data are more than what has been received ahead */
    src = (typeof(src)){.data = live_start, .len = live_end - live_start, .stream = true, .block_ms = 100,
                        .stall_at = 120000, .stall_ms = 7000};
    placed = UID;
    downloads = 0;
    uint32_t b = bytes;
    pb_play_content(UID);
    pb_play_content_token(UID, no_token);
    wait_plays(10000);
    check_plays();
    check_ends(20000);
    check_full(b);
    /* figure still there: requested again after a second */
    wait_plays(10000);
    CHECK(downloads == 2);
    check_plays();
    /* taken off, nothing is left on the card */
    placed = 0;
    check_stops(2000);
    vTaskDelay(pdMS_TO_TICKS(2000));
    CHECK(downloads == 2 && !pb_is_busy());
    char tmp[64];
    struct stat st;
    snprintf(tmp, sizeof(tmp), "%s.tmp", name);
    CHECK(stat(name, &st) != 0 && stat(tmp, &st) != 0);
    /* taken off while the stream stalls */
    src.stall_ms = 30000;
    placed = UID;
    pb_play_content_token(UID, no_token);
    wait_plays(10000);
    vTaskDelay(pdMS_TO_TICKS(8000));
    CHECK(pb_is_playing());
    int64_t t = esp_timer_get_time();
    /* the reader waits up to 3 s for data (PB_DL_WAIT_MAX_MS) */
    check_stops(4000);
    ESP_LOGI(TAG, "stopped during the stall after %d ms", (int)((esp_timer_get_time() - t) / 1000));
    free(name);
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
        check_stops(2000);
    }
    size_t heap = esp_get_free_heap_size();
    test_end();
    test_download();
    test_stream();
    ESP_LOGI(TAG, "heap before %u, after %u", (unsigned)heap, (unsigned)esp_get_free_heap_size());
    ESP_LOGI(TAG, "RESULT %s (%d failed)", failed ? "FAIL" : "OK", failed);
    while (1)
    {
        vTaskDelay(1000);
    }
}
