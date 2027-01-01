/* The playback and the downloads of the box together: playback.c, the
   pipeline, read-ahead, file check and the whole cloud code run as on the
   box, every task a thread, the time 50 times faster. Figures are placed,
   swapped and taken off at random while the WiFi drops, teddyCloud answers
   strangely, the SD card fails and the memory runs out. After every storm
   everything works again, and then the box has to as well: the figure plays
   completely with the right data, the file on the card is right, nothing is
   left open and no memory is lost.
     ./sim [seed] [rounds] [faults: w WiFi/server, s SD card, m memory,
     or n: in every round only one, the next allocation fails] [-v] */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include <pthread.h>
#include <stdarg.h>
#include <sys/socket.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "lwip/netdb.h"
#include "battery.h"
#include "celt_stream.h"
#include "cloud.h"
#include "dac3100.h"
#include "mbedtls/sha1.h"
#include "mempeak.h"
#include "playback.h"
#include "readahead.h"
#include "settings.h"
#include "taf_verify.h"
#ifdef SIM_MQTT
#include "web.h"
#endif

/* --- log and errors: the last lines are kept for a failure */
#define LINES 160
static char lines[LINES][200];
static unsigned n_lines;
static bool verbose;
static unsigned seed, round_no;
static pthread_mutex_t log_mux = PTHREAD_MUTEX_INITIALIZER;
void sim_log(char level, const char *tag, const char *fmt, ...)
{
    char s[170];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof(s), fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&log_mux);
    char *l = lines[n_lines++ % LINES];
    int64_t ms = esp_timer_get_time() / 1000;
    snprintf(l, sizeof(lines[0]), "%c %5d.%03d %s: %s", level, (int)(ms / 1000), (int)(ms % 1000), tag, s);
    if (verbose)
    {
        puts(l);
    }
    pthread_mutex_unlock(&log_mux);
}
void __sanitizer_print_stack_trace(void) __attribute__((weak));
void sim_bug(const char *file, int line, const char *fmt, ...)
{
    static pthread_mutex_t once = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&once);
    pthread_mutex_lock(&log_mux);
    for (unsigned i = n_lines > LINES ? n_lines - LINES : 0; i < n_lines && !verbose; i++)
    {
        puts(lines[i % LINES]);
    }
    printf("\nBUG (seed %u, round %u) %s:%d: ", seed, round_no, file, line);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    puts("");
    fflush(stdout);
    if (__sanitizer_print_stack_trace)
    {
        __sanitizer_print_stack_trace();
    }
    _exit(1);
}
static unsigned next_rnd(uint64_t *s)
{
    *s = *s * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)(*s >> 33);
}
static __thread uint64_t rnd_state;
static void sim_rnd_reset(void) { rnd_state = 0; }
unsigned sim_rnd(unsigned n)
{
    static atomic_uint threads;
    if (!rnd_state)
    {
        rnd_state = seed * 1000003ULL + atomic_fetch_add(&threads, 1) * 77ULL + 1;
        next_rnd(&rnd_state);
    }
    return next_rnd(&rnd_state) % n;
}
#define NOTE(...) sim_log('*', "SIM", __VA_ARGS__)

/* --- contents: every 64 bytes say which content and which position they are */
#define FIGURES 4
#define UID(i) (0xE004035000000001ULL + (i))
#define SOUND_ID 0xF00D
typedef struct { uint32_t id; int blocks; size_t len; uint8_t *data; } content_t;
static content_t figure[FIGURES]; /* what teddyCloud has now */
static pthread_mutex_t content_mux = PTHREAD_MUTEX_INITIALIZER;

static content_t make_content(uint32_t id, int blocks)
{
    content_t c = {.id = id, .len = 4096 * (size_t)(1 + blocks)};
    c.blocks = blocks;
    c.data = calloc(1, c.len);
    for (size_t o = 4096; o + 64 <= c.len; o += 64)
    {
        uint8_t *u = c.data + o;
        if (o % 4096 == 0)
        {
            uint64_t granule = o * 4; /* 12 KB/s */
            memcpy(u, "OggS\0\0", 6);
            memcpy(u + 6, &granule, 8);
        }
        uint32_t pos = o;
        memcpy(u + 32, &id, 4);
        memcpy(u + 36, &pos, 4);
    }
    mbedtls_sha1_context sha;
    uint8_t digest[20];
    mbedtls_sha1_starts(&sha);
    mbedtls_sha1_update(&sha, c.data + 4096, c.len - 4096);
    mbedtls_sha1_finish(&sha, digest);
    TonieboxAudioFileHeader h = TONIEBOX_AUDIO_FILE_HEADER__INIT;
    uint32_t chapters[4];
    h.audio_id = id;
    h.num_bytes = c.len - 4096;
    h.n_track_page_nums = 4;
    for (int i = 0; i < 4; i++)
    {
        chapters[i] = blocks * i / 4;
    }
    h.track_page_nums = chapters;
    h.sha1_hash.data = digest;
    h.sha1_hash.len = 20;
    static uint8_t zeros[4096];
    h._fill.data = zeros;
    h._fill.len = 4092 - toniebox_audio_file_header__get_packed_size(&h) - 1;
    size_t n = toniebox_audio_file_header__get_packed_size(&h);
    c.data[2] = n >> 8;
    c.data[3] = n;
    toniebox_audio_file_header__pack(&h, c.data + 4);
    return c;
}

/* --- teddyCloud and the network */
static atomic_bool wifi_up, calm;
bool wifi_is_connected(void) { return wifi_up; }
static atomic_uint network = 1; /* counts the connections as wifi.c does */
uint32_t wifi_generation(void) { return network; }
/* who answers at the address at home: teddyCloud, nothing (the connection
   waits for its timeout), or another device that is not trusted */
enum { HOME_TC, HOME_NOTHING, HOME_OTHER };
static atomic_int home, home_connects, away_connects, probes;
/* the address for outside is a name with several entry servers, as Tailscale
   Funnel has them: 10.9.0.1, .2, ... */
