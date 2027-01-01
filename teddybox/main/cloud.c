/*
 * Cloud task and connections: picks the backend (teddyCloud, or the Boxine
 * cloud as opt-in fallback), keeps the time, runs the freshness check and
 * the names lookup, and serves the requests of the other parts one after
 * the other. Content downloads: cloud_download.c, "tonie placed" (claim):
 * cloud_claim.c. Shared internals: cloud_internal.h.
 */

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"

#include "esp_log.h"
#include "esp_system.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_tls.h"
#include "tls_slot.h"
#include "tls_write.h"
#include "tls_mfl.h"
#include "net_probe.h"
#include "tls_connect.h"
#include "mbedtls/x509_crt.h"
#include "nvs_flash.h"

#include "lwip/err.h"
#include "lwip/sockets.h"
#include "lwip/sys.h"
#include "lwip/netdb.h"
#include "lwip/dns.h"

#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "memdiag.h"
#include "mempeak.h"
#include "readahead.h"
#include "cloud.h"
#include "maint.h"
#include "wifi.h"
#include "playback.h"
#include "settings.h"
#include "freshness.h"
#include "tonie_names_tc.h"
#include "taskwatch.h"
#include "bootsel.h"
#include "sd_retry.h"
#include "cloud_internal.h"
#include "cloud_time.h"
#include "taf_verify.h"
#include "rtnl.h"

cloud_backend_t backends[BACKENDS];
volatile int active_backend = BACKEND_TEDDYCLOUD;
/* teddyCloud answers (time sync worked) and is the backend in use */
static volatile bool teddycloud_up = false;
/* wifi_generation() when the backend was chosen */
static volatile uint32_t backend_wifi = 0;

/* with an address for outside the box is expected to change networks, the
   address has to be chosen again in each */
static bool network_checked(void)
{
    return !backends[BACKEND_AWAY].host || backend_wifi == wifi_generation();
}
/* WiFi up and a backend answered (time request): downloads can start */
static volatile bool cloud_ready = false;
static char user_agent[64];

static const char *TAG = "Cloud";

uint8_t *client_der = NULL;
uint8_t *private_der = NULL;
size_t client_der_len = 0;
size_t private_der_len = 0;
static esp_app_desc_t running_app_info;
QueueHandle_t cloud_request_queue;

/********************************************************/
/* TLS connection handling                              */
/********************************************************/

static cloud_bufs_t *bufs;

cloud_bufs_t *cloud_bufs(void)
{
    if (!bufs)
    {
        bufs = heap_caps_malloc(sizeof(*bufs), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!bufs)
        {
            ESP_LOGE(TAG, "No memory for the request buffers (%u bytes)", (unsigned)sizeof(*bufs));
        }
    }
    return bufs;
}

uint8_t *cloud_header_buffer(void)
{
    cloud_bufs_t *b = cloud_bufs();
    return b ? b->header : NULL;
}

/* the caller holds the TLS slot (tls_slot.h) */
esp_tls_t *cloud_connect_teddycloud(void)
{
    /* never the Boxine cloud */
    if (!cloud_teddycloud_up() || !client_der)
    {
        return NULL;
    }
    cloud_backend_t *b = &backends[BACKEND_TEDDYCLOUD];
    esp_tls_cfg_t cfg = {
        .cacert_buf = b->ca,
        .cacert_bytes = b->ca_len,
        .clientcert_buf = client_der,
        .clientcert_bytes = client_der_len,
        .clientkey_buf = private_der,
        .clientkey_bytes = private_der_len,
        .timeout_ms = 10000,
        .common_name = b->tls_name,
        .skip_common_name = b->tls_name == NULL};
    bool peak = mempeak_enter("TLS handshake", 8000);
    readahead_squeeze(true);
    esp_tls_t *tls = esp_tls_init();
    if (tls && esp_tls_conn_new_sync(b->host, strlen(b->host), b->port, &cfg, tls) != 1)
    {
        esp_tls_conn_destroy(tls);
        tls = NULL;
    }
    readahead_squeeze(false);
    mempeak_leave(peak);
    if (tls)
    {
        tls_send_timeout(tls);
    }
    return tls;
}

/* while nothing comes, the request looks this often whether it is still
   wanted: with the 10 s of the handshake, a figure taken off while the WiFi
   was gone left the box busy with its download for up to a minute, and no
   other figure played */
#define CLOUD_READ_TIMEOUT_MS 1000
/* 1 minute without any data */
#define CLOUD_READ_IDLE_MAX 60
int cloud_taskwatch = -1;

/* a TLS request of the cloud task is running (see cloud_tls_busy) */
static int request_active = 0;

