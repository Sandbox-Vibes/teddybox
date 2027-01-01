/* The setup page's API as a whole: every address with any query and body,
   bodies that end early or come in pieces, failing allocations and SD
   errors. Every answer must be valid JSON, nothing may be lost, and saved
   settings must be the same after the next start. */
#define SIM_INTERNAL
#include "../box_sim/sim_io.h"
#include "../box_sim/sim.h"
#include "portal_stub.h"
#include <cJSON.h>
#include "backup.h"
#include "portal_guard.h"
#include "bootsel.h"
#include "cloud_check.h"
#include "cloud_reset.h"
#include "discharge_rec.h"
#include "fw_fetch.h"
#include "ofw_patch.h"
#include "ota.h"
#include "crashlog.h"
#include "playback.h"
#include "settings.h"
#include "setup_portal.h"
#include "tonie_seen.h"

#ifndef SETUP_SIM /* ../setup_sim has its own of what is left out */
void sim_log(char level, const char *tag, const char *fmt, ...)
{
    char s[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof(s), fmt, ap); /* reads the arguments */
    va_end(ap);
    if (getenv("SIM_VERBOSE"))
    {
        printf("%c %s: %s\n", level, tag, s);
    }
}
void sim_bug(const char *file, int line, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "BUG %s:%d: ", file, line);
    vfprintf(stderr, fmt, ap);
    fputs("\n", stderr);
    va_end(ap);
    abort();
}
void sim_sleep(long long ms) { (void)ms; } /* a slow card (sd.c) */
unsigned sim_rnd(unsigned n)
{
    static unsigned s = 1;
    s = s * 1103515245 + 12345;
    return (s >> 8) % n;
}

#endif
/* heap_check() looks for leaks */
const char *__asan_default_options(void) { return "detect_leaks=0"; }

/* --- web server */
static const uint8_t *in;
static size_t in_len;
static int piece, timeouts;
static char out[70000];
static size_t out_len;
static bool json;
static httpd_uri_t uris[60];
static int n_uris;
esp_err_t httpd_register_uri_handler(httpd_handle_t h, const httpd_uri_t *u) { (void)h; uris[n_uris++] = *u; return ESP_OK; }
int httpd_req_recv(httpd_req_t *r, char *buf, size_t len)
{
    (void)r;
#ifdef SETUP_SIM
    slow_network();
#endif
    if (timeouts && sim_rnd(3) == 0)
    {
        return HTTPD_SOCK_ERR_TIMEOUT;
    }
    size_t n = len < in_len ? len : in_len;
    n = n < (size_t)piece ? n : (size_t)piece;
    memcpy(buf, in, n);
    in += n;
    in_len -= n;
    return n; /* 0: the connection is closed */
}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r, const char *field, char *val, size_t size)
{
    const char *v = !strcmp(field, "Host") ? r->host : r->origin;
    if (!v)
    {
        return ESP_ERR_NOT_FOUND;
    }
    snprintf(val, size, "%s", v);
    return strlen(v) < size ? ESP_OK : ESP_FAIL;
}
/* as ESP-IDF's: the value is cut to the buffer (an error, but filled) */
esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *buf, size_t len)
{
    if (!r->query[0])
    {
        return ESP_ERR_NOT_FOUND;
    }
    snprintf(buf, len, "%s", r->query);
    return strlen(r->query) < len ? ESP_OK : ESP_FAIL;
}
esp_err_t httpd_query_key_value(const char *q, const char *key, char *val, size_t size)
{
    size_t k = strlen(key);
    while (q && *q)
    {
        const char *end = strchr(q, '&');
        size_t n = end ? (size_t)(end - q) : strlen(q);
        if (n > k && q[k] == '=' && !strncasecmp(q, key, k))
        {
            snprintf(val, size, "%.*s", (int)(n - k - 1), q + k + 1);
            return n - k - 1 < size ? ESP_OK : ESP_FAIL;
        }
        q = end ? end + 1 : NULL;
    }
    return ESP_ERR_NOT_FOUND;
}
esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *buf, ssize_t len)
{
    (void)r;
    size_t n = !buf ? 0 : len < 0 ? strlen(buf) : (size_t)len;
    if (out_len + n >= sizeof(out))
    {
        BUG("answer too long");
    }
    memcpy(out + out_len, buf ? buf : "", n);
    out_len += n;
    out[out_len] = 0;
    return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *r, const char *buf, ssize_t len) { return httpd_resp_send_chunk(r, buf, len); }