enum { ENTRY_UP, ENTRY_DEAD, ENTRY_SLOW, ENTRY_SILENT };
#define ENTRIES 3
static atomic_int entry[ENTRIES], entry_connects[ENTRIES], entries = ENTRIES;
static struct { struct addrinfo ai; struct sockaddr_in addr; } dns_answer[ENTRIES];
int sim_getaddrinfo(const char *host, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
    (void)service, (void)hints;
    if (strcmp(host, "tc.example"))
    {
        BUG("DNS query for %s", host);
    }
    *res = NULL;
    if (!wifi_up || !entries)
    {
        return EAI_FAIL;
    }
    for (int i = 0; i < entries; i++)
    {
        dns_answer[i].addr = (struct sockaddr_in){.sin_family = AF_INET, .sin_addr.s_addr = htonl(0x0a090001 + i)};
        dns_answer[i].ai = (struct addrinfo){.ai_family = AF_INET, .ai_addr = (struct sockaddr *)&dns_answer[i].addr,
                                             .ai_next = i + 1 < entries ? &dns_answer[i + 1].ai : NULL};
    }
    *res = &dns_answer[0].ai;
    return 0;
}
void sim_freeaddrinfo(struct addrinfo *res) { (void)res; }
static __thread bool name_unchecked;
void tls_name_unchecked(bool on) { name_unchecked = on; }
bool net_probe(const char *host, uint16_t port, int timeout_ms)
{
    if (strcmp(host, "teddycloud") || port != 443)
    {
        BUG("probe of %s:%u", host, port);
    }
    probes++;
    sim_sleep(!wifi_up || home == HOME_NOTHING ? timeout_ms : 5);
    return wifi_up && home != HOME_NOTHING;
}
enum { S_OK, S_REFUSE, S_SILENT, S_DROP, S_ERROR, S_404, S_500, S_NO_RANGE, S_STALL, S_MODES };
static const char *const mode_name[] = {"ok", "refuse", "silent", "drop", "error", "404", "500", "no range", "stall"};
static atomic_int server_mode, server_kib_s;
static atomic_int connections, content_requests;
/* teddyCloud only looks at If-Range for random pools, Boxine always */
static atomic_bool if_range_counts;
struct esp_tls
{
    char request[1024];
    size_t request_len;
    char header[256];
    size_t header_len, header_pos;
    uint8_t *body; /* own copy: the content may change meanwhile */
    size_t body_len, body_pos;
    int mode;
    size_t event_at; /* body position where the mode strikes */
    int wait_ms;
#ifdef SIM_MQTT
    rtnl_conn_t rtnl;
    bool is_rtnl;
#endif
};
/* one connection at a time (tls_slot.c) */
static esp_tls_t *connection;
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd)
{
    *fd = t == connection ? 5 : -1;
    return ESP_OK;
}
int sim_setsockopt(int fd, int option, const struct timeval *tv)
{
    if (fd == 5 && option == SO_RCVTIMEO)
    {
        connection->wait_ms = tv->tv_sec * 1000 + tv->tv_usec / 1000;
    }
    return 0;
}
esp_tls_t *esp_tls_init(void)
{
    /* the records and the context of a real connection */
    return sim_calloc(sizeof(esp_tls_t), "esp_tls", 1);
}
int esp_tls_conn_destroy(esp_tls_t *t)
{
    if (t)
    {
        connection = NULL;
        free(t->body);
        sim_free(t);
    }
    return 0;
}
int esp_tls_conn_http_new_sync(const char *url, const esp_tls_cfg_t *cfg, esp_tls_t *t)
{
    int e = strncmp(url, "10.9.0.", 7) ? -1 : url[7] - '1';
    bool away = e >= 0;
    if (name_unchecked != away || (away && (cfg->skip_common_name || strcmp(cfg->common_name, "tc.example"))) ||
        (!away && !cfg->skip_common_name))
    {
        BUG("server name for %s: %s, unchecked %d", url, cfg->common_name ? cfg->common_name : "-", name_unchecked);
    }
    if (connection)
    {
        BUG("two TLS connections at once"); /* no memory for that */
    }
    connection = t;
    t->mode = calm ? S_OK : server_mode;
    t->wait_ms = cfg->timeout_ms;
    connections++;
    *(away ? &away_connects : &home_connects) += 1;
    if (!away && home == HOME_OTHER)
    {
        sim_sleep(500);
        return -1;
    }
    if (!wifi_up || t->mode == S_REFUSE || (!away && home == HOME_NOTHING))
    {
        sim_sleep(sim_rnd(2) ? 50 : cfg->timeout_ms);
        return -1;
    }
    if (away)
    {
        entry_connects[e]++;
        int ms = entry[e] == ENTRY_SLOW ? 7000 : 0;
        if (entry[e] == ENTRY_DEAD || ms > cfg->timeout_ms)
        {
            sim_sleep(cfg->timeout_ms);
            return -1;
        }
        sim_sleep(ms);
        if (entry[e] == ENTRY_SILENT)
        {
            t->mode = S_SILENT;
        }
    }
    void *records = sim_alloc(16384, "esp_tls", 2);
    sim_sleep(300 + sim_rnd(calm ? 200 : 1500));
    sim_free(records);
    return records && wifi_up ? 1 : -1;
}
int esp_tls_conn_new_sync(const char *host, int len, int port, const esp_tls_cfg_t *cfg, esp_tls_t *t)
{
    (void)len, (void)port;
    return esp_tls_conn_http_new_sync(host, cfg, t);
}
#ifdef SIM_DAYS
static time_t true_time(void);
static int freshness_answer(esp_tls_t *t);
#else
static time_t true_time(void) { return 1766740000; }
#endif
static void answer(esp_tls_t *t)
{
    unsigned long long hi, lo;
    unsigned from = 0, if_range = 0;
    char *r = strstr(t->request, "Range: bytes=");
    if (r)
    {
        from = strtoul(r + 13, NULL, 10);
    }
    r = strstr(t->request, "If-Range: ");
    if (r)
    {
        if_range = strtoul(r + 10, NULL, 10);
    }
    int code = 200;
    size_t total = 0;
    if (strstr(t->request, "GET /v1/time"))
    {
        t->body = malloc(24);
        t->body_len = snprintf((char *)t->body, 24, "%lld", (long long)true_time());
        t->event_at = 0;
    }
    else if (sscanf(t->request, "GET /v2/content/%8llx%8llx", &hi, &lo) == 2)
    {
        /* the UID comes byte by byte from its low end */
        int i = (int)(hi >> 24) - 1;
        if (i < 0 || i >= FIGURES)
        {
            BUG("download of an unknown figure: %.60s", t->request);
        }
        if (t->mode == S_404 || t->mode == S_500)
        {
            code = t->mode == S_404 ? 404 : 500;
        }
        else
        {
            pthread_mutex_lock(&content_mux);
            content_t *c = &figure[i];
            total = c->len;
            content_requests++;
            if (from && ((if_range_counts && (from >= total || (if_range && if_range != c->id))) || t->mode == S_NO_RANGE))
            {
                from = 0;
            }
            code = from >= total ? 416 : from ? 206 : 200;
            t->body_len = code == 416 ? 0 : total - from;
            t->body = malloc(t->body_len + 1);
            memcpy(t->body, c->data + from, t->body_len);
            pthread_mutex_unlock(&content_mux);
            t->event_at = sim_rnd(t->body_len + 1);
        }
    }
#ifdef SIM_DAYS
    else if (strstr(t->request, "POST /v1/freshness-check"))
    {
        code = freshness_answer(t);
    }
#endif
    int n = snprintf(t->header, sizeof(t->header), "HTTP/1.1 %d X\r\nContent-Length: %zu\r\n", code, t->body_len);
    if (code == 206)
    {
        n += snprintf(t->header + n, sizeof(t->header) - n, "Content-Range: bytes %u-%zu/%zu\r\n", from, total - 1, total);
    }
    n += snprintf(t->header + n, sizeof(t->header) - n, "\r\n");
    t->header_len = n;
}
#ifdef SIM_MQTT
/* the events have no answer: whether they arrive is only seen when the socket is full */
static ssize_t rtnl_write(esp_tls_t *t, const void *data, size_t len)
{
    if (!t->is_rtnl)
    {
        t->is_rtnl = t->rtnl.first = true;
        rtnl_connects++;
        t->event_at = sim_rnd(400);
    }
    len = 1 + sim_rnd(len);
    bool strike = t->body_pos >= t->event_at && !calm;
    if (!wifi_up || (strike && (t->mode == S_STALL || t->mode == S_SILENT)))
    {
        sim_sleep(2000);
        return ESP_TLS_ERR_SSL_WANT_WRITE;
    }
    if (strike && (t->mode == S_DROP || t->mode == S_ERROR))
    {
        return -0x50;
    }
    t->body_pos += len;
    rtnl_server(&t->rtnl, data, len);
    return len;
}
#endif
ssize_t esp_tls_conn_write(esp_tls_t *t, const void *data, size_t len)
{
#ifdef SIM_MQTT
    if (t->is_rtnl || (!t->request_len && *(const uint8_t *)data == 0))
    {
        return rtnl_write(t, data, len);
    }
#endif
    if (t->request_len + len >= sizeof(t->request))
    {
        BUG("request too long");
    }
    memcpy(t->request + t->request_len, data, len);
    t->request_len += len;
    const char *end = strstr(t->request, "\r\n\r\n"), *body = strstr(t->request, "Content-Length: ");
    if (end && t->request + t->request_len >= end + 4 + (body && body < end ? atoi(body + 16) : 0))
    {
        answer(t);
    }
    return len;
}
ssize_t esp_tls_conn_read(esp_tls_t *t, void *data, size_t len)
{
    if (!t->header_len)
    {
        BUG("reads without a request");
    }
    len = 1 + sim_rnd(len);
    sim_sleep(1 + len / server_kib_s);
    bool strike = t->header_pos == t->header_len && t->body_pos >= t->event_at;
    if (!wifi_up || t->mode == S_SILENT || (strike && t->mode == S_STALL && !calm))
    {
        /* nothing comes any more: the socket's timeout */
        for (int i = 0; i < t->wait_ms / 100; i++)
        {
            sim_sleep(100);
        }
        return ESP_TLS_ERR_SSL_WANT_READ;
    }
    if (strike && (t->mode == S_DROP || t->mode == S_ERROR))
    {
        return t->mode == S_DROP ? 0 : -0x50;
    }
    if (t->header_pos < t->header_len)
    {
        size_t n = t->header_len - t->header_pos;
        n = len < n ? len : n;
        memcpy(data, t->header + t->header_pos, n);
        t->header_pos += n;
        return n;
    }
    size_t n = t->body_len - t->body_pos;
    n = len < n ? len : n;
    if (n)
    {
        memcpy(data, t->body + t->body_pos, n);
    }
    t->body_pos += n;
    return n;
}

