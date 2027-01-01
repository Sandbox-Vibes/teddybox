/* QEMU test of cloud_check.c (connection check on the setup page) against a
   local teddyCloud: everything right, the web port instead of the box port,
   a CA that did not sign the server certificate, a name that does not
   resolve, a missing box key. The box certificates come from the assets
   partition, mounted as /sdcard here (cloud_check.c is patched to look in
   /sdcard/CERT/). */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_eth.h"
#include "esp_vfs_fat.h"
#include "nvs_flash.h"
#include "settings.h"
#include "cloud_check.h"

static const char *TAG = "CCTEST";
extern const uint8_t ca_start[] asm("_binary_tc_ca_der_start");
extern const uint8_t ca_end[] asm("_binary_tc_ca_der_end");

static volatile bool got_ip;
static void on_ip(void *a, esp_event_base_t b, int32_t c, void *d) { got_ip = true; }

static int fails;
static void check(const char *what, bool ok)
{
    ESP_LOGI(TAG, "%s %s", ok ? "OK  " : "FAIL", what);
    fails += !ok;
}

static cloud_check_item_t it[CC_COUNT];

static void run(const char *host, uint16_t port)
{
    check("check starts", cloud_check_start(host, port, false));
    for (int i = 0; i < 600 && cloud_check_get(it, NULL); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    check("check finished", !cloud_check_get(it, NULL));
    for (int i = 0; i < CC_COUNT; i++)
    {
        ESP_LOGI(TAG, "  step %d: state %d, %s", i, it[i].state, it[i].msg);
    }
}

static bool has(int i, cloud_check_state_t st, const char *text)
{
    return it[i].state == st && (!text || strstr(it[i].msg, text));
}

void app_main(void)
{
    nvs_flash_init();
    settings_init();
    static wl_handle_t wl;
    esp_vfs_fat_mount_config_t mc = {.format_if_mount_failed = false, .max_files = 6};
    ESP_ERROR_CHECK(esp_vfs_fat_spiflash_mount_rw_wl("/sdcard", "assets", &mc, &wl));
    FILE *f = fopen("/sdcard/tcca.der", "wb");
    fwrite(ca_start, 1, ca_end - ca_start, f);
    fclose(f);
    settings_t *s = settings_get_mutable();
    strcpy(s->ca_path, "/sdcard/tcca.der");

    esp_netif_init();
    esp_event_loop_create_default();
    /* without a network: the hotspot case */
    run("10.0.2.2", 443);
    check("1 box certificate and key fit", has(CC_CERTS, CC_OK, "valid until"));
    check("1 teddyCloud CA", has(CC_CA, CC_OK, "TeddyCloud"));
    check("1 not in the home network: rest skipped", has(CC_NET, CC_SKIP, "hotspot") && it[CC_TLS].state == CC_SKIP);

    esp_netif_config_t cfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&cfg);
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    esp_eth_mac_t *emac = esp_eth_mac_new_openeth(&mac_config);
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.autonego_timeout_ms = 100;
    esp_eth_phy_t *phy = esp_eth_phy_new_dp83848(&phy_config);
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(emac, phy);
    esp_eth_handle_t eth;
    ESP_ERROR_CHECK(esp_eth_driver_install(&config, &eth));
    esp_netif_attach(netif, esp_eth_new_netif_glue(eth));
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip, NULL);
    esp_eth_start(eth);
    while (!got_ip)
    {
        vTaskDelay(100);
    }
    esp_netif_set_default_netif(netif);

    run("10.0.2.2", 443);
    check("2 all right: TLS and time", has(CC_NET, CC_OK, NULL) && has(CC_DNS, CC_OK, NULL) &&
                                           has(CC_TLS, CC_OK, "accepted") && has(CC_TIME, CC_OK, "time 20"));

    run("10.0.2.2", 80);
    check("3 web port: TLS fails", has(CC_TLS, CC_FAIL, "not the web port") && it[CC_TIME].state == CC_SKIP);

    strcpy(s->ca_path, "/sdcard/CERT/client.der"); /* a certificate that did not sign the server's */
    run("10.0.2.2", 443);
    check("4 other CA: warning", has(CC_CA, CC_WARN, "not teddyCloud"));
    check("4 other CA: server not trusted", has(CC_TLS, CC_FAIL, "not signed by this CA"));
    strcpy(s->ca_path, "/sdcard/tcca.der");

    run("no-such-host.invalid", 443);
    check("5 name does not resolve", has(CC_DNS, CC_FAIL, "not found") && it[CC_TLS].state == CC_SKIP);

    rename("/sdcard/CERT/private.der", "/sdcard/CERT/private.sav");
    run("10.0.2.2", 443);
    check("6 key missing", has(CC_CERTS, CC_FAIL, "private.der missing") && has(CC_TLS, CC_SKIP, NULL));
    rename("/sdcard/CERT/private.sav", "/sdcard/CERT/private.der");

    ESP_LOGI(TAG, "%s", fails ? "FAILED" : "ALL OK");
}
