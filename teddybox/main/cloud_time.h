#pragma once

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

/*
 * Answer of GET /v1/time: the Unix time in seconds as text. Only an HTTP 200
 * with a plausible time counts; an error page (502 of a proxy, 404 of
 * another server) does not.
 */
typedef struct
{
    int status;    /* HTTP status, 0: no answer */
    char text[24]; /* start of the body */
    size_t len;
} cloud_time_t;

/* callbacks for http_parser_t, ctx = cloud_time_t */
esp_err_t cloud_time_status_cbr(void *ctx, int status_code);
esp_err_t cloud_time_data_cbr(void *ctx, uint8_t *data, size_t length);
/* the time, 0 if the answer has none */
time_t cloud_time_result(const cloud_time_t *t);