/* --- decoder: checks the data instead of decoding it */
struct celt_stream { celt_stream_out_t out; bool have; };
static struct celt_stream decoder;
static struct { uint32_t id; long next; long bytes; int jumps; } heard; /* since the last open */
static pthread_mutex_t heard_mux = PTHREAD_MUTEX_INITIALIZER;
celt_stream_t *celt_stream_create(celt_stream_out_t out, void *ctx)
{
    (void)ctx;
    decoder.out = out;
    return &decoder;
}
int celt_stream_state_size(void) { return 0; }
bool celt_stream_open(celt_stream_t *s)
{
    if (!s->have)
    {
        void *p = sim_alloc(18000, "decoder", 1);
        if (!p)
        {
            return false;
        }
        s->have = true;
    }
    pthread_mutex_lock(&heard_mux);
    memset(&heard, 0, sizeof(heard));
    pthread_mutex_unlock(&heard_mux);
    return true;
}
bool celt_stream_feed(celt_stream_t *s, const uint8_t *data, size_t len)
{
    static const int16_t pcm[4096 / 2];
    if (!s->have || len % 64)
    {
        BUG("decoder: %zu bytes, open %d", len, s->have);
    }
    pthread_mutex_lock(&heard_mux);
    for (size_t o = 0; o < len; o += 64)
    {
        uint32_t id, pos;
        memcpy(&id, data + o + 32, 4);
        memcpy(&pos, data + o + 36, 4);
        if (!id || (heard.id && id != heard.id) || pos < 4096 || (o && (long)pos != heard.next))
        {
            BUG("decoder gets wrong data: content %x at %u, expected content %x at %ld", id, pos, heard.id, heard.next);
        }
        heard.jumps += (long)pos != (heard.id ? heard.next : 4096);
        heard.id = id;
        heard.next = pos + 64;
        heard.bytes += 64;
    }
    pthread_mutex_unlock(&heard_mux);
    /* 12 KB of the file are a second */
    for (int left = (int)len * 16; left > 0; left -= sizeof(pcm))
    {
        if (!s->out(NULL, pcm, left < (int)sizeof(pcm) ? left : (int)sizeof(pcm)))
        {
            return false;
        }
    }
    return true;
}

