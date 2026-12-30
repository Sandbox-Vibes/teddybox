#pragma once
/* what setup_portal.c, tonies_portal.c, tc_remote.c and tonie_names_tc.c
   use of ESP-IDF, for fuzz_portal.c and fuzz_tc_json.c */
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "esp_err.h"
#undef ESP_ERR_NOT_FOUND
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_INVALID_ARG 0x102
void audio_board_hw_status(bool *sd, bool *dac, bool *accel, bool *nfc);
const char *audio_board_accel_part(void);
void sim_log(char level, const char *tag, const char *fmt, ...);
#define ESP_LOGE(t, ...) sim_log('E', t, __VA_ARGS__)
#define ESP_LOGW(t, ...) sim_log('W', t, __VA_ARGS__)
#define ESP_LOGI(t, ...) sim_log('I', t, __VA_ARGS__)
#define ESP_LOGD(t, ...) ((void)(t))
#define ESP_LOG_INFO 3
#define esp_log_level_set(t, l) ((void)(t))
int64_t esp_timer_get_time(void);

/* web server */
typedef void *httpd_handle_t;
/* host, origin: NULL if not sent; peer: the last byte of the address */
typedef struct { size_t content_len; const char *query, *uri; int method; void *user_ctx; const char *host, *origin; int peer; const char *status, *location; } httpd_req_t;
typedef enum { HTTPD_404_NOT_FOUND } httpd_err_code_t;
enum { HTTP_GET, HTTP_POST };
typedef struct { const char *uri; int method; esp_err_t (*handler)(httpd_req_t *); void *user_ctx; } httpd_uri_t;
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r, const char *field, char *val, size_t size);
#define HTTPD_SOCK_ERR_TIMEOUT -3
#define HTTPD_RESP_USE_STRLEN -1
int httpd_req_recv(httpd_req_t *r, char *buf, size_t len);
esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *buf, size_t len);
esp_err_t httpd_query_key_value(const char *q, const char *key, char *val, size_t size);
esp_err_t httpd_resp_send(httpd_req_t *r, const char *buf, ssize_t len);
esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *buf, ssize_t len);
#define httpd_resp_sendstr(r, s) httpd_resp_send(r, s, HTTPD_RESP_USE_STRLEN)
#define httpd_resp_send_500(r) httpd_resp_send(r, "", 0)
#define httpd_resp_set_type(r, t) ((void)(r), (void)(t))
#define httpd_resp_set_hdr(r, k, v) ((void)(strcmp(k, "Location") ? 0 : ((r)->location = (v), 0)))
#define httpd_resp_set_status(r, s) ((void)((r)->status = (s)))
esp_err_t httpd_register_uri_handler(httpd_handle_t h, const httpd_uri_t *u);
#define httpd_register_err_handler(h, c, f) ((void)(f), ESP_OK)

/* HTTP client */
typedef struct client *esp_http_client_handle_t;
typedef enum { HTTP_METHOD_GET, HTTP_METHOD_POST } esp_http_client_method_t;
typedef struct
{
    const char *host, *path, *query, *url, *user_agent;
    int port, timeout_ms, buffer_size, buffer_size_tx, max_redirection_count;
    esp_http_client_method_t method;
    void *crt_bundle_attach;
} esp_http_client_config_t;
#define esp_crt_bundle_attach NULL
void esp_http_client_set_redirection(esp_http_client_handle_t c);
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c);
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len);
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c);
int esp_http_client_get_status_code(esp_http_client_handle_t c);
int esp_http_client_read(esp_http_client_handle_t c, char *buf, int len);
int esp_http_client_write(esp_http_client_handle_t c, const char *buf, int len);
#define esp_http_client_set_header(c, k, v) ((void)(c), (void)(k), (void)(v))
#define esp_http_client_close(c) ((void)(c))
void esp_http_client_cleanup(esp_http_client_handle_t c);

/* system */
typedef struct { uint32_t magic_word; char version[32], project_name[32]; } esp_app_desc_t;
#define ESP_APP_DESC_MAGIC_WORD 0xABCD5432
typedef struct { const char *label; uint32_t address, size; } esp_partition_t;
typedef int esp_ota_handle_t;
const esp_partition_t *esp_ota_get_running_partition(void);
#define esp_ota_get_partition_description(p, d) ((void)(p), snprintf((d)->version, 32, "v1.2.3"), snprintf((d)->project_name, 32, "teddybox"), ESP_OK)
enum { ESP_MAC_WIFI_STA, ESP_MAC_WIFI_SOFTAP };
#define esp_read_mac(m, t) memset(m, 0xAB, 6)
typedef union { struct { uint8_t ssid[32], password[64]; } sta; struct { uint8_t ssid[32]; int ssid_len, channel, max_connection, authmode; } ap; } wifi_config_t;
typedef struct { bool show_hidden; } wifi_scan_config_t;
typedef struct { uint8_t ssid[33]; int8_t rssi; int authmode; } wifi_ap_record_t;
#define WIFI_AUTH_OPEN 0
#define esp_wifi_scan_start(c, b) ((void)(c), ESP_OK)
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *r);
#define esp_vfs_fat_info(p, t, f) (*(t) = 8ULL << 30, *(f) = 4ULL << 30, ESP_OK)
typedef unsigned long DWORD;
typedef struct { uint32_t n_fatent, csize; int fs_type; } FATFS;
#define FF_VOLUMES 2
#define FF_SS_SDCARD 512
enum { FR_OK, FS_FAT32, FS_EXFAT };
#define f_getfree(d, f, fs) ((void)(d), (void)(f), (void)(fs), 1)
typedef struct { struct { uint32_t addr; } ip; } esp_netif_ip_info_t;
typedef void esp_netif_t;
#define esp_netif_get_handle_from_ifkey(k) NULL
#define esp_netif_get_ip_info(n, i) ((void)(i), ESP_FAIL)
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(a) 1, 2, 3, 4
#ifdef SETUP_SIM /* the setup mode as a whole, with tasks */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "setup_mode.h"
#else
typedef uint32_t TickType_t;
#define pdMS_TO_TICKS(ms) (ms)
#define portMAX_DELAY 0xFFFFFFFFu
#define vTaskDelay(t) ((void)(t))
#define vTaskDelete(t) ((void)(t))
#define xTaskCreate(f, n, s, a, p, h) ((void)(f), 1)
#endif
#define MALLOC_CAP_8BIT 4
#define heap_caps_get_largest_free_block(c) ((size_t)60000)

/* certificates: PEM or DER by their first bytes, nothing is parsed */
typedef struct { int subject; struct { uint8_t *p; size_t len; } raw; struct { int year, mon, day; } valid_to; } mbedtls_x509_crt;
void mbedtls_x509_crt_init(mbedtls_x509_crt *c);
int mbedtls_x509_crt_parse(mbedtls_x509_crt *c, const unsigned char *d, size_t len);
void mbedtls_x509_crt_free(mbedtls_x509_crt *c);
int mbedtls_x509_dn_gets(char *b, size_t n, const int *subject);
/* SHA-1 of the upload: a sum, so that the fuzzer can hit it */
typedef struct { uint8_t s; } mbedtls_sha1_context;
#define mbedtls_sha1_init(c) ((c)->s = 0)
#define mbedtls_sha1_starts(c) ((c)->s = 0)
#define mbedtls_sha1_free(c) ((void)(c))
static inline void mbedtls_sha1_update(mbedtls_sha1_context *c, const uint8_t *d, size_t n) { while (n--) c->s ^= *d++; }
#define mbedtls_sha1_finish(c, out) memset(out, (c)->s & 1, 20)
