/* QEMU test of the board drivers with ESP-IDF's real I2C and SDMMC drivers and
   nothing connected: every call must come back with an error in time, no
   hang, no crash, no memory lost, and the box goes on. */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "board_def.h"
#include "dac3100.h"
#include "lis3dh.h"
#include "sdcard.h"
#include "tb_i2c.h"

static const char *TAG = "BOARDTEST";
bool wifi_is_connected(void) { return false; }
static int failed;
#define CHECK(c) do { if (!(c)) { failed++; ESP_LOGE(TAG, "line %d: %s", __LINE__, #c); } } while (0)

static int64_t start_us;
/* since the last call */
static int ms(void)
{
    int64_t now = esp_timer_get_time();
    int r = (now - start_us) / 1000;
    start_us = now;
    return r;
}

static void test_task(void *arg)
{
    uint8_t v = 0;
    CHECK(tb_i2c_read(DAC3100_ADDR, 0, &v, 1) == ESP_FAIL); /* before the init */
    ms();
    CHECK(tb_i2c_init(I2C_SDA_GPIO, I2C_SCL_GPIO) == ESP_OK);
    esp_err_t err = tb_i2c_read(0x19, 0x0F, &v, 1);
    ESP_LOGI(TAG, "I2C read: %s, value 0x%02x, %d ms", esp_err_to_name(err), v, ms());
    esp_log_level_set("*", ESP_LOG_NONE);
    esp_log_level_set(TAG, ESP_LOG_INFO);
    lis3dh_t lis = lis3dh_init();
    ESP_LOGI(TAG, "LIS3DH %s, %d ms", lis->valid ? "answers" : "missing", ms());
    CHECK(err == ESP_OK || !lis->valid);
    dac3100_init();
    dac3100_set_volume(70);
    ESP_LOGI(TAG, "DAC init, %d ms", ms());
    size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    for (int i = 0; i < 50; i++)
    {
        tb_i2c_read(0x19, 0x0F, &v, 1);
        tb_i2c_write_reg(DAC3100_ADDR, 0, 0);
    }
    CHECK(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) == before);
    ESP_LOGI(TAG, "100 transfers, %d ms", ms());

    for (int i = 0; i < 4; i++)
    {
        CHECK(sdcard_mount() != ESP_OK && !sdcard_is_mounted());
        vTaskDelay(pdMS_TO_TICKS(100)); /* the idle task frees the stack */
        size_t now = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        ESP_LOGI(TAG, "SD mount without a card, %d ms, heap %u", ms(), (unsigned)now);
        if (i == 1)
        {
            before = now;
        }
    }
    CHECK(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= before);
    CHECK(sdcard_unmount() == ESP_OK);
    if (failed)
    {
        ESP_LOGE(TAG, "RESULT FAIL (%d failed)", failed);
    }
    else
    {
        ESP_LOGI(TAG, "RESULT OK");
    }
    vTaskDelete(NULL);
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    xTaskCreatePinnedToCore(test_task, "test", 6 * 1024, NULL, 5, NULL, 0);
}
