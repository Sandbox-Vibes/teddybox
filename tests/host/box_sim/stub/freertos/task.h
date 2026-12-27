#pragma once
#include "freertos/FreeRTOS.h"
typedef struct sim_task *TaskHandle_t;
typedef enum { eRunning, eReady, eBlocked, eSuspended, eDeleted, eInvalid } eTaskState;
typedef struct { const char *pcTaskName; TaskHandle_t xHandle; uint32_t ulRunTimeCounter; } TaskStatus_t;
BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, uint32_t stack, void *arg, unsigned prio, TaskHandle_t *out, int core);
#define xTaskCreate(fn, name, stack, arg, prio, out) xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, 0)
void vTaskDelete(TaskHandle_t t) __attribute__((noreturn));
void vTaskDelay(TickType_t t);
TickType_t xTaskGetTickCount(void);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
void xTaskNotifyGive(TaskHandle_t t);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
#define uxTaskGetStackHighWaterMark(t) ((void)(t), 4096u)
/* only for the log of the box */
#define uxTaskGetNumberOfTasks() 1u
#define uxTaskGetSystemState(ts, n, total) ((void)(ts), *(total) = 0, 0u)
#define xTaskGetHandle(name) ((void)(name), (TaskHandle_t)NULL)
#define eTaskGetState(t) ((void)(t), eReady)
#define xTaskGetCurrentTaskHandleForCore(c) ((TaskHandle_t)NULL)
#define pcTaskGetName(t) ((void)(t), "?")
