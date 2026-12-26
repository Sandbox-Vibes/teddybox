/* taf_verify.c: the background check of a file starts after an open TLS
   connection has ended, not next to it (#148), and gives way to a playback,
   a download and the power off. 1 tick = 0.1 ms here */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "battery.h"
#include "taf_verify.h"

#define FILE_NAME "/tmp/tb_verify.taf"
#define DATA_LEN 20000

static int fails;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    fails += !ok;
}

static volatile bool rtnl, tls, download;
bool rtnl_is_connected(void)
{
    return rtnl;
}
bool cloud_tls_busy(void)
{
    return tls || download;
}
bool cloud_download_busy(void)
{
    return download;
}
battery_state_t battery_get_state(void)
{
    return BATTERY_OK;
}

static uint8_t sum[20];
static uint32_t next_id = 1;

/* a damaged file: when the check has read it, it is renamed to .bad */
static void start_check(void)
{
    FILE *f = fopen(FILE_NAME, "wb");
    for (int i = 0; i < 4096 + DATA_LEN; i++)
    {
        fputc(i & 0xff, f);
    }
    fclose(f);
    unlink(FILE_NAME ".bad");
    memset(sum, 0xee, sizeof(sum));
    taf_verify_start(FILE_NAME, sum, sizeof(sum), DATA_LEN, next_id++);
}

static bool checked(void)
{
    return access(FILE_NAME ".bad", F_OK) == 0;
}

static bool ends_within(int ms)
{
    for (int i = 0; i < ms / 10 && taf_verify_running(); i++)
    {
        vTaskDelay(10);
    }
    vTaskDelay(50); /* the rename follows after running = false */
    return !taf_verify_running();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);

    start_check();
    check(ends_within(2000) && checked(), "no connection: checked at once");

    rtnl = true;
    start_check();
    vTaskDelay(1000);
    check(taf_verify_running() && !checked(), "waits for RTNL");
    rtnl = false;
    check(ends_within(2000) && checked(), "checked after RTNL closed");

    tls = true;
    start_check();
    vTaskDelay(5000);
    check(taf_verify_running() && !checked(), "waits for a request of the cloud task");
    tls = false;
    check(ends_within(2000) && checked(), "checked after the request");

    tls = true;
    start_check();
    vTaskDelay(12000);
    check(!checked(), "still waiting after 12 s");
    check(ends_within(8000) && checked(), "goes on after 15 s, not blocked for good");
    tls = false;

    download = true;
    start_check();
    check(ends_within(1000) && !checked(), "download: postponed at once");
    download = false;

    tls = true;
    start_check();
    vTaskDelay(500);
    taf_verify_set_playing("/tmp/other.taf");
    check(ends_within(1000) && !checked(), "playback during the wait: paused");
    tls = false;
    taf_verify_file_closed("/tmp/other.taf");
    check(ends_within(2000) && checked(), "continues when the playback ends");

    tls = true;
    start_check();
    vTaskDelay(500);
    check(taf_verify_stop() && !checked(), "power off during the wait: ends in time");

    unlink(FILE_NAME);
    unlink(FILE_NAME ".bad");
    printf("taf_verify: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