/* --- the rest of the box */
#ifndef SETUP_SIM
int64_t esp_timer_get_time(void) { static int64_t t; return t += 1000; }
#endif
static esp_partition_t slot = {.label = "ota_1"};
const esp_partition_t *esp_ota_get_running_partition(void) { return &slot; }
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *r)
{
    /* names of networks are any bytes */
    for (int i = 0; i < 5; i++)
    {
        for (int k = 0; k < 32; k++)
        {
            r[i].ssid[k] = in_len ? in[(i * 32 + k) % in_len] : 'a';
        }
        r[i].rssi = i * 7 % 5;
    }
    *n = 5;
    return ESP_OK;
}
void mbedtls_x509_crt_init(mbedtls_x509_crt *c) { memset(c, 0, sizeof(*c)); }
int mbedtls_x509_crt_parse(mbedtls_x509_crt *c, const unsigned char *d, size_t len)
{
    if (len < 4 || (d[0] != 0x30 && d[0] != '-'))
    {
        return -1;
    }
    c->raw.p = malloc(len);
    c->raw.len = len;
    memcpy(c->raw.p, d, len);
    return 0;
}
void mbedtls_x509_crt_free(mbedtls_x509_crt *c) { free(c->raw.p); c->raw.p = NULL; }
int mbedtls_x509_dn_gets(char *b, size_t n, const int *subject) { (void)subject; return snprintf(b, n, "O=x, CN=\"test\", C=DE"); }
bool cloud_ca_is_teddycloud(const uint8_t *der, size_t len) { return len > 4 && der[4] == 1; }
bool cloud_boxine_ca_keep(void) { return false; }
int cloud_load_cert(const char *path, uint8_t **buf, size_t *len)
{
    FILE *f = strncmp(path, "/sdcard", 7) ? NULL : sim_fopen(path, "rb");
    if (!f)
    {
        return -1;
    }
    *buf = sim_alloc(8192, "cert", 1);
    *len = *buf ? sim_fread(*buf, 1, 8192, f) : 0;
    sim_fclose(f);
    if (!*len)
    {
        sim_free(*buf);
        *buf = NULL;
        return -1;
    }
    return 0;
}
static char ssid_now[33];
void wifi_get_last_ssid(char *s, size_t n) { snprintf(s, n, "%s", ssid_now); }
esp_err_t wifi_store_credentials(const char *s, const char *p)
{
    if (!s[0] || strlen(s) > 32 || strlen(p) > 64)
    {
        BUG("WiFi");
    }
    snprintf(ssid_now, sizeof(ssid_now), "%s", s);
    return ESP_OK;
}
bool cloud_check_start(const char *host, uint16_t port, bool away) { (void)port, (void)away; return strlen(host) < 1000; }
bool cloud_check_get(cloud_check_item_t it[CC_COUNT], const char **key[])
{
    static const char *k[CC_COUNT] = {"a", "b", "c", "d", "e", "f"};
    memset(it, 0, CC_COUNT * sizeof(*it));
    *key = k;
    return false;
}
/* ../test_cloud_reset.c checks the request itself */
static bool told;
bool cloud_reset_start(void) { told = true; return true; }
cloud_reset_state_t cloud_reset_get(int *http) { *http = 0; return told ? CR_RUNNING : CR_IDLE; }
const char *cloud_reset_state_name(cloud_reset_state_t st) { return st == CR_RUNNING ? "running" : "idle"; }
static dis_curve_t curve;
const dis_curve_t *discharge_curve(void) { return &curve; }
const discharge_stats_t *discharge_last(void) { return NULL; }
void discharge_reset(void) {}
void discharge_learned(int *c, int *p) { *c = *p = 0; }
void audio_board_hw_status(bool *sd, bool *dac, bool *accel, bool *nfc) { *sd = *dac = *accel = *nfc = true; }
const char *audio_board_accel_part(void) { return "LIS3DH"; }
bool ear_released = true;
bool backup_unlocked(httpd_req_t *r) { (void)r; return ear_released; }
esp_err_t backup_register(httpd_handle_t s) { (void)s; return ESP_OK; }
esp_err_t crashlog_register(httpd_handle_t s, void (*t)(void)) { (void)s, (void)t; return ESP_OK; }
#ifndef SETUP_SIM
bool fw_fetch_running(void) { return false; }
esp_err_t fw_fetch_register(httpd_handle_t s, void (*t)(void), void (*f)(void)) { (void)s, (void)t, (void)f; return ESP_OK; }
#endif
bool ofw_patch_host_valid(const char *h) { return h[0] && strlen(h) <= OFW_HOST_MAX; }
esp_err_t ofw_patch_status(ofw_patch_status_t *st) { memset(st, 0, sizeof(*st)); return ESP_OK; }
esp_err_t ofw_patch_apply(const char *h, char *err, size_t n) { snprintf(err, n, "%s", h); return ESP_FAIL; }
esp_err_t ofw_patch_undo(char *err, size_t n) { (void)err, (void)n; return ESP_OK; }
/* ../reset_sim checks the reset itself */
static bool reset_noted, reset_sd, patch_stuck;
void portal_restarted(void);
void portal_home(bool home);
esp_err_t ofw_patch_reset(char *err, size_t n)
{
    if (patch_stuck)
    {
        snprintf(err, n, "stuck");
        return ESP_FAIL;
    }
    return ESP_OK;
}
esp_err_t factory_reset_request(bool sd) { reset_noted = true; reset_sd = sd; return ESP_OK; }
bool factory_reset_incomplete(bool *sd) { if (sd) *sd = reset_sd; return reset_noted; }
void factory_reset_dismiss(void) { reset_noted = false; }
#ifndef SETUP_SIM
const char *ota_check_header(const uint8_t *d, size_t len, size_t total, esp_app_desc_t *desc)
{
    memset(desc, 0, sizeof(*desc));
    return len < 8 || total < len || d[0] != 0xE9 ? "no firmware" : NULL;
}
static bool ota_open;
const char *ota_session_begin(ota_session_t *s, size_t len, bool pd, bool *needs_pd)
{
    *needs_pd = !pd;
    memset(s, 0, sizeof(*s));
    s->written = len;
    ota_open = pd;
    return pd ? NULL : "PD";
}
const char *ota_session_write(ota_session_t *s, const uint8_t *d, size_t len)
{
    s->written -= len;
    return len && d[len - 1] == 0x77 ? "flash" : NULL;
}
const char *ota_session_finish(ota_session_t *s)
{
    if (s->written)
    {
        BUG("firmware: %zu bytes missing", s->written);
    }
    ota_open = false;
    return NULL;
}
void ota_session_abort(ota_session_t *s) { (void)s; ota_open = false; }
#endif
int tonie_seen_get(tonie_seen_t o[TONIE_SEEN_MAX]) { o[0] = (tonie_seen_t){0xE004035000000001ULL, 1}; return 1; }
char *pb_build_filename(uint64_t uid)
{
    char b[48];
    snprintf(b, sizeof(b), "/sdcard/CONTENT/%08X/%08X", __builtin_bswap32((uint32_t)uid), __builtin_bswap32((uint32_t)(uid >> 32)));
    return sim_strdup(b, __FILE__, __LINE__);
}
bool pb_file_is_own(const char *file)
{
    char p[72];
    struct stat st;
    snprintf(p, sizeof(p), "%s.own", file);
    return sim_stat(p, &st) == 0;
}
TonieboxAudioFileHeader *pb_toniefile_get_header(FILE *f)
{
    uint8_t b[4096];
    if (sim_fread(b, 1, 4096, f) != 4096)
    {
        return NULL;
    }
    uint32_t n = b[2] << 8 | b[3];
    return n > 4092 ? NULL : toniebox_audio_file_header__unpack(NULL, n, b + 4);
}
bool freshness_uid_from_names(const char *dir, const char *file, uint64_t *uid)
{
    unsigned a, b;
    if (sscanf(dir, "%8x", &a) != 1 || sscanf(file, "%8x", &b) != 1)
    {
        return false;
    }
    *uid = (uint64_t)__builtin_bswap32(b) << 32 | __builtin_bswap32(a);
    return true;
}
const uint8_t page[] = "x";
__asm__(".globl _binary_setup_html_gz_start, _binary_setup_html_gz_end, _binary_taf_worker_js_gz_start, _binary_taf_worker_js_gz_end,"
        "_binary_opusenc_js_gz_start, _binary_opusenc_js_gz_end\n"
        ".data\n_binary_setup_html_gz_start: _binary_taf_worker_js_gz_start: _binary_opusenc_js_gz_start: .byte 1\n"
        "_binary_setup_html_gz_end: _binary_taf_worker_js_gz_end: _binary_opusenc_js_gz_end: .byte 0\n.text\n");

