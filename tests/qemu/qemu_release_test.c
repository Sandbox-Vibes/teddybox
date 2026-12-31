/* QEMU test of what TeddyBox tells the manufacturer cloud directly, with the
   real TLS stack against fake_manufacturer.py: releasing the box
   (cloud_reset.c, setup mode) and, with the cloud task running, a placed
   figure (cloud_claim.c) and the box settings. The certificates are made by
   mkqrelease.sh; the server's part of the check is in its log. */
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
#include "nvs.h"
#include "nvs_flash.h"
#include "bootsel.h"
#include "cloud.h"
#include "cloud_reset.h"
#include "freshness.h"
#include "settings.h"
#include "test_certs.h"

static const char *TAG = "RELTEST";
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
    if (!f || fwrite(d, 1, n, f) != n)
    {
        check(path, false);
    }
    if (f)
    {
        fclose(f);
    }
}
#define PUT(path, name) put(path, name##_der, name##_der_len)

static cloud_reset_state_t release(int *http)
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

static bool baseline(const char *key)
{
    nvs_handle_t h;
    size_t n = 0;
    bool there = nvs_open("TB_TCSET", NVS_READONLY, &h) == ESP_OK;
    if (there)
    {
        there = nvs_get_blob(h, key, NULL, &n) == ESP_OK;
        nvs_close(h);
    }
    return there;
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
    mkdir("/sdcard/teddybox", 0777);
    PUT("/sdcard/CERT/client.der", client);
    PUT("/sdcard/CERT/private.der", private);
    PUT("/sdcard/CERT/ca.der", teddycloud); /* a box patched for teddyCloud */
    unlink(CLOUD_BOXINE_CA_FILE);
    settings_t *s = settings_get_mutable();
    strcpy(s->boxine_host, "10.0.2.2");
    strcpy(s->boxine_ca, "/sdcard/CERT/ca.der");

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

    /* the server's connections 1 to 4, in this order */
    int http;
    check("1 only teddyCloud's CA: no request", release(&http) == CR_NO_CA);
    PUT(CLOUD_BOXINE_CA_FILE, manufacturer);
    check("2 the CA on the SD card is found, 200: released", release(&http) == CR_OK && http == 200);
    check("3 403: refused", release(&http) == CR_REFUSED && http == 403);
    check("4 server with another name: nothing sent", release(&http) == CR_NO_CONN);
    int heap = esp_get_free_heap_size();
    check("5 silent server: unclear", release(&http) == CR_NO_ANSWER && http == 0);
    heap -= esp_get_free_heap_size();
    ESP_LOGI(TAG, "%d bytes of the heap used", heap);
    check("no memory lost", heap < 500);

    /* normal operation without teddyCloud */
    s->boxine_fallback = true;
    s->claim = true;
    strcpy(s->boxine_ca, CLOUD_BOXINE_CA_FILE);
    cloud_init();
    static const uint8_t token[32] = {0xAB, 0xCD};
    for (int i = 0; i < 300 && !cloud_is_ready(); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    check("6 the manufacturer cloud is the backend", cloud_is_ready() && cloud_backend_is_boxine());
    cloud_claim(0xE004035000000001ULL, token);
    vTaskDelay(pdMS_TO_TICKS(9000));
    s->boxine_claim = true;
    cloud_claim(0xE004010000000002ULL, token); /* an own tag */
    vTaskDelay(pdMS_TO_TICKS(9000));
    cloud_claim(0xE004035000000003ULL, token); /* the only one the server may see */
    vTaskDelay(pdMS_TO_TICKS(9000));
    /* what the freshness check gives on; the card here has no figure to ask for */
    freshness_settings_t box = {.max_vol_spk = 2, .slap_en = 1, .slap_dir = 0, .max_vol_hdp = 2, .led = 0};
    freshness_box_settings_received(&box);
    check("7 box settings: a baseline of its own", baseline("last_boxine") && !baseline("last"));
    check("8 no release while the cloud task runs", release(&http) == CR_NO_CONN);
    if (fails)
    {
        ESP_LOGE(TAG, "RESULT FAIL (%d failed)", fails);
    }
    else
    {
        ESP_LOGI(TAG, "RESULT OK");
    }
}
