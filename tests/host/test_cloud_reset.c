/* cloud_reset.c: the request as the original sends it, once, and what the
   setup page is told about each way it can end */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cloud_internal.h"
#include "cloud_reset.h"
#include "net_probe.h"

static int fails;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    fails += !ok;
}
TickType_t xTaskGetTickCount(void) { return 0; }

cloud_backend_t backends[BACKENDS];
volatile int active_backend;
static cloud_tc_ready_t ready;
static bool with_away, home_up;
cloud_tc_ready_t cloud_teddycloud_prepare(void)
{
    memset(backends, 0, sizeof(backends));
    if (ready == CLOUD_TC_READY)
    {
        backends[BACKEND_TEDDYCLOUD] = (cloud_backend_t){.host = "teddycloud", .port = 443};
        if (with_away)
        {
            backends[BACKEND_AWAY] = (cloud_backend_t){.host = "outside", .port = 10000};
        }
        /* must never be used, whatever is in it */
        backends[BACKEND_BOXINE] = (cloud_backend_t){.host = "manufacturer", .port = 443};
    }
    return ready;
}
bool net_probe(const char *host, uint16_t port, int timeout_ms)
{
    check(!strcmp(host, "teddycloud") && port == 443 && timeout_ms > 0, "probes the address at home");
    return home_up;
}
static uint8_t header[MAX_HTTP_HEADER_SIZE + 1];
static bool no_memory;
uint8_t *cloud_header_buffer(void) { return no_memory ? NULL : header; }

static int requests, manufacturer;
static bool as_original, connects;
static const char *last_host, *connects_to, *answer;
esp_err_t cloud_request(cloud_req_t *req)
{
    requests++;
    last_host = req->host;
    manufacturer += active_backend == BACKEND_BOXINE || !strcmp(req->host, "manufacturer");
    as_original = !strcmp(req->path, "/v1/cloud-reset") && req->body && !req->body_len &&
                  !req->auth && !req->range_start && !strcmp(req->headers, "X-Toniebox: a1b2c3d43a7f\r\n");
    if (connects_to && strcmp(connects_to, req->host))
    {
        return ESP_FAIL;
    }
    if (!connects)
    {
        return ESP_FAIL;
    }
    req->sent = true;
    usleep(20000);
    if (answer)
    {
        /* in two pieces */
        size_t n = strlen(answer), a = n / 3;
        esp_err_t r = req->data_received_cbr(req->data_received_ctx, (uint8_t *)answer, a);
        if (r == ESP_OK)
        {
            r = req->data_received_cbr(req->data_received_ctx, (uint8_t *)answer + a, n - a);
        }
        if (r != ESP_OK)
        {
            return r == CBR_CLOSE_OK ? ESP_OK : ESP_FAIL;
        }
    }
    req->connection_closed_cbr(req->connection_closed_ctx);
    return ESP_FAIL;
}

static cloud_reset_state_t run(cloud_tc_ready_t r, bool c, const char *a, int *http)
{
    ready = r;
    connects = c;
    answer = a;
    requests = 0;
    as_original = false;
    if (!cloud_reset_start() || !cloud_reset_start()) /* pressed twice */
    {
        return CR_IDLE;
    }
    cloud_reset_state_t st;
    for (int i = 0; (st = cloud_reset_get(http)) == CR_RUNNING && i < 5000; i++)
    {
        usleep(1000);
    }
    return st;
}

#define OK_ANSWER "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: 2\r\n\r\n{}"
#define HOST(h) (last_host && !strcmp(last_host, h))

int main(void)
{
    int http = -1;
    check(cloud_reset_get(&http) == CR_IDLE && !http, "nothing by itself");
    check(run(CLOUD_TC_READY, true, OK_ANSWER, &http) == CR_OK && http == 200, "200: teddyCloud has it");
    check(as_original && requests == 1 && HOST("teddycloud"), "as the original sends it, once, to teddyCloud");
    check(run(CLOUD_TC_READY, true, "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n", &http) == CR_REFUSED && http == 403, "403: refused");
    check(run(CLOUD_TC_READY, true, NULL, &http) == CR_NO_ANSWER && !http, "sent, no answer: unclear, the 403 before is forgotten");
    check(requests == 1, "not repeated by itself");
    check(run(CLOUD_TC_READY, true, "nonsense\r\n\r\n", &http) == CR_NO_ANSWER && !http, "no HTTP: unclear");
    check(run(CLOUD_TC_READY, false, NULL, &http) == CR_NO_CONN && requests == 1, "no connection: nothing was sent, no other address tried");
    check(run(CLOUD_TC_NO_HOST, true, NULL, &http) == CR_NO_HOST && !requests, "no teddyCloud: no request");
    check(run(CLOUD_TC_NO_CA, true, NULL, &http) == CR_NO_CA && !requests, "not teddyCloud's CA: no request");
    check(run(CLOUD_TC_NO_CERT, true, NULL, &http) == CR_NO_CERT && !requests, "no box certificate: no request");
    check(run(CLOUD_TC_BUSY, true, NULL, &http) == CR_NO_CONN && !requests, "the cloud task runs: no request");

    with_away = true;
    home_up = true;
    check(run(CLOUD_TC_READY, true, OK_ANSWER, &http) == CR_OK && requests == 1 && HOST("teddycloud"), "at home: not to the address for outside");
    check(run(CLOUD_TC_READY, true, NULL, &http) == CR_NO_ANSWER && requests == 1, "at home, no answer: not sent a second time outside");
    connects_to = "outside";
    check(run(CLOUD_TC_READY, true, OK_ANSWER, &http) == CR_OK && requests == 2 && HOST("outside"), "another device at home: outside");
    home_up = false;
    check(run(CLOUD_TC_READY, true, OK_ANSWER, &http) == CR_OK && requests == 1 && HOST("outside"), "nothing at home: outside at once");
    check(run(CLOUD_TC_READY, false, NULL, &http) == CR_NO_CONN && requests == 1, "nothing anywhere");
    no_memory = true;
    check(run(CLOUD_TC_READY, true, NULL, &http) == CR_NO_CONN && !requests, "no memory: no request");
    for (int i = CR_IDLE; i <= CR_REFUSED; i++)
    {
        check(cloud_reset_state_name(i)[0] != 0, "has a name");
    }
    check(!manufacturer, "never to the manufacturer cloud");
    printf("cloud_reset: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
