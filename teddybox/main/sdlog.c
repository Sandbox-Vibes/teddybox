#include "sdlog.h"
#include "portal_guard.h"

#ifdef CONFIG_TEDDYBOX_SD_LOG
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_cpu.h"

#define LOG_FILE "/sdcard/tb_log.txt"
#define LOG_OLD "/sdcard/tb_log.old.txt"
#define LOG_MAX (4L * 1024 * 1024)
#define RING_SIZE 4608
#define CHUNK 1024
#define FLUSH_MS 5000
#define STAMP_S 60 /* a line with the clock time at most once a minute */
/* copying a line needs vsnprintf on the logging task's stack (about 1 KB):
   with less left than this the line only goes to the serial port. The
   readahead task (3 KB) got down to 32 bytes free with SD errors logged. */
#define STACK_RESERVE 1536

static char ring[RING_SIZE];
static size_t head, used; /* write position, bytes in the ring */
static unsigned dropped;
static char line[256];   /* formatting, under the lock (no extra stack in the logging task) */
static char chunk[CHUNK]; /* writer only */
static SemaphoreHandle_t lock;    /* ring and line */
static SemaphoreHandle_t file_lock; /* the files: writer, download, delete */
static TaskHandle_t writer;
static vprintf_like_t prev;
static volatile bool writing, stopped;
static int64_t last_stamp_us = -1;
static void (*log_touch)(void);

static void ring_put(const char *s, size_t n)
{
    if (n > RING_SIZE)
    {
        s += n - RING_SIZE;
        dropped += n - RING_SIZE;
        n = RING_SIZE;
    }
    if (used + n > RING_SIZE)
    {
        /* full: drop the oldest */
        size_t drop = used + n - RING_SIZE;
        dropped += drop;
        used -= drop;
    }
    for (size_t i = 0; i < n; i++)
    {
        ring[(head + i) % RING_SIZE] = s[i];
    }
    head = (head + n) % RING_SIZE;
    used += n;
}

static size_t ring_take(char *out, size_t max)
{
    size_t n = used < max ? used : max;
    size_t tail = (head + RING_SIZE - used) % RING_SIZE;
    for (size_t i = 0; i < n; i++)
    {
        out[i] = ring[(tail + i) % RING_SIZE];
    }
    used -= n;
    return n;
}

static int hook(const char *fmt, va_list ap)
{
    va_list copy;
    va_copy(copy, ap);
    int r = prev ? prev(fmt, ap) : vprintf(fmt, ap);
    /* not from interrupts, not from the writer itself (FATFS logs) */
    if (xPortInIsrContext() || xTaskGetCurrentTaskHandle() == writer || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
    {
        va_end(copy);
        return r;
    }
    /* little stack left in this task: no vsnprintf here (would overflow it) */
    if ((uint8_t *)esp_cpu_get_sp() - (uint8_t *)pxTaskGetStackStart(NULL) < STACK_RESERVE)
    {
        dropped += 80;
        va_end(copy);
        return r;
    }
    if (xSemaphoreTake(lock, pdMS_TO_TICKS(20)) == pdTRUE)
    {
        int n = vsnprintf(line, sizeof(line), fmt, copy);
        if (n > 0)
        {
            ring_put(line, (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1);
        }
        bool wake = used > RING_SIZE / 2;
        xSemaphoreGive(lock);
        if (wake && writer && writing)
        {
            xTaskNotifyGive(writer);
        }
    }
    else
    {
        dropped += 80; /* about a line */
    }
    va_end(copy);
    return r;
}

static void rotate(FILE **f)
{
    long size = ftell(*f);
    if (size < LOG_MAX)
    {
        return;
    }
    fclose(*f);
    remove(LOG_OLD);
    rename(LOG_FILE, LOG_OLD);
    *f = fopen(LOG_FILE, "a");
}

/* everything from the ring into the file */
static void flush_wait(TickType_t wait)
{
    if (!writing || stopped || xSemaphoreTake(file_lock, wait) != pdTRUE)
    {
        return;
    }
    FILE *f = fopen(LOG_FILE, "a");
    if (f)
    {
        int64_t now = esp_timer_get_time();
        time_t t = time(NULL);
        if (last_stamp_us < 0 || now - last_stamp_us > STAMP_S * 1000000LL)
        {
            last_stamp_us = now;
            char when[32] = "clock not set";
            if (t > 1700000000)
            {
                struct tm tm;
                localtime_r(&t, &tm);
                strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tm);
            }
            fprintf(f, "--- %s, %lld ms since start\n", when, (long long)(now / 1000));
        }
        for (;;)
        {
            xSemaphoreTake(lock, portMAX_DELAY);
            unsigned lost = dropped;
            dropped = 0;
            size_t n = ring_take(chunk, sizeof(chunk));
            xSemaphoreGive(lock);
            if (lost)
            {
                fprintf(f, "--- about %u bytes of log lost (RAM buffer full or little stack in the logging task)\n", lost);
            }
            if (!n)
            {
                break;
            }
            fwrite(chunk, 1, n, f);
        }
        fseek(f, 0, SEEK_END);
        rotate(&f);
        if (f)
        {
            fclose(f);
        }
    }
    xSemaphoreGive(file_lock);
}

static void flush_now(void)
{
    flush_wait(portMAX_DELAY);
}

static void writer_task(void *arg)
{
    for (;;)
    {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FLUSH_MS));
        flush_now();
    }
}