static esp_err_t cloud_request_do(cloud_req_t *req);

/* power off, see cloud_stop() */
static bool cloud_stopping;
/* entry server in use on the address for outside */
static tls_connect_t away_addr;

static bool request_unwanted(void *ctx)
{
    const cloud_req_t *req = ctx;
    return __atomic_load_n(&cloud_stopping, __ATOMIC_SEQ_CST) || (req->abort && __atomic_load_n(req->abort, __ATOMIC_RELAXED));
}

/* RTNL gives the slot up within 100 ms; the connection check of the setup
   page takes a few seconds, a firmware download from GitHub minutes */
#define CLOUD_SLOT_WAIT_MS 20000

esp_err_t cloud_request(cloud_req_t *req)
{
    __atomic_add_fetch(&request_active, 1, __ATOMIC_SEQ_CST);
    /* one TLS connection at a time (tls_slot.h): 28 Nov, the freshness
       handshake started while RTNL was still connected and free RAM fell to
       2.7 KB; 20 Dec, the old wait for RTNL (1 s) ran out during its
       handshake and both ran at once (#148) */
    bool slot = tls_slot_take("cloud request", CLOUD_SLOT_WAIT_MS);
    esp_err_t ret = slot ? cloud_request_do(req) : ESP_ERR_TIMEOUT;
    tls_slot_give(slot);
    __atomic_sub_fetch(&request_active, 1, __ATOMIC_SEQ_CST);
    return ret;
}

bool cloud_tls_busy(void)
{
    return cloud_download_busy() || __atomic_load_n(&request_active, __ATOMIC_SEQ_CST) > 0;
}

