/* What teddyCloud's web interface answers: cmd.json for the remote control
   and getTagInfo for the names, with any status, in pieces or cut off. No
   command may run twice, and every value must be in its range. */
#include <assert.h>
#include <stdlib.h>
#include "portal_stub.h"
#include "nvs.h"
#define NVS_READWRITE 1
int nvs_set_i64(nvs_handle_t h, const char *k, int64_t v);
int nvs_get_i64(nvs_handle_t h, const char *k, int64_t *v);
int nvs_commit(nvs_handle_t h);
#include "../../../teddybox/main/tc_remote.c"
#undef POLL_MS
#define TAG TAG_NAMES
#include "../../../teddybox/main/tonie_names_tc.c"
#undef TAG

static const uint8_t *in;
static size_t in_len;
static int status, piece;
struct client { int dummy; };
static int clients;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) { (void)c; clients++; return malloc(sizeof(struct client)); }
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len) { return status == 0 ? -1 : 0; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return -1; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return status; }
int esp_http_client_read(esp_http_client_handle_t c, char *buf, int len)
{
    size_t n = in_len < (size_t)len ? in_len : (size_t)len;
    n = n < (size_t)piece ? n : (size_t)piece;
    memcpy(buf, in, n);
    in += n;
    in_len -= n;
    return n;
}
int esp_http_client_write(esp_http_client_handle_t c, const char *buf, int len) { return len; }
void esp_http_client_cleanup(esp_http_client_handle_t c) { clients--; free(c); }

void sim_log(char level, const char *tag, const char *fmt, ...)
{
    char s[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof(s), fmt, ap);
    va_end(ap);
}
static int64_t now_us = 1;
int64_t esp_timer_get_time(void) { return now_us; }
static settings_t settings = {.cloud_host = "tc", .tc_web_port = 80, .cloud_enabled = true, .tc_remote = true};
const settings_t *settings_get(void) { return &settings; }
settings_t *settings_get_mutable(void) { return &settings; }
void box_cmd_exec(ha_cmd_t cmd, int v, const char *who) { assert(v >= -1000000 && v <= 1000000); }
void box_state_collect(ha_state_t *st, box_name_cache_t *n) {}
bool box_state_differs(const ha_state_t *a, const ha_state_t *b) { return false; }
void box_diag_collect(box_diag_t *b) {}
void ctrl_request_volume_max(int a, int b) { assert((a == -1 || (a >= 10 && a <= 100)) && (b == -1 || (b >= 10 && b <= 100))); }
void ctrl_request_volume_min(int v) { assert(v == -64 || (v >= -40 && v <= -20)); }
void ctrl_request_save(void) {}
int ctrl_get_speaker_eq(void) { return 0; }
int ctrl_get_led_brightness(void) { return 0; }
bool crashlog_delete(void) { return true; }
bool mempeak_busy(void) { return false; }
bool cloud_tls_busy(void) { return false; }
bool cloud_teddycloud_up(void) { return true; }
bool taf_verify_running(void) { return false; }
bool pb_settling(void) { return false; }
bool pb_is_playing(void) { return false; }
bool wifi_is_connected(void) { return true; }
const esp_partition_t *esp_ota_get_running_partition(void) { return NULL; }
uint64_t pb_get_current_uid(void) { return 0; }
char *pb_build_filename(uint64_t uid) { return strdup("/sdcard/CONTENT/01000000/500304E0"); }
bool freshness_uid_from_names(const char *d, const char *f, uint64_t *u) { return false; }
bool tls_slot_take(const char *who, uint32_t ms) { return true; }
void tls_slot_give(bool taken) {}
int nvs_set_i64(nvs_handle_t h, const char *k, int64_t v) { return 0; }
int nvs_get_i64(nvs_handle_t h, const char *k, int64_t *v) { return -1; }
int nvs_commit(nvs_handle_t h) { return 0; }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2)
    {
        return 0;
    }
    static const int codes[] = {200, 200, 200, 200, 200, 0, 404, 500};
    status = codes[data[0] & 7];
    piece = data[1] & 1 ? 1 + (data[1] >> 1) : 100000;
    in = data + 2;
    in_len = size - 2;
    if (data[0] & 8)
    {
        mkdir("/tmp/tb_names_fuzz", 0700);
        tried_n = 0;
        fetch(0xE004035000000001ULL);
        char name[TONIE_NAME_LEN];
        tonie_name_lookup(0xE004035000000001ULL, name, sizeof(name));
    }
    else
    {
        cmd_done = 0;
        poll_commands();
        int64_t done = cmd_done;
        in = data + 2;
        in_len = size - 2;
        assert(poll_commands() <= 0 && cmd_done == done);
    }
    assert(clients == 0);
    return 0;
}
