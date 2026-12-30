/* QEMU test of who may do what on the setup page (portal_guard.c, backup.c),
   with the real web server; mkqguard.sh run drives it with curl. The assets
   FAT is /sdcard. /test/... stand for hands and Home Assistant. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_eth.h"
#include "esp_vfs_fat.h"
#include "esp_http_server.h"
#include "nvs_flash.h"
#include "backup.h"
#include "portal_guard.h"
#include "settings.h"
#include "setup_portal.h"

static const char *TAG = "GDTEST";
static volatile bool got_ip, restarting;
static void on_ip(void *a, esp_event_base_t b, int32_t c, void *d) { got_ip = true; }
bool wifi_is_connected(void) { return got_ip; }

static esp_err_t ear(httpd_req_t *req)
{
    backup_test_unlock();
    return httpd_resp_sendstr(req, "ok");
}
static esp_err_t started_remote(httpd_req_t *req)
{
    portal_guard_init(true, "teddybox-ab12", "10.0.2.15", &restarting);
    return httpd_resp_sendstr(req, "ok");
}
static esp_err_t stack(httpd_req_t *req)
{
    char b[16];
    snprintf(b, sizeof(b), "%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    return httpd_resp_sendstr(req, b);
}

void app_main(void)
{
    nvs_flash_init();
    static wl_handle_t wl;
    esp_vfs_fat_mount_config_t mc = {.format_if_mount_failed = false, .max_files = 6};
    ESP_ERROR_CHECK(esp_vfs_fat_spiflash_mount_rw_wl("/sdcard", "assets", &mc, &wl));
    settings_init();

    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_config_t cfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&cfg);
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mac_config);
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.autonego_timeout_ms = 100;
    esp_eth_phy_t *phy = esp_eth_phy_new_dp83848(&phy_config);
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth;
    ESP_ERROR_CHECK(esp_eth_driver_install(&config, &eth));
    esp_netif_attach(netif, esp_eth_new_netif_glue(eth));
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip, NULL);
    esp_eth_start(eth);
    while (!got_ip)
    {
        vTaskDelay(100);
    }
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.stack_size = 8192;
    hc.max_uri_handlers = 50;
    httpd_handle_t server;
    portal_guard_init(false, "teddybox-ab12", "10.0.2.15", &restarting);
    ESP_ERROR_CHECK(httpd_start(&server, &hc));
    ESP_ERROR_CHECK(setup_portal_register(server));
    httpd_register_uri_handler(server, &(httpd_uri_t){.uri = "/test/ear", .method = HTTP_GET, .handler = ear});
    httpd_register_uri_handler(server, &(httpd_uri_t){.uri = "/test/remote", .method = HTTP_GET, .handler = started_remote});
    httpd_register_uri_handler(server, &(httpd_uri_t){.uri = "/test/stack", .method = HTTP_GET, .handler = stack});
    ESP_LOGI(TAG, "READY");
    while (1)
    {
        vTaskDelay(1000);
    }
}