static esp_err_t cloud_request_do(cloud_req_t *req)
{
    esp_err_t ret = ESP_FAIL;
    cloud_bufs_t *b = cloud_bufs();
    if (!b)
    {
        return ESP_FAIL;
    }

    char auth_line[96] = "";
    char range_line[72] = "";
    char *request = b->request;
    char *url = b->url;

    if (req->auth)
    {
        snprintf(auth_line, sizeof(auth_line), "Authorization: BD %s\r\n", req->auth);
    }
    if (req->range_start)
    {
        if (req->if_range)
        {
            snprintf(range_line, sizeof(range_line), "Range: bytes=%" PRIu32 "-\r\nIf-Range: %" PRIu32 "\r\n",
                     req->range_start, req->if_range);
        }
        else
        {
            snprintf(range_line, sizeof(range_line), "Range: bytes=%" PRIu32 "-\r\n", req->range_start);
        }
    }
    if (snprintf(url, sizeof(b->url), "https://%s:%d%s", req->host, req->port, req->path) >= (int)sizeof(b->url))
    {
        ESP_LOGE(TAG, "URL too long: %s", req->path);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Connect to %s...", url);

    char body_line[48] = "";
    if (req->body)
    {
        snprintf(body_line, sizeof(body_line), "Content-Length: %u\r\n", (unsigned)req->body_len);
    }

    int request_n = snprintf(request, sizeof(b->request), "%s %s HTTP/1.1\r\n"
                       "Host: %s\r\n"
                       "%s"
                       "%s"
                       "%s"
                       "%s"
                       "User-Agent: %s\r\n"
                       "Connection: close\r\n"
                       "\r\n",
             req->body ? "POST" : "GET", req->path, req->host, auth_line, range_line, body_line, req->headers ? req->headers : "", user_agent);
    if (request_n >= (int)sizeof(b->request))
    {
        ESP_LOGE(TAG, "Request too long: %s", req->path);
        return ESP_FAIL;
    }

    // ESP_LOGI(TAG, "Header %s...", request);
    esp_tls_cfg_t cfg = {
        .cacert_buf = backends[active_backend].ca,
        .cacert_bytes = backends[active_backend].ca_len,
        .clientcert_buf = client_der,
        .clientcert_bytes = client_der_len,
        .clientkey_buf = private_der,
        .clientkey_bytes = private_der_len,
        .timeout_ms = 10000,
        .common_name = backends[active_backend].tls_name ? backends[active_backend].tls_name : backends[active_backend].sni,
        .skip_common_name = !backends[active_backend].tls_name && !backends[active_backend].sni};

    uint8_t *receive_buffer = b->rx;

    /* the handshake is one of the two big memory peaks, see mempeak.h */
    bool peak = mempeak_enter("TLS handshake", 8000);
    readahead_squeeze(true);
    bool away = active_backend == BACKEND_AWAY;
    esp_tls_t *tls = away ? NULL : esp_tls_init();
    tls_name_unchecked(backends[active_backend].sni != NULL);
    int connected_ok = away  ? tls_connect_any(req->host, req->port, &cfg, &away_addr, request_unwanted, req, &tls)
                       : tls ? esp_tls_conn_http_new_sync(url, &cfg, tls)
                             : -1;
    if (tls && connected_ok != 1)
    {
        esp_tls_conn_destroy(tls);
        tls = NULL;
    }
    tls_name_unchecked(false);
    readahead_squeeze(false);
    mempeak_leave(peak);
    if (!tls)
    {
        ESP_LOGE(TAG, "Connection failed...");
        goto exit;
    }

    ESP_LOGI(TAG, "Connection to '%s' established...", req->host);
    tls_send_timeout(tls);
    tls_receive_timeout(tls, CLOUD_READ_TIMEOUT_MS);

    req->sent = true;
    if (!tls_write_all(tls, request, strlen(request)) ||
        (req->body && !tls_write_all(tls, req->body, req->body_len)))
    {
        ESP_LOGE(TAG, "Sending the request failed");
        goto exit;
    }

    bool connected = true;
    int idle = 0;
    const int idle_max = req->idle_s ? req->idle_s * 1000 / CLOUD_READ_TIMEOUT_MS : CLOUD_READ_IDLE_MAX;

    ret = ESP_OK;

    while (connected)
    {
        int len = esp_tls_conn_read(tls, receive_buffer, HTTP_RECEIVE_SIZE);

        if (len == ESP_TLS_ERR_SSL_WANT_WRITE || len == ESP_TLS_ERR_SSL_WANT_READ)
        {
            /* the socket timeout (timeout_ms) passed without data; a server
               that stays silent must not keep the cloud task forever */
            bool abort = req->abort && __atomic_load_n(req->abort, __ATOMIC_RELAXED);
            if (++idle >= idle_max || abort)
            {
                away_addr.next = away && !abort;
                ESP_LOGE(TAG, "No data for %d s, %s", idle * CLOUD_READ_TIMEOUT_MS / 1000,
                         abort ? "not wanted any more" : "giving up the connection");
                if (req->connection_closed_cbr)
                {
                    req->connection_closed_cbr(req->connection_closed_ctx);
                }
                ret = ESP_FAIL;
                connected = false;
                continue;
            }
            if (idle % 10 == 0)
            {
                ESP_LOGI(TAG, "TLS socket idle");
            }
            continue;
        }
        idle = 0;

        if (len < 0)
        {
            ESP_LOGE(TAG, "esp_tls_conn_read returned [-0x%02X](%s)", -len, esp_err_to_name(len));
            away_addr.next = away;
            if (req->connection_closed_cbr)
            {
                req->connection_closed_cbr(req->connection_closed_ctx);
            }
            ret = ESP_FAIL;
            connected = false;
            continue;
        }

        if (len == 0)
        {
            connected = false;
            continue;
        }

        if (req->data_received_cbr)
        {
            esp_err_t cbr_ret = req->data_received_cbr(req->data_received_ctx, receive_buffer, len);

            switch (cbr_ret)
            {
            case ESP_OK:
                break;

            case ESP_FAIL:
                ret = ESP_FAIL;
                connected = false;
                continue;

            case CBR_CLOSE_OK:
                connected = false;
                continue;
            }
        }
    }

    ESP_LOGI(TAG, "connection closed");
    memdiag_log("after TLS");
    if (req->connection_closed_cbr)
    {
        req->connection_closed_cbr(req->connection_closed_ctx);
    }

exit:
    esp_tls_conn_destroy(tls);
    /* the request may carry the auth token */
    memset(b->request, 0, sizeof(b->request));
    memset(auth_line, 0, sizeof(auth_line));

    return ret;
}

/********************************************************/
/* time request handler                                 */
/********************************************************/

esp_err_t cloud_set_time(void)
{
    cloud_time_t answer = {0};
    http_parser_t http_parser_handler_ctx = {
        .http_status_cbr = &cloud_time_status_cbr,
        .http_data_cbr = &cloud_time_data_cbr,
        .ctx = &answer,
        .header_buffer = cloud_header_buffer()};
    if (!http_parser_handler_ctx.header_buffer)
    {
        return ESP_ERR_NO_MEM;
    }
    cloud_req_t req = {
        .host = CLOUD_HOST,
        .port = CLOUD_PORT,
        .path = "/v1/time",
        .idle_s = 10,
        .data_received_cbr = &http_parser_received_cbr,
        .data_received_ctx = &http_parser_handler_ctx};

    esp_err_t ret = cloud_request(&req);
    /* the request can work without a time in it: an error page of a proxy,
       another server on that port. That is not teddyCloud (#180) */
    time_t unixTime = cloud_time_result(&answer);
    if (!unixTime)
    {
        if (answer.status)
        {
            ESP_LOGE(TAG, "No time from %s:%d (HTTP %d), not used as cloud", CLOUD_HOST, CLOUD_PORT, answer.status);
        }
        return ret == ESP_OK ? ESP_FAIL : ret;
    }

    maint_clock_synced(unixTime);
    struct timeval tv = {
        .tv_sec = unixTime,
        .tv_usec = 0};
    if (settimeofday(&tv, NULL) == -1)
    {
        return ESP_FAIL;
    }

    char buffer[80];
    struct tm timeInfo;
    localtime_r(&unixTime, &timeInfo);
    strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeInfo);
    ESP_LOGI(TAG, "Current Date and Time: %s", buffer);
    return ESP_OK;
}

