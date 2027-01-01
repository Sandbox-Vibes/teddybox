/*
 * Factory reset, see factory_reset.h.
 *
 * Always:
 *  - TeddyBox: teddybox.ini, TOKENS/, the logs and the crash file with the
 *    core dump, teddyCloud's CA on the SD card, its own NVS namespaces
 *    (own_ns); the caller clears the RTC memory
 *  - original firmware, as its own reset does it: the stored networks,
 *    TB_WIFI/INDEX = 0, TB_SETTINGS/LANG_ID = FAC_LANG_ID,
 *    TB_META/FIRST_BOOT_EU = 1
 * With sd: everything on the SD card, except (keep()) what the original's
 * reset leaves there too: the system sounds in CONTENT/00000000 to 00000003,
 * its list of bad blocks and update/; and the manufacturer's CA while the
 * one in flash is teddyCloud's.
 *
 * Never: the certificates in flash, TB_OTA, REGION, FAC_LANG_ID, the battery
 * thresholds, the firmware slots and the boot slot. The NVS partition is
 * never erased as a whole. A teddyCloud patch of the original firmware is
 * undone by the setup page before the request (ofw_patch_reset()).
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "ff.h"
#include "nvs.h"

#include "cloud.h"
#include "crashlog.h"
#include "factory_reset.h"
#include "settings.h"

static const char *TAG = "Reset";

#define SD "/sdcard"
#define NVS_NS "TB_RESET"
#define KEY_STATE "state"
#define KEY_TRIES "tries"
enum
{
    ST_PENDING = 1,
    ST_SD = 2,
    ST_INCOMPLETE = 4,
};
/* a card that crashes the box or a battery that gives up every time must not
   keep it from starting for good */
#define TRIES_MAX 5
#define PATH_LEN 300
#define DEPTH_MAX 12

/* ofwpatch is not here: its record is needed as long as a patch is there */
static const char *const own_ns[] = {"TB_CHG", "TB_DIS", "TB_MAINT", "TB_CRASH", "TB_SEEN", "TB_TCSET", "TB_TCR",
                                     /* the WiFi driver's own, which makes it again: a network and its password,
                                        if something used that storage once */
                                     "nvs.net80211"};

/* --- request */
static uint8_t get_u8(const char *key)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        nvs_get_u8(h, key, &v);
        nvs_close(h);
    }
    return v;
}

static esp_err_t set_state(uint8_t state, uint8_t tries)
{
    nvs_handle_t h;
    esp_err_t r = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (r != ESP_OK)
    {
        return r;
    }
    r = nvs_set_u8(h, KEY_TRIES, tries);
    if (r == ESP_OK)
    {
        r = nvs_set_u8(h, KEY_STATE, state);
    }
    if (r == ESP_OK)
    {
        r = nvs_commit(h);
    }
    nvs_close(h);
    return r;
}

esp_err_t factory_reset_request(bool sd)
{
    return set_state(ST_PENDING | (sd ? ST_SD : 0), 0);
}

bool factory_reset_pending(void)
{
    return get_u8(KEY_STATE) & ST_PENDING;
}

bool factory_reset_incomplete(bool *sd)
{
    uint8_t st = get_u8(KEY_STATE);
    if (sd)
    {
        *sd = st & ST_SD;
    }
    /* still pending in the setup mode: factory_reset_run() gave up */
    return st & (ST_INCOMPLETE | ST_PENDING);
}

void factory_reset_dismiss(void)
{
    if (factory_reset_incomplete(NULL))
    {
        set_state(0, 0);
    }
}

/* --- SD card */
static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static bool remove_entry(const char *path, bool dir)
{
    if ((dir ? rmdir(path) : unlink(path)) == 0)
    {
        return true;
    }
    if (errno == EACCES)
    {
        /* write protected on a PC; the VFS has no chmod, and which FatFs
           drive the card is depends on the order of mounting */
        for (int v = 0; v < FF_VOLUMES; v++)
        {
            char *p = malloc(PATH_LEN);
            if (p)
            {
                snprintf(p, PATH_LEN, "%d:%s", v, path + strlen(SD));
                f_chmod(p, 0, AM_RDO);
                free(p);
            }
        }
        if ((dir ? rmdir(path) : unlink(path)) == 0)
        {
            return true;
        }
    }
    if (!exists(path))
    {
        return true;
    }
    ESP_LOGE(TAG, "Cannot delete '%s' (%d)", path, errno);
    return false;
}

