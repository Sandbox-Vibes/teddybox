#pragma once
#include_next "esp_heap_caps.h"
#define heap_caps_get_minimum_free_size(caps) ((size_t)0)
#define MALLOC_CAP_DEFAULT 0
#define heap_caps_calloc(n, s, caps) calloc(n, s)
