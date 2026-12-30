#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "esp_err.h"
typedef struct esp_tls esp_tls_t;
typedef struct
{
    const uint8_t *cacert_buf, *clientcert_buf, *clientkey_buf;
    size_t cacert_bytes, clientcert_bytes, clientkey_bytes;
    int timeout_ms;
    const char *common_name;
    bool skip_common_name;
} esp_tls_cfg_t;
#define ESP_TLS_ERR_SSL_WANT_READ -0x6900
#define ESP_TLS_ERR_SSL_WANT_WRITE -0x6880
esp_tls_t *esp_tls_init(void);
int esp_tls_conn_http_new_sync(const char *url, const esp_tls_cfg_t *cfg, esp_tls_t *tls);
int esp_tls_conn_new_sync(const char *host, int len, int port, const esp_tls_cfg_t *cfg, esp_tls_t *tls);
ssize_t esp_tls_conn_read(esp_tls_t *tls, void *data, size_t len);
ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *data, size_t len);
int esp_tls_conn_destroy(esp_tls_t *tls);
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *tls, int *fd);
