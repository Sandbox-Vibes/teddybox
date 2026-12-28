/* teddyCloud's web interface and its RTNL server for ops.c. tc_remote.c and
   tonie_names_tc.c talk to it over esp_http_client, rtnl.c over the TLS
   connection of sim.c. It can be gone, silent, cut the connection or the
   answer, ask for a login, answer with errors or rubbish, or lose its own
   answer after it did what was asked. The library behaves like teddyCloud's:
   no upload into a folder that is not there. */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include <ctype.h>
#include <pthread.h>
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "rtnl_encode.h"
#include "web.h"
#include "wifi.h"

const char *const web_mode_name[] = {"ok", "refuses", "silent", "drops", "login", "404", "500", "cut", "rubbish", "answer lost", "slow"};
#define BOX "teddybox/020000000001"
web_t *web;
atomic_int web_mode, web_mode_next = -1, web_names_asked;
static pthread_mutex_t mux = PTHREAD_MUTEX_INITIALIZER;

size_t sim_largest_block(void) { return oom_permille && sim_rnd(3) == 0 ? 7600 : 60000; }

/* --- NVS */
esp_err_t nvs_open(const char *n, int m, nvs_handle_t *h)
{
    if (strcmp(n, "TB_TCR") || sim_oom(40) || (m == NVS_READONLY && !web->nvs_set))
    {
        return ESP_FAIL;
    }
    *h = 1;
    return ESP_OK;
}
esp_err_t nvs_get_i64(nvs_handle_t h, const char *k, int64_t *v)
{
    (void)h, (void)k;
    *v = web->nvs_done;
    return ESP_OK;
}
esp_err_t nvs_set_i64(nvs_handle_t h, const char *k, int64_t v)
{
    (void)h, (void)k;
    sim_sleep(web->nvs_ms ? web->nvs_ms : sim_rnd(4) ? 5 : 300); /* sometimes with a page to erase */
    web->nvs_done = v;
    web->nvs_set = true;
    return ESP_OK;
}

/* freshness.c is not part of ops */
bool freshness_uid_from_names(const char *dir, const char *file, uint64_t *uid)
{
    unsigned lo, hi;
    if (strlen(dir) != 8 || strlen(file) != 8 || sscanf(dir, "%8x", &lo) != 1 || sscanf(file, "%8x", &hi) != 1 || strcasecmp(file, "500304E0"))
    {
        return false;
    }
    *uid = (uint64_t)__builtin_bswap32(hi) << 32 | __builtin_bswap32(lo);
    return true;
}

/* --- the page */
void web_command(const char *cmd, const char *key, const char *value, int ts_age)
{
    pthread_mutex_lock(&mux);
    /* only what the box has not done yet, as far as the page knows */
    int n = 0;
    for (int i = 0; i < web->cmds; i++)
    {
        if (web->cmd[i].id > web->cmd_done)
        {
            web->cmd[n++] = web->cmd[i];
        }
    }
    if (n == WEB_CMDS)
    {
        memmove(web->cmd, web->cmd + 1, sizeof(web->cmd[0]) * --n);
    }
    int64_t id = time(NULL) * 1000LL;
    id = id > web->last_id ? id : web->last_id + 1;
    web->last_id = id;
    web->cmd[n].id = id;
    web->cmd[n].ts = time(NULL) - ts_age;
    char k[40] = "", v[40] = "";
    if (key)
    {
        snprintf(k, sizeof(k), ",\"key\":\"%s\"", key);
    }
    if (value)
    {
        snprintf(v, sizeof(v), ",\"value\":%s", value);
    }
    snprintf(web->cmd[n].json, sizeof(web->cmd[n].json), "\"cmd\":\"%s\"%s%s", cmd, k, v);
    web->cmds = n + 1;
    web->cmd_file = true;
    pthread_mutex_unlock(&mux);
}
static char *cmd_json(size_t *len)
{
    size_t size = 200 * WEB_CMDS + 100, n = 0;
    char *b = malloc(size);
    n += snprintf(b, size, "{\"v\":1,\"cmds\":[");
    /* sometimes in another order, or one twice */
    int first = web->cmds ? (int)sim_rnd(web->cmds) : 0, extra = web->cmds && sim_rnd(4) == 0;
    for (int i = 0; i < web->cmds + extra; i++)
    {
        int c = (first + i) % web->cmds;
        n += snprintf(b + n, size - n, "%s{\"id\":%lld,\"ts\":%lld,%s}", i ? "," : "", (long long)web->cmd[c].id,
                      (long long)web->cmd[c].ts, web->cmd[c].json);
    }
    n += snprintf(b + n, size - n, "]}");
    *len = n;
    return b;
}
void web_ran(int cmd)
{
    pthread_mutex_lock(&mux);
    int ran = ++web->ran[cmd], sent = web->sent[cmd];
    pthread_mutex_unlock(&mux);
    if (ran > sent)
    {
        BUG("command %d from teddyCloud carried out %d times, sent %d times", cmd, ran, sent);
    }
}

