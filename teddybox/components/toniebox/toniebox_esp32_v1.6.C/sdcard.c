#include "sdcard.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "board_def.h"

static const char *TAG = "SDCARD";

#define MOUNT_POINT "/sdcard"
#define MAX_OPEN_FILES 5
#define MOUNT_TRIES 2
#define MOUNT_RETRY_MS 300

static sdmmc_card_t *card;
static volatile bool mounted;

static esp_err_t mount_once(void)
{
    const esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = MAX_OPEN_FILES,
        .allocation_unit_size = 64 * 1024,
    };
    const sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT(); /* no card detect, no write protect */
    slot.width = 4;
    slot.clk = SD_CLK_GPIO;
    slot.cmd = SD_CMD_GPIO;
    slot.d0 = SD_D0_GPIO;
    slot.d1 = SD_D1_GPIO;
    slot.d2 = SD_D2_GPIO;
    slot.d3 = SD_D3_GPIO;
    slot.d4 = slot.d5 = slot.d6 = slot.d7 = GPIO_NUM_NC;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    return esp_vfs_fat_sdmmc_mount(MOUNT_POINT, &host, &slot, &mount, &card);
}

/* A short-lived task, because mounting needs more stack than the main task
   has to spare. */
static void mount_task(void *arg)
{
    for (int i = 0; i < MOUNT_TRIES && !mounted; i++)
    {
        if (i)
        {
            vTaskDelay(pdMS_TO_TICKS(MOUNT_RETRY_MS));
        }
        esp_err_t err = mount_once();
        if (err == ESP_OK)
        {
            ESP_LOGI(TAG, "mounted, card %s", card->cid.name);
            mounted = true;
        }
        else
        {
            ESP_LOGE(TAG, "mount failed: %s", esp_err_to_name(err));
        }
    }
    xTaskNotifyGive((TaskHandle_t)arg);
    vTaskDelete(NULL);
}

esp_err_t sdcard_mount(void)
{
    if (mounted)
    {
        return ESP_OK;
    }
    /* core 0: the SDMMC interrupt stays on the core of the task that mounts,
       core 1 belongs to the decoder */
    if (xTaskCreatePinnedToCore(mount_task, "sd mount", 4096, xTaskGetCurrentTaskHandle(), 5, NULL, 0) != pdPASS)
    {
        return ESP_ERR_NO_MEM;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    return mounted ? ESP_OK : ESP_FAIL;
}

esp_err_t sdcard_unmount(void)
{
    if (!mounted)
    {
        return ESP_OK;
    }
    /* unregisters the volume (waits for an access in progress: the volume
       lock), frees the card and stops the SDMMC host, so no transfer runs
       when the card loses its power */
    esp_err_t err = esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "unmount failed: %s", esp_err_to_name(err));
        return err;
    }
    card = NULL;
    mounted = false;
    ESP_LOGI(TAG, "unmounted");
    return ESP_OK;
}

bool sdcard_is_mounted(void)
{
    return mounted;
}