static void same_after_start(void)
{
    settings_t was = *settings_get();
    settings_init();
    settings_load_ini();
    const settings_t *s = settings_get();
#define STR(f) if (strcmp(s->f, was.f)) BUG(#f ": saved '%s', after the start '%s'", was.f, s->f)
#define NUM(f) if (s->f != was.f) BUG(#f ": saved %ld, after the start %ld", (long)was.f, (long)s->f)
    STR(cloud_host); STR(mqtt_host); STR(mqtt_user); STR(mqtt_pass); STR(mqtt_topic); STR(ha_discovery_prefix);
    STR(timezone); STR(ca_path); STR(boxine_ca);
    STR(cloud_host_away); NUM(cloud_port_away); NUM(cloud_port); NUM(tc_web_port); NUM(cloud_enabled); NUM(mqtt_port); NUM(lang_id); NUM(volume_max); NUM(volume_max_hdp);
    NUM(volume_min_db); NUM(volume_default); NUM(idle_timeout_s); NUM(speaker_eq); NUM(led_brightness); NUM(slap_level);
    NUM(slap_reverse); NUM(tilt_level); NUM(update_hour); NUM(update_battery); NUM(freshness_min); NUM(cpu_mhz);
    NUM(dl_playing_kib_s); NUM(claim); NUM(rtnl); NUM(tc_remote); NUM(text_de); NUM(readahead); NUM(boxine_fallback);
    NUM(tc_box_settings); NUM(mem_log); NUM(ears_poweroff); NUM(charge_led); NUM(user_agent_original);
}

