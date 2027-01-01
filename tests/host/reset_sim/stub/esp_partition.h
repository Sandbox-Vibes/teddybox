#pragma once
/* the 16 KB of the NVS partition, see sim.c */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_attr.h"
#include "esp_err.h"
#include "spi_flash_mmap.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { ESP_PARTITION_TYPE_DATA = 1 } esp_partition_type_t;
typedef enum { ESP_PARTITION_SUBTYPE_DATA_NVS = 2 } esp_partition_subtype_t;
typedef struct
{
    void *flash_chip;
    esp_partition_type_t type;
    esp_partition_subtype_t subtype;
    uint32_t address, size, erase_size;
    char label[17];
    bool encrypted, readonly;
} esp_partition_t;
const esp_partition_t *esp_partition_find_first(esp_partition_type_t t, esp_partition_subtype_t s, const char *label);
esp_err_t esp_partition_read(const esp_partition_t *p, size_t at, void *d, size_t n);
esp_err_t esp_partition_write(const esp_partition_t *p, size_t at, const void *d, size_t n);
esp_err_t esp_partition_read_raw(const esp_partition_t *p, size_t at, void *d, size_t n);
esp_err_t esp_partition_write_raw(const esp_partition_t *p, size_t at, const void *d, size_t n);
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t n);
uint32_t esp_partition_get_main_flash_sector_size(void);
#ifdef __cplusplus
}
#endif
