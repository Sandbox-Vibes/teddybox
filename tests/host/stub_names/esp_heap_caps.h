#pragma once
#include <stddef.h>
#define MALLOC_CAP_8BIT 4
size_t heap_caps_get_largest_free_block(unsigned caps);
#define MALLOC_CAP_INTERNAL 2048
void *heap_caps_malloc(size_t size, unsigned caps);
