/* the answer of /v1/time through the real HTTP parser, in one piece and
   byte by byte: only HTTP 200 with a plausible time gives a time */
#include <stdio.h>
#include <string.h>

#include "cloud_http.h"
#include "cloud_time.h"

static int fails;

static time_t feed(const char *answer, size_t piece, esp_err_t *ret, int *status)
{
    static uint8_t header[MAX_HTTP_HEADER_SIZE + 1];
    cloud_time_t t = {0};
    http_parser_t p = {.http_status_cbr = cloud_time_status_cbr, .http_data_cbr = cloud_time_data_cbr, .ctx = &t, .header_buffer = header};
    size_t len = strlen(answer);
    *ret = ESP_OK;
    for (size_t o = 0; o < len && *ret == ESP_OK; o += piece)
    {
        char buf[512];
        size_t n = len - o < piece ? len - o : piece;
        memcpy(buf, answer + o, n);
        *ret = http_parser_received_cbr(&p, (uint8_t *)buf, n);
    }
    *status = t.status;
    return cloud_time_result(&t);
}

static void expect(const char *name, const char *answer, long long want, int want_status)
{
    for (int bytewise = 0; bytewise < 2; bytewise++)
    {
        esp_err_t ret;
        int status;
        long long got = feed(answer, bytewise ? 1 : 512, &ret, &status);
        int ok = got == want && status == want_status && (!want || ret == CBR_CLOSE_OK);
        printf("%s %s%s\n", ok ? "ok  " : "FAIL", name, bytewise ? " (byte by byte)" : "");
        fails += !ok;
    }
}

int main(void)
{
    expect("200 with the time", "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n1766488140", 1766488140, 200);
    expect("200 with the time and a line end", "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n1766488140\n", 1766488140, 200);
    expect("200 with the time, no length", "HTTP/1.1 200 OK\r\n\r\n1766488140", 1766488140, 200);
    expect("200 with a fraction behind the time", "HTTP/1.1 200 OK\r\nContent-Length: 14\r\n\r\n1766488140.123", 1766488140, 200);
    expect("200 without a body", "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 0, 200);
    expect("200 with 0", "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\n0", 0, 200);
    expect("200 with an old time", "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n1000000000", 0, 200);
    expect("200 with a short text", "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello", 0, 200);
    expect("200 with a web page",
           "HTTP/1.1 200 OK\r\nContent-Length: 60\r\n\r\n<html><body>Welcome, this is another web server here.</body>", 0, 200);
    expect("404", "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nNot found", 0, 404);
    expect("502 with a page",
           "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 60\r\n\r\n<html><body>502 Bad Gateway, upstream not reachable</body></", 0, 502);
    expect("503 with a time in the body", "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 10\r\n\r\n1766488140", 0, 503);
    printf(fails ? "cloud_time: %d FAILED\n" : "cloud_time: all ok\n", fails);
    return fails != 0;
}
