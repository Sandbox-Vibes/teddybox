#pragma once
/* one loop, run by the MQTT task itself: broker.c */
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
typedef const char *esp_event_base_t;
typedef void *esp_event_loop_handle_t;
typedef void (*esp_event_handler_t)(void *arg, esp_event_base_t base, int32_t id, void *data);
typedef struct { int32_t queue_size; const char *task_name; } esp_event_loop_args_t;
#define ESP_EVENT_ANY_ID -1
#define ESP_EVENT_DECLARE_BASE(b) extern esp_event_base_t const b
#define ESP_EVENT_DEFINE_BASE(b) esp_event_base_t const b = #b
esp_err_t esp_event_loop_create(const esp_event_loop_args_t *a, esp_event_loop_handle_t *l);
esp_err_t esp_event_loop_delete(esp_event_loop_handle_t l);
esp_err_t esp_event_loop_run(esp_event_loop_handle_t l, TickType_t t);
esp_err_t esp_event_handler_register_with(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, esp_event_handler_t h, void *arg);
esp_err_t esp_event_handler_unregister_with(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, esp_event_handler_t h);
esp_err_t esp_event_post_to(esp_event_loop_handle_t l, esp_event_base_t b, int32_t id, const void *data, size_t n, TickType_t t);
