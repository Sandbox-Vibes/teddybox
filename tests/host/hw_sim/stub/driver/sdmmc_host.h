#pragma once
/* the part of ESP-IDF's SDMMC driver that sdcard.c uses */
#include <stdint.h>
#include "driver/gpio.h"
#include "esp_err.h"
#define SDMMC_SLOT_FLAG_INTERNAL_PULLUP 1u
typedef struct
{
    int max_freq_khz;
} sdmmc_host_t;
#define SDMMC_HOST_DEFAULT() {.max_freq_khz = 20000}
typedef struct
{
    int clk, cmd, d0, d1, d2, d3, d4, d5, d6, d7, cd, wp;
    uint8_t width;
    uint32_t flags;
} sdmmc_slot_config_t;
/* other pins than the box has */
#define SDMMC_SLOT_CONFIG_DEFAULT() {.clk = 14, .cmd = 15, .d0 = 2, .d1 = 4, .d2 = 12, .d3 = 13, .d4 = 33, .d5 = 34, .d6 = 35, .d7 = 36, .cd = -1, .wp = -1}
typedef struct
{
    struct
    {
        char name[8];
    } cid;
} sdmmc_card_t;
