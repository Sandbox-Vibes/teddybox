/* QEMU test of the decoder (celt_stream.c): PCM checksums of the test files to
   compare with the host decode (celt_host_reference.c), also with a jump into
   the middle of the stream and data in odd pieces. */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "celt_stream.h"

static const char *TAG = "CODECTEST";
bool wifi_is_connected(void) { return false; }
extern const uint8_t jingle_start[] asm("_binary_jingle_ogg_start"), jingle_end[] asm("_binary_jingle_ogg_end");
extern const uint8_t music_start[] asm("_binary_music_ogg_start"), music_end[] asm("_binary_music_ogg_end");
static uint32_t hash, bytes;

static bool out(void *ctx, const int16_t *pcm, int len)
{
    const uint8_t *p = (const uint8_t *)pcm;
    for (int i = 0; i < len; i++)
    {
        hash = (hash ^ p[i]) * 16777619u;
    }
    bytes += len;
    return true;
}

static void feed(celt_stream_t *s, const uint8_t *p, size_t len, size_t piece)
{
    while (len)
    {
        size_t n = len < piece ? len : piece;
        celt_stream_feed(s, p, n);
        p += n;
        len -= n;
        vTaskDelay(1); /* the idle task watchdog */
    }
}

/* jump_from: goes on at jump_to there */
static void run(const char *name, celt_stream_t *s, const uint8_t *p, const uint8_t *end, size_t jump_from, size_t jump_to, size_t piece)
{
    size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    hash = 2166136261u;
    bytes = 0;
    if (!celt_stream_open(s))
    {
        ESP_LOGE(TAG, "%s: no memory", name);
        return;
    }
    if (jump_from)
    {
        feed(s, p, jump_from, piece);
    }
    feed(s, p + jump_to, end - p - jump_to, piece);
    ESP_LOGI(TAG, "%s: %u bytes PCM, hash %08x, RAM taken %d bytes", name, (unsigned)bytes, (unsigned)hash,
             (int)(before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
}

static void test_task(void *arg)
{
    celt_stream_t *s = celt_stream_create(out, NULL);
    run("jingle", s, jingle_start, jingle_end, 0, 0, 2048);
    run("music", s, music_start, music_end, 0, 0, 2048);
    run("music, odd pieces", s, music_start, music_end, 0, 0, 1021);
    /* after the headers (first 2 pages) to the page at JUMP_TO */
    run("seek", s, music_start, music_end, JUMP_FROM, JUMP_TO, 2048);
    ESP_LOGI(TAG, "done");
    vTaskDelete(NULL);
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    xTaskCreatePinnedToCore(test_task, "test", 20 * 1024, NULL, 5, NULL, 1);
}