/* the names have everything that JSON, the name file and the length limit can
   stumble over; teddyCloud does not know figure 3 */
static const char *const series[] = {"Der \"Gr\xC3\xBC\x66\x66\x65lo\"", "Umst\xC3\xA4ndliche, \xC3\xA4u\xC3\x9F\x65rst lange "
    "Geschichten vom B\xC3\xA4ren, der \xC3\xBC\x62\x65r \xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC gro\xC3\x9F wird", "A=B\nC \\", ""};
void web_figure_name(int i, char *out, size_t n)
{
    char s[200];
    snprintf(s, sizeof(s), "%s%s", series[i], i < 3 ? " \xE2\x80\x93 Folge 1" : "");
    size_t len = strlen(s);
    if (len > 95)
    {
        for (len = 95; ((uint8_t)s[len] & 0xC0) == 0x80; len--)
        {
        }
    }
    s[len] = 0;
    for (char *p = s; *p; p++)
    {
        *p = *p == '\n' ? ' ' : *p;
    }
    snprintf(out, n, "%s", s);
}
static void put_json(char *out, const char *s)
{
    for (; *s; s++)
    {
        uint8_t c = *s;
        if (c == '"' || c == '\\')
        {
            *out++ = '\\';
            *out++ = c;
        }
        else if (c < 0x20)
        {
            out += sprintf(out, "\\u%04x", c);
        }
        else if (c == 0xC3 && sim_rnd(2))
        {
            out += sprintf(out, "\\u%04x", 0xC0 + (*++s & 63));
        }
        else
        {
            *out++ = c;
        }
    }
    *out = 0;
}

/* a JSON text: quotes, escapes and brackets have to match */
static void check_json(const char *s, size_t n)
{
    char open_[16];
    int depth = 0;
    size_t i = 0;
    for (; i < n; i++)
    {
        char c = s[i];
        if (c == '"')
        {
            for (i++; i < n && s[i] != '"'; i++)
            {
                if ((unsigned char)s[i] < 0x20)
                {
                    BUG("control character in the status: %.*s", (int)n, s);
                }
                i += s[i] == '\\';
            }
        }
        else if (c == '{' || c == '[')
        {
            open_[depth++] = c + 2;
        }
        else if (c == '}' || c == ']')
        {
            if (!depth || open_[--depth] != c)
            {
                BUG("brackets in the status: %.*s", (int)n, s);
            }
        }
        else if (!depth)
        {
            break;
        }
    }
    if (depth || !n || (i < n))
    {
        BUG("not a whole status: %.*s", (int)n, s);
    }
}
static const char *after(const char *s, const char *key)
{
    const char *p = strstr(s, key);
    if (!p)
    {
        BUG("the status has no %s: %s", key, s);
    }
    return p + strlen(key);
}
static void got_status(const char *s, size_t n)
{
    char b[2600];
    if (n >= sizeof(b))
    {
        BUG("status of %zu bytes", n);
    }
    memcpy(b, s, n);
    b[n] = 0;
    check_json(b, n);
    web->online = !strncmp(after(b, "\"online\":"), "true", 4);
    web->volume = atoi(after(b, "\"volume\":"));
    web->cmd_done = atoll(after(b, "\"cmd_done\":"));
    after(b, "\"free_kb\":"); /* the diagnostics are there, too */
    const char *name = after(b, "\"tonie_name\":\"");
    size_t o = 0;
    for (; *name != '"' && o < sizeof(web->name) - 1; name++)
    {
        name += *name == '\\';
        web->name[o++] = *name;
    }
    web->name[o] = 0;
    web->statuses++;
    if (web_mode_next >= 0)
    {
        web_mode = atomic_exchange(&web_mode_next, -1);
    }
}