static void on_restart(void)
{
    /* esp_restart(): what is left, the scheduler still runs; not stuck behind a download */
    flush_wait(pdMS_TO_TICKS(500));
}

void sdlog_init(void)
{
    lock = xSemaphoreCreateMutex();
    file_lock = xSemaphoreCreateMutex();
    if (!lock || !file_lock)
    {
        return;
    }
    prev = esp_log_set_vprintf(hook);
}

static long file_size(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 ? (long)st.st_size : 0;
}

void sdlog_start(void)
{
    if (!lock || writer)
    {
        return;
    }
    struct stat st;
    if (stat("/sdcard", &st) != 0)
    {
        return;
    }
    if (file_size(LOG_FILE) >= LOG_MAX && file_size(LOG_FILE) == file_size(LOG_OLD))
    {
        /* power failed in the rename of rotate(): two names for the same
           clusters. Going on with them could damage other files (safe_file.h). */
        remove(LOG_OLD);
        remove(LOG_FILE);
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    const esp_app_desc_t *app = esp_app_get_description();
    char hdr[128];
    int n = snprintf(hdr, sizeof(hdr), "\n=== TeddyBox %s start, reset reason %d ===\n", app->version, (int)esp_reset_reason());
    /* in front of what is in the ring is not possible; it marks the start well enough after it */
    ring_put(hdr, n);
    xSemaphoreGive(lock);
    writing = true;
    stopped = false;
    if (xTaskCreate(writer_task, "sdlog", 5120, NULL, 1, &writer) != pdPASS)
    {
        writing = false;
        return;
    }
    esp_register_shutdown_handler(on_restart);
}

void sdlog_stop(void)
{
    flush_now();
    stopped = true;
}

/* ---- setup page ---- */

static void touch_page(void)
{
    if (log_touch)
    {
        log_touch();
    }
}

static esp_err_t send_file(httpd_req_t *req, const char *path, char *buf)
{
    FILE *f = fopen(path, "r");
    if (!f)
    {
        return ESP_OK;
    }
    size_t n;
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && (n = fread(buf, 1, 1024, f)) > 0)
    {
        err = httpd_resp_send_chunk(req, buf, n);
    }
    fclose(f);
    return err;
}

static esp_err_t log_get_handler(httpd_req_t *req)
{
    touch_page();
    flush_now();
    char *buf = malloc(1024);
    if (!buf)
    {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"teddybox_log.txt\"");
    /* the files stay as they are while they are sent (the writer waits) */
    xSemaphoreTake(file_lock, portMAX_DELAY);
    esp_err_t err = send_file(req, LOG_OLD, buf);
    if (err == ESP_OK)
    {
        err = send_file(req, LOG_FILE, buf);
    }
    xSemaphoreGive(file_lock);
    free(buf);
    if (err == ESP_OK)
    {
        err = httpd_resp_send_chunk(req, NULL, 0);
    }
    return err;
}

static esp_err_t log_info_handler(httpd_req_t *req)
{
    /* no touch_page(): tools/logfetch.py --watch asks this every 15 s to
       see whether the box is in setup mode, and kept it there all night
       (the 15 min without use never ran out). Fetching the log still counts */
    char out[96];
    snprintf(out, sizeof(out), "{\"size\":%ld,\"writing\":%s}", file_size(LOG_FILE) + file_size(LOG_OLD),
             writing && !stopped ? "true" : "false");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, out);
}

static esp_err_t log_delete_handler(httpd_req_t *req)
{
    touch_page();
    xSemaphoreTake(file_lock, portMAX_DELAY);
    remove(LOG_OLD);
    bool ok = remove(LOG_FILE) == 0 || file_size(LOG_FILE) == 0;
    last_stamp_us = -1;
    xSemaphoreGive(file_lock);
    ESP_LOGI("SDLOG", "Log deleted from the setup page");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

esp_err_t sdlog_register(httpd_handle_t server, void (*touch)(void))
{
    static const httpd_uri_t uris[SDLOG_URIS] = {
        {.uri = "/api/log", .method = HTTP_GET, .handler = log_get_handler},
        {.uri = "/api/log/info", .method = HTTP_GET, .handler = log_info_handler},
        {.uri = "/api/log/delete", .method = HTTP_POST, .handler = log_delete_handler},
    };
    log_touch = touch;
    for (int i = 0; i < SDLOG_URIS; i++)
    {
        esp_err_t err = portal_register(server, &uris[i]);
        if (err != ESP_OK)
        {
            return err;
        }
    }
    return ESP_OK;
}
#endif
