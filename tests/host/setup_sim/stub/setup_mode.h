#pragma once
/* what setup_portal_run() needs besides the API */
bool connect_home_net(void);
#define esp_netif_init() ESP_OK
#define esp_event_loop_create_default() ESP_OK
#define esp_netif_create_default_wifi_ap() ((void)0)
#define esp_netif_create_default_wifi_sta() ((void)0)
typedef struct { int x; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() {0}
#define esp_wifi_init(c) ((void)(c), ESP_OK)
#define esp_wifi_set_storage(s) ESP_OK
#define esp_wifi_set_mode(m) ESP_OK
#define esp_wifi_set_config(i, c) ((void)(c), ESP_OK)
#define esp_wifi_start() ESP_OK
#define esp_wifi_stop() ((void)0)
#ifndef ESP_ERROR_CHECK
#define ESP_ERROR_CHECK(x) ((void)(x))
#endif
typedef struct { int stack_size, max_open_sockets, lru_purge_enable, max_uri_handlers; } httpd_config_t;
#define HTTPD_DEFAULT_CONFIG() {0}
esp_err_t httpd_start(httpd_handle_t *h, const httpd_config_t *c);
esp_err_t httpd_stop(httpd_handle_t h);
void esp_restart(void) __attribute__((noreturn));
#define esp_err_to_name(e) ((void)(e), "error")
#define ESP_ERR_OTA_VALIDATE_FAILED 0x1503
typedef int esp_ota_img_states_t;
#define ESP_OTA_IMG_PENDING_VERIFY 1
esp_err_t esp_ota_begin(const esp_partition_t *p, size_t len, esp_ota_handle_t *h);
esp_err_t esp_ota_write(esp_ota_handle_t h, const void *d, size_t len);
esp_err_t esp_ota_end(esp_ota_handle_t h);
esp_err_t esp_ota_abort(esp_ota_handle_t h);
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p);
