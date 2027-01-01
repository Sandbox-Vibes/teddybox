/* The setup mode as a whole: setup_portal_run() with the web server's task,
   the online update (fw_fetch.c) next to it, ota.c, the figures and settings
   on the card, and hands: a browser that asks for everything in any order,
   both ears, an empty battery, or nobody.
     ./sim [seed] [rounds] [-v]
   Checked: every answer is valid JSON, only one update writes at a time, what
   the page reports as installed starts next and is complete, a restart does
   not cut an update off, saved settings are there after it, and the box goes
   off without an open file, but not while somebody uses the page. */
#include <pthread.h>
#include <stdatomic.h>
static void slow_network(void);
#include "../fuzz/fuzz_portal.c"
#include <sys/wait.h>
#include "esp_app_format.h"
#include "mbedtls/sha256.h"
#include "battery.h"
#include "charge_led.h"
#include "ledman.h"

static unsigned seed = 1;
static int round_no;
static bool verbose;
enum { OFF = 80, RESTART, ORIGINAL };

/* --- log, random numbers */
static pthread_mutex_t log_mux = PTHREAD_MUTEX_INITIALIZER;
static char lines[60][200];
static unsigned n_lines;
void sim_log(char level, const char *tag, const char *fmt, ...)
{
    char s[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof(s), fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&log_mux);
    snprintf(lines[n_lines++ % 60], 200, "%c %9.3f [%s]: %s", level, esp_timer_get_time() / 1e6, tag, s);
    if (verbose)
    {
        puts(lines[(n_lines - 1) % 60]);
    }
    pthread_mutex_unlock(&log_mux);
}
#define NOTE(...) sim_log('*', "SIM", __VA_ARGS__)
void sim_bug(const char *file, int line, const char *fmt, ...)
{
    pthread_mutex_lock(&log_mux);
    for (unsigned i = n_lines > 60 ? n_lines - 60 : 0; !verbose && i < n_lines; i++)
    {
        puts(lines[i % 60]);
    }
    printf("\nBUG (seed %u, round %d) %s:%d: ", seed, round_no, file, line);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    puts("");
    fflush(stdout);
    _exit(1);
}
unsigned sim_rnd(unsigned n)
{
    static atomic_int threads;
    static __thread uint64_t s;
    if (!s)
    {
        s = (seed * 1000003ull + round_no) * 1000003ull + ++threads;
    }
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    return (s >> 11) % n;
}

/* --- flash */
#define SLOT 200000
static uint8_t flash[SLOT];
static atomic_int writers;
static size_t flash_len, flash_want;
static atomic_bool installed; /* the new firmware starts next */
static const esp_partition_t target = {.label = "ota_0", .address = 0x10000, .size = SLOT};
const esp_partition_t *bootsel_get_update_target(bool pd) { return pd ? &target : NULL; }
static uint64_t sum(const uint8_t *p, size_t n)
{
    uint64_t s = 1469598103934665603ull;
    while (n--)
    {
        s = (s ^ *p++) * 1099511628211ull;
    }
    return s;
}
esp_err_t esp_ota_begin(const esp_partition_t *p, size_t len, esp_ota_handle_t *h)
{
    (void)p;
    if (atomic_fetch_add(&writers, 1))
    {
        BUG("two updates write into the same slot");
    }
    if (installed)
    {
        BUG("the slot of the installed update is erased");
    }
    sim_sleep(2000); /* erasing */
    flash_len = 0;
    flash_want = len;
    *h = 1;
    return ESP_OK;
}
esp_err_t esp_ota_write(esp_ota_handle_t h, const void *d, size_t len)
{
    (void)h;
    if (flash_len + len > flash_want)
    {
        BUG("more written than announced");
    }
    sim_sleep(10);
    memcpy(flash + flash_len, d, len);
    flash_len += len;
    return ESP_OK;
}
/* the image ends with its sum */
static bool complete(void)
{
    uint64_t s;
    memcpy(&s, flash + flash_len - 8, 8);
    return flash_len == flash_want && sum(flash, flash_len - 8) == s;
}
esp_err_t esp_ota_end(esp_ota_handle_t h)
{
    (void)h;
    sim_sleep(300);
    writers--;
    return complete() ? ESP_OK : ESP_ERR_OTA_VALIDATE_FAILED;
}
esp_err_t esp_ota_abort(esp_ota_handle_t h) { (void)h; writers--; return ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) { (void)p; installed = true; return ESP_OK; }

