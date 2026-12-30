#pragma once
/* recursive mutex on pthreads */
#include <pthread.h>
#include "stubs.h"
typedef pthread_mutex_t StaticSemaphore_t;
typedef pthread_mutex_t *SemaphoreHandle_t;
#define portMAX_DELAY 0
static inline SemaphoreHandle_t xSemaphoreCreateRecursiveMutexStatic(StaticSemaphore_t *m)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(m, &a);
    return m;
}
#define xSemaphoreTakeRecursive(m, t) (pthread_mutex_lock(m) == 0)
#define xSemaphoreGiveRecursive(m) pthread_mutex_unlock(m)