/********************************************************/
/* small POST requests with the response in memory      */
/********************************************************/

typedef struct
{
    uint8_t *buf;
    size_t size;
    size_t len;
    int status;
    bool overflow;
} cloud_mem_ctx_t;

static esp_err_t cloud_mem_status_cbr(void *ctx, int status_code)
{
    cloud_mem_ctx_t *m = (cloud_mem_ctx_t *)ctx;
    m->status = status_code;
    return status_code == 200 ? ESP_OK : ESP_FAIL;
}

static esp_err_t cloud_mem_data_cbr(void *ctx, uint8_t *data, size_t length)
{
    cloud_mem_ctx_t *m = (cloud_mem_ctx_t *)ctx;
    if (m->len + length > m->size)
    {
        m->overflow = true;
        return ESP_FAIL;
    }
    memcpy(m->buf + m->len, data, length);
    m->len += length;
    return ESP_OK;
}

esp_err_t cloud_post(const char *path, const uint8_t *body, size_t body_len, uint8_t *resp, size_t resp_size, size_t *resp_len)
{
    cloud_mem_ctx_t mem = {.buf = resp, .size = resp_size};
    http_parser_t parser = {
        .http_status_cbr = &cloud_mem_status_cbr,
        .http_data_cbr = &cloud_mem_data_cbr,
        .ctx = &mem,
        .header_buffer = cloud_header_buffer()};
    if (!parser.header_buffer)
    {
        return ESP_ERR_NO_MEM;
    }

    cloud_req_t req = {
        .host = CLOUD_HOST,
        .port = CLOUD_PORT,
        .path = path,
        .body = body,
        .body_len = body_len,
        .data_received_cbr = &http_parser_received_cbr,
        .data_received_ctx = &parser,
        .connection_closed_cbr = &http_parser_closed_cbr,
        .connection_closed_ctx = &parser};

    esp_err_t ret = cloud_request(&req);
    bool complete = parser.finished && parser.has_content_length && parser.received_data_length == parser.content_length;

    if (ret != ESP_OK || mem.status != 200 || mem.overflow || !complete)
    {
        ESP_LOGE(TAG, "POST %s failed: HTTP %d%s", path, mem.status, mem.overflow ? ", response too large" : "");
        return ESP_FAIL;
    }
    *resp_len = mem.len;
    return ESP_OK;
}

/********************************************************/
/* cloud request code, called from external code        */
/********************************************************/

const char *cloud_sni(const char *host)
{
    /* an IP address is no server name (RFC 6066) */
    return host[strspn(host, "0123456789.")] ? host : NULL;
}

bool cloud_is_enabled(void)
{
    return cloud_request_queue != NULL;
}

bool cloud_teddycloud_up(void)
{
    /* its web interface is plain HTTP: only in the network where teddyCloud was
       verified by its certificate */
    return teddycloud_up && network_checked();
}

bool cloud_backend_is_boxine(void)
{
    return active_backend == BACKEND_BOXINE;
}

bool cloud_is_ready(void)
{
    return cloud_ready && wifi_is_connected() && network_checked();
}

/********************************************************/
/* certificate loading                                  */
/********************************************************/

esp_err_t cloud_load_cert(const char *path, uint8_t **ptr, size_t *length)
{
    struct stat st;
    if (stat(path, &st) != 0)
    {
        ESP_LOGE(TAG, "Certificate %s not found", path);
        return ESP_FAIL;
    }

    FILE *ca = fopen(path, "rb");
    if (!ca)
    {
        ESP_LOGE(TAG, "Certificate %s not found", path);
        return ESP_FAIL;
    }

    *ptr = malloc(st.st_size);
    *length = st.st_size;
    if (!*ptr || fread(*ptr, *length, 1, ca) != 1)
    {
        ESP_LOGE(TAG, "Failed to read certificate");
        fclose(ca);
        free(*ptr);
        *ptr = NULL;
        *length = 0;
        return ESP_FAIL;
    }
    fclose(ca);
    ESP_LOGI(TAG, "Loaded '%s' with %d bytes", path, *length);

    return ESP_OK;
}

