#pragma once
#include "bootloader_common.h"
#include "bootloader_config.h"
/* bootloader.c: the slot the bootloader starts, -1: none */
int bootloader_choose(const bootloader_state_t *bs);
esp_err_t bootloader_flash_erase_sector(size_t s);
esp_err_t bootloader_flash_write(size_t a, void *src, size_t n, bool enc);
const void *bootloader_mmap(uint32_t a, uint32_t n);
#define bootloader_munmap(p) ((void)(p))
