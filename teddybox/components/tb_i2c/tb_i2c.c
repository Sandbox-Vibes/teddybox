#include "tb_i2c.h"
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "I2C";

#define CLOCK_HZ 400000
#define TIMEOUT_MS 200
/* a disturbed transfer once more: the DAC has pages, one lost page register
   sends the rest of a sequence to the wrong registers, up to no sound until
   the next restart. Repeating a register write or read does no harm. Only
   after a transfer that worked: a dead bus costs TIMEOUT_MS every time. */
static bool last_ok = true;
/* DAC3100 (0x18), LIS3DH (0x19) and the other accelerometer addresses board.c
   tries (0x1C, 0x1D) */
#define MAX_DEVICES 6

static i2c_master_bus_handle_t bus;
static struct
{
    uint8_t addr;
    i2c_master_dev_handle_t handle;
} devices[MAX_DEVICES];
static int device_count;
/* one transfer at a time, also covers the device list */
static StaticSemaphore_t lock_buf;
static SemaphoreHandle_t lock;

esp_err_t tb_i2c_init(int sda, int scl)
{
    if (bus)
    {
        return ESP_OK;
    }
    if (!lock)
    {
        lock = xSemaphoreCreateMutexStatic(&lock_buf);
    }
    const i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = sda,
        .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&cfg, &bus);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "init failed: %s", esp_err_to_name(err));
        bus = NULL;
    }
    return err;
}

/* with the lock held */
static i2c_master_dev_handle_t device(uint8_t addr)
{
    for (int i = 0; i < device_count; i++)
    {
        if (devices[i].addr == addr)
        {
            return devices[i].handle;
        }
    }
    if (device_count == MAX_DEVICES)
    {
        return NULL;
    }
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = CLOCK_HZ,
    };
    i2c_master_dev_handle_t handle;
    if (i2c_master_bus_add_device(bus, &cfg, &handle) != ESP_OK)
    {
        return NULL;
    }
    devices[device_count].addr = addr;
    devices[device_count].handle = handle;
    device_count++;
    return handle;
}

/* sends tx, then reads rx_len bytes (0: only sends) */
static esp_err_t transfer(uint8_t addr, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len)
{
    if (!bus)
    {
        return ESP_FAIL;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    i2c_master_dev_handle_t dev = device(addr);
    esp_err_t err = ESP_ERR_NO_MEM;
    for (int tries = last_ok ? 2 : 1; dev && err != ESP_OK && tries > 0; tries--)
    {
        err = rx_len ? i2c_master_transmit_receive(dev, tx, tx_len, rx, rx_len, TIMEOUT_MS)
                     : i2c_master_transmit(dev, tx, tx_len, TIMEOUT_MS);
    }
    last_ok = err == ESP_OK;
    xSemaphoreGive(lock);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "%s 0x%02x register 0x%02x failed: %s", rx_len ? "read" : "write", addr, tx[0], esp_err_to_name(err));
        /* callers combine several results with |= */
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t tb_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    const uint8_t tx[] = {reg, val};
    return transfer(addr, tx, sizeof(tx), NULL, 0);
}

esp_err_t tb_i2c_read(uint8_t addr, uint8_t reg, uint8_t *data, size_t len)
{
    return transfer(addr, &reg, 1, data, len);
}
