/* cloud_claim.c: who hears about a placed figure. teddyCloud only with
   claim, the Boxine cloud only with boxine_claim (and never about tags that
   are not original figures), and nobody before a backend has answered */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cloud.h"
#include "cloud_internal.h"
#include "settings.h"
#include "wifi.h"

#define TONIE 0xE004035000000001ULL
#define OWN_TAG 0xE004010000000001ULL
static const uint8_t token[32] = {0xAB, [31] = 0xCD}, zeros[32];

static int fails;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    fails += !ok;
}

static settings_t settings;
const settings_t *settings_get(void) { return &settings; }
cloud_backend_t backends[2] = {{.host = "teddycloud", .port = 443}, {.host = "manufacturer", .port = 443}};
volatile int active_backend;
static uint8_t header[MAX_HTTP_HEADER_SIZE + 1];
uint8_t *cloud_header_buffer(void) { return header; }
static bool wifi = true;
bool wifi_is_connected(void) { return wifi; }
static TickType_t now;
TickType_t xTaskGetTickCount(void) { return now; }
/* as in cloud_download.c */
bool cloud_tag_is_custom(uint64_t uid, const uint8_t *t)
{
    return (uid >> 40) != 0xE00403 || (t && !memcmp(t, zeros, 32));
}

static int sent;
static char host[32], path[40], auth[80];
static const char *answer;
static esp_err_t last;
esp_err_t cloud_request(cloud_req_t *req)
{
    sent++;
    snprintf(host, sizeof(host), "%s", req->host);
    snprintf(path, sizeof(path), "%s", req->path);
    snprintf(auth, sizeof(auth), "%s", req->auth);
    check(!req->body, "a GET");
    last = req->data_received_cbr(req->data_received_ctx, (uint8_t *)answer, strlen(answer));
    return last == ESP_FAIL ? ESP_FAIL : ESP_OK;
}

/* places a figure; the backend answers up_ms later; how many requests in 2 min */
static int place(int backend, bool claim, bool bx_claim, bool fallback, uint64_t uid, const uint8_t *t, int up_ms)
{
    settings.claim = claim;
    settings.boxine_claim = bx_claim;
    settings.boxine_fallback = fallback;
    sent = 0;
    host[0] = path[0] = 0;
    active_backend = BACKEND_TEDDYCLOUD; /* until another one has answered */
    cloud_claim(uid, t);
    for (int ms = 0; ms < 120000; ms += 100, now += 100)
    {
        if (ms >= up_ms)
        {
            active_backend = backend;
        }
        cloud_claim_step(ms >= up_ms);
        if (ms < 5000 && sent)
        {
            check(0, "sent while the playback starts");
        }
    }
    return sent;
}

int main(void)
{
    enum { TC = BACKEND_TEDDYCLOUD, BX = BACKEND_BOXINE };
    answer = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
    check(place(TC, false, false, true, TONIE, token, 0) == 0, "all off: teddyCloud hears nothing");
    check(place(BX, false, false, true, TONIE, token, 0) == 0, "all off: the manufacturer hears nothing");
    check(place(TC, true, false, true, TONIE, token, 0) == 1 && !strcmp(host, "teddycloud"), "claim: teddyCloud, once");
    check(!strcmp(path, "/v1/claim/01000000500304E0") && !strncmp(auth, "AB00", 4) && strlen(auth) == 64 && !strcmp(auth + 62, "CD"),
          "UID byte by byte from its low end, the token");
    check(place(BX, true, false, true, TONIE, token, 0) == 0, "claim alone: never the manufacturer");
    answer = "HTTP/1.1 204 No Content\r\nServer: nginx\r\n\r\n";
    check(place(BX, false, true, true, TONIE, token, 0) == 1 && !strcmp(host, "manufacturer"), "boxine_claim: the manufacturer, once");
    check(last == CBR_CLOSE_OK, "204 without a length: done at once");
    check(place(TC, false, true, true, TONIE, token, 0) == 0, "boxine_claim alone: not teddyCloud");
    check(place(BX, false, true, true, OWN_TAG, token, 0) == 0, "own tag: never the manufacturer");
    check(place(BX, false, true, true, TONIE, zeros, 0) == 0, "no token: never the manufacturer");
    check(place(TC, true, true, true, OWN_TAG, token, 0) == 1, "own tag: teddyCloud may know");
    check(place(BX, false, true, false, TONIE, token, 0) == 0, "boxine_claim without the fallback: nothing");
    check(place(BX, false, true, true, TONIE, token, 20000) == 1, "teddyCloud away, fallback after 20 s: still sent");
    check(place(BX, true, false, true, TONIE, token, 20000) == 0, "the same with claim only: not sent");
    check(place(BX, false, true, true, TONIE, token, 70000) == 0, "no backend for a minute: given up");
    wifi = false;
    check(place(BX, true, true, true, TONIE, token, 0) == 0, "no WiFi: nothing");
    printf("cloud_claim: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
