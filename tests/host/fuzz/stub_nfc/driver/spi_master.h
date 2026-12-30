#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/queue.h"
typedef int spi_host_device_t;
typedef struct spi_dev *spi_device_handle_t;
#define SPI_TRANS_USE_RXDATA 1
#define SPI_TRANS_USE_TXDATA 2
typedef struct
{
    uint32_t flags;
    size_t length;
    union { const void *tx_buffer; uint8_t tx_data[4]; };
    union { void *rx_buffer; uint8_t rx_data[4]; };
} spi_transaction_t;
typedef struct { int clock_speed_hz, mode, spics_io_num, queue_size; } spi_device_interface_config_t;
esp_err_t spi_bus_add_device(spi_host_device_t host, const spi_device_interface_config_t *cfg, spi_device_handle_t *out);
esp_err_t spi_device_polling_transmit(spi_device_handle_t dev, spi_transaction_t *t);