static void *json_alloc(size_t n) { return sim_alloc(n, "cJSON", 1); }

#ifndef SETUP_SIM
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static bool ready;
    if (!ready)
    {
        ready = true;
        sd_new();
        atexit(sd_remove);
        sim_mkdir("/sdcard/CONTENT");
        sim_mkdir("/sdcard/teddybox");
        settings_init();
        cJSON_InitHooks(&(cJSON_Hooks){json_alloc, sim_free});
        if (setup_portal_register(NULL) != ESP_OK)
        {
            BUG("register");
        }
    }
    if (size < 5)
    {
        return 0;
    }
    const httpd_uri_t *u = &uris[data[0] % n_uris];
    int flags = data[1], n_oom = data[2], sd = data[3];
    data += 4;
    size -= 4;
    const uint8_t *nl = memchr(data, '\n', size < 100 ? size : 100);
    char query[101] = "";
    if (nl)
    {
        memcpy(query, data, nl - data);
        size -= nl + 1 - data;
        data = nl + 1;
    }
    /* the names a request may carry; a good one ends as a home network does */
    if (portal_host_ok(query, "teddybox-abab") && query[strspn(query, "0123456789.:")] && strncasecmp(query, "teddybox-abab", 13))
    {
        BUG("host name '%s' accepted", query);
    }
    portal_origin_ok(query, "192.168.1.9");
    portal_needs_ear(query, flags & 1, flags & 2);
    in = data;
    in_len = size;
    piece = flags & 1 ? 1 + (flags >> 4) : 100000;
    timeouts = flags & 2;
    httpd_req_t req = {.content_len = size, .query = query, .uri = u->uri, .method = u->method, .user_ctx = u->user_ctx, .host = "192.168.1.9"};
    if (flags & 4)
    {
        req.content_len += 1 + n_oom * 40; /* the connection ends early */
    }
    out_len = 0;
    json = strcmp(u->uri, "/") && !strstr(u->uri, ".js");
    reset_noted = reset_sd = told = false;
    portal_home(!(flags & 128));
    patch_stuck = flags & 8;
    heap_mark();
    oom_nth = flags & 4 ? 0 : n_oom;
    sd_fault_permille = sd < 128 ? 0 : (sd - 127) * 4;
    int faults = sd_faults + oom_faults;
    u->handler(&req);
    oom_nth = 0;
    sd_fault_permille = 0;
    bool clean = faults == sd_faults + oom_faults;
    if (ota_open)
    {
        BUG("%s: the update was left open", u->uri);
    }
    if (clean)
    {
        /* without memory cJSON loses what it cannot attach: setup mode ends
           with a restart */
        heap_check(u->uri);
    }
    if (json)
    {
        cJSON *j = cJSON_ParseWithLength(out, out_len + 1);
        if (!j && clean)
        {
            BUG("%s answers no JSON: %s", u->uri, out);
        }
        if (clean && !strcmp(u->uri, "/api/save") && cJSON_IsTrue(cJSON_GetObjectItem(j, "ok")))
        {
            same_after_start();
        }
        if (told && (strcmp(u->uri, "/api/cloudreset") || u->method != HTTP_POST || flags & 128 ||
                     !memmem(data, size, "send", 4) || (clean && !cJSON_IsTrue(cJSON_GetObjectItem(j, "ok")))))
        {
            BUG("%s told teddyCloud, nobody asked for that: %s", u->uri, out);
        }
        if (!strcmp(u->uri, "/api/reset") && reset_noted)
        {
            if (u->method != HTTP_POST || (clean && !cJSON_IsTrue(cJSON_GetObjectItem(j, "ok"))))
            {
                BUG("a reset was noted: %s", out);
            }
            if (!memmem(data, size, "sd", 2) || (patch_stuck && !memmem(data, size, "force", 5)))
            {
                BUG("a reset nobody asked for like that");
            }
            portal_restarted();
        }
        else if (reset_noted)
        {
            BUG("%s noted a reset", u->uri);
        }
        cJSON_Delete(j);
    }
    return 0;
}
#endif
