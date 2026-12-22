#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "tls_slot.h"

static const char *TAG = "TLS";
static SemaphoreHandle_t sem;
static StaticSemaphore_t sem_buf;
static int sem_state; /* 0 none, 1 being created, 2 ready */
static const char *holder; /* atomic: read for the log and by tls_slot_holder() */
static int waiters;

/* created once, by whichever task comes first (as in mempeak.c); static,
   no malloc */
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

bool tls_slot_take(const char *who, uint32_t wait_ms)
{
    sem_ready();
    if (xSemaphoreTake(sem, 0) == pdTRUE)
    {
        __atomic_store_n(&holder, who, __ATOMIC_SEQ_CST);
        return true;
    }
    if (wait_ms == 0)
    {
        return false;
    }
    const char *h = __atomic_load_n(&holder, __ATOMIC_SEQ_CST);
    ESP_LOGI(TAG, "%s waits for %s", who, h ? h : "?");
    __atomic_add_fetch(&waiters, 1, __ATOMIC_SEQ_CST);
    bool taken = xSemaphoreTake(sem, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
    __atomic_sub_fetch(&waiters, 1, __ATOMIC_SEQ_CST);
    if (!taken)
    {
        h = __atomic_load_n(&holder, __ATOMIC_SEQ_CST);
        ESP_LOGW(TAG, "%s: %s still connected after %u ms", who, h ? h : "?", (unsigned)wait_ms);
        return false;
    }
    __atomic_store_n(&holder, who, __ATOMIC_SEQ_CST);
    return true;
}

void tls_slot_give(bool taken)
{
    if (taken && sem)
    {
        __atomic_store_n(&holder, NULL, __ATOMIC_SEQ_CST);
        xSemaphoreGive(sem);
    }
}

bool tls_slot_wanted(void)
{
    return __atomic_load_n(&waiters, __ATOMIC_SEQ_CST) > 0;
}

const char *tls_slot_holder(void)
{
    return __atomic_load_n(&holder, __ATOMIC_SEQ_CST);
}
