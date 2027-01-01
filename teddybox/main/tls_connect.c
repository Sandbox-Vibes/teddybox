#include <string.h>
#include "esp_log.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "tls_connect.h"

/* as many as CONFIG_LWIP_DNS_MAX_HOST_IP lets lwIP keep */
#define ADDRS_MAX 3
#define TIMEOUT_MS 10000
/* while there is another address to try: a slow entry server took 3.6 s */
#define TIMEOUT_SHORT_MS 5000

static const char *TAG = "TLS";

static int resolve(const char *host, uint32_t *ips)
{
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *res = NULL;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
    {
        return 0;
    }
    int n = 0;
    for (struct addrinfo *a = res; a && n < ADDRS_MAX; a = a->ai_next)
    {
        ips[n++] = ((struct sockaddr_in *)a->ai_addr)->sin_addr.s_addr;
    }
    freeaddrinfo(res);
    return n;
}

int tls_connect_any(const char *host, uint16_t port, esp_tls_cfg_t *cfg, tls_connect_t *state,
                    bool (*stop)(void *), void *ctx, esp_tls_t **tls)
{
    *tls = NULL;
    uint32_t ips[ADDRS_MAX];
    int n = resolve(host, ips);
    if (!n)
    {
        ESP_LOGE(TAG, "No address for '%s'", host);
        return -1;
    }
    int first = 0;
    for (int i = 0; i < n; i++)
    {
        if (ips[i] == state->ip)
        {
            first = state->next ? (i + 1) % n : i;
        }
    }
    state->next = false;
    cfg->timeout_ms = n > 1 && !state->patient ? TIMEOUT_SHORT_MS : TIMEOUT_MS;
    for (int i = 0; i < n; i++)
    {
        if (i && stop && stop(ctx))
        {
            return -1;
        }
        if (*tls)
        {
            esp_tls_conn_destroy(*tls);
        }
        *tls = esp_tls_init();
        if (!*tls)
        {
            return -1;
        }
        struct in_addr in = {.s_addr = ips[(first + i) % n]};
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &in, ip, sizeof(ip));
        if (esp_tls_conn_new_sync(ip, strlen(ip), port, cfg, *tls) == 1)
        {
            if (n > 1)
            {
                ESP_LOGI(TAG, "Connected over address %d of %d of '%s'", (first + i) % n + 1, n, host);
            }
            state->ip = in.s_addr;
            state->patient = false;
            return 1;
        }
        if (n > 1)
        {
            ESP_LOGW(TAG, "No connection over address %d of %d of '%s'", (first + i) % n + 1, n, host);
        }
    }
    state->patient = true;
    return -1;
}
