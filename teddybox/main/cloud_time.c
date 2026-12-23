#include <stdlib.h>
#include <string.h>

#include "cloud_http.h"
#include "cloud_time.h"

/* Sept 2020, as the connection check of the setup page */
#define TIME_MIN 1600000000LL
/* a time has 10 digits until the year 2286 */
#define TIME_DIGITS 10

esp_err_t cloud_time_status_cbr(void *ctx, int status_code)
{
    cloud_time_t *t = ctx;
    t->status = status_code;
    return status_code == 200 ? ESP_OK : ESP_FAIL;
}

time_t cloud_time_result(const cloud_time_t *t)
{
    if (t->status != 200 || strspn(t->text, "0123456789") != TIME_DIGITS)
    {
        return 0;
    }
    long long v = strtoll(t->text, NULL, 10);
    return v > TIME_MIN ? (time_t)v : 0;
}

esp_err_t cloud_time_data_cbr(void *ctx, uint8_t *data, size_t length)
{
    cloud_time_t *t = ctx;
    size_t space = sizeof(t->text) - 1 - t->len;
    size_t n = length < space ? length : space;
    memcpy(t->text + t->len, data, n);
    t->len += n;
    t->text[t->len] = 0;
    if (cloud_time_result(t))
    {
        /* complete: do not wait for a server that keeps the connection open */
        return CBR_CLOSE_OK;
    }
    /* far longer than a time: a web page, the rest is not needed */
    return n < length || n == space ? ESP_FAIL : ESP_OK;
}
