/*
 * Remote control through teddyCloud's web interface, for the TeddyBox
 * plugin (teddycloud-plugin/teddybox). teddyCloud needs nothing new: the
 * box and the plugin exchange files in teddyCloud's library, folder
 * teddybox/<mac>/ (plain HTTP to tc_web_port, as for the tonie names):
 *
 *   status.json  written by the box: state, settings, diagnostics, the last
 *                command done; at start, every 30 s, on changes, and with
 *                "online": false before it goes to sleep
 *   cmd.json     written by the plugin: {"cmds":[{"id":..,"ts":..,"cmd":..}]};
 *                the box polls it every 5 s while it is awake (10 s while a
 *                tonie plays; not during downloads, TLS handshakes and file
 *                checks) and runs every
 *                command with an id above the last one done (kept in NVS,
 *                so nothing runs twice after a restart). Commands older than
 *                10 minutes are skipped, except settings ("set")
 *   crash.txt    the end of tb_crash.txt, when there is one
 *
 * Off with tc_remote = 0. Needs teddyCloud's web interface without login.
 */
#include "tc_remote.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "nvs.h"
#include "cJSON.h"
#include "box_state.h"
#include "cloud.h"
#include "control.h"
#include "crashlog.h"
#include "mempeak.h"
#include "playback.h"
#include "taf_verify.h"
#include "settings.h"
#include "wifi.h"

static const char *TAG = "TC-Remote";

#define POLL_MS 5000
#define POLL_PLAYING_MS 10000
#define STATUS_MS 30000
#define STATUS_MIN_GAP_MS 2000
#define RETRY_MS 30000
#define CMD_MAX_AGE_S 600
#define CMD_BUF 3072
#define CRASH_TAIL 8192
#define BOUNDARY "teddyboxRemoteBoundary7f3a"
#define NVS_NS "TB_TCR"

static char box_id[13];
static char dir[32];   /* teddybox/<mac> */
static char fw[32];
static int64_t cmd_done;
static volatile bool going_down, down_done;
static volatile bool status_now;

/* ---- HTTP to teddyCloud's web interface ---- */

static esp_http_client_handle_t http_new(const char *path, const char *query, esp_http_client_method_t method)
{
    const settings_t *s = settings_get();
    esp_http_client_config_t cfg = {
        .host = s->cloud_host,
        .port = s->tc_web_port,
        .path = path,
        .query = query,
        .method = method,
        .timeout_ms = 3000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
    };
    return esp_http_client_init(&cfg);
}

