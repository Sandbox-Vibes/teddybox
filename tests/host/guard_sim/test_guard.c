/* portal_guard.c with the release of backup.c (the small ear): who may do what
   on the setup page. Web server, clock and ear are simulated here. */
#include "portal_stub.h"
#include <netinet/in.h>
#include <sys/socket.h>
#define LWIP_IPV6 1
static int bk_lock;
#define taskENTER_CRITICAL(l) ((void)(l))
#define taskEXIT_CRITICAL(l) ((void)(l))
#define pdPASS 1
#undef vTaskDelay
#undef vTaskDelete
#undef xTaskCreate
#define vTaskDelete(t) ((void)0)
#define SETUP_LED_PATTERN "setup"
#define ledman_change(p) ((void)(p))
static int64_t now_us = 1;
static bool ear_now, ear_ever;
static int press_at_ms;                /* 0: nobody presses */
static void (*task)(void *);
static int elapsed_ms;
int64_t esp_timer_get_time(void) { return now_us; }
static void vTaskDelay(int ms) { now_us += ms * 1000; elapsed_ms += ms; ear_now = press_at_ms && elapsed_ms >= press_at_ms; }
static int xTaskCreate(void (*f)(void *), const char *n, int s, void *a, int p, void *h) { task = f; return pdPASS; }
static bool audio_board_ear_small(void) { return ear_now; }
void sim_log(char l, const char *t, const char *f, ...) {}
uint32_t backup_flash_size(void) { return 8 << 20; }
#define httpd_req_to_sockfd(r) ((r)->peer)
static int peer(int fd, struct sockaddr *a, socklen_t *len)
{
    struct sockaddr_in6 *s = (void *)a;
    memset(s, 0, sizeof(*s));
    s->sin6_family = AF_INET6;
    s->sin6_port = rand();
    uint8_t ip[16] = {[10] = 0xff, [11] = 0xff, 192, 168, 1, fd};
    memcpy(&s->sin6_addr, ip, 16);
    return fd ? 0 : -1;
}
#define getpeername peer
static char body[400];
esp_err_t httpd_resp_send(httpd_req_t *r, const char *b, ssize_t len) { snprintf(body, sizeof(body), "%s", b ? b : ""); return ESP_OK; }
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r, const char *f, char *val, size_t size)
{
    const char *v = !strcmp(f, "Host") ? r->host : r->origin;
    if (!v) return ESP_ERR_NOT_FOUND;
    snprintf(val, size, "%s", v);
    return strlen(v) < size ? ESP_OK : ESP_FAIL;
}
static httpd_uri_t reg;
esp_err_t httpd_register_uri_handler(httpd_handle_t h, const httpd_uri_t *u) { reg = *u; return ESP_OK; }
#include "settings.h"
static settings_t st;
const settings_t *settings_get(void) { return &st; }
#include "portal_guard.c"
#undef TAG
#define TAG "backup"
#define refuse backup_refuse
#include "backup_copy.c"
#undef refuse

static int fails, checks;
static bool restarting;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool ran;
static esp_err_t handler(httpd_req_t *r) { ran = true; return ESP_OK; }
static bool call(int from, int method, const char *uri, const char *host, const char *origin)
{
    httpd_uri_t u = {.uri = uri, .method = method, .handler = handler};
    portal_register(NULL, &u);
    httpd_req_t r = {.uri = uri, .method = method, .user_ctx = reg.user_ctx, .host = host, .origin = origin, .peer = from};
    ran = false;
    body[0] = 0;
    CHECK(reg.handler(&r) == ESP_OK);
    CHECK(ran == !(r.status));
    if (r.location) CHECK(!ran && !strcmp(r.status, "302 Found"));
    return ran;
}
static void ask(int from) { httpd_req_t r = {.peer = from}; unlock_handler(&r); }
static const char *status(int from) { httpd_req_t r = {.peer = from}; status_handler(&r); return body; }
static void wait_ear(int ms) { elapsed_ms = 0; press_at_ms = ms; if (task) task(NULL); task = NULL; ear_now = false; }

