#pragma once
/* one task whose notification really wakes it, unlike ../stub_rtos */
#include "freertos/semphr.h"
#define configMAX_PRIORITIES 25
typedef SemaphoreHandle_t TaskHandle_t;
static __thread TaskHandle_t stub_self;
typedef struct
{
    void (*fn)(void *);
    void *arg;
    TaskHandle_t self;
} stub_task_t;
static inline void *stub_task_run(void *p)
{
    stub_task_t t = *(stub_task_t *)p;
    free(p);
    stub_self = t.self;
    t.fn(t.arg);
    return NULL;
}
static inline BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, uint32_t stack, void *arg,
                                                 unsigned prio, TaskHandle_t *out, int core)
{
    (void)name, (void)stack, (void)prio, (void)core;
    pthread_t t;
    stub_task_t *s = malloc(sizeof(*s));
    *s = (stub_task_t){fn, arg, xSemaphoreCreateBinaryStatic(malloc(sizeof(StaticSemaphore_t)))};
    *out = s->self;
    if (pthread_create(&t, NULL, stub_task_run, s))
    {
        return 0;
    }
    pthread_detach(t);
    return pdPASS;
}
#define ulTaskNotifyTake(clear, ticks) \
    while (!xSemaphoreTake(stub_self, 10000)) \
    {                                         \
    }
#define xTaskNotifyGive(t) xSemaphoreGive(t)
static inline SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    return xSemaphoreCreateBinaryStatic(malloc(sizeof(StaticSemaphore_t)));
}
static inline int uxSemaphoreGetCount(SemaphoreHandle_t s)
{
    pthread_mutex_lock(&s->m);
    int n = s->count;
    pthread_mutex_unlock(&s->m);
    return n;
}
#define portENTER_CRITICAL_ISR portENTER_CRITICAL
#define portEXIT_CRITICAL_ISR portEXIT_CRITICAL
