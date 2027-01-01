/* two small stores: the system sounds copied to the card (sfx.c, a full card)
   and the networks in NVS (wifi.c, a key of 64 hex digits) */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NVS_NOT_FOUND 0x1102
#define ESP_ERR_NVS_INVALID_LENGTH 0x110c
#define ESP_LOGI(t, ...) ((void)(t))
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
#define esp_err_to_name(e) ""
static const char *TAG = "test";
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

/* ---- NVS with the length rules of the real one ---- */
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
static struct { char key[16]; uint8_t v[80]; size_t len; } nv[20];
static int nvs_open(const char *ns, int mode, nvs_handle_t *h) { (void)ns, (void)mode; *h = 1; return ESP_OK; }
static void nvs_close(nvs_handle_t h) { (void)h; }
static int nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
static int nvs_set_blob(nvs_handle_t h, const char *key, const void *v, size_t len)
{
    (void)h;
    int i = 0;
    while (nv[i].key[0] && strcmp(nv[i].key, key)) i++;
    strcpy(nv[i].key, key);
    memcpy(nv[i].v, v, len);
    nv[i].len = len;
    return ESP_OK;
}
static int nvs_get_blob(nvs_handle_t h, const char *key, void *v, size_t *len)
{
    (void)h;
    for (int i = 0; nv[i].key[0]; i++)
        if (!strcmp(nv[i].key, key))
        {
            if (nv[i].len > *len) return ESP_ERR_NVS_INVALID_LENGTH;
            memcpy(v, nv[i].v, *len = nv[i].len);
            return ESP_OK;
        }
    return ESP_ERR_NVS_NOT_FOUND;
}
static int nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v) { return nvs_set_blob(h, key, &v, 1); }
static int nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *v) { size_t n = 1; return nvs_get_blob(h, key, v, &n); }

typedef struct { struct { uint8_t ssid[32], password[64]; } sta; } wifi_config_t;
#define WIFI_NVS_NAMESPACE "TB_WIFI"
#define WIFI_NVS_SLOTS 7
#define SFX_COPY_BUF 2048
#include "store_copy.c"

int main(void)
{
    /* newest first, all lengths of a password */
    char pw[65];
    wifi_config_t n[WIFI_NVS_SLOTS];
    CHECK(read_nvs(n, 7, true) == 0);
    for (int len = 0; len <= 64; len = len ? len + 1 : 8)
    {
        char ssid[33];
        snprintf(ssid, sizeof(ssid), "net %d", len);
        memset(pw, 'a', sizeof(pw));
        pw[len] = 0;
        CHECK(wifi_store_credentials(ssid, pw) == ESP_OK);
        CHECK(read_nvs(n, 7, false) >= 1 && !strcmp((char *)n[0].sta.ssid, ssid));
        CHECK(strnlen((char *)n[0].sta.password, 64) == (size_t)len);
    }
    CHECK(read_nvs(n, 7, false) == 7);

    /* a card that is full just before the end: nothing may be installed */
    char dir[] = "/tmp/tb_sfx_XXXXXX", dst[60], tmp[64];
    CHECK(mkdtemp(dir));
    snprintf(dst, sizeof(dst), "%s/00000001", dir);
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    FILE *src = fopen("Makefile", "rb");
    CHECK(sfx_copy(src, 1000, dst) == ESP_OK && access(dst, F_OK) == 0);
    unlink(dst);
    rewind(src);
    CHECK(symlink("/dev/full", tmp) == 0);
    CHECK(sfx_copy(src, 1000, dst) != ESP_OK && access(dst, F_OK) != 0);
    struct stat st;
    CHECK(lstat(tmp, &st) != 0);
    fclose(src);
    rmdir(dir);
    printf("system sounds and networks: %s\n", fails ? "FAILED" : "all tests ok");
    return fails != 0;
}