/* power off: no new step (freshness check, names, claim, downloads), all of
   which may use the SD card. Log 15: at a critical shutdown the background
   file check was stopped, which let the freshness check start; its opendir
   ran into the unmount and the box crashed (FatFs mutex deleted). */
static bool cloud_in_step;

bool cloud_stop(uint32_t wait_ms)
{
    __atomic_store_n(&cloud_stopping, true, __ATOMIC_SEQ_CST);
    /* a download is one long step: without this the wait ran out and the
       card stayed mounted (log 27, power off while a tonie downloaded) */
    cloud_download_abort_current();
    for (uint32_t t = 0; t < wait_ms; t += 50)
    {
        if (!__atomic_load_n(&cloud_in_step, __ATOMIC_SEQ_CST))
        {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return !__atomic_load_n(&cloud_in_step, __ATOMIC_SEQ_CST);
}

static void cloud_task(void *ctx)
{
    bool cloud_available = false;
    TickType_t next_try = xTaskGetTickCount();
    bool fc_done = false;
    TickType_t fc_last = 0;
    bool fc_played = false;
    TickType_t backend_since = 0;
    /* on the address for outside: when to look for the one at home again */
    uint32_t home_retry_ms = AWAY_PROBE_MS;
    cloud_taskwatch = taskwatch_add("cloud", 120000);
    while (true)
    {
        __atomic_store_n(&cloud_in_step, false, __ATOMIC_SEQ_CST);
        vTaskDelay(100 / portTICK_PERIOD_MS);
        taskwatch_feed(cloud_taskwatch);
        /* in a step first, then the check: cloud_stop() sets the flag first
           and then waits for no step, so one of the two sees the other */
        __atomic_store_n(&cloud_in_step, true, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&cloud_stopping, __ATOMIC_SEQ_CST))
        {
            /* a figure placed during the "battery empty" announcement: its
               download is refused, the playback waited for it for good and
               the card stayed mounted */
            cloud_content_req_t *late;
            if (xQueueReceive(cloud_request_queue, &late, 0) == pdTRUE)
            {
                cloud_download_serve(late, false);
            }
            continue;
        }

        /* another network: choose the address again */
        if (cloud_available && wifi_is_connected() && !network_checked())
        {
            cloud_available = false;
            /* now, not after the new choice: that sets backend_wifi first */
            teddycloud_up = false;
            next_try = xTaskGetTickCount();
        }
        /* on the address for outside: back as soon as the one at home answers.
           The plain TCP probe keeps the connection that works meanwhile */
        else if (cloud_available && active_backend == BACKEND_AWAY)
        {
            if (!pb_is_playing() && !pb_settling() && xTaskGetTickCount() - backend_since >= pdMS_TO_TICKS(home_retry_ms))
            {
                backend_since = xTaskGetTickCount();
                home_retry_ms = AWAY_PROBE_MS;
                if (wifi_is_connected() &&
                    net_probe(backends[BACKEND_TEDDYCLOUD].host, backends[BACKEND_TEDDYCLOUD].port, HOME_PROBE_TIMEOUT_MS))
                {
                    cloud_available = false;
                    next_try = xTaskGetTickCount();
                }
            }
        }
        /* on the fallback: try to get back to teddyCloud from time to time */
        else if (cloud_available && active_backend != BACKEND_TEDDYCLOUD && backends[BACKEND_TEDDYCLOUD].host &&
                 xTaskGetTickCount() - backend_since >= pdMS_TO_TICKS(BACKEND_RETRY_PREFERRED_MS))
        {
            cloud_available = false;
            next_try = xTaskGetTickCount();
        }

        if (wifi_is_connected() && !cloud_available && (int32_t)(xTaskGetTickCount() - next_try) >= 0)
        {
            int previous = active_backend;
            uint32_t wifi = wifi_generation();
            home_retry_ms = AWAY_PROBE_MS;
            for (int b = 0; b < BACKENDS && !cloud_available; b++)
            {
                if (!backends[b].host)
                {
                    continue;
                }
                if (b == BACKEND_TEDDYCLOUD && backends[BACKEND_AWAY].host)
                {
                    /* in another network the TLS connection would wait 10 s */
                    if (!net_probe(backends[b].host, backends[b].port, HOME_PROBE_TIMEOUT_MS))
                    {
                        ESP_LOGI(TAG, "No answer from %s, trying the address for outside", backends[b].host);
                        continue;
                    }
                    /* another device with this address: no handshake with it every minute */
                    home_retry_ms = BACKEND_RETRY_PREFERRED_MS;
                }
                active_backend = b;
                ESP_LOGI(TAG, "Try to get time from %s (%s:%d)", backends[b].name, CLOUD_HOST, CLOUD_PORT);
                cloud_available = (cloud_set_time() == ESP_OK);
            }
            if (cloud_available)
            {
                backend_since = xTaskGetTickCount();
                backend_wifi = wifi;
                if (active_backend == BACKEND_AWAY)
                {
                    ESP_LOGI(TAG, "teddyCloud reached at its address for outside: content only, no remote control, figure names and live events");
                }
                if (active_backend == BACKEND_BOXINE)
                {
                    ESP_LOGW(TAG, "Using the manufacturer cloud directly (fallback)");
                }
                /* at home and outside it is the same teddyCloud */
                if ((active_backend == BACKEND_BOXINE) != (previous == BACKEND_BOXINE))
                {
                    /* other backend, other content versions: check freshness there too */
                    fc_done = false;
                }
            }
            else
            {
                active_backend = previous;
            }
            next_try = xTaskGetTickCount() + pdMS_TO_TICKS(10000);
        }

        if (cloud_available)
        {
            /* never far in the past: after 124 days it would look like the future */
            next_try = xTaskGetTickCount();
        }
        teddycloud_up = cloud_available && active_backend == BACKEND_TEDDYCLOUD;
        cloud_ready = cloud_available && wifi_is_connected();
        /* names, freshness and claim wait for a tonie start to settle (#148: at a start the
           names, the time request and RTNL ran next to the decoder start) */
        bool settling = pb_settling();
        if (cloud_teddycloud_up() && !settling)
        {
            /* names of the tonies from teddyCloud's web API (plain HTTP, short) */
            tonie_names_tc_step();
        }

        /* freshness check after boot, then every freshness_interval minutes
           and after a tonie was removed (at most every 15 minutes), between
           downloads; not while something plays, a TLS handshake next to the
           decoder is the tightest spot for the internal RAM */
        bool playing = pb_is_playing();
        if (playing)
        {
            fc_played = true;
        }
        TickType_t fc_age = xTaskGetTickCount() - fc_last;
        /* the minutes outside: pdMS_TO_TICKS() counts in 32 bits, from 358
           minutes on the interval became a few seconds or minutes */
        TickType_t fc_interval = settings_get()->freshness_min * pdMS_TO_TICKS(FRESHNESS_MINUTE_MS);
        bool after_play = fc_played && fc_age >= pdMS_TO_TICKS(FRESHNESS_AFTER_PLAY_MIN * FRESHNESS_MINUTE_MS);
        /* and not while a file is checked in the background (its buffers and
           stack): 28 Nov, end of a tonie: check of the new download, RTNL
           connection and this handshake together left 1.4 KB, WiFi could
           not allocate a buffer */
        /* nor while a figure was just placed and its decoder is about to start,
           and pb_is_busy(): a playback that is just ending starts that check
           when it closes its file (#148) */
        if (cloud_available && !playing && !settling && !pb_is_busy() && !taf_verify_running() &&
            (!fc_done || fc_age >= fc_interval || after_play))
        {
            fc_played = false;
            fc_last = xTaskGetTickCount();
            fc_done = freshness_run() == ESP_OK;
            if (!fc_done)
            {
                /* retry in a minute, not in a loop */
                fc_done = true;
                fc_last = xTaskGetTickCount() - fc_interval + pdMS_TO_TICKS(FRESHNESS_MINUTE_MS);
            }
        }

        if (!settling)
        {
            cloud_claim_step(cloud_available);
        }

        cloud_content_req_t *req;
        if (xQueueReceive(cloud_request_queue, &req, 0) != pdTRUE)
        {
            continue;
        }

        /* every request gets an answer, otherwise the playback side would wait forever */
        bool connection_failed = cloud_download_serve(req, cloud_available);

        if (connection_failed)
        {
            /* check reachability again before the next request; a figure
               placed meanwhile waits for that instead of failing at once */
            cloud_available = false;
            cloud_ready = false;
        }
    }
    vTaskDelete(NULL);
}

static void cloud_init_user_agent(void)
{
    esp_ota_get_partition_description(esp_ota_get_running_partition(), &running_app_info);
    esp_app_desc_t ofw;
    if (settings_get()->user_agent_original && bootsel_get_original_desc(&ofw))
    {
        /* same format as the original firmware: "<project>/<version>" */
        snprintf(user_agent, sizeof(user_agent), "%s/%s", ofw.project_name, ofw.version);
        ESP_LOGW(TAG, "Sending the original firmware's user agent '%s'", user_agent);
    }
    else
    {
        if (settings_get()->user_agent_original)
        {
            ESP_LOGW(TAG, "No original firmware found, using the TeddyBox user agent");
        }
        snprintf(user_agent, sizeof(user_agent), "toniebox-esp32-teddybox/%s", running_app_info.version);
    }
}

bool cloud_ca_is_teddycloud(const uint8_t *der, size_t len)
{
    /* teddyCloud names its own root "TeddyCloud Root CA" (src/cert.c) */
    mbedtls_x509_crt crt;
    mbedtls_x509_crt_init(&crt);
    bool tc = false;
    if (mbedtls_x509_crt_parse_der(&crt, der, len) == 0)
    {
        char subject[128];
        if (mbedtls_x509_dn_gets(subject, sizeof(subject), &crt.subject) > 0)
        {
            tc = strstr(subject, "TeddyCloud") != NULL;
        }
    }
    mbedtls_x509_crt_free(&crt);
    return tc;
}

#define FLASH_CA "/spiflash/cert/ca.der"

/* teddyCloud's CA (by name, or the same bytes as the CA used for teddyCloud) */
static bool ca_is_teddycloud_or_same(const uint8_t *der, size_t len)
{
    if (cloud_ca_is_teddycloud(der, len))
    {
        return true;
    }
    const settings_t *s = settings_get();
    if (!s->cloud_host[0] || !strcmp(s->ca_path, FLASH_CA))
    {
        return false; /* compared with itself: says nothing */
    }
    uint8_t *tc = NULL;
    size_t tc_len = 0;
    bool same = false;
    if (cloud_load_cert(s->ca_path, &tc, &tc_len) == ESP_OK)
    {
        same = tc_len == len && !memcmp(tc, der, len);
        free(tc);
    }
    return same;
}

bool cloud_boxine_ca_keep(void)
{
    settings_t *s = settings_get_mutable();
    if (!s->boxine_fallback || (s->boxine_ca[0] && strcmp(s->boxine_ca, FLASH_CA)))
    {
        return false; /* off, or an own CA file is set */
    }
    uint8_t *ca = NULL;
    size_t len = 0;
    if (cloud_load_cert(FLASH_CA, &ca, &len) != ESP_OK)
    {
        return false;
    }
    if (ca_is_teddycloud_or_same(ca, len))
    {
        /* patched box: cloud_init says what to do */
        free(ca);
        return false;
    }
    mkdir("/sdcard/teddybox", S_IRWXU);
    FILE *f = fopen(CLOUD_BOXINE_CA_FILE, "wb");
    bool ok = f && fwrite(ca, len, 1, f) == 1;
    if (f)
    {
        ok = (fclose(f) == 0) && ok;
    }
    free(ca);
    if (!ok)
    {
        ESP_LOGW(TAG, "Could not copy the original CA to the SD card, the one in flash is used");
        unlink(CLOUD_BOXINE_CA_FILE);
        return false;
    }
    snprintf(s->boxine_ca, sizeof(s->boxine_ca), "%s", CLOUD_BOXINE_CA_FILE);
    ESP_LOGI(TAG, "Original CA from flash copied to '%s'", CLOUD_BOXINE_CA_FILE);
    return true;
}

static void teddycloud_backends(const settings_t *s)
{
    backends[BACKEND_TEDDYCLOUD] = (cloud_backend_t){.name = "teddyCloud", .host = s->cloud_host, .port = s->cloud_port};
    if (cloud_load_cert(s->ca_path, &backends[BACKEND_TEDDYCLOUD].ca, &backends[BACKEND_TEDDYCLOUD].ca_len) != ESP_OK)
    {
        cloud_load_cert("/spiflash/cert/ca.der", &backends[BACKEND_TEDDYCLOUD].ca, &backends[BACKEND_TEDDYCLOUD].ca_len);
    }
    if (s->cloud_host_away[0])
    {
        /* the same server, so the same CA */
        backends[BACKEND_AWAY] = backends[BACKEND_TEDDYCLOUD];
        backends[BACKEND_AWAY].name = "teddyCloud (outside)";
        backends[BACKEND_AWAY].host = s->cloud_host_away;
        backends[BACKEND_AWAY].port = s->cloud_port_away;
        backends[BACKEND_AWAY].sni = cloud_sni(s->cloud_host_away);
    }
}

cloud_tc_ready_t cloud_teddycloud_prepare(void)
{
    if (cloud_is_enabled())
    {
        return CLOUD_TC_BUSY;
    }
    const settings_t *s = settings_get();
    if (!s->cloud_enabled || !s->cloud_host[0])
    {
        return CLOUD_TC_NO_HOST;
    }
    if ((!client_der && cloud_load_cert("/spiflash/cert/client.der", &client_der, &client_der_len) != ESP_OK) ||
        (!private_der && cloud_load_cert("/spiflash/cert/private.der", &private_der, &private_der_len) != ESP_OK))
    {
        return CLOUD_TC_NO_CERT;
    }
    free(backends[BACKEND_TEDDYCLOUD].ca); /* of an earlier try, shared with BACKEND_AWAY */
    memset(backends, 0, sizeof(backends));
    teddycloud_backends(s);
    const cloud_backend_t *tc = &backends[BACKEND_TEDDYCLOUD];
    if (!tc->ca || !cloud_ca_is_teddycloud(tc->ca, tc->ca_len))
    {
        return CLOUD_TC_NO_CA;
    }
    active_backend = BACKEND_TEDDYCLOUD;
    cloud_init_user_agent();
    return CLOUD_TC_READY;
}

void cloud_init(void)
{
    esp_log_level_set(TAG, ESP_LOG_INFO);

    cloud_init_user_agent();

    if (cloud_boxine_ca_keep() && settings_save_ini(SETTINGS_INI_PATH) != 0)
    {
        ESP_LOGW(TAG, "Could not save the settings");
    }
    const settings_t *s = settings_get();
    if (s->cloud_enabled)
    {
        teddycloud_backends(s);
    }
    if (s->boxine_fallback && s->boxine_host[0])
    {
        /* SNI and host name check like the original firmware */
        cloud_backend_t *bx = &backends[BACKEND_BOXINE];
        *bx = (cloud_backend_t){.name = "Boxine", .host = s->boxine_host, .port = 443, .tls_name = s->boxine_host};
        const char *ca = s->boxine_ca[0] ? s->boxine_ca : FLASH_CA;
        const cloud_backend_t *tc = &backends[BACKEND_TEDDYCLOUD];
        if (cloud_load_cert(ca, &bx->ca, &bx->ca_len) != ESP_OK)
        {
            ESP_LOGE(TAG, "Manufacturer-cloud fallback off: no CA in '%s'", ca);
            bx->host = NULL;
        }
        else if (cloud_ca_is_teddycloud(bx->ca, bx->ca_len) ||
                 (tc->ca && tc->ca_len == bx->ca_len && !memcmp(tc->ca, bx->ca, bx->ca_len)))
        {
            /* the box was patched for teddyCloud: every Boxine connection
               would fail the server check */
            ESP_LOGE(TAG, "Manufacturer-cloud fallback off: '%s' is the CA of teddyCloud, not of the manufacturer cloud. "
                          "Put the original one (teddyCloud: certs/client/ca.der) on the SD card, "
                          "setup page Advanced or boxine_ca in teddybox.ini", ca);
            free(bx->ca);
            bx->ca = NULL;
            bx->host = NULL;
        }
    }

    if (!backends[BACKEND_TEDDYCLOUD].host && !backends[BACKEND_BOXINE].host)
    {
        ESP_LOGI(TAG, "No cloud configured, playing local content only");
        return;
    }
    active_backend = backends[BACKEND_TEDDYCLOUD].host ? BACKEND_TEDDYCLOUD : BACKEND_BOXINE;

    cloud_request_queue = xQueueCreate(4, sizeof(cloud_content_req_t *));

    ESP_LOGI(TAG, "Cloud: teddyCloud %s, manufacturer-cloud fallback %s, user agent '%s'",
             backends[BACKEND_TEDDYCLOUD].host ? backends[BACKEND_TEDDYCLOUD].host : "-",
             backends[BACKEND_BOXINE].host ? backends[BACKEND_BOXINE].host : "off", user_agent);
    if (backends[BACKEND_AWAY].host)
    {
        ESP_LOGI(TAG, "teddyCloud outside the home network: %s:%u", backends[BACKEND_AWAY].host, backends[BACKEND_AWAY].port);
    }
    cloud_load_cert("/spiflash/cert/client.der", &client_der, &client_der_len);
    cloud_load_cert("/spiflash/cert/private.der", &private_der, &private_der_len);

    xTaskCreate(&cloud_task, "[TB] cloud", 5000, NULL, 5, NULL);
}