/* --- I2S: 10 buffers, one leaves every 10.7 ms */
static i2s_event_callbacks_t i2s_cbs;
static SemaphoreHandle_t room;
static void i2s_sent(void *arg)
{
    (void)arg;
    i2s_event_data_t ev = {.size = 2048};
    i2s_cbs.on_sent(NULL, &ev, NULL);
    xSemaphoreGive(room);
}
esp_err_t i2s_new_channel(const i2s_chan_config_t *c, i2s_chan_handle_t *tx, i2s_chan_handle_t *rx)
{
    (void)c, (void)rx;
    room = sim_queue_new(10, 0, 10);
    *tx = &room;
    return ESP_OK;
}
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t *c) { return h && c ? ESP_OK : ESP_FAIL; }
esp_err_t i2s_channel_register_event_callback(i2s_chan_handle_t h, const i2s_event_callbacks_t *c, void *ctx)
{
    (void)h, (void)ctx;
    i2s_cbs = *c;
    return ESP_OK;
}
esp_err_t i2s_channel_enable(i2s_chan_handle_t h)
{
    (void)h;
    esp_timer_handle_t t;
    esp_timer_create(&(esp_timer_create_args_t){.callback = i2s_sent}, &t);
    return esp_timer_start_periodic(t, 10667);
}
esp_err_t i2s_channel_write(i2s_chan_handle_t h, const void *src, size_t len, size_t *written, uint32_t ms)
{
    (void)h, (void)src;
    static size_t part;
    *written = 0;
    while (len)
    {
        if (!part)
        {
            if (!xSemaphoreTake(room, pdMS_TO_TICKS(ms)))
            {
                return ESP_ERR_TIMEOUT;
            }
            part = 2048;
        }
        size_t n = len < part ? len : part;
        part -= n;
        len -= n;
        *written += n;
    }
    return ESP_OK;
}

/* --- the other parts of the box */
static _Atomic uint64_t placed;
#ifndef SIM_OPS
uint64_t nfc_get_current_uid(void) { return placed; }
bool nfc_get_current_token(uint8_t token[32]) { memset(token, 1, 32); return placed != 0; }
#endif
static settings_t settings = {.cloud_enabled = true, .cloud_host = "teddycloud", .cloud_port = 443, .claim = true,
                              .readahead = true, .freshness_min = 60};
const settings_t *settings_get(void) { return &settings; }
settings_t *settings_get_mutable(void) { return &settings; }
int settings_save_ini(const char *path) { (void)path; return 0; }
static atomic_bool headset_irq;
bool board_headset_irq(void) { return atomic_exchange(&headset_irq, false); }
#ifndef SIM_OPS
uint8_t dac3100_headset_detected(void) { return sim_rnd(2); }
esp_err_t dac3100_set_output(dac3100_output_t o) { (void)o; return ESP_OK; }
esp_err_t dac3100_set_mute(bool m) { (void)m; return ESP_OK; }
battery_state_t battery_get_state(void) { return BATTERY_OK; }
#endif
static const char *_Atomic led = "";
void ledman_change(const char *name) { led = name; }
#ifndef SIM_MQTT /* ops.c: the real ones, against web.c */
void rtnl_audio_id(uint32_t id) { (void)id; }
void rtnl_event(uint32_t type) { (void)type; }
bool rtnl_is_connected(void) { return false; }
void tonie_names_tc_step(void) {}
#endif
void memdiag_log(const char *where) { (void)where; }
#ifndef SIM_DAYS
atomic_int token_save_ms;
atomic_bool token_saving;
void maint_token_save(uint64_t uid, const uint8_t token[32])
{
    (void)uid, (void)token;
    token_saving = true;
    sim_sleep(token_save_ms ? token_save_ms : sim_rnd(4) ? 5 : 300); /* the NVS, sometimes with a page to erase */
    token_saving = false;
}
void maint_clock_synced(time_t t) { (void)t; }
#ifndef SIM_OPS /* ops.c: not while switching off */
esp_err_t freshness_run(void) { return ESP_OK; }
#endif
#endif
bool bootsel_get_original_desc(esp_app_desc_t *d) { (void)d; return false; }

/* the box restarts when a task is stuck longer than this */
static struct { const char *name; uint32_t timeout_ms; _Atomic int64_t fed; } watch[8];
static atomic_int watches;
int taskwatch_add(const char *name, uint32_t timeout_ms)
{
    static atomic_int next;
    int i = next++;
    watch[i].name = name;
    watch[i].timeout_ms = timeout_ms;
    watch[i].fed = esp_timer_get_time();
    watches++; /* not i + 1: two tasks may start at the same time */
    return i;
}
void taskwatch_feed(int id)
{
    if (id >= 0)
    {
        watch[id].fed = esp_timer_get_time();
    }
}
static void check_watch(void *arg)
{
    (void)arg;
    for (int i = 0; i < watches; i++)
    {
        int64_t ms = (esp_timer_get_time() - watch[i].fed) / 1000;
        if (watch[i].name && ms > watch[i].timeout_ms)
        {
            BUG("task watchdog: '%s' stuck for %d s, the box would restart", watch[i].name, (int)(ms / 1000));
        }
    }
}

/* --- the story */
extern QueueHandle_t playback_requests; /* rtos.c */
/* nothing plays, loads or waits to be handled, for half a second */
static bool idle(void)
{
    static int64_t since;
    if (pb_is_busy() || cloud_download_busy() || sim_queue_count(playback_requests))
    {
        since = 0;
        return false;
    }
    since = since ? since : esp_timer_get_time();
    return esp_timer_get_time() - since > 500000;
}
static bool has(const char *set, char c) { return strchr(set, c) != NULL; }
static const char *faults = "wsm";
static const uint8_t token[32] = {1, 2, 3};
static int longest_ms[S_MODES + 1], starts, stops;

