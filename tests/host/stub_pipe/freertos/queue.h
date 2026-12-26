#pragma once
/* a queue on pthreads, copies its items like FreeRTOS */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
typedef struct
{
    pthread_mutex_t m;
    pthread_cond_t c;
    int len, size, count, first;
    char items[];
} *QueueHandle_t;
static inline QueueHandle_t xQueueCreate(int len, int size)
{
    QueueHandle_t q = calloc(1, sizeof(*q) + len * size);
    pthread_mutex_init(&q->m, NULL);
    pthread_cond_init(&q->c, NULL);
    q->len = len;
    q->size = size;
    return q;
}
static inline BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t ticks)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    long long ns = ts.tv_nsec + ticks * 1000000LL;
    ts.tv_sec += ns / 1000000000LL;
    ts.tv_nsec = ns % 1000000000LL;
    pthread_mutex_lock(&q->m);
    int r = 0;
    while (q->count == q->len && r != ETIMEDOUT)
    {
        r = pthread_cond_timedwait(&q->c, &q->m, &ts);
    }
    int room = q->count < q->len;
    if (room)
    {
        memcpy(q->items + (q->first + q->count++) % q->len * q->size, item, q->size);
    }
    pthread_mutex_unlock(&q->m);
    return room;
}
/* does not wait */
static inline BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t ticks)
{
    (void)ticks;
    pthread_mutex_lock(&q->m);
    int there = q->count > 0;
    if (there)
    {
        memcpy(item, q->items + q->first * q->size, q->size);
        q->first = (q->first + 1) % q->len;
        q->count--;
        pthread_cond_signal(&q->c);
    }
    pthread_mutex_unlock(&q->m);
    return there;
}
static inline void xQueueReset(QueueHandle_t q)
{
    pthread_mutex_lock(&q->m);
    q->count = 0;
    pthread_cond_signal(&q->c);
    pthread_mutex_unlock(&q->m);
}
