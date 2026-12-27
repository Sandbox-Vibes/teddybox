#pragma once
#include "freertos/semphr.h"
#include "freertos/task.h"
typedef uint32_t EventBits_t;
typedef struct sim_events *EventGroupHandle_t;
#define BIT0 1
#define BIT1 2
#define BIT2 4
#define BIT3 8
EventGroupHandle_t xEventGroupCreate(void);
void vEventGroupDelete(EventGroupHandle_t g);
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t b);
EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t b);
#define xEventGroupGetBits(g) xEventGroupClearBits(g, 0)
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t b, BaseType_t clear, BaseType_t all, TickType_t t);