/* GET into buf (NUL terminated); returns the HTTP status, -1 if unreachable */
static int http_get(const char *path, const char *query, char *buf, size_t size)
{
    esp_http_client_handle_t c = http_new(path, query, HTTP_METHOD_GET);
    if (!c)
    {
        return -1;
    }
    int status = -1;
    buf[0] = 0;
    if (esp_http_client_open(c, 0) == ESP_OK)
    {
        esp_http_client_fetch_headers(c);
        status = esp_http_client_get_status_code(c);
        if (status == 200)
        {
            int got = 0, r;
            while (got < (int)size - 1 && (r = esp_http_client_read(c, buf + got, size - 1 - got)) > 0)
            {
                got += r;
            }
            buf[got] = 0;
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return status;
}

/* POST with a body; returns the HTTP status, -1 if unreachable */
static int http_post(const char *path, const char *query, const char *type, const char *const *parts, const size_t *lens, int n)
{
    esp_http_client_handle_t c = http_new(path, query, HTTP_METHOD_POST);
    if (!c)
    {
        return -1;
    }
    size_t total = 0;
    for (int i = 0; i < n; i++)
    {
        total += lens[i];
    }
    esp_http_client_set_header(c, "Content-Type", type);
    int status = -1;
    if (esp_http_client_open(c, total) == ESP_OK)
    {
        bool ok = true;
        for (int i = 0; i < n && ok; i++)
        {
            ok = esp_http_client_write(c, parts[i], lens[i]) == (int)lens[i];
        }
        if (ok)
        {
            esp_http_client_fetch_headers(c);
            status = esp_http_client_get_status_code(c);
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return status;
}

/* writes a file into the box's folder in teddyCloud's library */
static int upload(const char *name, const char *data, size_t len)
{
    char head[192];
    int hl = snprintf(head, sizeof(head),
                      "--" BOUNDARY "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"%s\"\r\n"
                      "Content-Type: application/octet-stream\r\n\r\n",
                      name);
    static const char tail[] = "\r\n--" BOUNDARY "--\r\n";
    /* one piece: teddyCloud's multipart parser writes an empty file when a
       received chunk ends right after the part header (seen with separate
       writes for header and data) */
    size_t total = hl + len + sizeof(tail) - 1;
    char *body = malloc(total);
    if (!body)
    {
        return -1;
    }
    memcpy(body, head, hl);
    memcpy(body + hl, data, len);
    memcpy(body + hl + len, tail, sizeof(tail) - 1);
    const char *parts[] = {body};
    const size_t lens[] = {total};
    char query[64];
    snprintf(query, sizeof(query), "special=library&path=%s", dir);
    int status = http_post("/api/fileUpload", query, "multipart/form-data; boundary=" BOUNDARY, parts, lens, 1);
    free(body);
    return status;
}

static void make_dirs(void)
{
    static const char top[] = "teddybox";
    const char *p1[] = {top};
    const size_t l1[] = {sizeof(top) - 1};
    http_post("/api/dirCreate", "special=library", "text/plain", p1, l1, 1);
    const char *p2[] = {dir};
    const size_t l2[] = {strlen(dir)};
    http_post("/api/dirCreate", "special=library", "text/plain", p2, l2, 1);
}

/* everything big, allocated by the task: nothing is spent while tc_remote is off */
typedef struct
{
    char json[2560];
    char state[768];
    char diag_json[640]; /* here, not on the task stack */
    box_diag_t diag;
    ha_state_t now, last;
    box_name_cache_t names;
} tcr_mem_t;

/* ---- status ---- */

static void cmd_done_store(int64_t id)
{
    cmd_done = id;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_i64(h, "done", id);
        nvs_commit(h);
        nvs_close(h);
    }
}

static int status_json(tcr_mem_t *m, bool online)
{
    char *buf = m->json;
    size_t size = sizeof(m->json);
    const ha_state_t *st = &m->now;
    char *state = m->state;
    char *diag_json = m->diag_json;
    if (ha_state_json(st, state, sizeof(m->state)) < 0)
    {
        snprintf(state, sizeof(m->state), "{}");
    }
    box_diag_collect(&m->diag);
    if (ha_diag_json(&m->diag.d, diag_json, sizeof(m->diag_json)) < 0)
    {
        snprintf(diag_json, sizeof(m->diag_json), "{}");
    }
    char ip[16] = "";
    esp_netif_ip_info_t info;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (sta && esp_netif_get_ip_info(sta, &info) == ESP_OK && info.ip.addr)
    {
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&info.ip));
    }
    struct stat sb;
    bool crash = stat(CRASHLOG_PATH, &sb) == 0 && sb.st_size > 0;
    const settings_t *s = settings_get();
    int n = snprintf(buf, size,
                     "{\"v\":1,\"id\":\"%s\",\"fw\":\"%s\",\"ts\":%lld,\"uptime\":%lld,\"online\":%s,\"ip\":\"%s\","
                     "\"interval\":%d,\"poll\":%d,\"cmd_done\":%lld,\"crash\":%s,\"state\":%s,\"diag\":%s,"
                     "\"settings\":{\"volume_max\":%d,\"volume_max_hdp\":%d,\"volume_min_db\":%d,\"speaker_eq\":%d,"
                     "\"led\":%d,\"slap\":%d,\"tilt\":%d,\"slap_reverse\":%d,\"idle_timeout\":%u,\"ears_poweroff\":%d,"
                     "\"tc_log\":%d,\"tc_firmware\":%d}}",
                     box_id, fw, (long long)time(NULL), (long long)(esp_timer_get_time() / 1000000), online ? "true" : "false", ip,
                     STATUS_MS / 1000, (pb_is_playing() ? POLL_PLAYING_MS : POLL_MS) / 1000, (long long)cmd_done, crash ? "true" : "false", state, diag_json,
                     s->volume_max, s->volume_max_hdp, s->volume_min_db, ctrl_get_speaker_eq(), ctrl_get_led_brightness(),
                     s->slap_level, s->tilt_level, s->slap_reverse ? 1 : 0, (unsigned)s->idle_timeout_s, s->ears_poweroff ? 1 : 0,
                     s->tc_log ? 1 : 0, s->tc_firmware ? 1 : 0);
    return (n < 0 || (size_t)n >= size) ? -1 : n;
}

/* the end of tb_crash.txt, as on the setup page */
static int upload_crash(void)
{
    struct stat sb;
    if (stat(CRASHLOG_PATH, &sb) != 0 || sb.st_size <= 0)
    {
        return 0;
    }
    size_t len = sb.st_size > CRASH_TAIL ? CRASH_TAIL : sb.st_size;
    char *buf = malloc(len);
    FILE *f = buf ? fopen(CRASHLOG_PATH, "rb") : NULL;
    bool ok = f && fseek(f, sb.st_size - len, SEEK_SET) == 0 && fread(buf, 1, len, f) == len;
    if (f)
    {
        /* before the upload: that can take longer than a power off waits,
           and the card must not be unmounted under an open file */
        fclose(f);
    }
    int status = ok ? upload("crash.txt", buf, len) : -1;
    free(buf);
    return status;
}

/* ---- commands ---- */

static bool set_value(const char *key, int v)
{
    settings_t *s = settings_get_mutable();
    if (!strcmp(key, "led"))
    {
        box_cmd_exec(HA_CMD_LED, v, "teddyCloud");
    }
    else if (!strcmp(key, "speaker_eq"))
    {
        box_cmd_exec(HA_CMD_SPEAKER_EQ, v, "teddyCloud");
    }
    else if (!strcmp(key, "slap"))
    {
        box_cmd_exec(HA_CMD_SLAP, v, "teddyCloud");
    }
    else if (!strcmp(key, "tilt"))
    {
        box_cmd_exec(HA_CMD_TILT, v, "teddyCloud");
    }
    else if (!strcmp(key, "slap_reverse"))
    {
        box_cmd_exec(HA_CMD_SLAP_REVERSE, v ? 1 : 0, "teddyCloud");
    }
    else if (!strcmp(key, "volume_max") && v >= 10 && v <= 100)
    {
        ctrl_request_volume_max(v, -1);
    }
    else if (!strcmp(key, "volume_max_hdp") && v >= 10 && v <= 100)
    {
        ctrl_request_volume_max(-1, v);
    }
    else if (!strcmp(key, "volume_min_db") && (v == -64 || (v >= -40 && v <= -20)))
    {
        ctrl_request_volume_min(v);
    }
    else if (!strcmp(key, "idle_timeout") && v >= 10 && v <= 86400)
    {
        s->idle_timeout_s = v;
        ctrl_request_save();
    }
    else if (!strcmp(key, "ears_poweroff"))
    {
        s->ears_poweroff = v != 0;
        ctrl_request_save();
    }
    else
    {
        ESP_LOGW(TAG, "Unknown setting '%s' or value %d", key, v);
        return false;
    }
    ESP_LOGI(TAG, "Setting %s = %d", key, v);
    return true;
}

/* a JSON number as int; outside the range (also nan, inf, 1e99, whose
   conversion is undefined: found by fuzzing the MQTT commands) dflt */
static int64_t json_int(const cJSON *j, int64_t min, int64_t max, int64_t dflt)
{
    if (!cJSON_IsNumber(j) || !(j->valuedouble >= (double)min && j->valuedouble <= (double)max))
    {
        return dflt;
    }
    return (int64_t)j->valuedouble;
}

static void run_command(cJSON *c)
{
    const char *cmd = cJSON_GetStringValue(cJSON_GetObjectItem(c, "cmd"));
    int v = (int)json_int(cJSON_GetObjectItem(c, "value"), -1000000, 1000000, 0);
    if (!cmd)
    {
        return;
    }
    if (!strcmp(cmd, "set"))
    {
        const char *key = cJSON_GetStringValue(cJSON_GetObjectItem(c, "key"));
        if (key)
        {
            set_value(key, v);
        }
        return;
    }
    if (!strcmp(cmd, "crash_clear"))
    {
        ESP_LOGI(TAG, "Crash log deleted from teddyCloud: %s", crashlog_delete() ? "done" : "there was none");
        static const char empty[] = "";
        upload("crash.txt", empty, 0);
        return;
    }
    if (!strcmp(cmd, "refresh"))
    {
        return; /* the status goes out after every command anyway */
    }
    static const struct
    {
        const char *name;
        ha_cmd_t cmd;
    } map[] = {
        {"volume", HA_CMD_VOLUME},     {"stop", HA_CMD_STOP},         {"next", HA_CMD_NEXT},
        {"prev", HA_CMD_PREV},         {"poweroff", HA_CMD_POWEROFF}, {"original", HA_CMD_BOOT_ORIGINAL},
        {"setup", HA_CMD_SETUP},       {"sleep_timer", HA_CMD_SLEEP_TIMER},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        if (!strcmp(cmd, map[i].name))
        {
            box_cmd_exec(map[i].cmd, v, "teddyCloud");
            return;
        }
    }
    ESP_LOGW(TAG, "Unknown command '%s'", cmd);
}

/* returns the number of commands run, -1 if teddyCloud did not answer */
static int poll_commands(void)
{
    char *buf = malloc(CMD_BUF);
    if (!buf)
    {
        return 0;
    }
    char path[64];
    snprintf(path, sizeof(path), "/content/%s/cmd.json", dir);
    int status = http_get(path, "special=library", buf, CMD_BUF);
    if (status < 0)
    {
        free(buf);
        return -1;
    }
    if (status == 404)
    {
        /* an empty one, else teddyCloud logs two lines for every poll */
        static const char empty[] = "{\"v\":1,\"cmds\":[]}";
        upload("cmd.json", empty, sizeof(empty) - 1);
    }
    int ran = 0;
    cJSON *j = status == 200 ? cJSON_Parse(buf) : NULL;
    free(buf);
    cJSON *cmds = cJSON_GetObjectItem(j, "cmds");
    if (cJSON_IsArray(cmds))
    {
        time_t now = time(NULL);
        bool clock_ok = now > 1700000000;
        /* in id order; the plugin appends, but do not rely on it */
        for (;;)
        {
            cJSON *next = NULL;
            int64_t next_id = 0;
            cJSON *c;
            cJSON_ArrayForEach(c, cmds)
            {
                cJSON *jid = cJSON_GetObjectItem(c, "id");
                int64_t id = json_int(jid, 0, 1000000000000000LL, 0);
                if (id > cmd_done && (!next || id < next_id))
                {
                    next = c;
                    next_id = id;
                }
            }
            if (!next)
            {
                break;
            }
            const char *cmd = cJSON_GetStringValue(cJSON_GetObjectItem(next, "cmd"));
            cJSON *jts = cJSON_GetObjectItem(next, "ts");
            bool old = clock_ok && cJSON_IsNumber(jts) && (double)now - jts->valuedouble > CMD_MAX_AGE_S;
            if (old && cmd && strcmp(cmd, "set") && strcmp(cmd, "crash_clear"))
            {
                ESP_LOGW(TAG, "Command '%s' is older than %d minutes, skipped", cmd, CMD_MAX_AGE_S / 60);
                cmd_done_store(next_id);
            }
            else
            {
                /* stored first: "setup" and "original" restart the box at
                   once, and it would do the same again after the next start */
                cmd_done_store(next_id);
                run_command(next);
            }
            ran++;
        }
    }
    cJSON_Delete(j);
    return ran;
}

/* ---- task ---- */

/* the big memory peaks of the box: a download (TLS, about 10 KB more on
   top of playback), a TLS handshake (about 40 KB), the background check of a
   new file, a tonie start. The remote control waits, as the RTNL connection
   does */
static bool busy(void)
{
    return mempeak_busy() || cloud_tls_busy() || taf_verify_running() || pb_settling();
}

static void tc_remote_task(void *arg)
{
    tcr_mem_t *m;
    while (!(m = calloc(1, sizeof(*m))))
    {
        ESP_LOGW(TAG, "No memory, trying again later");
        for (int i = 0; i < 10; i++)
        {
            vTaskDelay(pdMS_TO_TICKS(1000));
            if (going_down)
            {
                down_done = true;
                vTaskDelete(NULL);
                return;
            }
        }
    }
    m->last.battery_state = "";
    bool started = false, dirs = false, crash_sent = false;
    int64_t next_poll = 0, next_status = 0, last_status = 0, retry_at = 0, status_retry_at = 0;

    while (true)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
        int64_t t = esp_timer_get_time() / 1000;
        const settings_t *s = settings_get();
        bool can = s->tc_remote && s->tc_web_port && wifi_is_connected() && cloud_teddycloud_up();

        if (going_down)
        {
            /* the last status goes out even next to a download */
            if (can && started)
            {
                box_state_collect(&m->now, &m->names);
                int len = status_json(m, false);
                if (len > 0)
                {
                    upload("status.json", m->json, len);
                }
            }
            down_done = true;
            vTaskDelay(portMAX_DELAY);
        }
        if (!can || t < retry_at || busy())
        {
            continue;
        }
        if (!dirs)
        {
            make_dirs();
            dirs = true;
        }
        if (!started)
        {
            started = true;
            status_now = true;
            ESP_LOGI(TAG, "Remote control through teddyCloud: library folder %s", dir);
        }

        if (t >= next_poll)
        {
            /* while a tonie plays half as often: less next to the decoder */
            next_poll = t + (pb_is_playing() ? POLL_PLAYING_MS : POLL_MS);
            int ran = poll_commands();
            if (ran < 0)
            {
                ESP_LOGW(TAG, "teddyCloud's web interface (%s:%u) not reachable, retrying in %d s", s->cloud_host,
                         s->tc_web_port, RETRY_MS / 1000);
                retry_at = t + RETRY_MS;
                started = false;
                continue;
            }
            if (ran > 0)
            {
                /* let the main loop apply the commands first */
                vTaskDelay(pdMS_TO_TICKS(300));
                status_now = true;
            }
        }

        box_state_collect(&m->now, &m->names);
        bool changed = box_state_differs(&m->now, &m->last) && t - last_status >= STATUS_MIN_GAP_MS;
        if ((status_now || changed || t >= next_status) && t >= status_retry_at && !busy())
        {
            status_now = false;
            int len = status_json(m, true);
            int st = len > 0 ? upload("status.json", m->json, len) : -1;
            if (st == 200)
            {
                m->last = m->now;
            }
            else
            {
                /* not every 2 s (a login, no space), and the folder may be
                   missing: creating it failed, or somebody deleted it */
                status_retry_at = t + RETRY_MS;
                dirs = false;
            }
            if (st > 0 && st != 200)
            {
                ESP_LOGW(TAG, "Status upload: HTTP %d%s", st, st == 401 || st == 403 ? " (teddyCloud's web interface needs a login)" : "");
            }
            last_status = t;
            next_status = t + STATUS_MS;
            if (!crash_sent && st == 200)
            {
                crash_sent = true;
                upload_crash();
            }
        }
    }
}

void tc_remote_init(void)
{
    esp_log_level_set(TAG, ESP_LOG_INFO);
    const settings_t *s = settings_get();
    if (!s->tc_remote || !s->tc_web_port || !s->cloud_enabled)
    {
        return;
    }
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(box_id, sizeof(box_id), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(dir, sizeof(dir), "teddybox/%s", box_id);
    esp_app_desc_t app;
    esp_ota_get_partition_description(esp_ota_get_running_partition(), &app);
    snprintf(fw, sizeof(fw), "%s", app.version);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        nvs_get_i64(h, "done", &cmd_done);
        nvs_close(h);
    }
    xTaskCreate(&tc_remote_task, "[TB] tc_remote", 5120, NULL, 4, NULL);
}

void tc_remote_status_now(void)
{
    status_now = true;
}

void tc_remote_shutdown(void)
{
    const settings_t *s = settings_get();
    if (!s->tc_remote || !s->tc_web_port || !box_id[0])
    {
        return;
    }
    going_down = true;
    for (int i = 0; i < 40 && !down_done; i++)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