static bool keep_boxine_ca;

/* what stays; *into: a folder that stays, but not all that is in it */
static bool keep(const char *path, bool dir, bool *into)
{
    const char *p = path + strlen(SD);
    *into = false;
    if (dir && !strcasecmp(p, "/CONTENT"))
    {
        return *into = true;
    }
    if (dir && !strncasecmp(p, "/CONTENT/0000000", 16) && p[16] >= '0' && p[16] <= '3' && !p[17])
    {
        return true;
    }
    if (dir && keep_boxine_ca && !strcasecmp(p, "/teddybox"))
    {
        return *into = true;
    }
    if (keep_boxine_ca && !strcasecmp(path, CLOUD_BOXINE_CA_FILE))
    {
        return true;
    }
    return !strcasecmp(p, "/badblock") || (dir && !strcasecmp(p, "/update"));
}

/* deletes what is in the folder path (a buffer of PATH_LEN, used for the
   names below it too). A few entries at a time, with the folder closed while
   they are deleted. */
static bool empty_dir(char *path, int depth)
{
    enum { BATCH = 16 };
    const size_t len = strlen(path);
    bool ok = true;
    if (depth > DEPTH_MAX)
    {
        ESP_LOGE(TAG, "Too deep: '%s'", path);
        return false;
    }
    char **name = calloc(BATCH, sizeof(*name));
    if (!name)
    {
        return false;
    }
    int skip = 0; /* entries at the start that stay, or could not be deleted */
    while (true)
    {
        DIR *d = opendir(path);
        if (!d)
        {
            ESP_LOGE(TAG, "Cannot open '%s'", path);
            ok = false;
            break;
        }
        int n = 0, at = 0;
        bool broken = false;
        bool is_dir[BATCH];
        struct dirent *e;
        errno = 0;
        while (n < BATCH && (e = readdir(d)) != NULL)
        {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || at++ < skip)
            {
                continue;
            }
            is_dir[n] = e->d_type == DT_DIR;
            name[n] = strdup(e->d_name);
            if (!name[n])
            {
                broken = true;
                break;
            }
            n++;
        }
        if (n < BATCH && errno)
        {
            broken = true; /* a read error is not the end of the folder */
        }
        closedir(d);
        for (int i = 0; i < n; i++)
        {
            bool into = false, done;
            if (snprintf(path + len, PATH_LEN - len, "/%s", name[i]) >= (int)(PATH_LEN - len))
            {
                path[len] = 0;
                ESP_LOGE(TAG, "Path too long in '%s'", path);
                done = false;
                skip++;
            }
            else if (keep(path, is_dir[i], &into))
            {
                done = !into || empty_dir(path, depth + 1);
                skip++;
            }
            else
            {
                done = (!is_dir[i] || empty_dir(path, depth + 1)) && remove_entry(path, is_dir[i]);
                skip += !done;
            }
            ok = ok && done;
            path[len] = 0;
            free(name[i]);
            name[i] = NULL;
        }
        ok = ok && !broken;
        if (!n || broken)
        {
            break;
        }
        vTaskDelay(1);
    }
    free(name);
    return ok;
}

static bool sd_reset(bool all)
{
    DIR *d = opendir(SD);
    char *path = malloc(PATH_LEN);
    if (d)
    {
        closedir(d);
    }
    if (!d || !path)
    {
        ESP_LOGE(TAG, "SD card not readable");
        free(path);
        return false;
    }
    static const char *const files[] = {SETTINGS_INI_PATH, SETTINGS_INI_PATH ".tmp", SD "/tb_log.txt", SD "/tb_log.old.txt",
                                        CRASHLOG_PATH, SD "/teddybox/ca.der"};
    bool ok = true;
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++)
    {
        ok = (!exists(files[i]) || remove_entry(files[i], false)) && ok;
    }
    strcpy(path, SD "/TOKENS");
    if (exists(path))
    {
        ok = empty_dir(path, 0) && remove_entry(path, true) && ok;
    }
    if (all)
    {
        uint8_t *ca = NULL;
        size_t len = 0;
        /* not readable: better keep the copy too */
        keep_boxine_ca = cloud_load_cert("/spiflash/cert/ca.der", &ca, &len) != ESP_OK || cloud_ca_is_teddycloud(ca, len);
        free(ca);
        strcpy(path, SD);
        ok = empty_dir(path, 0) && ok;
    }
    free(path);
    return ok;
}