int main(void)
{
    const char *n = "teddybox-ab12", *ip = "192.168.1.9";
    static const char *const good[] = {"192.168.1.9", "192.168.1.9:80", "teddybox-ab12", "teddybox-ab12.local", "TeddyBox-AB12.fritz.box",
                                       "teddybox-ab12.lan:80", "teddybox-ab12.home.arpa"};
    static const char *const bad[] = {"", "evil.example", "teddybox-ab12.evil.example", "teddybox-ab12.local.evil.example", "teddybox-ab123",
                                      "teddybox-ab12.", "1.2.3.4.evil.example", "192.168.1.9@evil.example", "192.168.1.9:80x", "xteddybox-ab12", ":80", "teddybox-ab12.localx", "[::1]"};
    for (size_t i = 0; i < sizeof(good) / sizeof(*good); i++) CHECK(portal_host_ok(good[i], n));
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) CHECK(!portal_host_ok(bad[i], n));
    CHECK(!portal_host_ok("teddybox-ab12", "") && !portal_host_ok("", ""));
    CHECK(portal_origin_ok("http://192.168.1.9", ip) && !portal_origin_ok("null", ip) && !portal_origin_ok("https://192.168.1.9", ip));
    CHECK(!portal_origin_ok("http://192.168.1.9.evil.example", ip) && !portal_origin_ok("http://192.168.1.90", ip) && !portal_origin_ok("", ip));

    /* started with the ear at the box */
    portal_guard_init(false, n, ip, &restarting);
    CHECK(call(5, HTTP_GET, "/", ip, NULL) && call(5, HTTP_GET, "/api/config", NULL, NULL));
    CHECK(call(5, HTTP_POST, "/api/save", ip, "http://192.168.1.9") && call(5, HTTP_POST, "/api/save", ip, NULL));
    CHECK(!call(5, HTTP_POST, "/api/save", ip, "http://evil.example") && !call(5, HTTP_POST, "/api/save", ip, "null"));
    CHECK(!call(5, HTTP_GET, "/api/config", "evil.example", NULL) && !call(5, HTTP_POST, "/api/save", "evil.example", "http://evil.example"));
    CHECK(!call(5, HTTP_GET, "/", "captive.example", NULL)); /* redirected */
    char big[300];
    memset(big, 'a', 299);
    big[299] = 0;
    CHECK(!call(5, HTTP_POST, "/api/save", big, NULL) && !call(5, HTTP_POST, "/api/save", ip, big));
    CHECK(call(5, HTTP_GET, "/api/firmware/fetch/status", ip, NULL));
    CHECK(!call(5, HTTP_POST, "/api/firmware", ip, NULL) && strstr(body, "\"needs_ear\":true"));
    CHECK(!call(5, HTTP_POST, "/api/reset", ip, NULL) && !call(5, HTTP_POST, "/api/cloudreset", ip, NULL));
    CHECK(call(5, HTTP_GET, "/api/reset", ip, NULL) && call(5, HTTP_GET, "/api/cloudreset", ip, NULL));
    CHECK(!call(5, HTTP_POST, "/api/firmware?pd=1", ip, NULL) && !call(5, HTTP_POST, "/api/firmware/fetch?tag=v1.0.0", ip, NULL));

    /* the ear, for the device that asked */
    ask(5);
    CHECK(strstr(status(5), "\"waiting\":true") && strstr(status(5), "\"other\":false"));
    ask(6); /* cannot take it over */
    CHECK(strstr(status(6), "\"waiting\":false") && strstr(status(6), "\"other\":true"));
    CHECK(!call(5, HTTP_POST, "/api/firmware", ip, NULL));
    wait_ear(5000);
    CHECK(strstr(status(5), "\"unlocked\":true") && strstr(status(6), "\"unlocked\":false") && strstr(status(6), "\"other\":false"));
    CHECK(call(5, HTTP_POST, "/api/reset", ip, NULL) && !call(6, HTTP_POST, "/api/reset", ip, NULL) && call(5, HTTP_POST, "/api/cloudreset", ip, NULL));
    CHECK(call(5, HTTP_POST, "/api/firmware?pd=1", ip, NULL) && !call(6, HTTP_POST, "/api/firmware", ip, NULL) && !call(0, HTTP_POST, "/api/firmware", ip, NULL));
    CHECK(!call(5, HTTP_POST, "/api/firmware", ip, "http://evil.example")); /* the ear does not help another page */
    ask(6); /* now the other one: the first loses it, before the ear as well */
    CHECK(!call(5, HTTP_POST, "/api/firmware", ip, NULL) && !call(6, HTTP_POST, "/api/firmware", ip, NULL));
    wait_ear(0); /* nobody presses: over after 60 s */
    CHECK(strstr(status(6), "\"waiting\":false") && strstr(status(6), "\"unlocked\":false"));
    ear_now = true; /* already held when asked: not a press */
    ask(6);
    press_at_ms = 1, elapsed_ms = 0, task(NULL), task = NULL, ear_now = false;
    CHECK(strstr(status(6), "\"unlocked\":false"));
    ask(6);
    wait_ear(100);
    CHECK(call(6, HTTP_POST, "/api/firmware", ip, NULL));
    now_us += 11 * 60 * 1000000LL;
    CHECK(!call(6, HTTP_POST, "/api/firmware", ip, NULL));

    /* started from afar: reading is free, changing is not */
    portal_guard_init(true, n, ip, &restarting);
    CHECK(call(5, HTTP_GET, "/api/config", ip, NULL) && call(5, HTTP_POST, "/api/backup/unlock", ip, NULL) && call(5, HTTP_POST, "/api/cloudcheck", ip, NULL));
    static const char *const change[] = {"/api/save", "/api/ca", "/api/ca/delete?for=boxine", "/api/original", "/api/tonie/upload?uid=1", "/api/tonie/delete?uid=1", "/api/log/delete", "/api/backup/unlockx"};
    for (size_t i = 0; i < sizeof(change) / sizeof(*change); i++) CHECK(!call(5, HTTP_POST, change[i], ip, NULL));
    ask(5);
    wait_ear(1000);
    for (size_t i = 0; i < sizeof(change) / sizeof(*change); i++) CHECK(call(5, HTTP_POST, change[i], ip, NULL) && !call(6, HTTP_POST, change[i], ip, NULL));
    restarting = true; /* saved: nothing new is begun any more */
    CHECK(!call(5, HTTP_POST, "/api/save", ip, NULL) && !strstr(body, "\"needs_ear\":true") && call(5, HTTP_GET, "/api/config", ip, NULL));
    printf("setup page guard: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
