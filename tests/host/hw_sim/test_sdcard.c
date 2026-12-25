/* sdcard.c: mount with a second try, unmount, on a model of ESP-IDF's mount
   call; tasks are threads */
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_vfs_fat.h"
#include "sdcard.h"

int log_errors;
static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int notified, tasks, core = -1, delayed_ms;
static bool no_task;
static pthread_t last;
static struct { void (*fn)(void *); void *arg; } next;
static void *run(void *p)
{
    next.fn(next.arg);
    return NULL;
}
BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, uint32_t stack, void *arg, unsigned prio, TaskHandle_t *out, int c)
{
    if (no_task)
    {
        return pdFALSE;
    }
    tasks++;
    core = c;
    next.fn = fn;
    next.arg = arg;
    pthread_create(&last, NULL, run, NULL);
    return pdPASS;
}
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return &notified; }
void vTaskDelay(TickType_t t) { delayed_ms += t; }
void vTaskDelete(TaskHandle_t t) { CHECK(!t); tasks--; }
void xTaskNotifyGive(TaskHandle_t t)
{
    CHECK(t == &notified);
    pthread_mutex_lock(&m);
    notified++;
    pthread_cond_signal(&cond);
    pthread_mutex_unlock(&m);
}
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks)
{
    pthread_mutex_lock(&m);
    while (!notified)
    {
        pthread_cond_wait(&cond, &m);
    }
    notified = 0;
    pthread_mutex_unlock(&m);
    return 1;
}

static int mounts, unmounts, mount_errors;
static esp_err_t unmount_result;
static sdmmc_card_t the_card = {.cid.name = "SD16G"};
esp_err_t esp_vfs_fat_sdmmc_mount(const char *path, const sdmmc_host_t *host, const void *slot_config,
                                  const esp_vfs_fat_sdmmc_mount_config_t *cfg, sdmmc_card_t **card)
{
    const sdmmc_slot_config_t *s = slot_config;
    mounts++;
    usleep(20000);
    /* pins of the box, see README "Hardware" and board_def.h */
    CHECK(!strcmp(path, "/sdcard") && s->width == 4 && (s->flags & SDMMC_SLOT_FLAG_INTERNAL_PULLUP));
    CHECK(s->clk == 35 && s->cmd == 38 && s->d0 == 36 && s->d1 == 37 && s->d2 == 33 && s->d3 == 34);
    CHECK(s->d4 == -1 && s->d5 == -1 && s->d6 == -1 && s->d7 == -1 && s->cd == -1 && s->wp == -1);
    /* never format a card with tonies on it */
    CHECK(!cfg->format_if_mount_failed && cfg->max_files == 5 && host->max_freq_khz == 20000);
    if (mount_errors)
    {
        mount_errors--;
        return ESP_ERR_TIMEOUT;
    }
    *card = &the_card;
    return ESP_OK;
}
esp_err_t esp_vfs_fat_sdcard_unmount(const char *path, sdmmc_card_t *card)
{
    unmounts++;
    CHECK(!strcmp(path, "/sdcard") && card == &the_card);
    return unmount_result;
}

static void reset(int errors)
{
    mounts = unmounts = delayed_ms = log_errors = 0;
    mount_errors = errors;
}
static esp_err_t mount(void)
{
    esp_err_t err = sdcard_mount();
    pthread_join(last, NULL);
    CHECK(tasks == 0 && core == 0);
    return err;
}

int main(void)
{
    CHECK(!sdcard_is_mounted() && sdcard_unmount() == ESP_OK && unmounts == 0);

    reset(0);
    CHECK(mount() == ESP_OK && sdcard_is_mounted() && mounts == 1 && delayed_ms == 0);
    CHECK(sdcard_mount() == ESP_OK && mounts == 1); /* mounted already */

    /* still in use: stays mounted, the next try works */
    unmount_result = ESP_ERR_INVALID_STATE;
    CHECK(sdcard_unmount() == ESP_ERR_INVALID_STATE && sdcard_is_mounted());
    unmount_result = ESP_OK;
    CHECK(sdcard_unmount() == ESP_OK && !sdcard_is_mounted() && unmounts == 2);
    CHECK(sdcard_unmount() == ESP_OK && unmounts == 2);

    /* first try fails: again after 300 ms */
    reset(1);
    CHECK(mount() == ESP_OK && sdcard_is_mounted() && mounts == 2 && delayed_ms == 300);
    CHECK(sdcard_unmount() == ESP_OK);

    /* no card */
    reset(100);
    CHECK(mount() == ESP_FAIL && !sdcard_is_mounted() && mounts == 2 && log_errors == 2);
    CHECK(sdcard_unmount() == ESP_OK && unmounts == 0);

    /* no memory for the task: an error at once, no waiting */
    reset(0);
    no_task = true;
    CHECK(sdcard_mount() == ESP_ERR_NO_MEM && mounts == 0);
    printf("sdcard: %s\n", fails ? "FAILED" : "all tests ok");
    return fails != 0;
}