/* --- the server */
struct esp_http_client
{
    char path[100], query[80];
    esp_http_client_method_t method;
    int timeout_ms, mode, status;
    char type[80];
    char *body; /* of the request */
    int body_len, body_n;
    char *answer;
    int answer_len, answer_n;
    int cut_at; /* where the answer ends or stops */
    bool open_;
};
static void say(esp_http_client_handle_t c, int status, char *answer, size_t len)
{
    c->status = status;
    free(c->answer);
    c->answer = answer;
    c->answer_len = len;
}
static bool folder_ok(const char *query)
{
    const char *p = strstr(query, "path=");
    return p && !strcmp(p + 5, BOX) && web->dir;
}
static void upload(esp_http_client_handle_t c)
{
    static const char mp[] = "multipart/form-data; boundary=";
    char bound[90], end[96];
    if (strncmp(c->type, mp, sizeof(mp) - 1))
    {
        BUG("upload with '%s'", c->type);
    }
    snprintf(bound, sizeof(bound), "--%s\r\n", c->type + sizeof(mp) - 1);
    snprintf(end, sizeof(end), "\r\n--%s--\r\n", c->type + sizeof(mp) - 1);
    char *data = memmem(c->body, c->body_len, "\r\n\r\n", 4), *name = memmem(c->body, c->body_len, "filename=\"", 10);
    size_t e = strlen(end);
    if (memcmp(c->body, bound, strlen(bound)) || !data || !name || name > data || memcmp(c->body + c->body_len - e, end, e))
    {
        BUG("no multipart body: %.*s", c->body_len, c->body);
    }
    if (!folder_ok(c->query))
    {
        say(c, 500, NULL, 0);
        return;
    }
    data += 4;
    size_t n = c->body + c->body_len - e - data;
    name += 10;
    if (!strncmp(name, "status.json\"", 12))
    {
        got_status(data, n);
    }
    else if (!strncmp(name, "cmd.json\"", 9))
    {
        web->cmd_file = true;
        web->cmds = 0;
    }
    else if (!strncmp(name, "crash.txt\"", 10))
    {
        n = n < sizeof(web->crash) ? n : sizeof(web->crash);
        memcpy(web->crash, data, n);
        web->crash_len = n; /* last: ops.c looks at it from another thread */
    }
    else
    {
        BUG("uploads %.20s", name);
    }
    say(c, 200, NULL, 0);
}
static void handle(esp_http_client_handle_t c)
{
    if (c->method == HTTP_METHOD_POST && !strcmp(c->path, "/api/dirCreate"))
    {
        bool top = c->body_len == 8 && !memcmp(c->body, "teddybox", 8), box = c->body_len == strlen(BOX) && !memcmp(c->body, BOX, c->body_len);
        if (!top && !box)
        {
            BUG("creates the folder %.*s", c->body_len, c->body);
        }
        bool there = top ? web->dir_top : web->dir, can = top || web->dir_top;
        web->dir_top |= top;
        web->dir |= box && can;
        say(c, there || !can ? 500 : 200, NULL, 0);
    }
    else if (c->method == HTTP_METHOD_POST && !strcmp(c->path, "/api/fileUpload"))
    {
        upload(c);
    }
    else if (!strcmp(c->path, "/content/" BOX "/cmd.json"))
    {
        size_t n = 0;
        char *a = web->cmd_file ? cmd_json(&n) : NULL;
        say(c, web->cmd_file ? 200 : 404, a, n);
    }
    else if (!strcmp(c->path, "/api/getTagInfo"))
    {
        unsigned hi, lo;
        if (sscanf(c->query, "ruid=%8x%8x", &hi, &lo) != 2 || strlen(c->query) != 21 || (hi >> 24) - 1 > 3 || lo != 0x500304E0)
        {
            BUG("asks for the name of %s", c->query);
        }
        web_names_asked++;
        char s[600], *a = malloc(9000);
        put_json(s, series[(hi >> 24) - 1]);
        int n = sprintf(a, "{\"tagInfo\":{\"ruid\":\"%s\",\"valid\":true,\"tonieInfo\":{\"tracks\":[", c->query + 5);
        for (int i = sim_rnd(2) ? 0 : (int)sim_rnd(60); i > 0; i--)
        {
            n += sprintf(a + n, "\"Kapitel \\\"%d\\\"\"%s", i, i > 1 ? "," : "");
        }
        n += sprintf(a + n, "],\"model\":\"\",\"series\":\"%s\",\"episode\":\"%s\"}}}", s, s[0] ? "Folge 1" : "");
        say(c, 200, a, n);
    }
    else
    {
        BUG("unknown request %s?%s", c->path, c->query);
    }
}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg)
{
    /* the client and its two buffers */
    esp_http_client_handle_t c = sim_calloc(sizeof(*c) + cfg->buffer_size + cfg->buffer_size_tx, "http_client", 1);
    if (c)
    {
        snprintf(c->path, sizeof(c->path), "%s", cfg->path);
        snprintf(c->query, sizeof(c->query), "%s", cfg->query);
        c->method = cfg->method;
        c->timeout_ms = cfg->timeout_ms;
    }
    return c;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *key, const char *value)
{
    if (!strcmp(key, "Content-Type"))
    {
        snprintf(c->type, sizeof(c->type), "%s", value);
    }
    return ESP_OK;
}
static void nothing_comes(int ms)
{
    while (ms > 0)
    {
        sim_sleep(100);
        ms -= 100;
    }
}
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len)
{
    c->mode = web_mode;
    if (!wifi_is_connected() || c->mode == WEB_REFUSE)
    {
        nothing_comes(sim_rnd(2) ? 50 : c->timeout_ms);
        return ESP_FAIL;
    }
    if (sim_oom(600)) /* lwIP */
    {
        return ESP_FAIL;
    }
    sim_sleep(5 + sim_rnd(c->mode == WEB_SLOW ? c->timeout_ms : 40));
    c->body = malloc(len + 1);
    c->body_n = len;
    c->open_ = true;
    return ESP_OK;
}
int esp_http_client_write(esp_http_client_handle_t c, const char *data, int len)
{
    if (!c->open_ || c->body_len + len > c->body_n)
    {
        BUG("more than announced");
    }
    if (!wifi_is_connected() || (c->mode == WEB_DROP && sim_rnd(2)))
    {
        nothing_comes(c->mode == WEB_DROP ? 50 : c->timeout_ms);
        return -1;
    }
    memcpy(c->body + c->body_len, data, len);
    c->body_len += len;
    return len;
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c)
{
    c->status = -1;
    if (c->body_len != c->body_n)
    {
        BUG("%d of %d bytes sent", c->body_len, c->body_n);
    }
    if (!wifi_is_connected() || c->mode == WEB_SILENT)
    {
        nothing_comes(c->timeout_ms);
        return -0x7007;
    }
    if (c->mode == WEB_DROP)
    {
        return ESP_FAIL;
    }
    sim_sleep(5 + sim_rnd(c->mode == WEB_SLOW ? c->timeout_ms : 60));
    if (c->mode == WEB_LOGIN || c->mode == WEB_404 || c->mode == WEB_500)
    {
        web->refused++;
        c->status = c->mode == WEB_LOGIN ? 401 : c->mode == WEB_404 ? 404 : 500;
        return 0;
    }
    pthread_mutex_lock(&mux);
    handle(c);
    pthread_mutex_unlock(&mux);
    if (c->mode == WEB_LOST)
    {
        c->status = -1;
        return ESP_FAIL;
    }
    c->cut_at = c->answer_len;
    if (c->mode == WEB_CUT && c->answer_len)
    {
        c->cut_at = sim_rnd(c->answer_len);
    }
    if (c->mode == WEB_RUBBISH)
    {
        for (int i = 0; i < 1 + c->answer_len / 50 && c->answer_len; i++)
        {
            c->answer[sim_rnd(c->answer_len)] = sim_rnd(3) ? "{}[]\",:\\0e-"[sim_rnd(11)] : (char)sim_rnd(256);
        }
    }
    return c->answer_len;
}
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->status; }
int esp_http_client_read(esp_http_client_handle_t c, char *buf, int len)
{
    if (!c->open_ || c->status < 0)
    {
        BUG("reads without an answer");
    }
    int n = c->cut_at - c->answer_n;
    if (n <= 0 && c->cut_at < c->answer_len)
    {
        /* the rest does not come: closed, or nothing any more */
        if (sim_rnd(2))
        {
            return 0;
        }
        nothing_comes(c->timeout_ms);
        return -0x7007;
    }
    n = n < len ? n : len;
    if (n > 0)
    {
        memcpy(buf, c->answer + c->answer_n, n);
        c->answer_n += n;
    }
    return n;
}
esp_err_t esp_http_client_close(esp_http_client_handle_t c) { c->open_ = false; return ESP_OK; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c)
{
    free(c->body);
    free(c->answer);
    sim_free(c);
    return ESP_OK;
}