/* waits until cond, a bug after ms of the box */
#define WAIT(cond, ms, what)                                                  \
    for (int64_t t0_ = esp_timer_get_time(); !(cond);)                        \
    {                                                                         \
        if (esp_timer_get_time() - t0_ > (ms) * 1000LL)                       \
        {                                                                     \
            BUG("%s: not after %d s", what, (int)((ms) / 1000));              \
        }                                                                     \
        sim_sleep(20);                                                       \
    }

static void place(int i)
{
    placed = UID(i);
    starts++;
    pb_play_content(UID(i));
    sim_sleep(sim_rnd(3) ? 100 + sim_rnd(300) : 0);
    pb_play_content_token(UID(i), token);
}
static void take_off(void)
{
    placed = 0;
    stops++;
    if (sim_rnd(4))
    {
        pb_figure_gone();
    }
    else
    {
        pb_stop();
    }
}
static void faults_off(void)
{
    sd_fault_permille = oom_permille = oom_over = 0;
    server_mode = S_OK;
    server_kib_s = 300;
    wifi_up = true;
    calm = true;
}
static void new_content(int i, uint32_t id)
{
    /* never the length of an earlier version: that is what tells them apart */
    static atomic_int versions[FIGURES];
    content_t c = make_content(id, 24 + (i * 11 + seed + 13 * versions[i]++) % 40);
    pthread_mutex_lock(&content_mux);
    free(figure[i].data);
    figure[i] = c;
    pthread_mutex_unlock(&content_mux);
}

static void storm(void)
{
    calm = false;
    int64_t until = 0; /* end of the SD or memory fault */
    int actions = 5 + sim_rnd(30);
    for (int a = 0; a < actions; a++)
    {
        switch (sim_rnd(15))
        {
        case 0:
        case 1:
        case 2:
            place(sim_rnd(FIGURES));
            break;
        case 3:
        case 4:
            take_off();
            break;
        case 14:
        {
            /* the reader loses the figure for a moment */
            int i = (int)(placed - UID(0));
            if (placed)
            {
                take_off();
                sim_sleep(sim_rnd(4000));
                place(i);
            }
            break;
        }
        case 5:
            if (has(faults, 'w'))
            {
                wifi_up = !wifi_up || sim_rnd(3) == 0;
                NOTE("WiFi %s", wifi_up ? "on" : "off");
            }
            break;
        case 6:
        case 7:
            if (has(faults, 'w'))
            {
                server_mode = sim_rnd(3) ? (int)sim_rnd(S_MODES) : S_OK;
                if_range_counts = sim_rnd(3) == 0;
                server_kib_s = sim_rnd(3) ? 300 : 5 + sim_rnd(20);
                NOTE("server: %s, %d KiB/s", mode_name[server_mode], server_kib_s);
            }
            break;
        case 8:
        case 9:
            if (has(faults, 's'))
            {
                sd_fault_permille = (int[]){5, 50, 300, 1000}[sim_rnd(4)];
                until = esp_timer_get_time() + (100 + sim_rnd(5000)) * 1000LL;
                NOTE("SD card: %d of 1000 accesses fail", sd_fault_permille);
            }
            break;
        case 10:
            if (has(faults, 'm'))
            {
                if (sim_rnd(2))
                {
                    oom_permille = (int[]){10, 100, 400, 1000}[sim_rnd(4)];
                }
                else
                {
                    oom_over = (int[]){300, 1500, 4000, 8000}[sim_rnd(4)];
                }
                until = esp_timer_get_time() + (100 + sim_rnd(4000)) * 1000LL;
                NOTE("memory: %d of 1000 fail, all from %d bytes", oom_permille, oom_over);
                if (sim_rnd(3))
                {
                    place(sim_rnd(FIGURES));
                }
            }
            break;
        case 11:
            pb_seek_chapter((int)sim_rnd(5) - 2);
            pb_seek((int)sim_rnd(41) - 20);
            break;
        case 12:
            if (sim_rnd(4) == 0)
            {
                /* a new episode at teddyCloud */
                int i = sim_rnd(FIGURES);
                NOTE("new content for figure %d", i);
                new_content(i, figure[i].id + 16);
            }
            else if (sim_rnd(2))
            {
                pb_play_default(CONTENT_DEFAULT_NETWORK_ERROR);
            }
            headset_irq = true;
            break;
        default:
            break;
        }
        int64_t wait = sim_rnd(3) ? sim_rnd(800) : sim_rnd(9000);
        for (int64_t e = esp_timer_get_time() + wait * 1000; esp_timer_get_time() < e; sim_sleep(20))
        {
            if (until && esp_timer_get_time() > until)
            {
                until = 0;
                sd_fault_permille = oom_permille = oom_over = 0;
            }
            pb_get_chapter_count();
        }
    }
}

/* one start of a figure in which only the n-th allocation fails; false:
   there were not that many */
static bool one_failure(int n)
{
    int i = n % FIGURES;
    if (sim_rnd(2))
    {
        /* with a download */
        new_content(i, figure[i].id + 16);
        char *name = pb_build_filename(UID(i));
        WAIT(idle(), 60000, "idle");
        sim_unlink(name);
        sim_free(name);
    }
    oom_nth = n;
    place(i);
    for (int t = 0; t < 12000 && oom_nth > 0; t += 50)
    {
        sim_sleep(50);
    }
    sim_sleep(3000);
    return atomic_exchange(&oom_nth, 0) <= 0;
}

