#pragma once
#include <stddef.h>
#define MALLOC_CAP_8BIT 4
size_t heap_caps_get_largest_free_block(unsigned caps);