/* --- RTNL: 4 bytes length, then an RPC with log2 or log3 */
atomic_int rtnl_frames, rtnl_connects, rtnl_volumes;
_Atomic uint32_t rtnl_last_audio;
_Atomic uint64_t rtnl_last_tag, rtnl_last_removed;
atomic_uint rtnl_types;
static uint64_t varint(const uint8_t *p, size_t n, size_t *o)
{
    uint64_t v = 0;
    for (int s = 0; *o < n && s < 64; s += 7)
    {
        uint8_t b = p[(*o)++];
        v |= (uint64_t)(b & 127) << s;
        if (b < 128)
        {
            return v;
        }
    }
    BUG("RTNL: varint cut");
}
static uint64_t le(const uint8_t *p, int n) { return n ? p[0] | le(p + 1, n - 1) << 8 : 0; }
static void frame(rtnl_conn_t *c, const uint8_t *p, size_t n)
{
    size_t o = 2;
    if (n < 4 || (p[0] != 0x12 && p[0] != 0x1A) || p[1] != n - 2)
    {
        BUG("RTNL: frame %02x %02x of %zu bytes", p[0], p[1], n);
    }
    uint64_t f[7] = {0};
    const uint8_t *payload = NULL;
    while (o < n)
    {
        uint64_t key = varint(p, n, &o);
        int field = key >> 3, type = key & 7;
        size_t len = type == 1 ? 8 : type == 5 ? 4 : 0;
        if (field < 1 || field > 6 || o + len > n || (type > 2 && type != 5))
        {
            BUG("RTNL: field %d type %d", field, type);
        }
        f[field] = len ? le(p + o, len) : varint(p, n, &o);
        o += len;
        if (type == 2)
        {
            payload = p + o;
            o += f[field];
        }
    }
    if (o != n)
    {
        BUG("RTNL: payload longer than its frame");
    }
    if (p[0] == 0x1A)
    {
        if (c->first || f[2] < 1 || f[2] > 13)
        {
            BUG("RTNL: event %d, first %d", (int)f[2], c->first);
        }
        rtnl_types |= 1u << f[2];
        return;
    }
    if (c->first != (f[4] == RTNL2_FUGR_FIRMWARE) || (!c->first && f[2] <= c->sequence))
    {
        BUG("RTNL: group %d, first %d, sequence %d after %u", (int)f[4], c->first, (int)f[2], c->sequence);
    }
    c->first = false;
    c->sequence = f[2];
    uint64_t uid = f[6] == 8 ? (uint64_t)__builtin_bswap32(le(payload + 4, 4)) << 32 | __builtin_bswap32(le(payload, 4)) : 0;
    if (f[4] == RTNL2_FUGR_TAG)
    {
        if (uid >> 4 != 0xE00403500000000ULL)
        {
            BUG("RTNL: tag %016llx", (unsigned long long)uid);
        }
        *(f[5] == RTNL2_FUNC_TAG_VALID_REMOVED ? &rtnl_last_removed : &rtnl_last_tag) = uid;
    }
    if (f[4] == RTNL2_FUGR_AUDIO_A)
    {
        rtnl_last_audio = le(payload, 4);
    }
    rtnl_volumes += f[4] == RTNL2_FUGR_VOLUME;
}
void rtnl_server(rtnl_conn_t *c, const uint8_t *data, size_t len)
{
    while (len)
    {
        size_t need = c->n < 4 ? 4 : 4 + (c->buf[2] << 8 | c->buf[3]);
        if (need > sizeof(c->buf))
        {
            BUG("RTNL: frame of %zu bytes", need);
        }
        size_t n = need - c->n < len ? need - c->n : len;
        memcpy(c->buf + c->n, data, n);
        c->n += n;
        data += n;
        len -= n;
        if (c->n > 4 && c->n == need)
        {
            frame(c, c->buf + 4, c->n - 4);
            rtnl_frames++;
            c->n = 0;
        }
    }
}
