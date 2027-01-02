#pragma once
#include "esp_attr.h"
#include "esp_sleep.h"

/* The one reason for the wake-up. ESP-IDF 6 only reports all of them at once
   (esp_sleep_get_wakeup_cause() is deprecated); the order is that of the old
   function: timer, wake line, ear. */
static inline esp_sleep_wakeup_cause_t wake_cause(void)
{
    uint32_t causes = esp_sleep_get_wakeup_causes();
    return causes & BIT(ESP_SLEEP_WAKEUP_TIMER)  ? ESP_SLEEP_WAKEUP_TIMER
           : causes & BIT(ESP_SLEEP_WAKEUP_EXT0) ? ESP_SLEEP_WAKEUP_EXT0
           : causes & BIT(ESP_SLEEP_WAKEUP_EXT1) ? ESP_SLEEP_WAKEUP_EXT1
                                                 : ESP_SLEEP_WAKEUP_UNDEFINED;
}