/* --- NVS. In the original's namespaces only what is there is changed. */
static bool gone(esp_err_t r)
{
    return r == ESP_OK || r == ESP_ERR_NVS_NOT_FOUND;
}

/* opens it if it exists; *h 0: not there (true) or an error (false) */
static bool open_existing(const char *ns, nvs_handle_t *h)
{
    *h = 0;
    esp_err_t r = nvs_open(ns, NVS_READONLY, h);
    if (r == ESP_OK)
    {
        nvs_close(*h);
        r = nvs_open(ns, NVS_READWRITE, h);
        if (r == ESP_OK)
        {
            return true;
        }
    }
    *h = 0;
    return r == ESP_ERR_NVS_NOT_FOUND;
}

static bool wifi_reset(void)
{
    nvs_handle_t h;
    const bool there = open_existing("TB_WIFI", &h);
    if (!h)
    {
        return there;
    }
    bool ok = true;
    for (int i = 0; i < 7; i++)
    {
        char key[16];
        snprintf(key, sizeof(key), "SSID%d", i);
        ok = gone(nvs_erase_key(h, key)) && ok;
        snprintf(key, sizeof(key), "PW%d", i);
        ok = gone(nvs_erase_key(h, key)) && ok;
    }
    uint8_t index;
    if (nvs_get_u8(h, "INDEX", &index) == ESP_OK)
    {
        ok = nvs_set_u8(h, "INDEX", 0) == ESP_OK && ok;
    }
    ok = nvs_commit(h) == ESP_OK && ok;
    nvs_close(h);
    return ok;
}

/* The original keeps both keys as u32. Entries as u8 can still be there, with
   another value. NVS only finds
   the first entry of a name in a page, whatever its type: rewriting one of the
   two can hide it behind the other. So all of them go, then one is written. */
static bool lang_reset(void)
{
    nvs_handle_t h;
    const bool there = open_existing("TB_SETTINGS", &h);
    if (!h)
    {
        return there;
    }
    uint8_t f8 = 0;
    uint32_t v = 0, f32 = 0;
    const bool have32 = nvs_get_u32(h, "FAC_LANG_ID", &f32) == ESP_OK, have8 = nvs_get_u8(h, "FAC_LANG_ID", &f8) == ESP_OK;
    const bool as32 = have32 || nvs_get_u32(h, "LANG_ID", &v) == ESP_OK;
    bool ok = true;
    if (have32 || have8)
    {
        esp_err_t r;
        int n = 0;
        while ((r = nvs_erase_key(h, "LANG_ID")) == ESP_OK && ++n < 10)
        {
        }
        ok = r == ESP_ERR_NVS_NOT_FOUND;
        r = as32 ? nvs_set_u32(h, "LANG_ID", have32 ? f32 : f8) : nvs_set_u8(h, "LANG_ID", f8);
        ok = r == ESP_OK && nvs_commit(h) == ESP_OK && ok;
    }
    nvs_close(h);
    return ok;
}

static bool first_boot_reset(void)
{
    nvs_handle_t h;
    const bool there = open_existing("TB_META", &h);
    if (!h)
    {
        return there;
    }
    uint8_t v;
    bool ok = true;
    if (nvs_get_u8(h, "FIRST_BOOT_EU", &v) == ESP_OK)
    {
        ok = nvs_set_u8(h, "FIRST_BOOT_EU", 1) == ESP_OK && nvs_commit(h) == ESP_OK;
    }
    nvs_close(h);
    return ok;
}

