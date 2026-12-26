#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
int64_t esp_timer_get_time(void);
typedef struct sim_timer *esp_timer_handle_t;
typedef struct { void (*callback)(void *); void *arg; const char *name; bool skip_unhandled_events; } esp_timer_create_args_t;
esp_err_t esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *t);
esp_err_t esp_timer_start_periodic(esp_timer_handle_t t, uint64_t us);
#include "esp_heap_caps.h"
