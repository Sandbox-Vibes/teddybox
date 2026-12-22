#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "esp_app_desc.h"
#include "rtnl.h"
#include "taf_verify.h"
#include "cloud.h"
#include "playback.h"
#include "tls_slot.h"
#include "settings.h"
#include "dac3100.h"

static const char *TAG = "RTNL";

/* connection closed after this long without events (frees its RAM) */
#define RTNL_IDLE_CLOSE_MS (60 * 1000)
/* after a failed connection, events are dropped for this long */
#define RTNL_RETRY_MS (30 * 1000)
#define RTNL_QUEUE_LEN 16

typedef struct
{
    uint8_t log3;
    uint8_t len;
    uint32_t a; /* log2: function group, log3: type */
    uint32_t b; /* log2: function */
    int64_t uptime_ms;
    uint32_t datetime;
    uint8_t payload[RTNL_PAYLOAD_MAX];
} rtnl_item_t;

static QueueHandle_t rtnl_queue;
static uint32_t rtnl_sequence;

static void rtnl_put(rtnl_item_t *it)
{
    if (!rtnl_queue || !settings_get()->rtnl)
    {
        return;
    }
    it->uptime_ms = esp_timer_get_time() / 1000;
    it->datetime = (uint32_t)time(NULL);
    xQueueSend(rtnl_queue, it, 0); /* full: dropped */
}

static void rtnl_log2(uint32_t group, uint32_t func, const void *payload, size_t len)
{
    rtnl_item_t it = {.log3 = 0, .a = group, .b = func, .len = len > RTNL_PAYLOAD_MAX ? RTNL_PAYLOAD_MAX : len};
    memcpy(it.payload, payload, it.len);
    rtnl_put(&it);
}

void rtnl_event(uint32_t type)
{
    rtnl_item_t it = {.log3 = 1, .a = type};
    rtnl_put(&it);
}

void rtnl_tag(uint64_t uid, bool valid)
{
    uint8_t p[8];
    rtnl_payload_uid(p, uid);
    rtnl_log2(RTNL2_FUGR_TAG, valid ? RTNL2_FUNC_TAG_VALID : RTNL2_FUNC_TAG_INVALID, p, sizeof(p));
}

void rtnl_tag_removed(uint64_t uid)
{
    uint8_t p[8];
    rtnl_payload_uid(p, uid);
    rtnl_log2(RTNL2_FUGR_TAG, RTNL2_FUNC_TAG_VALID_REMOVED, p, sizeof(p));
}

void rtnl_audio_id(uint32_t audio_id)
{
    uint8_t p[4];
    rtnl_payload_u32le(p, audio_id);
    rtnl_log2(RTNL2_FUGR_AUDIO_A, RTNL2_FUNC_AUDIO_ID, p, sizeof(p));
}

void rtnl_volume(int percent)
{
    uint8_t p[12];
    rtnl_payload_volume(p, dac3100_volume_half_db(percent), dac3100_volume_index(percent));
    rtnl_log2(RTNL2_FUGR_VOLUME, RTNL2_FUNC_VOLUME_CHANGE, p, sizeof(p));
}

static bool rtnl_write(esp_tls_t *tls, const uint8_t *buf, size_t len)
{
    size_t done = 0;
    while (done < len)
    {
        int r = esp_tls_conn_write(tls, buf + done, len - done);
        if (r >= 0)
        {
            done += r;
        }
        else if (r != ESP_TLS_ERR_SSL_WANT_READ && r != ESP_TLS_ERR_SSL_WANT_WRITE)
        {
            return false;
        }
    }
    return true;
}

static size_t rtnl_encode(uint8_t *out, const rtnl_item_t *it)
{
    if (it->log3)
    {
        return rtnl_encode_log3(out, it->datetime, it->a);
    }
    return rtnl_encode_log2(out, it->uptime_ms, rtnl_sequence++, it->a, it->b, it->payload, it->len);
}

/* the RTNL connection is open or its handshake runs (the background check
   of a new file waits for it to close) */
static volatile bool rtnl_connected = false;

bool rtnl_is_connected(void)
{
    return rtnl_connected;
}

/* the connection holds the TLS slot (tls_slot.h) and gives way to every
   other TLS user and to the background check of a new file (8 KB buffer
   and its stack). 28 Nov, end of a tonie: RTNL connected while the check
   ran, the heap was left fragmented (largest block 7.9 KB for minutes
   afterwards) */
static bool rtnl_must_wait(void)
{
    return tls_slot_wanted() || cloud_tls_busy() || taf_verify_running();
}