/* a firmware, damaged for kind 1 (one byte), not ours for 2, too big for 3 */
static uint8_t *image(size_t *len, int kind)
{
    size_t n = kind == 3 ? SLOT + 1000 : 20000 + sim_rnd(SLOT - 20000);
    uint8_t *p = malloc(n);
    for (size_t i = 0; i < n; i++)
    {
        p[i] = i * 7 + n;
    }
    esp_image_header_t h = {.magic = ESP_IMAGE_HEADER_MAGIC, .chip_id = ESP_CHIP_ID_ESP32S3};
    esp_app_desc_t d = {.magic_word = ESP_APP_DESC_MAGIC_WORD, .version = "v9.9.9"};
    strcpy(d.project_name, kind == 2 ? "toniebox-esp32-eu" : "teddybox");
    memcpy(p, &h, sizeof(h));
    memcpy(p + sizeof(h) + sizeof(esp_image_segment_header_t), &d, sizeof(d));
    uint64_t s = sum(p, n - 8);
    memcpy(p + n - 8, &s, 8);
    p[n / 2] ^= kind == 1;
    *len = n;
    return p;
}

int esp_ota_get_state_partition(const esp_partition_t *p, int *state) { (void)p, (void)state; return ESP_FAIL; }
int esp_ota_mark_app_invalid_rollback_and_reboot(void) { BUG("rollback"); }
int esp_ota_mark_app_valid_cancel_rollback(void) { return ESP_OK; }

/* --- GitHub, for fw_fetch.c */
enum { G_OK, G_GONE, G_CUT, G_WRONG_SUM, G_DAMAGED, G_404, G_MODES };
static atomic_int github;
static uint8_t *release;
static size_t release_len;
struct client { const char *body; size_t len, at; bool sums; int hop, status; char text[200]; };
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{
    struct client *h = sim_calloc(sizeof(*h), __FILE__, __LINE__);
    if (h)
    {
        h->sums = strstr(c->url, "SHA256SUMS");
    }
    return h;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len)
{
    (void)len;
    sim_sleep(500 + sim_rnd(2000));
    if (github == G_GONE)
    {
        return ESP_FAIL;
    }
    c->status = c->hop++ == 0 ? 302 : github == G_404 && !c->sums ? 404 : 200;
    c->at = 0;
    if (!c->sums && c->status == 200)
    {
        c->body = (char *)release;
        c->len = release_len;
    }
    else if (c->status == 200)
    {
        mbedtls_sha256_context s;
        uint8_t d[32];
        mbedtls_sha256_starts(&s, 0);
        mbedtls_sha256_update(&s, release, release_len);
        mbedtls_sha256_finish(&s, d);
        d[31] ^= github == G_WRONG_SUM;
        int n = 0;
        for (int i = 0; i < 32; i++)
        {
            n += sprintf(c->text + n, "%02x", d[i]);
        }
        strcpy(c->text + n, "  teddybox-v9.9.9.bin\n");
        c->body = c->text;
        c->len = strlen(c->text);
    }
    return ESP_OK;
}
void esp_http_client_set_redirection(esp_http_client_handle_t c) { (void)c; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return c->len; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->status; }
int esp_http_client_read(esp_http_client_handle_t c, char *buf, int len)
{
    sim_sleep(sim_rnd(100));
    if ((github == G_CUT && !c->sums && c->at > c->len / 2) || github == G_GONE)
    {
        return -1;
    }
    size_t n = c->len - c->at < (size_t)len ? c->len - c->at : (size_t)len;
    n = n > 1 ? 1 + sim_rnd(n) : n;
    memcpy(buf, c->body + c->at, n);
    c->at += n;
    return n;
}
void esp_http_client_cleanup(esp_http_client_handle_t c) { sim_free(c); }

