#pragma once
#include "esp_err.h"
#define ESP_LOG_INFO 3
#define ESP_LOG_NONE 0
#define esp_log_level_set(t, l) ((void)(t))
void sim_log(char level, const char *tag, const char *fmt, ...);
#define ESP_LOGE(t, ...) sim_log('E', t, __VA_ARGS__)
#define ESP_LOGW(t, ...) sim_log('W', t, __VA_ARGS__)
#define ESP_LOGI(t, ...) sim_log('I', t, __VA_ARGS__)
#define ESP_LOGD(t, ...) ((void)(t))
#define ESP_LOGV(t, ...) ((void)(t))
