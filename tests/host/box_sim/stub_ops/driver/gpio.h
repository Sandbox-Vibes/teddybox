#pragma once
#include "../../../hw_sim/stub/driver/gpio.h"
#include "driver/i2s_std.h" /* GPIO 10 to 12 */
#include "esp_err.h"
#include "esp_attr.h"
#include "freertos/task.h"
enum { GPIO_NUM_13 = 13, GPIO_NUM_14, GPIO_NUM_17 = 17, GPIO_NUM_18, GPIO_NUM_19, GPIO_NUM_20,
       GPIO_NUM_21, GPIO_NUM_26 = 26, GPIO_NUM_45 = 45, GPIO_NUM_47 = 47, GPIO_NUM_48 };
#define GPIO_INTR_POSEDGE 1
#define ESP_INTR_FLAG_LEVEL2 4
#define gpio_install_isr_service(f) ESP_OK
#define ESP_ERROR_CHECK_WITHOUT_ABORT(x) ((void)(x))
#define gpio_set_intr_type(p, t) ((void)0)
/* the only one is the accelerometer's click */
esp_err_t gpio_isr_handler_add(gpio_num_t pin, void (*fn)(void *), void *arg);
