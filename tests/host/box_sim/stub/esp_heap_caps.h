#pragma once
#include <stddef.h>
#define MALLOC_CAP_8BIT 4
#define MALLOC_CAP_INTERNAL 2048
#define heap_caps_malloc(size, caps) malloc(size)
#define heap_caps_get_largest_free_block(caps) ((size_t)0)
#define heap_caps_get_free_size(caps) ((size_t)0)
