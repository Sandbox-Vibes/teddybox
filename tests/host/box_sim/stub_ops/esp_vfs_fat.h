#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "wear_levelling.h"
typedef struct { bool format_if_mount_failed; int max_files; } esp_vfs_fat_mount_config_t;
#define esp_vfs_fat_spiflash_mount_rw_wl(path, label, cfg, wl) ((void)(cfg), (void)(wl), ESP_OK)
