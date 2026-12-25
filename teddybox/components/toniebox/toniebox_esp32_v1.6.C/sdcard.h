#pragma once
/* The SD card at /sdcard (FAT, 4 data lines). */
#include <stdbool.h>
#include "esp_err.h"

/* mounts it, second try after 300 ms; returns when that is done */
esp_err_t sdcard_mount(void);
/* Files still open lose what they did not sync. ESP_OK when nothing is
   mounted. */
esp_err_t sdcard_unmount(void);
bool sdcard_is_mounted(void);