static bool own_nvs_reset(void)
{
    bool ok = true;
    for (size_t i = 0; i < sizeof(own_ns) / sizeof(own_ns[0]); i++)
    {
        nvs_handle_t h;
        bool opened = open_existing(own_ns[i], &h);
        if (opened && h)
        {
            opened = nvs_erase_all(h) == ESP_OK && nvs_commit(h) == ESP_OK;
            nvs_close(h);
        }
        ok = opened && ok;
    }
    return ok;
}

/* NVS only marks an entry as erased, the WiFi password would stay readable
   in a flash dump until its page is used again. Bits can be cleared without
   erasing the page: erased entries are filled with zeros. NVS does not look
   at them any more. Page: 32 bytes header, 32 bytes with 2 bits for each of
   the 126 entries (11 empty, 10 written, 00 erased), entries of 32 bytes. */
static bool nvs_scrub(void)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, "nvs");
    if (!p || p->encrypted)
    {
        return p != NULL;
    }
    static const uint32_t zero[8];
    int n = 0;
    for (uint32_t page = 0; page + 4096 <= p->size; page += 4096)
    {
        uint32_t head[16], entry[8];
        if (esp_partition_read(p, page, head, sizeof(head)) != ESP_OK)
        {
            return false;
        }
        if (head[0] != 0xFFFFFFFE && head[0] != 0xFFFFFFFC)
        {
            continue; /* neither in use nor full */
        }
        const uint8_t *state = (const uint8_t *)&head[8];
        for (int i = 0; i < 126; i++)
        {
            if ((state[i / 4] >> (i % 4 * 2) & 3) != 0)
            {
                continue;
            }
            uint32_t at = page + 64 + i * 32;
            if (esp_partition_read(p, at, entry, sizeof(entry)) != ESP_OK)
            {
                return false;
            }
            if (!memcmp(entry, zero, sizeof(entry)))
            {
                continue;
            }
            if (esp_partition_write(p, at, zero, sizeof(zero)) != ESP_OK)
            {
                return false;
            }
            n++;
        }
    }
    ESP_LOGI(TAG, "%d erased NVS entries overwritten", n);
    return true;
}

static struct
{
    bool sd;
    SemaphoreHandle_t done;
} job;

/* all of it, also after an error: as much as possible is gone then */
static void reset_task(void *arg)
{
    (void)arg;
    bool card = sd_reset(job.sd);
    crashlog_delete(); /* the core dump holds a copy of the memory */
    bool nvs = wifi_reset();
    nvs = lang_reset() && nvs;
    nvs = first_boot_reset() && nvs;
    nvs = own_nvs_reset() && nvs;
    nvs = nvs_scrub() && nvs;
    if (!card || !nvs)
    {
        ESP_LOGE(TAG, "Incomplete:%s%s", card ? "" : " SD card", nvs ? "" : " NVS");
    }
    else
    {
        ESP_LOGW(TAG, "Done");
    }
    ESP_LOGI(TAG, "Stack left: %u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    set_state(card && nvs ? 0 : ST_INCOMPLETE | (job.sd ? ST_SD : 0), 0);
    xSemaphoreGive(job.done);
    vTaskDelete(NULL);
}

bool factory_reset_run(void)
{
    esp_log_level_set(TAG, ESP_LOG_INFO);
    const uint8_t sd = get_u8(KEY_STATE) & ST_SD, tries = get_u8(KEY_TRIES);
    if (tries >= TRIES_MAX)
    {
        ESP_LOGE(TAG, "Given up after %d interrupted tries", tries);
        set_state(ST_INCOMPLETE | sd, 0);
        return false;
    }
    if (set_state(ST_PENDING | sd, tries + 1) != ESP_OK)
    {
        /* it could never be noted as done either: no restart after restart */
        ESP_LOGE(TAG, "NVS not writable, no reset");
        return false;
    }
    ESP_LOGW(TAG, "Factory reset%s, try %d", sd ? " with the SD card" : "", tries + 1);

    /* folders in folders need more stack than the main task has */
    job.sd = sd != 0;
    job.done = xSemaphoreCreateBinary();
    if (!job.done || xTaskCreate(reset_task, "[TB] reset", 8192, NULL, 5, NULL) != pdPASS)
    {
        ESP_LOGE(TAG, "Out of memory");
        return false;
    }
    xSemaphoreTake(job.done, portMAX_DELAY);
    return true;
}