static bool watch_heap;
static bool tmp_may_stay; /* the previous version is played while the new one is not complete */
static void after_the_storm(void)
{
    char path[64], tmp[64];
    int mode = server_mode;
    /* the figure is taken off while the network is still bad: how long is
       the box busy with that? */
    take_off();
    NOTE("figure taken off, server %s, WiFi %d", mode_name[mode], wifi_up);
    int64_t t0 = esp_timer_get_time();
    sd_fault_permille = oom_permille = oom_over = 0;
    WAIT(idle(), 100000, "stop");
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    if (ms > 15000)
    {
        NOTE("busy for %d s after the stop", ms / 1000);
    }
    int *l = &longest_ms[wifi_up ? mode : S_MODES];
    *l = ms > *l ? ms : *l;

    faults_off();
    NOTE("calm");
    sim_sleep(500);
    WAIT(cloud_is_ready(), 180000, "cloud ready again");
    int i = sim_rnd(FIGURES);
    pb_set_last(0, 0, 0);
    memset(&heard, 0, sizeof(heard));
    placed = UID(i);
    pb_play_content(UID(i));
    sim_sleep(200);
    pb_play_content_token(UID(i), token);
    /* the whole figure, also when it is downloaded first */
    WAIT(heard.id && heard.id != SOUND_ID && pb_is_playing(), 60000, "figure plays");
    uint32_t id = heard.id;
    if (id % 16 != (uint32_t)i)
    {
        BUG("figure %d plays content %x", i, id);
    }
    WAIT(!pb_is_busy(), 60000, "end of the figure");
    char *name = pb_build_filename(UID(i));
    snprintf(path, sizeof(path), "%s", name);
    snprintf(tmp, sizeof(tmp), "%s.tmp", name);
    sim_free(name);
    struct stat st;
    /* an SD error can look like a missing file, the new download is given up
       then and leaves its .tmp */
    bool there = sim_stat(path, &st) == 0, tmp_there = sim_stat(tmp, &st) == 0;
    if (!there || (tmp_there && !sd_faults && !tmp_may_stay))
    {
        BUG("after playing: file %s, .tmp %s", there ? "there" : "missing", tmp_there ? "there" : "gone");
    }
    sim_stat(path, &st);
    if (heard.jumps || heard.bytes != st.st_size - 4096)
    {
        BUG("heard %ld of %ld bytes with %d jumps", heard.bytes, (long)st.st_size - 4096, heard.jumps);
    }
    placed = 0;
    pb_stop();
    WAIT(!taf_verify_running() && !cloud_tls_busy() && !readahead_busy(), 60000, "background work done");
    if (mempeak_busy())
    {
        BUG("the memory gate is still taken");
    }
    readahead_pool_release(); /* kept on purpose, not lost */
    int64_t t = esp_timer_get_time();
    while (heap_live() > 0 && esp_timer_get_time() - t < 8000000)
    {
        sim_sleep(50);
    }
    if (watch_heap)
    {
        heap_check("after the storm");
    }
}

/* the card as it comes: with the box's own sounds */
static void new_card(void)
{
    sd_new();
    sim_mkdir("/sdcard/CONTENT");
    sim_mkdir("/sdcard/CONTENT/00000000");
    content_t sound = make_content(SOUND_ID, 2);
    /* network error, battery low */
    static const char *const names[] = {"/sdcard/CONTENT/00000000/0000000F", "/sdcard/CONTENT/00000000/00000003"};
    for (int i = 0; i < 2; i++)
    {
        FILE *f = sim_fopen(names[i], "wb");
        if (!f || sim_fwrite(sound.data, 1, sound.len, f) != sound.len || sim_fclose(f) != 0)
        {
            BUG("sound file");
        }
    }
    free(sound.data);
}
static void switch_on(void)
{
    faults_off();
    cloud_init();
    pb_init(NULL);
    esp_timer_handle_t w;
    esp_timer_create(&(esp_timer_create_args_t){.callback = check_watch}, &w);
    esp_timer_start_periodic(w, 500000);
}

