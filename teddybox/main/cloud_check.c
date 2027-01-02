/*
 * Connection check for the setup page: before leaving setup mode the user
 * sees whether the box can reach teddyCloud with the entered address.
 *
 *   certs  the box certificate and key in flash (client.der, private.der):
 *          both readable, the key belongs to the certificate
 *   ca     the CA teddyCloud's server certificate is checked with
 *   net    the box is in the home network (not in the hotspot)
 *   dns    the address resolves
 *   tls    TLS handshake with that CA and the box certificate
 *   time   GET /v1/time answers
 *
 * Runs in its own task (the handshake needs stack and some time); the page
 * starts it with POST /api/cloudcheck and polls GET /api/cloudcheck.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_tls.h"
#include "tls_slot.h"
#include "lwip/netdb.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"

#include "cloud.h"
#include "cloud_check.h"
#include "settings.h"

static const char *TAG = "Check";

#define FLASH_CERT_DIR "/spiflash/cert/"

static cloud_check_item_t items[CC_COUNT];
static const char *const keys[CC_COUNT] = {"certs", "ca", "net", "dns", "tls", "time"};
static volatile bool running;
static SemaphoreHandle_t lock;
static char check_host[64];
static uint16_t check_port;
static char hp[72]; /* "host:port" for the messages */

/* message codes with English templates ({0}..{2}); the setup page has its own
   German and English texts for each code and only falls back to msg */
static const struct
{
    const char *code, *en;
} texts[] = {
    {"certs_missing", "{0} missing in flash (/spiflash/cert/): without it no server accepts the box; restore it from the backup"},
    {"certs_badcert", "client.der is no valid certificate"},
    {"certs_badkey", "private.der is no valid key"},
    {"certs_mismatch", "private.der does not belong to client.der (files from another box?)"},
    {"certs_ok", "box certificate {0}, valid until {1}"},
    {"ca_none", "no CA: upload teddyCloud's certs/server/ca.der"},
    {"ca_bad", "{0} is no valid certificate"},
    {"ca_ok", "{0} ({1})"},
    {"ca_other", "{0} ({1}) is not teddyCloud's CA; teddyCloud's server certificate is normally signed by \"TeddyCloud Root CA\" (certs/server/ca.der)"},
    {"net_nohost", "no teddyCloud address entered"},
    {"net_hotspot", "the box is in its hotspot, not in the home network: the connection can only be checked when the setup page is opened in the home network (otherwise: log after the next start)"},
    {"net_ok", "in the home network"},
    {"dns_fail", "{0} not found: name wrong, or use the IP address"},
    {"dns_ok", "{0} = {1}"},
    {"tls_skip", "needs the certificates above"},
    {"tls_running", "connecting..."},
    {"tls_ok", "TLS with {0}, certificate accepted"},
    {"tls_untrusted", "the server's certificate is not signed by this CA: wrong CA, or another server answers on {0}"},
    {"tls_flags", "the server's certificate was refused (flags {0})"},
    {"tls_alert", "the server refused the connection (box certificate not accepted?)"},
    {"tls_err", "TLS failed (mbedtls -{0})"},
    {"tls_noconn", "no TLS connection to {0}: teddyCloud not running there, wrong port (the box port, normally 443, not the web port) or a firewall"},
    {"time_send", "request could not be sent"},
    {"time_nohttp", "no HTTP answer"},
    {"time_ok", "teddyCloud answers, time {0} UTC"},
    {"time_status", "HTTP {0} instead of the time: is this teddyCloud's box port (443), not its web port?"},
    {"none", "-"},
};

