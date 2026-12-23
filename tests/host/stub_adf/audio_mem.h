#pragma once
#include <stdlib.h>
/* the test decides which allocation fails */
void *audio_malloc(size_t size);
#define audio_calloc calloc
#define audio_free free
