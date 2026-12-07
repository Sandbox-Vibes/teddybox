#pragma once
#include <stdio.h>
extern int sim_verbose;
#define ESP_LOGI(tag, fmt, ...) do { if (sim_verbose) printf("%s: " fmt "\n", tag, ##__VA_ARGS__); } while (0)
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
#define ESP_LOG_INFO 3
static inline void esp_log_level_set(const char *t, int l) { (void)t; (void)l; }
