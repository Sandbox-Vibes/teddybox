#pragma once
#include <stdbool.h>
#include "esp_http_server.h"
#include "sdkconfig.h"

/*
 * Debug build (CONFIG_TEDDYBOX_SD_LOG): the whole log (what the serial port
 * shows) also goes to the SD card, so no serial adapter is needed. The log
 * calls copy their lines into a small RAM ring; a low priority task appends
 * it to /sdcard/tb_log.txt every 5 s (and before power off / restart). At
 * 4 MB the file becomes tb_log.old.txt. The setup page (System) downloads
 * both and deletes them. Without the option all of this is left out.
 */
#ifdef CONFIG_TEDDYBOX_SD_LOG
/* first thing in app_main: lines are kept in RAM until sdlog_start */
void sdlog_init(void);
/* the SD card is mounted: write from now on */
void sdlog_start(void);
/* write what is in RAM now; stop writing (before the SD card is unmounted) */
void sdlog_stop(void);
/* setup page: GET /api/log (download), GET /api/log/info, POST /api/log/delete */
esp_err_t sdlog_register(httpd_handle_t server, void (*touch)(void));
#define SDLOG_URIS 3
#else
static inline void sdlog_init(void) {}
static inline void sdlog_start(void) {}
static inline void sdlog_stop(void) {}
static inline esp_err_t sdlog_register(httpd_handle_t server, void (*touch)(void))
{
    (void)server;
    (void)touch;
    return ESP_OK;
}
#define SDLOG_URIS 0
#endif
