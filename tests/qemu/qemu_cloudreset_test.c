/* QEMU test of the message to teddyCloud before a factory reset
   (cloud_reset.c) with the real TLS stack, against fake_teddycloud.py. The
   certificates are made by mkqcloudreset.sh; the server's part of the check is
   in its log. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_eth.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_vfs_fat.h"
#include "nvs_flash.h"
#include "bootsel.h"
#include "cloud.h"
#include "cloud_reset.h"
#include "settings.h"
#include "test_certs.h"

static const char *TAG = "CRTEST";
static volatile bool got_ip;
static void on_ip(void *a, esp_event_base_t b, int32_t c, void *d) { got_ip = true; }
bool wifi_is_connected(void) { return got_ip; }

static int fails;
static void check(const char *what, bool ok)
{
    ESP_LOGI(TAG, "%s %s", ok ? "OK  " : "FAIL", what);
    fails += !ok;
}

static void put(const char *path, const unsigned char *d, size_t n)
{
    FILE *f = fopen(path, "wb");
    bool ok = f && fwrite(d, 1, n, f) == n;
    if (f)
    {
        fclose(f);
    }
    if (!ok)
    {
        check(path, false);
    }
}
#define PUT(path, name) put(path, name##_der, name##_der_len)

static cloud_reset_state_t tell(int *http)
{
    if (!cloud_reset_start())
    {
        return CR_IDLE;
    }
    cloud_reset_state_t st;
    while ((st = cloud_reset_get(http)) == CR_RUNNING)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    ESP_LOGI(TAG, "%s, HTTP %d", cloud_reset_state_name(st), *http);
    vTaskDelay(pdMS_TO_TICKS(200)); /* its task is gone */
    return st;
}

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_erase());
    ESP_ERROR_CHECK(nvs_flash_init());
    settings_init();
    bootsel_init();
    static wl_handle_t wl;
    esp_vfs_fat_mount_config_t mc = {.format_if_mount_failed = true, .max_files = 6};
    ESP_ERROR_CHECK(esp_vfs_fat_spiflash_mount_rw_wl("/sdcard", "assets", &mc, &wl));
    mkdir("/sdcard/CERT", 0777);
    PUT("/sdcard/CERT/client.der", client);
    PUT("/sdcard/CERT/private.der", private);
    PUT("/sdcard/CERT/ca.der", another); /* as in a box that was never patched */
    PUT("/sdcard/tc.der", teddycloud);
    settings_t *s = settings_get_mutable();
    s->cloud_enabled = true;
    s->cloud_host[0] = 0;
    s->cloud_host_away[0] = 0;
    strcpy(s->ca_path, "/sdcard/none.der");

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
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    int http;
    check("1 no address: no request", tell(&http) == CR_NO_HOST);
    strcpy(s->cloud_host, "10.0.2.2");
    s->cloud_port = 4443;
    check("2 another CA in flash, and a server of it: no request", tell(&http) == CR_NO_CA);
    strcpy(s->ca_path, "/sdcard/tc.der");
    s->cloud_port = 443;
    check("3 200", tell(&http) == CR_OK && http == 200);
    int heap = esp_get_free_heap_size();
    check("4 403", tell(&http) == CR_REFUSED && http == 403);
    check("5 silent", tell(&http) == CR_NO_ANSWER && http == 0);
    strcpy(s->cloud_host_away, "10.0.2.2");
    s->cloud_port_away = 8443;
    check("6 at home, with an address for outside: 200 at home", tell(&http) == CR_OK);
    s->cloud_port = 9;
    check("7 nothing at home: outside", tell(&http) == CR_OK && http == 200);
    s->cloud_port = 4443;
    check("8 another server at home: outside", tell(&http) == CR_OK && http == 200);
    s->cloud_port = s->cloud_port_away = 9;
    check("9 nothing anywhere", tell(&http) == CR_NO_CONN);
    heap -= esp_get_free_heap_size();
    ESP_LOGI(TAG, "%d bytes of the heap used", heap);
    check("no memory lost", heap < 1000);
    if (fails)
    {
        ESP_LOGE(TAG, "RESULT FAIL (%d failed)", fails);
    }
    else
    {
        ESP_LOGI(TAG, "RESULT OK");
    }
}
