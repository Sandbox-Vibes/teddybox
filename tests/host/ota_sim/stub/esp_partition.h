#pragma once
/* the box's partition table on the flash of sim.c */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef enum { ESP_PARTITION_TYPE_APP, ESP_PARTITION_TYPE_DATA, ESP_PARTITION_TYPE_BOOTLOADER, ESP_PARTITION_TYPE_PARTITION_TABLE } esp_partition_type_t;
typedef int esp_partition_subtype_t;
enum { ESP_PARTITION_SUBTYPE_APP_FACTORY = 0, ESP_PARTITION_SUBTYPE_APP_OTA_MIN = 0x10, ESP_PARTITION_SUBTYPE_APP_OTA_0 = 0x10,
       ESP_PARTITION_SUBTYPE_APP_OTA_MAX = 0x20, ESP_PARTITION_SUBTYPE_APP_TEST = 0x20, ESP_PARTITION_SUBTYPE_DATA_OTA = 0,
       ESP_PARTITION_SUBTYPE_ANY = 0xff };
typedef struct { void *flash_chip; esp_partition_type_t type; esp_partition_subtype_t subtype; uint32_t address, size, erase_size;
                 char label[17]; bool encrypted; } esp_partition_t;
typedef const esp_partition_t *esp_partition_iterator_t;
typedef uint32_t esp_partition_mmap_handle_t;
#define ESP_PARTITION_MMAP_DATA 0
#define ESP_PARTITION_MMAP_BLOCKS_WRITE 0
const esp_partition_t *esp_partition_find_first(esp_partition_type_t t, esp_partition_subtype_t s, const char *label);
esp_partition_iterator_t esp_partition_find(esp_partition_type_t t, esp_partition_subtype_t s, const char *label);
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t i);
#define esp_partition_get(i) (i)
#define esp_partition_iterator_release(i) ((void)(i))
#define esp_partition_verify(p) (p)
esp_err_t esp_partition_read(const esp_partition_t *p, size_t off, void *dst, size_t len);
esp_err_t esp_partition_write(const esp_partition_t *p, size_t off, const void *src, size_t len);
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t len);
esp_err_t esp_partition_copy(const esp_partition_t *d, uint32_t doff, const esp_partition_t *s, uint32_t soff, size_t size);
esp_err_t esp_partition_mmap(const esp_partition_t *p, size_t off, size_t len, int memory, const void **out, esp_partition_mmap_handle_t *h);
#define esp_partition_munmap(h) ((void)(h))
