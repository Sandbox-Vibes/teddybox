#pragma once
/* counts the errors, prints nothing */
extern int log_errors;
#define ESP_LOGI(t, f, ...) ((void)(t))
#define ESP_LOGW(t, f, ...) ((void)(t))
#define ESP_LOGE(t, f, ...) ((void)(t), __sync_fetch_and_add(&log_errors, 1))
#define ESP_LOG_INFO 3
#define esp_log_level_set(t, l) ((void)(t))
