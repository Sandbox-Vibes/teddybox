#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "cloud.h"
#include "cloud_internal.h"
#include "taskwatch.h"
#include "wifi.h"

static const char *TAG = "Cloud";

/* a download that lost its connection midway is resumed with Range, while
   the requester waits (the tonie plays on from what is there). Boxine's CDN
   drops connections that teddyCloud passes through slowly
   (teddycloud#585); teddyCloud relies on the box to resume. */
#define CLOUD_RESUME_TRIES 6
static const uint8_t resume_delay_s[CLOUD_RESUME_TRIES] = {2, 4, 8, 15, 30, 30};
/* without WiFi no attempt is counted: after a router restart the box is
   back after 2-3 minutes (known networks, then the WPS window), longer than
   all attempts together (#194). Limited, so a box whose WiFi stays away
   does not wait silently at the end of the partial file until the battery
   is empty. */
#define CLOUD_RESUME_WIFI_WAIT_S 600

/* waits, at most wait_s, or until the WiFi is back if for_wifi */
static void resume_wait(cloud_content_req_t *req, int wait_s, bool for_wifi)
{
    for (int t = 0; t < wait_s * 10 && !req->abort && !(for_wifi && wifi_is_connected()); t++)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
        taskwatch_feed(cloud_taskwatch);
    }
}

void cloud_resume_lost(cloud_content_req_t *req)
{
    int tries = 0;
    uint32_t last = req->received;
    while (req->state == CC_STATE_RESUMING)
    {
        if (req->received > last)
        {
            /* it made progress: start counting again */
            tries = 0;
            last = req->received;
        }
        if (!req->abort && !wifi_is_connected())
        {
            ESP_LOGW(TAG, "[CDL] No WiFi, the download waits at %u of %u bytes", (unsigned)req->received,
                     (unsigned)req->content_length);
            resume_wait(req, CLOUD_RESUME_WIFI_WAIT_S, true);
            if (!req->abort && !wifi_is_connected())
            {
                ESP_LOGE(TAG, "[CDL] Giving up after %d s without WiFi", CLOUD_RESUME_WIFI_WAIT_S);
                req->state = CC_STATE_ERROR;
                break;
            }
            tries = 0; /* the attempts before were lost to the WiFi */
        }
        if (tries >= CLOUD_RESUME_TRIES)
        {
            ESP_LOGE(TAG, "[CDL] Giving up after %d attempts at %u of %u bytes", tries, (unsigned)req->received,
                     (unsigned)req->content_length);
            req->state = CC_STATE_ERROR;
            break;
        }
        if (!req->abort)
        {
            int delay_s = resume_delay_s[tries++];
            ESP_LOGW(TAG, "[CDL] Connection lost at %u of %u bytes, resuming in %d s (attempt %d of %d)",
                     (unsigned)req->received, (unsigned)req->content_length, delay_s, tries, CLOUD_RESUME_TRIES);
            resume_wait(req, delay_s, false);
        }
        if (req->abort)
        {
            req->state = CC_STATE_ABORTED;
            break;
        }
        if (!wifi_is_connected())
        {
            continue;
        }
        req->resume_attempt = tries;
        req->skip_left = 0;
        req->status_code = 0;
        cloud_process_request(req);
    }
    xSemaphoreGive(req->update_sem);
}