/* --- the box */
static atomic_bool ears, weak, quiet; /* quiet: nobody uses the page */
static atomic_bool serving, told_installed, wants_original, may_cut, server_up, server_stop, going;
static atomic_llong last_used;
static settings_t saved_settings;
static atomic_bool saved_ok;
bool connect_home_net(void) { sim_sleep(3000); return true; }
void setup_portal_start_dns(void) {}
bool audio_board_ear_big(void) { return ears; }
bool audio_board_ear_small(void) { return ears; }
bool audio_board_charger_present(void) { return false; }
void charge_station(bool on) { (void)on; }
void charge_awake(void) {}
void charge_lock(void) {}
bool battery_probe(uint32_t *vbat, uint32_t *vchg, bool *run) { (void)run; *vbat = weak ? 3000 : 3900, *vchg = 0; return true; }
void ledman_change(const char *n) { (void)n; }
bool pb_is_playing(void) { return false; }
static void leave(int how)
{
    if (atomic_exchange(&going, true))
    {
        pthread_exit(NULL);
    }
    if ((installed || told_installed) && !complete())
    {
        BUG("the installed firmware is not complete");
    }
    if (told_installed && !installed)
    {
        BUG("reported as installed, but the old one starts");
    }
    if (how != OFF && !may_cut && writers)
    {
        BUG("the restart cuts an update off");
    }
    /* a request in the middle is like a power failure, see power_sim */
    if (how == RESTART && saved_ok && !serving)
    {
        settings_init();
        settings_load_ini();
        const settings_t *s = settings_get();
        if (strcmp(s->cloud_host, saved_settings.cloud_host) || strcmp(s->mqtt_pass, saved_settings.mqtt_pass) ||
            s->volume_max != saved_settings.volume_max)
        {
            BUG("the saved settings are not there after the restart");
        }
    }
    NOTE("%s", how == OFF ? "off" : how == RESTART ? "restart" : "original firmware");
    fflush(stdout);
    _exit(how);
}
void esp_restart(void) { leave(RESTART); __builtin_unreachable(); }
esp_err_t bootsel_boot_original(void)
{
    if (!wants_original)
    {
        BUG("original firmware without being asked for");
    }
    leave(ORIGINAL);
    return ESP_OK;
}

