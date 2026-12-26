#pragma once
#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
static inline SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *b)
{
    pthread_mutex_init(&b->m, NULL);
    pthread_cond_init(&b->c, NULL);
    b->count = 0;
    return b;
}
static inline BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    pthread_mutex_lock(&s->m);
    int ok = s->count == 0;
    s->count = 1;
    pthread_cond_signal(&s->c);
    pthread_mutex_unlock(&s->m);
    return ok;
}
static inline BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    long long ns = ts.tv_nsec + (long long)ticks * 1000000LL;
    ts.tv_sec += ns / 1000000000LL;
    ts.tv_nsec = ns % 1000000000LL;
    pthread_mutex_lock(&s->m);
    int r = 0;
    while (s->count == 0 && ticks && r != ETIMEDOUT)
    {
        r = pthread_cond_timedwait(&s->c, &s->m, &ts);
    }
    int got = s->count == 1;
    if (got)
    {
        s->count = 0;
    }
    pthread_mutex_unlock(&s->m);
    return got;
}
static inline SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *b)
{
    xSemaphoreCreateBinaryStatic(b);
    b->count = 1;
    return b;
}
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    return xSemaphoreCreateMutexStatic((StaticSemaphore_t *)malloc(sizeof(StaticSemaphore_t)));
}
static inline void vSemaphoreDelete(SemaphoreHandle_t s)
{
    free(s);
}
