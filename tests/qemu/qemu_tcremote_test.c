/* QEMU test of tc_remote.c against a local teddyCloud (web API on port 80):
   status.json and crash.txt appear in the library, commands from cmd.json
   run once and in id order, old commands are skipped, crash_clear, the last
   status before power off. The main loop does not run in this build, so the
   commands checked are those that change settings directly. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_eth.h"
#include "esp_vfs_fat.h"
#include "esp_http_client.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "cJSON.h"
#include "settings.h"
#include "bootsel.h"
#include "cloud.h"
#include "crashlog.h"
#include "tc_remote.h"

static const char *TAG = "TCRTEST";
extern const uint8_t ca_start[] asm("_binary_tc_ca_der_start");
extern const uint8_t ca_end[] asm("_binary_tc_ca_der_end");
static volatile bool got_ip;
static void on_ip(void *a, esp_event_base_t b, int32_t c, void *d) { got_ip = true; }
bool wifi_is_connected(void) { return got_ip; }
static int fails;
static void check(const char *what, bool ok)
{
    fails += !ok;
    ESP_LOGI(TAG, "%s %s", ok ? "OK  " : "FAIL", what);
}

static char dir[32];

static int get(const char *name, char *buf, size_t size)
{
    char path[80];
    snprintf(path, sizeof(path), "/content/%s/%s", dir, name);
    esp_http_client_config_t cfg = {.host = "10.0.2.2", .port = 80, .path = path, .query = "special=library", .timeout_ms = 3000};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    int status = -1, got = 0;
    if (esp_http_client_open(c, 0) == ESP_OK)
    {
        esp_http_client_fetch_headers(c);
        status = esp_http_client_get_status_code(c);
        int r;
        while (got < (int)size - 1 && (r = esp_http_client_read(c, buf + got, size - 1 - got)) > 0)
        {
            got += r;
        }
    }
    buf[got] = 0;
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return status == 200 ? got : -1;
}

static void put(const char *name, const char *data)
{
    char head[160], query[64];
    int hl = snprintf(head, sizeof(head), "--XyZ\r\nContent-Disposition: form-data; name=\"file\"; filename=\"%s\"\r\n\r\n", name);
    const char *tail = "\r\n--XyZ--\r\n";
    snprintf(query, sizeof(query), "special=library&path=%s", dir);
    esp_http_client_config_t cfg = {.host = "10.0.2.2", .port = 80, .path = "/api/fileUpload", .query = query,
                                    .method = HTTP_METHOD_POST, .timeout_ms = 3000};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    esp_http_client_set_header(c, "Content-Type", "multipart/form-data; boundary=XyZ");
    static char body[1024];
    int bl = snprintf(body, sizeof(body), "%s%s%s", head, data, tail);
    if (esp_http_client_open(c, bl) == ESP_OK)
    {
        esp_http_client_write(c, body, bl); /* one piece, see tc_remote.c */
        esp_http_client_fetch_headers(c);
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
}

static cJSON *status(void)
{
    static char buf[3072];
    return get("status.json", buf, sizeof(buf)) > 0 ? cJSON_Parse(buf) : NULL;
}