/* --- the browser: one request after the other, as the web server does them */
static void slow_network(void) { sim_sleep(sim_rnd(4) ? 5 : sim_rnd(300)); }
static uint8_t *make_taf(size_t *len, uint32_t id)
{
    int blocks = 4 + sim_rnd(30);
    size_t n = 4096 * (1 + blocks);
    uint8_t *p = calloc(1, n), digest[20], *zeros = calloc(1, 4096);
    for (size_t i = 4096; i < n; i++)
    {
        p[i] = i * id;
    }
    mbedtls_sha1_context c;
    mbedtls_sha1_starts(&c);
    mbedtls_sha1_update(&c, p + 4096, n - 4096);
    mbedtls_sha1_finish(&c, digest);
    TonieboxAudioFileHeader h = TONIEBOX_AUDIO_FILE_HEADER__INIT;
    uint32_t chapter = 0;
    h.audio_id = id;
    h.num_bytes = n - 4096;
    h.n_track_page_nums = 1;
    h.track_page_nums = &chapter;
    h.sha1_hash.data = digest;
    h.sha1_hash.len = 20;
    h._fill.data = zeros;
    h._fill.len = 4092 - toniebox_audio_file_header__get_packed_size(&h) - 1;
    size_t k = toniebox_audio_file_header__get_packed_size(&h);
    p[2] = k >> 8, p[3] = k;
    toniebox_audio_file_header__pack(&h, p + 4);
    free(zeros);
    *len = n;
    return p;
}
static size_t came; /* so much of the body of the last request arrived before the connection broke */
static cJSON *ask(int method, const char *uri, const char *query, const uint8_t *body, size_t len, bool cut_off)
{
    const httpd_uri_t *u = NULL;
    for (int i = 0; i < n_uris; i++)
    {
        u = !strcmp(uris[i].uri, uri) && uris[i].method == method ? &uris[i] : u;
    }
    if (!u)
    {
        BUG("no %s", uri);
    }
    in = body;
    in_len = came = cut_off ? sim_rnd(len + 1) : len;
    piece = 1 + sim_rnd(8000);
    timeouts = sim_rnd(4) == 0;
    out_len = 0;
    httpd_req_t req = {.content_len = len, .query = query, .uri = u->uri, .method = u->method, .user_ctx = u->user_ctx, .host = "192.168.1.9"};
    NOTE("%s?%s (%zu bytes%s)", uri, query, len, cut_off ? ", cut off" : "");
    serving = true;
    last_used = esp_timer_get_time();
    u->handler(&req);
    serving = false;
    cJSON *j = cJSON_ParseWithLength(out, out_len + 1);
    if (!j)
    {
        BUG("%s answers no JSON: %.200s", uri, out);
    }
    return j;
}
static bool ok(cJSON *j)
{
    bool r = cJSON_IsTrue(cJSON_GetObjectItem(j, "ok"));
    if (!r && cJSON_GetStringValue(cJSON_GetObjectItem(j, "error")))
    {
        NOTE("refused: %s", cJSON_GetStringValue(cJSON_GetObjectItem(j, "error")));
    }
    cJSON_Delete(j);
    return r;
}
static int wish; /* what this round mostly does */
static void request(void)
{
    char q[80], b[300];
    size_t len;
    bool cut_off = sim_rnd(8) == 0;
    int uid = 1 + sim_rnd(4);
    switch (wish && sim_rnd(3) == 0 ? 100 + wish : (int)sim_rnd(12))
    {
    case 0:
        cJSON_Delete(ask(HTTP_GET, "/api/config", "", NULL, 0, false));
        break;
    case 1:
    case 2:
        cJSON_Delete(ask(HTTP_GET, "/api/tonies", "", NULL, 0, false));
        break;
    case 3:
    case 4:
    {
        uint8_t *t = make_taf(&len, 1000 + sim_rnd(1000));
        t[len - 1] ^= sim_rnd(6) == 0;
        snprintf(q, sizeof(q), "uid=E00403500000000%d", uid);
        ok(ask(HTTP_POST, "/api/tonie/upload", q, t, len, cut_off));
        free(t);
        break;
    }
    case 5:
        snprintf(q, sizeof(q), "uid=E00403500000000%d", uid);
        ok(ask(HTTP_POST, "/api/tonie/delete", q, NULL, 0, false));
        break;
    case 6:
        snprintf(q, sizeof(q), "uid=E00403500000000%d&on=%d", uid, sim_rnd(2));
        ok(ask(HTTP_POST, "/api/tonie/own", q, NULL, 0, false));
        break;
    case 7:
        snprintf(q, sizeof(q), "uid=E00403500000000%d", uid);
        snprintf(b, sizeof(b), "Figure %u", sim_rnd(1000));
        if (ok(ask(HTTP_POST, "/api/tonie/alias", q, (uint8_t *)b, strlen(b), cut_off)) && came < strlen(b))
        {
            BUG("saved a name of which only %zu of %zu bytes arrived", came, strlen(b));
        }
        break;
    case 8:
        cJSON_Delete(ask(HTTP_GET, "/api/scan", "", (uint8_t *)"net", 3, false));
        break;
    case 9:
    case 10:
    {
        cJSON *j = ask(HTTP_GET, "/api/firmware/fetch/status", "", NULL, 0, false);
        const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "state"));
        told_installed = told_installed || (s && !strcmp(s, "done"));
        cJSON_Delete(j);
        break;
    }
    case 11:
        cJSON_Delete(ask(HTTP_GET, "/api/battery_curve", "", NULL, 0, false));
        break;
    case 101: /* online update */
    case 102:
        snprintf(q, sizeof(q), "tag=v9.9.9&pd=%d", sim_rnd(5) > 0);
        ok(ask(HTTP_POST, "/api/firmware/fetch", q, NULL, 0, false));
        if (wish == 1)
        {
            break;
        }
        /* fall through: and one from the browser */
    case 103:
    {
        int kind = sim_rnd(3) ? 0 : 1 + sim_rnd(3);
        uint8_t *t = image(&len, kind);
        sim_sleep(sim_rnd(8000));
        if (ok(ask(HTTP_POST, "/api/firmware", sim_rnd(5) ? "pd=1" : "", t, len, cut_off)))
        {
            if (kind)
            {
                BUG("firmware of kind %d installed", kind);
            }
            told_installed = true;
        }
        free(t);
        break;
    }
    case 104:
    case 105: /* 5: next to an online update */
    case 106:
        if (wish == 5 || (wish == 6 && sim_rnd(2)))
        {
            ok(ask(HTTP_POST, "/api/firmware/fetch", "tag=v9.9.9&pd=1", NULL, 0, false));
            sim_sleep(sim_rnd(15000));
        }
        if (wish == 6)
        {
            wants_original = true;
            ok(ask(HTTP_POST, "/api/original", "", NULL, 0, false));
            break;
        }
        snprintf(b, sizeof(b), "{\"wifi_ssid\":\"home\",\"cloud_host\":\"tc%u.lan\",\"mqtt_host\":\"ha\",\"mqtt_user\":\"u\",\"mqtt_pass\":\"p%u\",\"volume_max\":%u}",
                 sim_rnd(100), sim_rnd(100000), 50 + sim_rnd(50));
        if (ok(ask(HTTP_POST, "/api/save", "", (uint8_t *)b, strlen(b), cut_off)))
        {
            saved_settings = *settings_get();
            saved_ok = true;
        }
        break;
    case 107: /* the factory reset, noted for the next start */
    {
        if (sim_rnd(2)) /* teddyCloud is told first */
        {
            const bool before = reset_noted;
            told = false;
            if (ok(ask(HTTP_POST, "/api/cloudreset", "", (uint8_t *)"{\"send\":true}", 13, false)) != told)
            {
                BUG("teddyCloud told: %d", told);
            }
            if (reset_noted != before || (before && told))
            {
                BUG("a reset by telling teddyCloud, or told after it");
            }
        }
        const bool all = sim_rnd(2);
        snprintf(b, sizeof(b), "{\"sd\":%s}", all ? "true" : "false");
        const bool done = ok(ask(HTTP_POST, "/api/reset", "", (uint8_t *)b, strlen(b), cut_off));
        if (done && (!reset_noted || reset_sd != all))
        {
            BUG("the reset was not noted");
        }
        if (reset_noted && ok(ask(HTTP_POST, "/api/save", "", (uint8_t *)"{\"wifi_ssid\":\"home\"}", 20, false)))
        {
            BUG("settings saved after the reset was noted");
        }
        break;
    }
    }
}
static pthread_t server;
static void *serve(void *arg)
{
    (void)arg;
    while (!server_stop)
    {
        sim_sleep(sim_rnd(3) ? sim_rnd(500) : sim_rnd(6000));
        if (!quiet && !server_stop)
        {
            request();
        }
    }
    return NULL;
}
esp_err_t httpd_start(httpd_handle_t *h, const httpd_config_t *c)
{
    (void)h, (void)c;
    server_up = true;
    return ESP_OK;
}
/* the server starts to answer once the addresses are registered */
void ota_confirm_running(void) { pthread_create(&server, NULL, serve, NULL); }
esp_err_t httpd_stop(httpd_handle_t h)
{
    (void)h;
    server_stop = true;
    pthread_join(server, NULL); /* as the real one: the running request ends first */
    server_up = false;
    return ESP_OK;
}
/* --- hands */
enum { H_NONE, H_EARS, H_BATTERY, H_AWAY, H_WAYS };
static int way;
static void *hands(void *arg)
{
    (void)arg;
    sim_sleep(4000 + sim_rnd(40000));
    if (way == H_EARS)
    {
        NOTE("both ears");
        may_cut = true;
        ears = true;
        sim_sleep(300 + sim_rnd(1000));
        ears = false;
    }
    else if (way == H_BATTERY)
    {
        NOTE("battery empty");
        may_cut = true;
        weak = true;
    }
    else
    {
        NOTE("nobody there any more");
        quiet = true;
        for (int i = 0; i < 14; i++)
        {
            sim_sleep(3000);
            sim_skipped_us += 60000000;
        }
    }
    return NULL;
}
static void one_round(void)
{
    static const uint8_t none[] = "";
    in = none;
    cJSON_InitHooks(&(cJSON_Hooks){json_alloc, sim_free});
    settings_init();
    settings_load_ini();
    wish = sim_rnd(8);
    way = sim_rnd(3) ? H_NONE : 1 + sim_rnd(H_WAYS - 1);
    if (!wish && !way)
    {
        way = H_AWAY;
    }
    github = sim_rnd(2) ? G_OK : (int)sim_rnd(G_MODES);
    release = image(&release_len, github == G_DAMAGED ? 1 : 0);
    pthread_t t;
    if (way)
    {
        pthread_create(&t, NULL, hands, NULL);
    }
    else if (wish == 1 || wish == 2 || wish == 3)
    {
        way = H_AWAY; /* an update that fails does not end the setup mode */
        pthread_create(&t, NULL, hands, NULL);
    }
    setup_portal_run(sim_rnd(2));
    if (going)
    {
        pthread_exit(NULL);
    }
    /* off: the card is unmounted now */
    if (server_up || serving)
    {
        BUG("the web server still runs");
    }
    if (sd_open_files())
    {
        BUG("%d open files at the end", sd_open_files());
    }
    if (way == H_AWAY && esp_timer_get_time() - last_used < SETUP_PORTAL_IDLE_TIMEOUT_MS * 1000LL)
    {
        BUG("gave up %lld s after the last request", (long long)(esp_timer_get_time() - last_used) / 1000000);
    }
    if (way == H_AWAY && writers)
    {
        BUG("gave up in the middle of an update");
    }
    leave(OFF);
}
int main(int argc, char **argv)
{
    seed = argc > 1 ? (unsigned)atoi(argv[1]) : 1;
    int rounds = argc > 2 ? atoi(argv[2]) : 20, count[3] = {0};
    verbose = argc > 3;
    setvbuf(stdout, NULL, _IOLBF, 0);
    sd_new();
    sim_mkdir("/sdcard/CONTENT");
    sim_mkdir("/sdcard/teddybox");
    if (setup_portal_register(NULL) != ESP_OK)
    {
        return 1;
    }
    n_uris = 0;
    for (round_no = 1; round_no <= rounds; round_no++)
    {
        pid_t pid = fork();
        if (!pid)
        {
            alarm(100);
            esp_timer_get_time();
            one_round();
        }
        int st;
        waitpid(pid, &st, 0);
        int how = WIFEXITED(st) ? WEXITSTATUS(st) : 0;
        if (how < OFF || how > ORIGINAL)
        {
            printf("setup_sim: seed %u failed in round %d (%s %d)\n", seed, round_no, WIFSIGNALED(st) ? "signal" : "exit", WIFSIGNALED(st) ? WTERMSIG(st) : how);
            return 1;
        }
        count[how - OFF]++;
    }
    printf("setup_sim: seed %u ok: %d times off, %d restarts, %d times the original firmware\n", seed, count[0], count[1], count[2]);
    sd_remove();
    return 0;
}
