/* tb_i2c.c and lis3dh.c on a model of ESP-IDF's I2C master driver with a
   DAC (0x18) and a LIS3DH (0x19) on the bus */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "driver/i2c_master.h"
#include "lis3dh.h"
#include "lis3dh_regs.h"
#include "tb_i2c.h"

int log_errors;
static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct fake_bus { int dummy; } the_bus;
struct fake_dev { int addr; };
static struct fake_dev devs[8];
static int dev_count, bus_count, bus_fails;
static uint8_t regs[128][256];
static bool present[128] = {[0x18] = true, [0x19] = true};
static volatile int busy, overlaps, transfers, disturbed;
static i2c_master_bus_config_t bus_cfg;

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *c, i2c_master_bus_handle_t *bus)
{
    if (bus_fails)
    {
        bus_fails--;
        return ESP_ERR_NO_MEM;
    }
    bus_cfg = *c;
    bus_count++;
    *bus = &the_bus;
    return ESP_OK;
}
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *c, i2c_master_dev_handle_t *dev)
{
    CHECK(bus == &the_bus && c->dev_addr_length == I2C_ADDR_BIT_LEN_7 && c->device_address < 0x80 && c->scl_speed_hz == 400000);
    for (int i = 0; i < dev_count; i++)
    {
        CHECK(devs[i].addr != c->device_address); /* one handle per part */
    }
    devs[dev_count].addr = c->device_address;
    *dev = &devs[dev_count++];
    return ESP_OK;
}
static esp_err_t start(i2c_master_dev_handle_t dev, int ms)
{
    if (__sync_fetch_and_add(&busy, 1))
    {
        overlaps++;
    }
    __sync_fetch_and_add(&transfers, 1);
    CHECK(ms > 0);
    nanosleep(&(struct timespec){.tv_nsec = 20000}, NULL);
    if (disturbed)
    {
        disturbed--;
        return ESP_ERR_INVALID_STATE;
    }
    return present[dev->addr] ? ESP_OK : ESP_ERR_INVALID_STATE;
}
esp_err_t i2c_master_transmit(i2c_master_dev_handle_t dev, const uint8_t *tx, size_t len, int ms)
{
    esp_err_t err = start(dev, ms);
    if (err == ESP_OK)
    {
        CHECK(len == 2);
        regs[dev->addr][tx[0]] = tx[1];
    }
    __sync_fetch_and_sub(&busy, 1);
    return err;
}
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t dev, const uint8_t *tx, size_t len, uint8_t *rx, size_t rx_len, int ms)
{
    esp_err_t err = start(dev, ms);
    if (err == ESP_OK)
    {
        CHECK(len == 1);
        /* LIS3DH: bit 7 of the register = auto increment */
        bool inc = dev->addr != 0x19 || (tx[0] & 0x80);
        for (size_t i = 0; i < rx_len; i++)
        {
            rx[i] = regs[dev->addr][(dev->addr == 0x19 ? tx[0] & 0x7F : tx[0]) + (inc ? i : 0)];
        }
    }
    __sync_fetch_and_sub(&busy, 1);
    return err;
}

static void *dac_task(void *arg)
{
    int *wrong = arg;
    for (int i = 0; i < 400; i++)
    {
        uint8_t v = 0;
        tb_i2c_write_reg(0x18, 0x41, (uint8_t)i);
        *wrong += tb_i2c_read(0x18, 0x41, &v, 1) != ESP_OK || v != (uint8_t)i;
    }
    return NULL;
}

