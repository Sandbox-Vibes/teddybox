#pragma once
/* FreeRTOS on pthreads for box_sim: every task is a thread. 1 tick = 5 ms of
   the box's time as on the box (CONFIG_FREERTOS_HZ=200); it runs SIM_SPEED times faster than the real one */
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifndef SIM_SPEED
#define SIM_SPEED 50
#endif
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned UBaseType_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portTICK_PERIOD_MS 5
#define portTICK_RATE_MS 5
/* 32 bits, overflows from 6 hours on, as the real one */
#define pdMS_TO_TICKS(ms) ((TickType_t)((TickType_t)(ms) * (TickType_t)200 / (TickType_t)1000))
#define portMAX_DELAY 0xffffffffu
#define configMAX_PRIORITIES 25
#define tskNO_AFFINITY 0x7fffffff
typedef pthread_mutex_t portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define taskENTER_CRITICAL(m) pthread_mutex_lock(m)
#define taskEXIT_CRITICAL(m) pthread_mutex_unlock(m)
#define portENTER_CRITICAL taskENTER_CRITICAL
#define portEXIT_CRITICAL taskEXIT_CRITICAL
#define portENTER_CRITICAL_ISR taskENTER_CRITICAL
#define portEXIT_CRITICAL_ISR taskEXIT_CRITICAL
/* one kind of object for semaphores, queues and notifications */
typedef struct sim_queue
{
    pthread_mutex_t m;
    pthread_cond_t c;
    int len, size, count, first;
    bool dynamic;
    char *items;
} StaticSemaphore_t, *SemaphoreHandle_t, *QueueHandle_t;
SemaphoreHandle_t sim_queue_init(SemaphoreHandle_t q, int len, int size, int count);
SemaphoreHandle_t sim_queue_new(int len, int size, int count);
void sim_queue_delete(SemaphoreHandle_t q);
BaseType_t sim_queue_put(SemaphoreHandle_t q, const void *item, TickType_t ticks);
BaseType_t sim_queue_get(SemaphoreHandle_t q, void *item, TickType_t ticks, bool remove);
int sim_queue_count(SemaphoreHandle_t q);
void sim_queue_reset(SemaphoreHandle_t q);
