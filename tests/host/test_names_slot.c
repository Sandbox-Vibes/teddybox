/* tonie_names_tc.c: the request for a figure name takes its turn with the
   TLS connections (tls_slot.c). In log 17 it ran next to the RTNL handshake
   and 740 bytes were left (#148) */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freshness.h"
#include "playback.h"
#include "settings.h"
#include "tls_slot.h"
#include "tonie_names.h"
#include "tonie_names_tc.h"

static int fails;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    fails += !ok;
}

static int64_t now_us = 1000000;
int64_t esp_timer_get_time(void)
{
    return now_us;
}
size_t heap_caps_get_largest_free_block(unsigned caps)
{
    (void)caps;
    return 100000;
}
static settings_t settings = {.cloud_host = "tc.example", .tc_web_port = 80};
const settings_t *settings_get(void)
{
    return &settings;
}

static uint64_t uid = 0xE004035000000001ULL;
uint64_t pb_get_current_uid(void)
{
    return uid;
}
char *pb_build_filename(uint64_t id)
{
    (void)id;
    return strdup("/sdcard/CONTENT/01000000/500304E0");
}
bool freshness_uid_from_names(const char *dir, const char *file, uint64_t *out)
{
    (void)dir, (void)file, (void)out;
    return false;
}
bool tonie_name_lookup(uint64_t id, char *out, size_t n)
{
    (void)id, (void)out, (void)n;
    return false;
}
void tonie_names_clean(char *s, size_t max)
{
    (void)s, (void)max;
}
bool tonie_names_set(const char *file, uint64_t id, const char *name)
{
    (void)file, (void)id, (void)name;
    return true;
}

static int requests;
static bool slot_held; /* while the request ran */
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg)
{
    (void)cfg;
    requests++;
    slot_held = tls_slot_holder() && !strcmp(tls_slot_holder(), "names");
    return (esp_http_client_handle_t)&requests;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len)
{
    (void)c, (void)len;
    return ESP_OK;
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c)
{
    (void)c;
    return 0;
}
int esp_http_client_get_status_code(esp_http_client_handle_t c)
{
    (void)c;
    return 200;
}
int esp_http_client_read(esp_http_client_handle_t c, char *buf, int len)
{
    (void)c, (void)buf, (void)len;
    return 0;
}
esp_err_t esp_http_client_close(esp_http_client_handle_t c)
{
    (void)c;
    return ESP_OK;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c)
{
    (void)c;
    return ESP_OK;
}
cJSON *cJSON_Parse(const char *s)
{
    (void)s;
    return NULL;
}
cJSON *cJSON_GetObjectItem(const cJSON *o, const char *k)
{
    (void)o, (void)k;
    return NULL;
}
char *cJSON_GetStringValue(const cJSON *o)
{
    (void)o;
    return NULL;
}
void cJSON_Delete(cJSON *o)
{
    (void)o;
}

int main(void)
{
    bool rtnl = tls_slot_take("RTNL", 0);
    tonie_names_tc_step();
    check(rtnl && requests == 0, "no request while a TLS connection is open");
    check(!tls_slot_wanted(), "and it does not push the connection out");
    tls_slot_give(rtnl);

    now_us += 5 * 1000000LL;
    tonie_names_tc_step();
    check(requests == 0, "not again at once");

    now_us += 30 * 1000000LL;
    tonie_names_tc_step();
    check(requests == 1, "asked for the same figure 30 s later");
    check(slot_held, "the request holds the slot");
    check(tls_slot_holder() == NULL, "the slot is free afterwards");

    now_us += 60 * 1000000LL;
    tonie_names_tc_step();
    check(requests == 1, "each figure once per start");
    return fails != 0;
}