#ifndef SIM_STORY
/* --- one case after the other, for errors that were found */
static void part_of(int i, int kib, int blocks)
{
    /* a figure of 200 blocks (800 KB, 67 s) of which the start is there */
    calm = false;
    server_kib_s = kib;
    pb_set_last(0, 0, 0);
    memset(&heard, 0, sizeof(heard));
    place(i);
    WAIT(heard.id && heard.id != SOUND_ID, 60000, "figure plays");
    sim_sleep(blocks * 4000 / kib);
}
static void gone(void)
{
    placed = 0;
    pb_figure_gone();
}
static void long_figure(int i, uint32_t id, int blocks)
{
    pthread_mutex_lock(&content_mux);
    free(figure[i].data);
    figure[i] = make_content(id, blocks);
    pthread_mutex_unlock(&content_mux);
}
static void ends_quietly(void)
{
    pb_stop();
    placed = 0;
    WAIT(idle(), 5000, "stop");
    faults_off();
}
static void whole_figure(int i, const char *what)
{
    WAIT(!pb_is_busy(), 200000, what);
    char *name = pb_build_filename(UID(i));
    if (pb_check_file(name) != PB_ERR_GOOD_FILE || pb_file_audio_id(name) != figure[i].id)
    {
        BUG("%s: the file is not complete", what);
    }
    sim_free(name);
    ends_quietly();
}
#define EXPECT(cond, ...) if (!(cond)) { BUG(__VA_ARGS__); }
static void cases(void)
{
    faults_off();
    WAIT(idle() && cloud_is_ready(), 60000, "ready");
    sim_sleep(3000);

    NOTE("case: figure lost for a second while it plays and downloads (#149)");
    long_figure(0, 0x2000, 200);
    part_of(0, 40, 10);
    int asked = content_requests;
    gone();
    sim_sleep(1000);
    place(0);
    WAIT(pb_is_playing(), 3000, "goes on");
    WAIT(!cloud_download_busy(), 60000, "download");
    EXPECT(content_requests == asked, "%d new requests for the download", content_requests - asked);
    whole_figure(0, "lost for a second");

    NOTE("case: lost for a second while it waits for the download");
    long_figure(1, 0x2001, 200);
    part_of(1, 40, 10);
    gone();
    WAIT(idle(), 10000, "stop");
    pb_set_last(UID(1), 151, 0x2001); /* had jumped to chapter 3 */
    memset(&heard, 0, sizeof(heard));
    asked = content_requests;
    place(1);
    WAIT(content_requests > asked, 5000, "request");
    asked = content_requests;
    EXPECT(pb_is_waiting() && !pb_is_playing(), "does not wait for the download");
    gone();
    sim_sleep(300);
    EXPECT(!pb_is_waiting(), "taken off, still waits");
    sim_sleep(700);
    place(1);
    sim_sleep(2000);
    EXPECT(pb_is_waiting() && content_requests == asked, "waiting %d, %d new requests", pb_is_waiting(), content_requests - asked);
    NOTE("case: a chapter is chosen while the jump before it is handled");
    uint64_t uid;
    uint32_t at, id;
    server_kib_s = 5;
    for (int k = 0; k < 8; k++)
    {
        sim_open_ms = 300;
        pb_seek_chapter(-1);
        sim_sleep(60 * k); /* one of them while the header is read */
        pb_set_chapter(3);
        sim_open_ms = 0;
        sim_sleep(1000);
        pb_get_last(&uid, &at, &id);
        EXPECT(at == 150 && pb_is_waiting(), "round %d: block %u, not chapter 3", k, at);
    }
    server_kib_s = 40;
    NOTE("case: chapter back while it waits (#149)");
    pb_seek_chapter(-1);
    pb_seek_chapter(-1);
    pb_seek_chapter(-1);
    WAIT(pb_is_playing() && heard.id, 1500, "chapter 0 plays");
    EXPECT(pb_get_chapter() == 0, "chapter %d", (int)pb_get_chapter());
    whole_figure(1, "chapter back");

    for (int k = 0; k < 8; k++)
    {
        NOTE("case: another chapter in the moment it starts, %d ms after the first", 40 * k);
        long_figure(3, 0x2020 + k, 200);
        part_of(3, 100, 120);
        gone();
        WAIT(idle(), 10000, "stop");
        server_kib_s = 40;
        pb_set_last(UID(3), 151, 0x2020 + k);
        place(3);
        WAIT(pb_is_waiting() && cloud_download_busy(), 5000, "waits for the download");
        sim_sleep(1000);
        sim_open_ms = 100;
        pb_set_chapter(1); /* is there, starts at once */
        sim_sleep(40 * k);
        k & 1 ? pb_seek_chapter(1) : pb_set_chapter(2);
        sim_open_ms = 0;
        WAIT(pb_is_playing() && pb_get_chapter() == 2, 5000, "chapter 2 plays");
        NOTE("case: two jumps in a row, %d ms apart", 20 * k);
        pb_seek_chapter(-1);
        sim_sleep(20 * k);
        pb_seek_chapter(-1);
        sim_sleep(1000);
        EXPECT(pb_get_chapter() == 0, "chapter %d", (int)pb_get_chapter());
        char *name = pb_build_filename(UID(3));
        gone();
        /* also a finished download keeps its file until the figure stayed away */
        WAIT(idle() && !sd_open_files(), 10000, "stop");
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%s.tmp", name);
        sim_unlink(tmp);
        sim_unlink(name);
        sim_free(name);
    }

    NOTE("case: the card fails during a download and keeps only what was synced");
    WAIT(!taf_verify_running(), 60000, "file check");
    char *old = pb_build_filename(UID(0));
    sim_unlink(old);
    sim_free(old);
    long_figure(0, 0x2030, 60);
    part_of(0, 20, 12);
    sd_fault_permille = 1000;
    sim_sleep(9000); /* longer than all retries of a write */
    sd_fault_permille = 0;
    WAIT(!cloud_download_busy(), 90000, "download");
    gone();
    WAIT(idle(), 10000, "stop");
    {
        char *name = pb_build_filename(UID(0));
        struct stat st;
        EXPECT(sim_stat(name, &st) == 0 && st.st_size == 61 * 4096, "file not complete");
        sim_free(name);
    }

    NOTE("case: stop from Home Assistant while it waits (#178)");
    long_figure(2, 0x2002, 200);
    part_of(2, 40, 10);
    gone();
    WAIT(idle(), 10000, "stop");
    pb_set_last(UID(2), 151, 0x2002);
    place(2);
    sim_sleep(2000);
    EXPECT(pb_is_waiting(), "does not wait for the download");
    pb_stop();
    WAIT(idle(), 2500, "stop while waiting");
    ends_quietly();

    NOTE("case: stays away, the download ends");
    calm = false;
    server_kib_s = 10;
    place(2);
    sim_sleep(3000);
    EXPECT(cloud_download_busy(), "no download");
    gone();
    sim_sleep(1500);
    EXPECT(cloud_download_busy(), "the download ended at once");
    WAIT(!cloud_download_busy(), 4000, "download ends");
    ends_quietly();

    /* figure 2 is there in part, at a server that ignores If-Range */
    static const int length[] = {180, 220, 25};
    for (int k = 0; k < 3; k++)
    {
        NOTE("case: other content of %d blocks for a partial file (#201)", length[k]);
        char *name = pb_build_filename(UID(2));
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%s.tmp", name);
        sim_free(name);
        struct stat st;
        EXPECT(sim_stat(tmp, &st) == 0 && st.st_size > 27 * 4096, "no partial file");
        long_figure(2, 0x2012 + 16 * k, length[k]);
        pb_set_last(UID(2), 151, k ? 0x2002 + 16 * k : 0x2002);
        memset(&heard, 0, sizeof(heard));
        server_kib_s = 300;
        calm = false;
        place(2);
        WAIT(pb_is_playing() && heard.id && heard.id != SOUND_ID, 10000, "new content plays");
        EXPECT(heard.id == figure[2].id && heard.jumps == 0, "content %x, %d jumps", heard.id, heard.jumps);
        whole_figure(2, "other content");
        /* a part of this version for the next round */
        WAIT(!taf_verify_running(), 60000, "file check");
        name = pb_build_filename(UID(2));
        sim_unlink(name);
        sim_free(name);
        if (k < 2)
        {
            part_of(2, 40, 30);
            gone();
            WAIT(idle(), 10000, "stop");
        }
    }
    puts("box_sim: all cases ok");
}