static void set(int i, cloud_check_state_t st, const char *code, const char *a0, const char *a1)
{
    const char *t = code;
    for (size_t k = 0; k < sizeof(texts) / sizeof(texts[0]); k++)
    {
        if (!strcmp(texts[k].code, code))
        {
            t = texts[k].en;
        }
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    cloud_check_item_t *it = &items[i];
    it->state = st;
    strlcpy(it->code, code, sizeof(it->code));
    strlcpy(it->arg[0], a0 ? a0 : "", sizeof(it->arg[0]));
    strlcpy(it->arg[1], a1 ? a1 : "", sizeof(it->arg[1]));
    size_t n = 0;
    for (const char *p = t; *p && n < sizeof(it->msg) - 1; p++)
    {
        if (p[0] == '{' && (p[1] == '0' || p[1] == '1') && p[2] == '}')
        {
            n += strlcpy(it->msg + n, it->arg[p[1] - '0'], sizeof(it->msg) - n);
            n = n < sizeof(it->msg) ? n : sizeof(it->msg) - 1;
            p += 2;
        }
        else
        {
            it->msg[n++] = *p;
        }
    }
    it->msg[n] = 0;
    xSemaphoreGive(lock);
    ESP_LOGI(TAG, "%s: %s %s", keys[i], st == CC_OK ? "ok" : st == CC_WARN ? "warning" : st == CC_FAIL ? "FAILED" : st == CC_SKIP ? "skipped" : "...",
             it->msg);
}

#if MBEDTLS_VERSION_MAJOR < 4
static int rng(void *ctx, unsigned char *out, size_t len)
{
    esp_fill_random(out, len);
    return 0;
}
#define KEY_PARSE(pk, key, len) mbedtls_pk_parse_key(pk, key, len, NULL, 0, rng, NULL)
#define KEY_PAIR(pub, pk) mbedtls_pk_check_pair(pub, pk, rng, NULL)
#else
/* mbedTLS 4 (ESP-IDF 6) has its own random numbers */
#define KEY_PARSE(pk, key, len) mbedtls_pk_parse_key(pk, key, len, NULL, 0)
/* mbedtls_pk_check_pair() of mbedTLS 4.0 does not know the public half of an
   RSA key in PKCS#8 form and calls every such pair wrong: compare the public
   keys in DER form, for which it is taken from the key */
static int key_pair(const mbedtls_pk_context *pub, const mbedtls_pk_context *prv)
{
    const size_t size = 600; /* RSA 4096: 550 bytes */
    uint8_t *a = malloc(2 * size);
    if (!a)
    {
        return -1;
    }
    uint8_t *b = a + size; /* both are written to the end of the buffer */
    int la = mbedtls_pk_write_pubkey_der(pub, a, size);
    int lb = mbedtls_pk_write_pubkey_der(prv, b, size);
    int ret = la > 0 && la == lb && memcmp(a + size - la, b + size - lb, la) == 0 ? 0 : -1;
    free(a);
    return ret;
}
#define KEY_PAIR(pub, pk) key_pair(pub, pk)
#endif

/* DER or PEM file with a terminating NUL (PEM needs it in the length) */
static uint8_t *load(const char *path, size_t *len, bool *pem)
{
    uint8_t *der = NULL;
    if (cloud_load_cert(path, &der, len) != ESP_OK)
    {
        return NULL;
    }
    uint8_t *buf = realloc(der, *len + 1);
    if (!buf)
    {
        free(der);
        return NULL;
    }
    buf[*len] = 0;
    *pem = strstr((char *)buf, "-----BEGIN") != NULL;
    if (*pem)
    {
        (*len)++;
    }
    return buf;
}

static void cn_of(const mbedtls_x509_crt *crt, char *out, size_t size)
{
    char subject[128];
    mbedtls_x509_dn_gets(subject, sizeof(subject), &crt->subject);
    const char *cn = strstr(subject, "CN=");
    strlcpy(out, cn ? cn + 3 : subject, size);
    char *comma = strchr(out, ',');
    if (comma)
    {
        *comma = 0;
    }
}

static bool check_certs(uint8_t **cert, size_t *cert_len, uint8_t **key, size_t *key_len)
{
    bool pem_c, pem_k;
    *cert = load(FLASH_CERT_DIR "client.der", cert_len, &pem_c);
    *key = load(FLASH_CERT_DIR "private.der", key_len, &pem_k);
    if (!*cert || !*key)
    {
        set(CC_CERTS, CC_FAIL, "certs_missing", !*cert ? "client.der" : "private.der", NULL);
        return false;
    }
    mbedtls_x509_crt crt;
    mbedtls_pk_context pk;
    mbedtls_x509_crt_init(&crt);
    mbedtls_pk_init(&pk);
    bool ok = false;
    if (mbedtls_x509_crt_parse(&crt, *cert, *cert_len) != 0)
    {
        set(CC_CERTS, CC_FAIL, "certs_badcert", NULL, NULL);
    }
    else if (KEY_PARSE(&pk, *key, *key_len) != 0)
    {
        set(CC_CERTS, CC_FAIL, "certs_badkey", NULL, NULL);
    }
    else if (KEY_PAIR(&crt.pk, &pk) != 0)
    {
        set(CC_CERTS, CC_FAIL, "certs_mismatch", NULL, NULL);
    }
    else
    {
        char cn[48];
        cn_of(&crt, cn, sizeof(cn));
        char until[40];
        snprintf(until, sizeof(until), "%04d-%02d-%02d", crt.valid_to.year, crt.valid_to.mon, crt.valid_to.day);
        set(CC_CERTS, CC_OK, "certs_ok", cn, until);
        ok = true;
    }
    mbedtls_pk_free(&pk);
    mbedtls_x509_crt_free(&crt);
    return ok;
}

static uint8_t *check_ca(size_t *len)
{
    const settings_t *s = settings_get();
    const char *path = s->ca_path;
    bool pem;
    uint8_t *ca = load(path, len, &pem);
    if (!ca)
    {
        path = FLASH_CERT_DIR "ca.der";
        ca = load(path, len, &pem);
    }
    if (!ca)
    {
        set(CC_CA, CC_FAIL, "ca_none", NULL, NULL);
        return NULL;
    }
    mbedtls_x509_crt crt;
    mbedtls_x509_crt_init(&crt);
    if (mbedtls_x509_crt_parse(&crt, ca, *len) != 0)
    {
        set(CC_CA, CC_FAIL, "ca_bad", path, NULL);
        mbedtls_x509_crt_free(&crt);
        free(ca);
        return NULL;
    }
    char cn[64];
    cn_of(&crt, cn, sizeof(cn));
    if (cloud_ca_is_teddycloud(crt.raw.p, crt.raw.len))
    {
        set(CC_CA, CC_OK, "ca_ok", cn, path);
    }
    else
    {
        /* the original CA in an unpatched box's flash; a custom one is possible */
        set(CC_CA, CC_WARN, "ca_other", cn, path);
    }
    mbedtls_x509_crt_free(&crt);
    return ca;
}

static bool in_home_net(void)
{
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!sta)
    {
        sta = esp_netif_get_default_netif();
    }
    esp_netif_ip_info_t ip;
    return sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && ip.ip.addr;
}

