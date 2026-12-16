#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "mempeak.h"

static const char *TAG = "MemPeak";
static SemaphoreHandle_t sem;
static StaticSemaphore_t sem_buf;
static int sem_state; /* 0 none, 1 being created, 2 ready */
static const char *volatile holder;

/* The first calls come from the playback and the cloud task at about the
   same time after a start, the moment the gate matters most. Created by
   one of them only: with two semaphores (the old lazy check) each task
   could hold "the" gate and both peaks ran at once. Static, no malloc. */
static void sem_ready(void)
{
    if (__atomic_load_n(&sem_state, __ATOMIC_ACQUIRE) == 2)
    {
        return;
    }
    int expected = 0;
    if (__atomic_compare_exchange_n(&sem_state, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        sem = xSemaphoreCreateBinaryStatic(&sem_buf);
        xSemaphoreGive(sem);
        __atomic_store_n(&sem_state, 2, __ATOMIC_RELEASE);
        return;
    }
    while (__atomic_load_n(&sem_state, __ATOMIC_ACQUIRE) != 2)
    {
        vTaskDelay(1);
    }
}

bool mempeak_enter(const char *who, uint32_t wait_ms)
{
    sem_ready();
    if (xSemaphoreTake(sem, 0) != pdTRUE)
    {
        const char *h = holder;
        ESP_LOGI(TAG, "%s waits for %s", who, h ? h : "?");
        if (xSemaphoreTake(sem, pdMS_TO_TICKS(wait_ms)) != pdTRUE)
        {
            ESP_LOGW(TAG, "%s: waited %u ms, going on anyway", who, (unsigned)wait_ms);
            return false;
        }
    }
    holder = who;
    return true;
}

void mempeak_leave(bool taken)
{
    if (taken && sem)
    {
        holder = NULL;
        xSemaphoreGive(sem);
    }
}

bool mempeak_busy(void)
{
    return holder != NULL;
}
