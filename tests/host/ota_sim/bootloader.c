/* the parts of ESP-IDF's bootloader that choose the slot, copied out of its
   sources by the Makefile (boot_copy.c), without the hardware around them */
#include <limits.h>
#include <setjmp.h>
#include <string.h>
#include <strings.h>
#include <sys/param.h>
#include "bootloader.h"
#include "esp_flash_encrypt.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_rom_crc.h"
static const char *TAG = "boot";
#define FLASH_SECTOR_SIZE 4096
#define bootloader_load_image sim_load_image
#define MAX_OTA_SLOTS 16
#define BOOTLOADER_BUILD 1
/* the chip's ROM inverts at the start and at the end, as zlib does */
#define esp_rom_crc32_le(c, b, n) crc32(c, b, n)
static bool ota_has_initial_contents;
static jmp_buf chosen;
static uint32_t chosen_at;
static esp_err_t bootloader_load_image(const esp_partition_pos_t *p, esp_image_metadata_t *data)
{
    data->start_addr = p->offset;
    return esp_image_verify(ESP_IMAGE_VERIFY, p, data);
}
static void __attribute__((noreturn)) load_image(const esp_image_metadata_t *d)
{
    chosen_at = d->start_addr;
    longjmp(chosen, 1);
}
static void __attribute__((noreturn)) bootloader_reset(void) { longjmp(chosen, 2); }
int bootloader_common_select_otadata(const esp_ota_select_entry_t *two_otadata, bool *valid_two_otadata, bool max);
#include "boot_copy.c"
int bootloader_choose(const bootloader_state_t *bs)
{
    int r = setjmp(chosen);
    if (!r)
    {
        bootloader_utility_load_boot_image(bs, bootloader_utility_get_selected_boot_partition(bs));
    }
    for (uint32_t i = 0; r == 1 && i < bs->app_count; i++)
    {
        if (bs->ota[i].offset == chosen_at)
        {
            return i;
        }
    }
    return -1;
}