static void tls_error(esp_tls_t *tls)
{
    int mb = 0, flags = 0;
    esp_tls_error_handle_t h = NULL;
    if (tls && esp_tls_get_error_handle(tls, &h) == ESP_OK && h)
    {
        esp_tls_get_and_clear_last_error(h, &mb, &flags);
    }
    /* esp-tls keeps the mbedtls code positive */
    int e = mb < 0 ? -mb : mb;
    if ((flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) || e == -MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
    {
        set(CC_TLS, CC_FAIL, "tls_untrusted", hp, NULL);
    }
    else if (flags)
    {
        char f[12];
        snprintf(f, sizeof(f), "0x%x", flags);
        set(CC_TLS, CC_FAIL, "tls_flags", f, NULL);
    }
    else if (e == -MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE)
    {
        set(CC_TLS, CC_FAIL, "tls_alert", NULL, NULL);
    }
    else if (e)
    {
        char c[12];
        snprintf(c, sizeof(c), "0x%04x", e);
        set(CC_TLS, CC_FAIL, "tls_err", c, NULL);
    }
    else
    {
        set(CC_TLS, CC_FAIL, "tls_noconn", hp, NULL);
    }
}

/* GET /v1/time over the open connection: status line and the seconds */
static void check_time(esp_tls_t *tls)
{
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "GET /v1/time HTTP/1.1\r\nHost: %s\r\nUser-Agent: toniebox-esp32-teddybox/check\r\n"
                                       "Connection: close\r\n\r\n",
                     check_host);
    if (esp_tls_conn_write(tls, buf, n) != n)
    {
        set(CC_TIME, CC_FAIL, "time_send", NULL, NULL);
        return;
    }
    size_t got = 0;
    while (got < sizeof(buf) - 1)
    {
        int r = esp_tls_conn_read(tls, buf + got, sizeof(buf) - 1 - got);
        if (r <= 0)
        {
            break;
        }
        got += r;
    }
    buf[got] = 0;
    int status = 0;
    if (sscanf(buf, "HTTP/1.%*d %d", &status) != 1)
    {
        set(CC_TIME, CC_FAIL, "time_nohttp", NULL, NULL);
        return;
    }
    const char *body = strstr(buf, "\r\n\r\n");
    long long t = body ? atoll(body + 4) : 0;
    if (status == 200 && t > 1600000000LL)
    {
        time_t tt = (time_t)t;
        struct tm tm;
        gmtime_r(&tt, &tm);
        char when[64];
        snprintf(when, sizeof(when), "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                 tm.tm_min);
        set(CC_TIME, CC_OK, "time_ok", when, NULL);
    }
    else
    {
        char st[8];
        snprintf(st, sizeof(st), "%d", status);
        set(CC_TIME, CC_FAIL, "time_status", st, NULL);
    }
}

static void check_task(void *arg)
{
    uint8_t *cert = NULL, *key = NULL, *ca = NULL;
    size_t cert_len = 0, key_len = 0, ca_len = 0;
    bool certs = check_certs(&cert, &cert_len, &key, &key_len);
    ca = check_ca(&ca_len);

    if (!check_host[0])
    {
        set(CC_NET, CC_SKIP, "net_nohost", NULL, NULL);
    }
    else if (!in_home_net())
    {
        set(CC_NET, CC_SKIP, "net_hotspot", NULL, NULL);
    }
    else
    {
        set(CC_NET, CC_OK, "net_ok", NULL, NULL);
        struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *res = NULL;
        if (getaddrinfo(check_host, NULL, &hints, &res) != 0 || !res)
        {
            set(CC_DNS, CC_FAIL, "dns_fail", check_host, NULL);
        }
        else
        {
            char ip[16];
            inet_ntoa_r(((struct sockaddr_in *)res->ai_addr)->sin_addr, ip, sizeof(ip));
            freeaddrinfo(res);
            set(CC_DNS, CC_OK, "dns_ok", check_host, ip);
            if (!certs || !ca)
            {
                set(CC_TLS, CC_SKIP, "tls_skip", NULL, NULL);
            }
            else
            {
                set(CC_TLS, CC_RUNNING, "tls_running", NULL, NULL);
                esp_tls_cfg_t cfg = {.cacert_buf = ca,
                                     .cacert_bytes = ca_len,
                                     .clientcert_buf = cert,
                                     .clientcert_bytes = cert_len,
                                     .clientkey_buf = key,
                                     .clientkey_bytes = key_len,
                                     .timeout_ms = 10000,
                                     /* as the box connects to teddyCloud */
                                     .skip_common_name = true};
                /* one TLS connection at a time (tls_slot.h); RTNL steps
                   aside, a download may take longer: then check anyway */
                bool slot = tls_slot_take("connection check", 10000);
                esp_tls_t *tls = esp_tls_init();
                int r = tls ? esp_tls_conn_new_sync(check_host, strlen(check_host), check_port, &cfg, tls) : -1;
                if (r == 1)
                {
                    set(CC_TLS, CC_OK, "tls_ok", hp, NULL);
                    check_time(tls);
                }
                else
                {
                    tls_error(tls);
                }
                esp_tls_conn_destroy(tls);
                tls_slot_give(slot);
            }
        }
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int i = 0; i < CC_COUNT; i++)
    {
        if (items[i].state == CC_RUNNING || items[i].state == CC_PENDING)
        {
            items[i].state = CC_SKIP;
            strlcpy(items[i].code, "none", sizeof(items[i].code));
            strlcpy(items[i].msg, "-", sizeof(items[i].msg));
        }
    }
    xSemaphoreGive(lock);
    free(cert);
    free(key);
    free(ca);
    running = false;
    vTaskDelete(NULL);
}

bool cloud_check_start(const char *host, uint16_t port)
{
    if (!lock)
    {
        lock = xSemaphoreCreateMutex();
    }
    if (running)
    {
        return true;
    }
    strlcpy(check_host, host ? host : "", sizeof(check_host));
    check_port = port ? port : 443;
    snprintf(hp, sizeof(hp), "%s:%u", check_host, check_port);
    xSemaphoreTake(lock, portMAX_DELAY);
    memset(items, 0, sizeof(items));
    xSemaphoreGive(lock);
    running = true;
    if (xTaskCreate(check_task, "[TB] check", 10240, NULL, 5, NULL) != pdPASS)
    {
        running = false;
        return false;
    }
    return true;
}

bool cloud_check_get(cloud_check_item_t out[CC_COUNT], const char **key_out[])
{
    if (!lock)
    {
        lock = xSemaphoreCreateMutex();
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(out, items, sizeof(items));
    xSemaphoreGive(lock);
    if (key_out)
    {
        *key_out = (const char **)keys;
    }
    return running;
}
