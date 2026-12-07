#pragma once
typedef void *SemaphoreHandle_t;
static inline SemaphoreHandle_t xSemaphoreCreateBinary(void) { return 0; }
static inline int xSemaphoreTake(SemaphoreHandle_t s, uint32_t t) { (void)s; (void)t; return 0; }
static inline int xSemaphoreGiveFromISR(SemaphoreHandle_t s, void *w) { (void)s; (void)w; return 0; }