int main(void)
{
    uint8_t v[6] = {0};
    CHECK(tb_i2c_read(0x18, 0, v, 1) == ESP_FAIL && tb_i2c_write_reg(0x18, 1, 1) == ESP_FAIL); /* before the init */
    bus_fails = 1;
    CHECK(tb_i2c_init(5, 6) != ESP_OK && tb_i2c_read(0x18, 0, v, 1) == ESP_FAIL);
    CHECK(tb_i2c_init(5, 6) == ESP_OK && tb_i2c_init(5, 6) == ESP_OK && bus_count == 1);
    CHECK(bus_cfg.sda_io_num == 5 && bus_cfg.scl_io_num == 6 && bus_cfg.flags.enable_internal_pullup);

    /* like the board check: nothing at 0x1C and 0x1D, always ESP_FAIL (the
       callers combine results with |=) */
    regs[0x19][0x0F] = 0x33;
    CHECK(tb_i2c_read(0x19, 0x0F, v, 1) == ESP_OK && v[0] == 0x33);
    log_errors = 0;
    CHECK(tb_i2c_read(0x1C, 0x0D, v, 1) == ESP_FAIL && tb_i2c_read(0x1D, 0x0D, v, 1) == ESP_FAIL && tb_i2c_write_reg(0x1C, 1, 1) == ESP_FAIL);
    CHECK(log_errors == 3 && tb_i2c_read(0x18, 0, v, 1) == ESP_OK);

    /* accelerometer: registers, 6 bytes in one transfer */
    lis3dh_t lis = lis3dh_init();
    CHECK(lis->valid && lis3dh_setup_click(lis, 100) == ESP_OK);
    CHECK(regs[0x19][LIS3DH_CTRL_REG1] == 0x77 && regs[0x19][LIS3DH_CTRL_REG4] == 0xA8 && regs[0x19][LIS3DH_CLICK_THS] == 0xE4 && lis->range == 8);
    memcpy(&regs[0x19][0x28], (uint8_t[]){0x40, 0x1F, 0xC0, 0xE0, 0x80, 0x3E}, 6); /* 8000, -8000, 16000 */
    float g[3];
    int before = transfers;
    CHECK(lis->fetch(lis, g) == ESP_OK && transfers == before + 1);
    CHECK(g[0] == 2.0f && g[1] == -2.0f && g[2] == 4.0f);

    /* two tasks at the same time */
    pthread_t t;
    int wrong = 0, wrong_dac = 0;
    pthread_create(&t, NULL, dac_task, &wrong_dac);
    for (int i = 0; i < 400; i++)
    {
        wrong += lis->fetch(lis, g) != ESP_OK || g[2] != 4.0f;
    }
    pthread_join(t, NULL);
    CHECK(wrong == 0 && wrong_dac == 0 && overlaps == 0);

    /* one disturbed transfer is repeated, two in a row are an error */
    log_errors = 0;
    disturbed = 1;
    CHECK(tb_i2c_write_reg(0x18, 0x42, 0x5A) == ESP_OK && regs[0x18][0x42] == 0x5A);
    disturbed = 1;
    CHECK(tb_i2c_read(0x18, 0x42, v, 1) == ESP_OK && v[0] == 0x5A && log_errors == 0);
    disturbed = 2;
    CHECK(tb_i2c_write_reg(0x18, 0x42, 1) == ESP_FAIL && regs[0x18][0x42] == 0x5A && log_errors == 1);
    /* a dead bus is not asked twice every time */
    disturbed = 1000;
    int asked = transfers;
    for (int i = 0; i < 10; i++)
    {
        CHECK(tb_i2c_read(0x18, 0x42, v, 1) == ESP_FAIL);
    }
    CHECK(transfers == asked + 10);
    disturbed = 0;
    CHECK(tb_i2c_read(0x18, 0x42, v, 1) == ESP_OK);

    /* the part stops answering, then it is back */
    present[0x19] = false;
    CHECK(lis->fetch(lis, g) == ESP_FAIL);
    present[0x19] = true;
    CHECK(lis->fetch(lis, g) == ESP_OK && dev_count == 4);

    /* more addresses than places: an error, no crash */
    for (int a = 0x40; a < 0x44; a++)
    {
        present[a] = true;
        CHECK((tb_i2c_read(a, 0, v, 1) == ESP_OK) == (a < 0x42));
    }
    CHECK(tb_i2c_read(0x18, 0, v, 1) == ESP_OK);
    free(lis);

    /* no accelerometer: lis3dh_init says so */
    present[0x19] = false;
    lis = lis3dh_init();
    CHECK(!lis->valid && lis3dh_setup_click(lis, 100) == ESP_FAIL);
    free(lis);
    printf("i2c: %s\n", fails ? "FAILED" : "all tests ok");
    return fails != 0;
}
