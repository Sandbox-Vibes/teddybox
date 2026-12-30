#pragma once
#include_next "esp_heap_caps.h"
/* sometimes too small for an answer buffer */
size_t sim_largest_block(void);
#undef heap_caps_get_largest_free_block
#define heap_caps_get_largest_free_block(caps) sim_largest_block()