static double num(cJSON *j, const char *a, const char *b)
{
    cJSON *o = cJSON_GetObjectItem(j, a);
    if (b)
    {
        o = cJSON_GetObjectItem(o, b);
    }
    return cJSON_IsNumber(o) ? o->valuedouble : -12345;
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
    /* a crash summary to be uploaded */
    f = fopen(CRASHLOG_PATH, "w");
    fputs("TeddyBox test crash: task 'x', PC 0x40001234\n", f);
    fclose(f);
    nvs_handle_t h;
    if (nvs_open("TB_TCR", NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
    settings_t *s = settings_get_mutable();
    strcpy(s->ca_path, "/sdcard/tcca.der");
    strcpy(s->cloud_host, "10.0.2.2");
    s->cloud_port = 443;
    s->tc_web_port = 80;
    s->cloud_enabled = true;
    s->tc_remote = true;
    s->idle_timeout_s = 180;
    s->ears_poweroff = false;
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(dir, sizeof(dir), "teddybox/%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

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
    /* a fresh NVS knows no done command: an old cmd.json from an earlier run
       would replay its settings and crash_clear (always applied), so start
       with an empty one */
    cloud_init();
    put("cmd.json", "{\"v\":1,\"cmds\":[]}");
    tc_remote_init();
    vTaskDelay(pdMS_TO_TICKS(12000)); /* time from teddyCloud, first status */

    cJSON *j = status();
    check("1 status.json in the library", j != NULL);
    check("1 online, firmware, interval", cJSON_IsTrue(cJSON_GetObjectItem(j, "online")) &&
                                              cJSON_GetStringValue(cJSON_GetObjectItem(j, "fw")) && num(j, "interval", NULL) == 30);
    check("1 state and settings", cJSON_GetObjectItem(j, "state") && num(j, "settings", "idle_timeout") == 180 &&
                                      cJSON_IsTrue(cJSON_GetObjectItem(j, "crash")));
    cJSON_Delete(j);
    static char buf[1024];
    check("1 crash.txt uploaded", get("crash.txt", buf, sizeof(buf)) > 0 && strstr(buf, "PC 0x40001234"));

    /* commands: out of order ids, one too old, an unknown one */
    long long now = (long long)time(NULL), base = now * 1000;
    char cmds[640];
    snprintf(cmds, sizeof(cmds),
             "{\"cmds\":[{\"id\":%lld,\"ts\":%lld,\"cmd\":\"set\",\"key\":\"ears_poweroff\",\"value\":1},"
             "{\"id\":%lld,\"ts\":%lld,\"cmd\":\"set\",\"key\":\"idle_timeout\",\"value\":300},"
             "{\"id\":%lld,\"ts\":%lld,\"cmd\":\"set\",\"key\":\"idle_timeout\",\"value\":240},"
             "{\"id\":%lld,\"ts\":%lld,\"cmd\":\"stop\"},"
             "{\"id\":%lld,\"ts\":%lld,\"cmd\":\"no_such_command\"}]}",
             base + 2, now, base + 1, now, base + 3, now, base + 4, now - 3600, base + 5, now);
    put("cmd.json", cmds);
    vTaskDelay(pdMS_TO_TICKS(9000));
    check("2 settings applied, in id order (240 last)", s->ears_poweroff && s->idle_timeout_s == 240);
    j = status();
    check("2 status reports the last command done", (long long)num(j, "cmd_done", NULL) == base + 5);
    check("2 status shows the new settings", num(j, "settings", "idle_timeout") == 240 && num(j, "settings", "ears_poweroff") == 1);
    cJSON_Delete(j);
    int64_t done = 0;
    if (nvs_open("TB_TCR", NVS_READONLY, &h) == ESP_OK)
    {
        nvs_get_i64(h, "done", &done);
        nvs_close(h);
    }
    check("2 last command kept in NVS", done == base + 5);

    /* the same file again: nothing runs twice */
    s->idle_timeout_s = 111;
    vTaskDelay(pdMS_TO_TICKS(7000));
    check("3 commands done are not repeated", s->idle_timeout_s == 111);

    /* crash_clear */
    snprintf(cmds, sizeof(cmds), "{\"cmds\":[{\"id\":%lld,\"ts\":%lld,\"cmd\":\"crash_clear\"}]}", base + 6, now);
    put("cmd.json", cmds);
    vTaskDelay(pdMS_TO_TICKS(8000));
    struct stat sb;
    check("4 crash log deleted on the box", stat(CRASHLOG_PATH, &sb) != 0);
    check("4 crash.txt emptied in teddyCloud", get("crash.txt", buf, sizeof(buf)) <= 0 || buf[0] == 0);
    j = status();
    check("4 status: no crash", j && cJSON_IsFalse(cJSON_GetObjectItem(j, "crash")));
    cJSON_Delete(j);

    /* power off */
    tc_remote_shutdown();
    j = status();
    check("5 last status: offline", j && cJSON_IsFalse(cJSON_GetObjectItem(j, "online")));
    cJSON_Delete(j);

    ESP_LOGI(TAG, "%s", fails ? "FAILED" : "ALL OK");
    while (1)
    {
        vTaskDelay(1000);
    }
}