/* the address for outside (cloud_host_away) */
static void move_to(int what)
{
    wifi_up = false;
    sim_sleep(3000);
    home = what;
    network++;
    wifi_up = true;
}
static void away_cases(void)
{
    WAIT(cloud_is_ready(), 60000, "ready");
    EXPECT(cloud_teddycloud_up() && !away_connects, "at home: not the address at home");

    NOTE("case: another network, nothing at the address at home");
    int before = home_connects;
    move_to(HOME_NOTHING);
    EXPECT(!cloud_teddycloud_up() && !cloud_is_ready(), "new network, teddyCloud counts as verified");
    WAIT(cloud_is_ready(), 12000, "ready outside");
    EXPECT(!cloud_teddycloud_up() && !cloud_backend_is_boxine(), "outside: web interface in use");
    EXPECT(home_connects == before, "TLS connection to the address at home");
    long_figure(0, 0x3000, 60);
    part_of(0, 300, 1);
    whole_figure(0, "download outside");
    EXPECT(home_connects == before, "the figure came from the address at home");

    NOTE("case: outside for 10 minutes: only short probes");
    int p = probes, a = away_connects;
    for (int s = 0; s < 600; s++)
    {
        sim_sleep(1000);
        EXPECT(cloud_is_ready(), "not ready after %d s", s);
    }
    EXPECT(probes - p >= 8 && probes - p <= 11, "%d probes in 10 minutes", probes - p);
    EXPECT(away_connects == a && home_connects == before, "%d connections", away_connects - a);

    NOTE("case: teddyCloud answers at home again in the same network");
    home = HOME_TC;
    WAIT(cloud_teddycloud_up(), 75000, "back home");
    EXPECT(cloud_is_ready(), "not ready at home");

    NOTE("case: another device has the address of teddyCloud");
    move_to(HOME_OTHER);
    before = home_connects;
    WAIT(cloud_is_ready(), 12000, "ready outside");
    for (int s = 0; s < 600; s++)
    {
        sim_sleep(1000);
        EXPECT(!cloud_teddycloud_up(), "another device taken for teddyCloud");
    }
    EXPECT(home_connects - before <= 3, "%d TLS connections to another device", home_connects - before);

    NOTE("case: home, and teddyCloud goes away while the box stays");
    move_to(HOME_TC);
    WAIT(cloud_teddycloud_up(), 12000, "home");
    home = HOME_NOTHING;
    long_figure(1, 0x3001, 60);
    place(1);
    WAIT(cloud_is_ready() && !cloud_teddycloud_up(), 90000, "other address after a failed download");
    ends_quietly();
    part_of(1, 300, 1);
    whole_figure(1, "download outside after a failure");
    puts("box_sim: all cases with an address for outside ok");
}

/* several entry servers under the address for outside (tls_connect.c) */
static void entry_cases(void)
{
    move_to(HOME_NOTHING);
    WAIT(cloud_is_ready(), 12000, "ready outside");

    NOTE("case: the entry server in use fails during a download, the next one goes on");
    EXPECT(entry_connects[0] && !entry_connects[1] && !entry_connects[2], "not always the same entry server");
    long_figure(2, 0x3002, 60);
    part_of(2, 300, 1);
    entry[0] = ENTRY_DEAD;
    move_to(HOME_NOTHING);
    whole_figure(2, "download over the next entry server");
    EXPECT(entry_connects[1] && !entry_connects[2], "entry servers %d %d %d", entry_connects[0], entry_connects[1], entry_connects[2]);

    NOTE("case: it stays with the one that works");
    int dead = entry_connects[0];
    long_figure(0, 0x3003, 60);
    part_of(0, 300, 1);
    whole_figure(0, "download over the same entry server");
    EXPECT(entry_connects[0] == dead && !entry_connects[2], "back to the dead entry server");

    NOTE("case: an entry server connects but sends nothing");
    entry[1] = ENTRY_SILENT;
    move_to(HOME_NOTHING);
    WAIT(cloud_is_ready(), 60000, "ready over the third entry server");
    EXPECT(entry_connects[2], "third entry server not used");

    NOTE("case: none in time, then all only slow");
    entry[0] = entry[1] = entry[2] = ENTRY_DEAD;
    move_to(HOME_NOTHING);
    sim_sleep(40000);
    EXPECT(!cloud_is_ready(), "ready over dead entry servers");
    entry[0] = entry[1] = entry[2] = ENTRY_SLOW;
    WAIT(cloud_is_ready(), 90000, "ready over slow entry servers");

    NOTE("case: one address, no address");
    entry[0] = ENTRY_UP;
    entries = 1;
    move_to(HOME_NOTHING);
    WAIT(cloud_is_ready(), 12000, "ready with one address");
    entries = 0;
    move_to(HOME_NOTHING);
    sim_sleep(20000);
    EXPECT(!cloud_is_ready(), "ready without an address");

    NOTE("case: power off while the entry servers are tried");
    entries = ENTRIES;
    entry[0] = entry[1] = entry[2] = ENTRY_DEAD;
    int tried = entry_connects[0] + entry_connects[1] + entry_connects[2];
    WAIT(entry_connects[0] + entry_connects[1] + entry_connects[2] > tried, 30000, "next try");
    EXPECT(cloud_stop(11000), "cloud task went on to the next entry server");
    puts("box_sim: all cases with entry servers ok");
}

int main(int argc, char **argv)
{
    bool entries_only = argc > 1 && !strcmp(argv[1], "-entries");
    bool away = entries_only || (argc > 1 && !strcmp(argv[1], "-away"));
    bool only_cases = away || (argc > 1 && !strcmp(argv[1], "-cases"));
    seed = argc > 1 ? (unsigned)atoi(argv[1]) : 1;
    int rounds = argc > 2 ? atoi(argv[2]) : 20;
    faults = argc > 3 ? argv[3] : "wsm";
    verbose = argc > (only_cases ? 2 : 4);
    setvbuf(stdout, NULL, _IOLBF, 0);
    new_card();
    for (int i = 0; i < FIGURES; i++)
    {
        new_content(i, 0x1000 + i);
    }
    if (away)
    {
        strcpy(settings.cloud_host_away, "tc.example");
        settings.cloud_port_away = 443;
    }
    switch_on();
    if (only_cases)
    {
        entries_only ? entry_cases() : away ? away_cases() : cases();
        fflush(stdout);
        sd_remove();
        _exit(0);
    }

    /* what is allocated once and kept is there after the first figure */
    after_the_storm();
    heap_mark();
    watch_heap = true;
    for (round_no = 1; round_no <= (unsigned)rounds; round_no++)
    {
        if (has(faults, 'n'))
        {
            one_failure(1 + (round_no - 1 + seed * 7) % 60);
        }
        else
        {
            storm();
        }
        after_the_storm();
    }
    printf("box_sim: seed %u ok: %d rounds, %d starts, %d stops, %d connections, %d SD faults, %d failed allocations;"
           " longest stop",
           seed, rounds, starts, stops, connections, sd_faults, oom_faults);
    for (int i = 0; i <= S_MODES; i++)
    {
        if (longest_ms[i] > 3000)
        {
            printf(" %s %d s", i < S_MODES ? mode_name[i] : "no WiFi", longest_ms[i] / 1000);
        }
    }
    puts("");
    fflush(stdout);
    sd_remove();
    _exit(0);
}
#endif