static void rtnl_close(esp_tls_t **tls, bool *slot)
{
    if (*tls)
    {
        esp_tls_conn_destroy(*tls);
        *tls = NULL;
    }
    rtnl_connected = false;
    tls_slot_give(*slot);
    *slot = false;
}

/* wait until the connection may be opened: nothing else needs the RAM, the
   playback start is over, the slot is free. Returns whether the slot was
   taken; false when RTNL was switched off meanwhile */
static bool rtnl_wait_for_slot(void)
{
    bool said = false;
    while (settings_get()->rtnl)
    {
        if (!rtnl_must_wait() && !pb_settling())
        {
            if (tls_slot_take("RTNL", 0))
            {
                /* checked again with the slot held: a request could have
                   come in between */
                if (!rtnl_must_wait() && !pb_settling())
                {
                    return true;
                }
                tls_slot_give(true);
            }
        }
        if (!said)
        {
            ESP_LOGD(TAG, "Waiting to connect (%s)", pb_settling() ? "playback start" : "other TLS user");
            said = true;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    return false;
}

static void rtnl_task(void *arg)
{
    esp_log_level_set(TAG, ESP_LOG_INFO);
    esp_tls_t *tls = NULL;
    bool slot = false;
    int64_t last_us = 0, retry_after_us = 0;
    static uint8_t buf[RTNL_FRAME_MAX];
    rtnl_item_t it;

    while (true)
    {
        if (tls && rtnl_must_wait())
        {
            /* another TLS user or the file check needs the RAM of this
               connection (about 10 KB); events wait in the queue */
            ESP_LOGI(TAG, "%s needs the memory, closing the connection",
                     taf_verify_running() ? "File check" : "Cloud request");
            rtnl_close(&tls, &slot);
        }
        if (xQueueReceive(rtnl_queue, &it, tls ? pdMS_TO_TICKS(100) : portMAX_DELAY) != pdTRUE)
        {
            if (tls && esp_timer_get_time() - last_us > RTNL_IDLE_CLOSE_MS * 1000LL)
            {
                ESP_LOGI(TAG, "Idle, closing the connection");
                rtnl_close(&tls, &slot);
            }
            continue;
        }
        if (!settings_get()->rtnl)
        {
            if (tls)
            {
                rtnl_close(&tls, &slot);
            }
            continue;
        }
        if (!tls)
        {
            if (esp_timer_get_time() < retry_after_us)
            {
                continue; /* dropped */
            }
            /* connect after the playback start and after other requests;
               events queue up meanwhile (dropped when the queue is full) */
            slot = rtnl_wait_for_slot();
            if (!slot)
            {
                continue;
            }
            /* counts as connected while the handshake runs: it needs the
               most RAM, the file check waits for it to end */
            rtnl_connected = true;
            tls = cloud_connect_teddycloud();
            if (!tls)
            {
                rtnl_close(&tls, &slot);
                /* teddyCloud not (yet) reachable or not the backend in use */
                retry_after_us = esp_timer_get_time() + RTNL_RETRY_MS * 1000LL;
                continue;
            }
            ESP_LOGI(TAG, "Connected to teddyCloud (stack left %u)", (unsigned)uxTaskGetStackHighWaterMark(NULL));
            /* firmware version first, as the original does after connecting */
            const esp_app_desc_t *app = esp_app_get_description();
            char ver[48];
            snprintf(ver, sizeof(ver), "TeddyBox %s", app->version);
            size_t n = rtnl_encode_log2(buf, esp_timer_get_time() / 1000, rtnl_sequence++, RTNL2_FUGR_FIRMWARE,
                                        RTNL2_FUNC_FIRMWARE_VERSION, (const uint8_t *)ver, strlen(ver));
            if (!rtnl_write(tls, buf, n))
            {
                rtnl_close(&tls, &slot);
                continue;
            }
        }
        size_t n = rtnl_encode(buf, &it);
        if (!rtnl_write(tls, buf, n))
        {
            ESP_LOGW(TAG, "Connection lost");
            rtnl_close(&tls, &slot);
            continue;
        }
        ESP_LOGD(TAG, "sent %s %u/%u", it.log3 ? "log3" : "log2", (unsigned)it.a, (unsigned)it.b);
        last_us = esp_timer_get_time();
    }
}

void rtnl_init(void)
{
    if (rtnl_queue)
    {
        return;
    }
    rtnl_queue = xQueueCreate(RTNL_QUEUE_LEN, sizeof(rtnl_item_t));
    xTaskCreatePinnedToCore(rtnl_task, "[TB] RTNL", 4096 /* 3 KB used (TLS connect) */, NULL, 3, NULL, 0);
}
