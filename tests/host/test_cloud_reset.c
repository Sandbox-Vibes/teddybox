/* cloud_reset.c: the request as the original sends it, once, and what the
   setup page is told about each way it can end */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cloud_internal.h"
#include "cloud_reset.h"

static int fails;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    fails += !ok;
}
TickType_t xTaskGetTickCount(void) { return 0; }

cloud_backend_t backends[2] = {{.host = "teddycloud"}, {.host = "manufacturer", .port = 443}};
volatile int active_backend;
static cloud_boxine_ready_t ready;
cloud_boxine_ready_t cloud_boxine_prepare(void)
{
    if (ready == CLOUD_BOXINE_READY)
    {
        active_backend = BACKEND_BOXINE;
    }
    return ready;
}
static uint8_t header[MAX_HTTP_HEADER_SIZE + 1];
static bool no_memory;
uint8_t *cloud_header_buffer(void) { return no_memory ? NULL : header; }

static int requests;
static bool as_original, connects;
static const char *answer;
esp_err_t cloud_request(cloud_req_t *req)
{
    requests++;
    as_original = !strcmp(req->host, "manufacturer") && !strcmp(req->path, "/v1/cloud-reset") && req->body && !req->body_len &&
                  !req->auth && !req->range_start && !strcmp(req->headers, "X-Toniebox: a1b2c3d43a7f\r\n");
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

static cloud_reset_state_t run(cloud_boxine_ready_t r, bool c, const char *a, int *http)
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

int main(void)
{
    int http = -1;
    check(cloud_reset_get(&http) == CR_IDLE && !http, "nothing by itself");
    check(run(CLOUD_BOXINE_READY, true, "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: 2\r\n\r\n{}", &http) == CR_OK && http == 200,
          "200: released");
    check(as_original && requests == 1, "as the original sends it, once");
    check(run(CLOUD_BOXINE_READY, true, "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n", &http) == CR_REFUSED && http == 403, "403: refused");
    check(run(CLOUD_BOXINE_READY, true, NULL, &http) == CR_NO_ANSWER && !http, "sent, no answer: unclear, the 403 before is forgotten");
    check(requests == 1, "not repeated by itself");
    check(run(CLOUD_BOXINE_READY, true, "nonsense\r\n\r\n", &http) == CR_NO_ANSWER && !http, "no HTTP: unclear");
    check(run(CLOUD_BOXINE_READY, false, NULL, &http) == CR_NO_CONN, "no connection: nothing was sent");
    check(run(CLOUD_BOXINE_NO_CA, true, NULL, &http) == CR_NO_CA && !requests, "only teddyCloud's CA: no request");
    check(run(CLOUD_BOXINE_NO_CERT, true, NULL, &http) == CR_NO_CERT && !requests, "no box certificate: no request");
    check(run(CLOUD_BOXINE_BUSY, true, NULL, &http) == CR_NO_CONN && !requests, "the cloud task runs: no request");
    no_memory = true;
    check(run(CLOUD_BOXINE_READY, true, NULL, &http) == CR_NO_CONN && !requests, "no memory: no request");
    for (int i = CR_IDLE; i <= CR_REFUSED; i++)
    {
        check(cloud_reset_state_name(i)[0] != 0, "has a name");
    }
    printf("cloud_reset: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
