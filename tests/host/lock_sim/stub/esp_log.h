#pragma once
#include <stdio.h>
extern int verbose;
#define ESP_LOGI(t, f, ...) do { if (verbose) printf("  %s: " f "\n", t, ##__VA_ARGS__); } while (0)
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
