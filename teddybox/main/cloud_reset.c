/* Releases the box at the manufacturer, see cloud_reset.h */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_mac.h"

#include "cloud_internal.h"
#include "cloud_reset.h"

static const char *TAG = "Release";

static int state = CR_IDLE;
static int status;

static esp_err_t status_cbr(void *ctx, int code)
{
    *(int *)ctx = code;
    return CBR_CLOSE_OK; /* the body is only {} */
}

static cloud_reset_state_t send_reset(void)
{
    switch (cloud_boxine_prepare())
    {
    case CLOUD_BOXINE_READY:
        break;
    case CLOUD_BOXINE_NO_CA:
        return CR_NO_CA;
    case CLOUD_BOXINE_NO_CERT:
        return CR_NO_CERT;
    default:
        return CR_NO_CONN;
    }
    http_parser_t parser = {
        .http_status_cbr = &status_cbr,
        .ctx = &status,
        .header_buffer = cloud_header_buffer()};
    if (!parser.header_buffer)
    {
        return CR_NO_CONN;
    }
    /* as the original sends it: no body, the box's MAC in X-Toniebox */
    uint8_t mac[6];
    char headers[40];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(headers, sizeof(headers), "X-Toniebox: %02x%02x%02x%02x%02x%02x\r\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    cloud_req_t req = {
        .host = CLOUD_HOST,
        .port = CLOUD_PORT,
        .path = "/v1/cloud-reset",
        .body = (const uint8_t *)"", /* makes it a POST */
        .body_len = 0,
        .headers = headers,
        .idle_s = 20,
        .data_received_cbr = &http_parser_received_cbr,
        .data_received_ctx = &parser,
        .connection_closed_cbr = &http_parser_closed_cbr,
        .connection_closed_ctx = &parser};
    cloud_request(&req);
    if (status)
    {
        return status == 200 ? CR_OK : CR_REFUSED;
    }
    return req.sent ? CR_NO_ANSWER : CR_NO_CONN;
}

static void reset_task(void *arg)
{
    (void)arg;
    cloud_reset_state_t r = send_reset();
    ESP_LOGW(TAG, "Release at the manufacturer: %s, HTTP %d", cloud_reset_state_name(r), status);
    ESP_LOGI(TAG, "Stack left: %u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    __atomic_store_n(&state, r, __ATOMIC_SEQ_CST);
    vTaskDelete(NULL);
}

bool cloud_reset_start(void)
{
    if (__atomic_load_n(&state, __ATOMIC_SEQ_CST) == CR_RUNNING)
    {
        return true;
    }
    esp_log_level_set(TAG, ESP_LOG_INFO);
    status = 0;
    __atomic_store_n(&state, CR_RUNNING, __ATOMIC_SEQ_CST);
    /* the handshake needs the stack, as in cloud_check.c */
    if (xTaskCreate(reset_task, "[TB] release", 10240, NULL, 5, NULL) != pdPASS)
    {
        __atomic_store_n(&state, CR_IDLE, __ATOMIC_SEQ_CST);
        return false;
    }
    return true;
}

cloud_reset_state_t cloud_reset_get(int *http)
{
    cloud_reset_state_t st = __atomic_load_n(&state, __ATOMIC_SEQ_CST);
    if (http)
    {
        *http = st == CR_RUNNING ? 0 : status;
    }
    return st;
}

const char *cloud_reset_state_name(cloud_reset_state_t st)
{
    static const char *const name[] = {"idle", "running", "ok", "no_ca", "no_cert", "no_conn", "no_answer", "refused"};
    return name[st];
}
