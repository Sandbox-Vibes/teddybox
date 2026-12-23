#pragma once
/* just enough for tls_write.c; the test provides esp_tls_conn_write() */
#include <stddef.h>
#include <sys/types.h>
typedef struct esp_tls esp_tls_t;
#define ESP_TLS_ERR_SSL_WANT_READ -0x6900
#define ESP_TLS_ERR_SSL_WANT_WRITE -0x6880
ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *data, size_t datalen);
