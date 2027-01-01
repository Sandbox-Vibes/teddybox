#pragma once
#include <stdlib.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
/* a test may let the time run faster */
#ifndef STUB_TICK_US
#define STUB_TICK_US 1000
#endif
static inline void vTaskDelay(TickType_t t)
{
    usleep(t * STUB_TICK_US);
}
typedef void *TaskHandle_t;
#define tskNO_AFFINITY 0x7fffffff
typedef struct
{
    void (*fn)(void *);
    void *arg;
} stub_task_t;
static inline void *stub_task_run(void *p)
{
    stub_task_t t = *(stub_task_t *)p;
    free(p);
    t.fn(t.arg);
    return NULL;
}
static inline BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, uint32_t stack, void *arg,
                                                 unsigned prio, TaskHandle_t *out, int core)
{
    (void)name, (void)stack, (void)prio, (void)out, (void)core;
    pthread_t t;
    stub_task_t *s = malloc(sizeof(*s));
    *s = (stub_task_t){fn, arg};
    if (pthread_create(&t, NULL, stub_task_run, s))
    {
        free(s);
        return 0;
    }
    pthread_detach(t);
    return pdPASS;
}
#define vTaskDelete(t) return
/* polls instead of waiting for the notification */
static inline uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks)
{
    (void)clear;
    usleep((ticks < 2 ? ticks : 2) * 1000);
    return 0;
}
#define xTaskNotifyGive(t) ((void)(t))
#define xTaskCreate(fn, name, stack, arg, prio, out) xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, tskNO_AFFINITY)
#define uxTaskGetStackHighWaterMark(t) ((void)(t), 0)
/* the test provides the clock */
TickType_t xTaskGetTickCount(void);
