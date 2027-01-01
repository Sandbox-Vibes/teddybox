/* QEMU test of factory_reset.c: the assets FAT is the SD card, the NVS is
   filled as on a box. Works on the copy of the flash image only. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "cloud.h"
#include "crashlog.h"
#include "factory_reset.h"
#include "settings.h"

static const char *TAG = "RESETTEST";
static int fails;
static void check(const char *w, bool ok)
{
    fails += !ok;
    ESP_LOGI(TAG, "%s %s", ok ? "OK  " : "FAIL", w);
}
static void put(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f || fputs("something", f) < 0)
    {
        ESP_LOGE(TAG, "write %s", path);
        fails++;
    }
    if (f)
    {
        fclose(f);
    }
}
static bool there(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}
static nvs_handle_t ns(const char *name)
{
    nvs_handle_t h;
    ESP_ERROR_CHECK(nvs_open(name, NVS_READWRITE, &h));
    return h;
}
#define SECRET "a very secret password 4711"
static bool in_flash(const char *text)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, "nvs");
    static uint8_t b[4096];
    for (uint32_t o = 0; o < p->size; o += sizeof(b))
    {
        esp_partition_read(p, o, b, sizeof(b));
        if (memmem(b, sizeof(b), text, strlen(text)))
        {
            return true;
        }
    }
    return false;
}
static void fill(void)
{
    nvs_handle_t h = ns("TB_WIFI");
    for (int i = 0; i < 30; i++)
    {
        char v[40];
        int n = snprintf(v, sizeof(v), SECRET " %d", i);
        nvs_set_blob(h, "SSID0", "Home", 4);
        nvs_set_blob(h, "PW0", v, n);
    }
    nvs_set_u8(h, "INDEX", 1);
    nvs_close(h);
    h = ns("TB_SETTINGS");
    nvs_set_u32(h, "LANG_ID", 3);
    nvs_set_u32(h, "FAC_LANG_ID", 1);
    nvs_set_str(h, "REGION", "EU");
    nvs_close(h);
    h = ns("TB_META");
    nvs_set_u8(h, "FIRST_BOOT_EU", 0);
    nvs_close(h);
    h = ns("TB_DIS");
    nvs_set_u32(h, "x", 7);
    nvs_close(h);
    mkdir("/sdcard/CONTENT", 0777);
    mkdir("/sdcard/CONTENT/00000001", 0777);
    put("/sdcard/CONTENT/00000001/00000001");
    mkdir("/sdcard/CONTENT/E0040350", 0777);
    put("/sdcard/CONTENT/E0040350/500304E0");
    mkdir("/sdcard/TOKENS", 0777);
    put("/sdcard/TOKENS/E0040350");
    put(SETTINGS_INI_PATH);
    put("/sdcard/tb_log.txt");
    put(CRASHLOG_PATH);
    mkdir("/sdcard/deep", 0777);
    char p[80] = "/sdcard/deep";
    for (int i = 0; i < 8; i++)
    {
        strcat(p, "/d");
        mkdir(p, 0777);
    }
    strcat(p, "/file");
    put(p);
    for (int i = 0; i < 40; i++)
    {
        snprintf(p, sizeof(p), "/sdcard/deep/f%d", i);
        put(p);
    }
}
static void values(void)
{
    nvs_handle_t h = ns("TB_WIFI");
    size_t n = 0;
    uint8_t v = 9;
    check("no network left", nvs_get_blob(h, "PW0", NULL, &n) == ESP_ERR_NVS_NOT_FOUND && nvs_get_blob(h, "SSID0", NULL, &n) == ESP_ERR_NVS_NOT_FOUND);
    check("INDEX 0", nvs_get_u8(h, "INDEX", &v) == ESP_OK && v == 0);
    nvs_close(h);
    h = ns("TB_SETTINGS");
    uint32_t l = 9;
    char r[8] = "";
    n = sizeof(r);
    check("the factory's language", nvs_get_u32(h, "LANG_ID", &l) == ESP_OK && l == 1);
    check("REGION stays", nvs_get_str(h, "REGION", r, &n) == ESP_OK && !strcmp(r, "EU"));
    nvs_close(h);
    h = ns("TB_META");
    check("FIRST_BOOT_EU 1", nvs_get_u8(h, "FIRST_BOOT_EU", &v) == ESP_OK && v == 1);
    nvs_close(h);
    h = ns("TB_DIS");
    check("learned battery curve gone", nvs_get_u32(h, "x", &l) == ESP_ERR_NVS_NOT_FOUND);
    nvs_close(h);
    check("the password is not in the flash any more", !in_flash("a very secret"));
    check("ini, token, log and crash file gone", !there(SETTINGS_INI_PATH) && !there("/sdcard/TOKENS") && !there("/sdcard/tb_log.txt") && !there(CRASHLOG_PATH));
    settings_init();
    check("TeddyBox takes the language of the original", settings_get()->lang_id == 1);
}

void app_main(void)
{
    static wl_handle_t wl;
    esp_vfs_fat_mount_config_t mc = {.format_if_mount_failed = false, .max_files = 6};
    ESP_ERROR_CHECK(esp_vfs_fat_spiflash_mount_rw_wl("/sdcard", "assets", &mc, &wl));
    if (nvs_flash_init() != ESP_OK)
    {
        nvs_flash_erase();
        ESP_ERROR_CHECK(nvs_flash_init());
    }
    /* once without, once with the card; each noted before a restart */
    if (!factory_reset_pending())
    {
        fill();
        check("the password is in the flash before", in_flash("a very secret"));
        check("noted", factory_reset_request(false) == ESP_OK && factory_reset_pending());
        if (!fails)
        {
            esp_restart();
        }
    }
    int heap = esp_get_free_heap_size();
    check("run without the card", factory_reset_run() && !factory_reset_pending() && !factory_reset_incomplete(NULL));
    vTaskDelay(20);
    heap -= esp_get_free_heap_size();
    ESP_LOGI(TAG, "%d bytes of the heap used", heap);
    check("no memory lost", heap < 500);
    check("figures and own files stay", there("/sdcard/CONTENT/E0040350/500304E0") && there("/sdcard/deep/f7"));
    values();

    fill();
    factory_reset_request(true);
    check("run with the card", factory_reset_run() && !factory_reset_incomplete(NULL));
    check("figures and own files gone", !there("/sdcard/CONTENT/E0040350") && !there("/sdcard/deep"));
    check("system sounds stay", there("/sdcard/CONTENT/00000001/00000001"));
    values();
    if (fails)
    {
        ESP_LOGE(TAG, "RESULT FAIL (%d failed)", fails);
    }
    else
    {
        ESP_LOGI(TAG, "RESULT OK");
    }
}
