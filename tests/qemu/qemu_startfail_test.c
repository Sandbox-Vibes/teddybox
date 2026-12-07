/* QEMU test of pipeline_reset_after_fail(): the CELT decoder task cannot be
   created (internal RAM taken by a hog), audio_pipeline_run() fails. Without
   the reset a second run says "already started" and decodes nothing (the box
   played no tonie until a restart); with it, the run after freeing the RAM
   decodes the jingle completely. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "audio_pipeline.h"
#include "audio_element.h"
#include "tb_opus_dec.h"
#include "pipeline_reset.h"

static const char *TAG = "SFTEST";
bool wifi_is_connected(void) { return false; }
extern const uint8_t jingle_start[] asm("_binary_jingle_ogg_start"), jingle_end[] asm("_binary_jingle_ogg_end");
static size_t pos;
static uint32_t bytes;

static int rd_cb(audio_element_handle_t el, char *buf, int len, TickType_t t, void *ctx)
{
    size_t left = jingle_end - jingle_start - pos;
    if (!left)
    {
        return AEL_IO_DONE;
    }
    if ((size_t)len > left)
    {
        len = left;
    }
    memcpy(buf, jingle_start + pos, len);
    pos += len;
    return len;
}
static int wr_cb(audio_element_handle_t el, char *buf, int len, TickType_t t, void *ctx)
{
    bytes += len;
    return len;
}

/* take internal RAM until the largest free block is below the decoder stack */
#define HOGS 64
static void *hog[HOGS];
static void hog_take(void)
{
    for (int i = 0; i < HOGS; i++)
    {
        size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (big < TB_OPUS_TASK_STACK - 2048)
        {
            break;
        }
        hog[i] = heap_caps_malloc(big - 1024, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    ESP_LOGI(TAG, "largest free block now %u (decoder stack %u)",
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)TB_OPUS_TASK_STACK);
}
static void hog_give(void)
{
    for (int i = 0; i < HOGS; i++)
    {
        free(hog[i]);
        hog[i] = NULL;
    }
}

/* pos and bytes are set to 0 before the run: the decoder runs at a high
   priority and may be through before this looks */
static bool decode_ok(audio_pipeline_handle_t p, audio_element_handle_t dec)
{
    for (int i = 0; i < 200; i++)
    {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (bytes && audio_element_get_state(dec) >= AEL_STATE_STOPPED)
        {
            break;
        }
    }
    bool ok = pos == (size_t)(jingle_end - jingle_start) && bytes > 0;
    ESP_LOGI(TAG, "read %u of %u bytes, %u bytes PCM", (unsigned)pos, (unsigned)(jingle_end - jingle_start),
             (unsigned)bytes);
    return ok;
}

static int fails;
#define CHECK(what, cond)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        bool c_ = (cond);                                                                                              \
        ESP_LOGI(TAG, "%s %s", c_ ? "ok  " : "FAIL", what);                                                            \
        fails += !c_;                                                                                                  \
    } while (0)

static void scenario(bool with_reset)
{
    audio_pipeline_cfg_t pc = DEFAULT_AUDIO_PIPELINE_CONFIG();
    audio_pipeline_handle_t p = audio_pipeline_init(&pc);
    audio_element_handle_t dec = tb_opus_dec_init(0, configMAX_PRIORITIES - 1);
    audio_pipeline_register(p, dec, "dec");
    const char *tags[1] = {"dec"};
    audio_pipeline_link(p, &tags[0], 1);
    audio_element_set_read_cb(dec, rd_cb, NULL);
    audio_element_set_write_cb(dec, wr_cb, NULL);

    hog_take();
    esp_err_t r = audio_pipeline_run(p);
    hog_give();
    CHECK(with_reset ? "reset: run fails without memory" : "old: run fails without memory", r != ESP_OK);
    if (with_reset)
    {
        pipeline_reset_after_fail(p);
    }
    else
    {
        /* what pb_pipeline_reset did before */
        audio_pipeline_stop(p);
        audio_pipeline_wait_for_stop(p);
        audio_pipeline_terminate(p);
    }
    pos = 0;
    bytes = 0;
    r = audio_pipeline_run(p);
    bool ok = r == ESP_OK && decode_ok(p, dec);
    if (with_reset)
    {
        CHECK("reset: the next run decodes the whole file", ok);
        /* and a normal stop and a third run still work */
        audio_pipeline_stop(p);
        audio_pipeline_wait_for_stop(p);
        audio_pipeline_terminate(p);
        audio_pipeline_reset_ringbuffer(p);
        audio_pipeline_reset_elements(p);
        pos = 0;
        bytes = 0;
        r = audio_pipeline_run(p);
        CHECK("reset: a normal stop and another run work", r == ESP_OK && decode_ok(p, dec));
    }
    else
    {
        CHECK("old: the next run decodes nothing (the bug)", !ok);
    }
    audio_pipeline_stop(p);
    audio_pipeline_wait_for_stop(p);
    audio_pipeline_terminate(p);
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    scenario(false);
    scenario(true);
    ESP_LOGI(TAG, "%s", fails ? "FAILED" : "ALL OK");
    while (1)
    {
        vTaskDelay(1000);
    }
}
