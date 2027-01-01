/* QEMU test of the address for outside (cloud_host_away) against a local
   teddyCloud behind a relay that only knows it by its server name, as
   Tailscale Funnel does (sni_relay.py). Its name has two addresses, nothing
   answers at the first. The box certificates come from the
   assets partition, mounted as /sdcard here. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_eth.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "nvs_flash.h"
#include "settings.h"
#include "bootsel.h"
#include "cloud.h"
#include "cloud_check.h"

#define NAME "tc.away.test"
static const char *TAG = "AWTEST";
extern const uint8_t ca_start[] asm("_binary_tc_ca_der_start");
extern const uint8_t ca_end[] asm("_binary_tc_ca_der_end");
esp_err_t cloud_test_get(const char *path, const char *auth, uint32_t *bytes);

static volatile bool got_ip;
bool wifi_is_connected(void) { return got_ip; }
static void on_ip(void *a, esp_event_base_t b, int32_t c, void *d) { got_ip = true; }

static int fails;
static void check(const char *what, bool ok)
{
    ESP_LOGI(TAG, "%s %s", ok ? "OK  " : "FAIL", what);
    fails += !ok;
}

static cloud_check_item_t it[CC_COUNT];
static void run(const char *host, uint16_t port, bool away)
{
    check("check starts", cloud_check_start(host, port, away));
    for (int i = 0; i < 600 && cloud_check_get(it, NULL); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    ESP_LOGI(TAG, "  TLS: state %d, %s", it[CC_TLS].state, it[CC_TLS].msg);
}

static int wait_for(bool (*cond)(void), int ms)
{
    int64_t t = esp_timer_get_time();
    while (!cond() && esp_timer_get_time() - t < ms * 1000LL)
    {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return cond() ? (int)((esp_timer_get_time() - t) / 1000) : -1;
}

void app_main(void)
{
    nvs_flash_init();
    settings_init();
    bootsel_init();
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
    esp_netif_dns_info_t dns = {.ip.type = ESP_IPADDR_TYPE_V4};
    dns.ip.u_addr.ip4.addr = esp_ip4addr_aton("10.0.2.2");
    esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns);

    /* setup page: check of the address */
    run(NAME, 8443, true);
    check("1 second address used, name sent, certificate for another name accepted", it[CC_TLS].state == CC_OK && it[CC_TIME].state == CC_OK);
    run("10.0.2.2", 8443, false);
    check("2 without the name the relay closes", it[CC_TLS].state == CC_FAIL);
    strcpy(s->ca_path, "/sdcard/CERT/client.der"); /* a certificate that did not sign the server's */
    run(NAME, 8443, true);
    check("3 name sent, but signed by another CA: refused", it[CC_TLS].state == CC_FAIL && strstr(it[CC_TLS].msg, "not signed by this CA"));
    strcpy(s->ca_path, "/sdcard/tcca.der");

    /* cloud.c: nothing answers at the address at home */
    strcpy(s->cloud_host, "10.0.2.2");
    s->cloud_port = 4450;
    s->cloud_enabled = true;
    strcpy(s->cloud_host_away, NAME);
    s->cloud_port_away = 8443;
    cloud_init();
    int ms = wait_for(cloud_is_ready, 30000);
    ESP_LOGI(TAG, "ready after %d ms", ms);
    check("4 ready over the address for outside", ms >= 0);
    check("4 web interface not used there", !cloud_teddycloud_up() && !cloud_backend_is_boxine());
    uint32_t n = 0;
    check("4 request answered", cloud_test_get("/v1/time", NULL, &n) == ESP_OK && n >= 10);
    vTaskDelay(pdMS_TO_TICKS(12000));
    size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    vTaskDelay(pdMS_TO_TICKS(16000));
    size_t after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    check("5 still outside after some probes", cloud_is_ready() && !cloud_teddycloud_up());
    ESP_LOGI(TAG, "heap %u -> %u", (unsigned)before, (unsigned)after);
    check("5 the probes lose no memory", after + 600 >= before);

    ESP_LOGI(TAG, "open home");
    ms = wait_for(cloud_teddycloud_up, 30000);
    ESP_LOGI(TAG, "home after %d ms", ms);
    check("6 back to the address at home", ms >= 0);
    ESP_LOGI(TAG, "%s", fails ? "FAILED" : "ALL OK");
}
