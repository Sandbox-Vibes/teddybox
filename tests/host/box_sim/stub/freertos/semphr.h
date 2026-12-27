#pragma once
#include "freertos/FreeRTOS.h"
#define xSemaphoreCreateBinary() sim_queue_new(1, 0, 0)
#define xSemaphoreCreateMutex() sim_queue_new(1, 0, 1)
#define xSemaphoreCreateBinaryStatic(b) sim_queue_init(b, 1, 0, 0)
#define xSemaphoreCreateMutexStatic(b) sim_queue_init(b, 1, 0, 1)
#define vSemaphoreDelete(s) sim_queue_delete(s)
#define xSemaphoreGive(s) sim_queue_put(s, NULL, 0)
#define xSemaphoreTake(s, t) sim_queue_get(s, NULL, t, true)
#define uxSemaphoreGetCount(s) sim_queue_count(s)
#define xSemaphoreGiveFromISR(s, woken) ((void)(woken), sim_queue_put(s, NULL, 0))
#define portYIELD_FROM_ISR() ((void)0)
static inline SemaphoreHandle_t xSemaphoreCreateRecursiveMutexStatic(StaticSemaphore_t *b)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&b->m, &a);
    return b;
}
#define xSemaphoreTakeRecursive(s, t) (pthread_mutex_lock(&(s)->m) == 0)
#define xSemaphoreGiveRecursive(s) pthread_mutex_unlock(&(s)->m)
#define xSemaphoreCreateRecursiveMutex() xSemaphoreCreateRecursiveMutexStatic(malloc(sizeof(StaticSemaphore_t)))
