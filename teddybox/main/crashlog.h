#pragma once
#include <stdbool.h>
#include "esp_http_server.h"
/*
 * Crash dumps: on a panic (exception, watchdog) ESP-IDF writes a core dump
 * to the "coredump" partition (0x7e0000, 128 KB). At the next start the
 * summary (task, program counter, backtrace) is logged and, once per
 * crash, appended to /sdcard/tb_crash.txt. Decode with the .elf of
 * the same version, see README "Crash dumps".
 */
void crashlog_check(void);
/* the file with the summaries (for the upload to teddyCloud) */
#define CRASHLOG_PATH "/sdcard/tb_crash.txt"
/* deletes it, true if there was one */
bool crashlog_delete(void);

/* setup page: GET /api/crashlog (last 8 KB of tb_crash.txt), POST /api/crashlog/delete */
esp_err_t crashlog_register(httpd_handle_t server, void (*touch)(void));
