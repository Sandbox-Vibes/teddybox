#pragma once
/* the layout of the real one, as far as ota.c looks */
#include <stdint.h>
typedef struct { uint8_t magic, segments, spi[2]; uint32_t entry; uint8_t wp, drv[3]; uint16_t chip_id; uint8_t rest[10]; } esp_image_header_t;
typedef struct { uint32_t load_addr, data_len; } esp_image_segment_header_t;
#define ESP_IMAGE_HEADER_MAGIC 0xE9
#define ESP_CHIP_ID_ESP32S3 9
