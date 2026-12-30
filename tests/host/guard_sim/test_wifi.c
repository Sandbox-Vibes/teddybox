/* the event handlers of wifi.c: WPS only on a box without a stored network, and
   the known networks are tried for good. Driver, timer and events are simulated. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
typedef const char *esp_event_base_t;
typedef void *esp_timer_handle_t;
typedef struct { struct { uint8_t ssid[32], password[64]; } sta; } wifi_config_t;
typedef struct { int ap_cred_cnt; struct { uint8_t ssid[32], passphrase[64]; } ap_cred[3]; } wifi_event_sta_wps_er_success_t;
typedef struct { int type; } esp_wps_config_t;
typedef struct { struct { int ip; } ip_info; } ip_event_got_ip_t;
#define WPS_CONFIG_INIT_DEFAULT(t) {0}
#define ESP_OK 0
#define ESP_EVENT_DEFINE_BASE(x) static esp_event_base_t x = #x
#define ESP_ERROR_CHECK(x) do { if (x) { puts("FAIL ESP_ERROR_CHECK"); fails++; } } while (0)
#define ESP_LOGI(t, ...) ((void)0)
#define IPSTR ""
#define IP2STR(x) 0
#define WIFI_IF_STA 0
enum { WIFI_EVENT_STA_START, WIFI_EVENT_STA_CONNECTED, WIFI_EVENT_STA_DISCONNECTED, WIFI_EVENT_STA_WPS_ER_SUCCESS,
       WIFI_EVENT_STA_WPS_ER_FAILED, WIFI_EVENT_STA_WPS_ER_TIMEOUT, WIFI_EVENT_STA_WPS_ER_PBC_OVERLAP };
#define WIFI_NVS_SLOTS 7
#define MAX_RETRY_ATTEMPTS 2
static const char *TAG = "WiFi";
static int fails, connects, wps_on, wps_starts, saved, posts, post_fails;
static int64_t timer_us;
static char tried[33];
static int esp_wifi_wps_enable(void *c) { return wps_on++ ? -1 : 0; }
static int esp_wifi_wps_start(int t) { wps_starts++; return 0; }
static int esp_wifi_wps_disable(void) { wps_on = 0; return 0; }
static int esp_wifi_connect(void) { connects++; return 0; }
static int esp_wifi_set_config(int i, wifi_config_t *c) { memcpy(tried, c->sta.ssid, 32); return 0; }
static int esp_wifi_get_config(int i, wifi_config_t *c) { return 0; }
static int esp_timer_start_once(esp_timer_handle_t t, uint64_t us) { if (timer_us) return 1; timer_us = us; return 0; }
static int esp_event_post(esp_event_base_t b, int id, void *d, int n, int w) { if (post_fails) { post_fails--; return 1; } posts++; return 0; }
void wifi_save_nvs(void);
#include "wifi_copy.c"
void wifi_save_nvs(void) { wps_pending_save = false; saved++; creds[0] = wps_cred; creds_num = 1; creds_idx = 1; }

#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static void ev(int id) { wifi_event_handler(NULL, NULL, id, NULL); }
static void timer(void)
{
    CHECK(timer_us > 0);
    timer_us = 0;
    retry_timer_cb(NULL);
    if (!timer_us) retry_event_handler(NULL, NULL, 0, NULL);
}
int main(void)
{
    ip_event_got_ip_t ip = {0};
    /* two stored networks, both away for hours: never WPS, both tried again and again */
    strcpy((char *)creds[0].sta.ssid, "home"), strcpy((char *)creds[1].sta.ssid, "holiday"), creds_num = 2;
    ev(WIFI_EVENT_STA_START);
    for (int round = 0; round < 500; round++)
    {
        CHECK(!strcmp(tried, "home"));
        for (int i = 0; i < 3; i++) ev(WIFI_EVENT_STA_DISCONNECTED);
        CHECK(!strcmp(tried, "holiday") && !timer_us);
        for (int i = 0; i < 3; i++) ev(WIFI_EVENT_STA_DISCONNECTED);
        CHECK(timer_us == RETRY_PAUSE_US);
        ev(WIFI_EVENT_STA_DISCONNECTED); /* one more during the pause */
        post_fails = round == 7; /* the event queue is full once */
        timer();
        if (round == 7) { CHECK(timer_us == 1000000); timer(); }
    }
    CHECK(!wps_starts && connects == 1 + 500 * 6);
    ev(WIFI_EVENT_STA_CONNECTED);
    got_ip_event_handler(NULL, NULL, 0, &ip);
    CHECK(wifi_is_connected());
    /* connected during the pause: left alone */
    int c = connects;
    retry_event_handler(NULL, NULL, 0, NULL);
    CHECK(connects == c);
    ev(WIFI_EVENT_STA_DISCONNECTED);
    CHECK(connects == c + 1 && !wifi_is_connected());

    /* a new box: WPS, also after a time without a press and with two routers at once */
    creds_num = creds_idx = 0;
    ev(WIFI_EVENT_STA_START);
    CHECK(wps_starts == 1 && wps_on);
    ev(WIFI_EVENT_STA_WPS_ER_TIMEOUT);
    ev(WIFI_EVENT_STA_WPS_ER_PBC_OVERLAP);
    ev(WIFI_EVENT_STA_WPS_ER_FAILED);
    CHECK(wps_starts == 4 && wps_on);
    wifi_event_sta_wps_er_success_t s = {1, {{"new", "example"}}};
    wifi_event_handler(NULL, NULL, WIFI_EVENT_STA_WPS_ER_SUCCESS, &s);
    ev(WIFI_EVENT_STA_CONNECTED);
    CHECK(!wps_on && saved == 1);
    /* that network goes away: it is stored now, no WPS any more */
    timer_us = 0;
    for (int i = 0; i < 3; i++) ev(WIFI_EVENT_STA_DISCONNECTED);
    CHECK(timer_us == RETRY_PAUSE_US && wps_starts == 4);
    timer();
    CHECK(!strcmp(tried, "new"));
    printf("WiFi and WPS: %d failed\n", fails);
    return fails != 0;
}
