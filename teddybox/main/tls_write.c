#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"

#include "tls_write.h"

static const char *TAG = "TLS";

static bool set_timeout(esp_tls_t *tls, int option, int ms)
{
    int fd = -1;
    struct timeval tv = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
    return esp_tls_get_conn_sockfd(tls, &fd) == ESP_OK && fd >= 0 && setsockopt(fd, SOL_SOCKET, option, &tv, sizeof(tv)) == 0;
}

void tls_send_timeout(esp_tls_t *tls)
{
    if (!set_timeout(tls, SO_SNDTIMEO, TLS_SEND_TIMEOUT_MS))
    {
        ESP_LOGW(TAG, "Send timeout not set");
    }
}

void tls_receive_timeout(esp_tls_t *tls, int ms)
{
    if (!set_timeout(tls, SO_RCVTIMEO, ms))
    {
        ESP_LOGW(TAG, "Receive timeout not set");
    }
}

bool tls_write_all(esp_tls_t *tls, const void *buf, size_t len)
{
    const char *p = buf;
    size_t done = 0;
    int64_t progress_us = esp_timer_get_time();
    while (done < len)
    {
        int r = (int)esp_tls_conn_write(tls, p + done, len - done);
        if (r > 0)
        {
            done += r;
            progress_us = esp_timer_get_time();
            continue;
        }
        if (r < 0 && r != ESP_TLS_ERR_SSL_WANT_READ && r != ESP_TLS_ERR_SSL_WANT_WRITE)
        {
            ESP_LOGW(TAG, "Write failed: -0x%04X", (unsigned)-r);
            return false;
        }
        int64_t stalled_ms = (esp_timer_get_time() - progress_us) / 1000;
        if (stalled_ms >= TLS_WRITE_STALL_MS)
        {
            ESP_LOGW(TAG, "Nothing sent for %d ms, giving up the connection", (int)stalled_ms);
            return false;
        }
        /* it may come back at once: do not spin */
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}
