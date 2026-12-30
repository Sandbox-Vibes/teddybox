#pragma once
#include <assert.h>
__attribute__((unused)) static int sem_given;
#define xSemaphoreCreateBinary() (sem_given = 0, &sem_given)
#define xSemaphoreGive(s) (*(s) = 1)
#define xSemaphoreTake(s, t) assert(*(s) == 1)
