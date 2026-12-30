/* cloud_resume.c: a download that lost its connection goes on after a WiFi
   outage longer than all attempts together (#194), gives up when only the
   server stays away or the WiFi never comes back, and stops when asked to.
   The clock is simulated (taskwatch_feed), the times are the box's */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "cloud.h"
#include "cloud_internal.h"
#include "taskwatch.h"
#include "wifi.h"

int cloud_taskwatch = 1;

static int fails;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    fails += !ok;
}

/* the box's clock: every wait step of cloud_resume.c is 100 ms and checks in
   at the watchdog */
static int now_ds, attempts, wifi_from_s, server_from_s, abort_at_s;
static cloud_content_req_t *cur;

void taskwatch_feed(int id)
{
    (void)id;
    now_ds++;
    if (abort_at_s && now_ds >= abort_at_s * 10)
    {
        cur->abort = true;
    }
}
bool wifi_is_connected(void)
{
    return now_ds >= wifi_from_s * 10;
}
esp_err_t cloud_process_request(cloud_content_req_t *req)
{
    attempts++;
    if (wifi_is_connected() && now_ds >= server_from_s * 10)
    {
        req->received = req->content_length;
        req->state = CC_STATE_FINISHED;
        return ESP_OK;
    }
    req->state = CC_STATE_RESUMING;
    return ESP_FAIL;
}

static cloud_content_state_t run(int wifi_s, int server_s, int abort_s)
{
    static StaticSemaphore_t sem;
    cloud_content_req_t req = {.state = CC_STATE_RESUMING, .received = 4096, .content_length = 8192};
    req.update_sem = xSemaphoreCreateBinaryStatic(&sem);
    cur = &req;
    now_ds = attempts = 0;
    wifi_from_s = wifi_s;
    server_from_s = server_s;
    abort_at_s = abort_s;
    cloud_resume_lost(&req);
    check(xSemaphoreTake(req.update_sem, 0) == pdTRUE, "the waiting side is told");
    return req.state;
}

int main(void)
{
    check(run(0, 0, 0) == CC_STATE_FINISHED && attempts == 1 && now_ds == 20, "short loss: resumed after 2 s");
    check(run(136, 0, 0) == CC_STATE_FINISHED && now_ds < 1400, "WiFi away for 136 s: resumed within 4 s of its return");
    check(run(136, 180, 0) == CC_STATE_FINISHED, "server back 44 s after the WiFi: all attempts are left");
    check(run(0, 100000, 0) == CC_STATE_ERROR && attempts == 6 && now_ds == 890, "server away: gives up after 6 attempts, 89 s");
    check(run(100000, 0, 0) == CC_STATE_ERROR && attempts == 0 && now_ds == 6000, "WiFi away for good: gives up after 10 min");
    check(run(100000, 0, 30) == CC_STATE_ABORTED && now_ds <= 301, "figure taken off without WiFi: stops at once");
    check(run(0, 100000, 10) == CC_STATE_ABORTED && now_ds <= 101, "figure taken off between two attempts: stops at once");
    printf("cloud_resume: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
