/* cloud HTTP response parser: whatever the server (teddyCloud, Boxine) sends,
   fed in pieces of the sizes the TLS layer delivers */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "cloud_http.h"

static size_t got, total_announced;
static esp_err_t on_data(void *ctx, uint8_t *d, size_t n)
{
    (void)ctx;
    volatile uint8_t x = 0;
    for (size_t i = 0; i < n; i++) /* touch every byte (ASan) */
        x ^= d[i];
    got += n;
    return ESP_OK;
}
static esp_err_t on_len(void *ctx, size_t start, size_t total)
{
    (void)ctx;
    (void)start;
    total_announced = total;
    return ESP_OK;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2)
        return 0;
    size_t piece = 1 + data[0] * 8; /* 1..2041 bytes per call */
    data++;
    size--;
    uint8_t *copy = malloc(size ? size : 1);
    memcpy(copy, data, size);
    http_parser_t p = {0};
    p.http_data_cbr = on_data;
    p.content_length_cbr = on_len;
    p.ctx = &p;
    p.header_buffer = malloc(MAX_HTTP_HEADER_SIZE + 1);
    got = 0;
    esp_err_t r = ESP_OK;
    for (size_t off = 0; off < size && r == ESP_OK; off += piece)
    {
        size_t n = size - off < piece ? size - off : piece;
        r = http_parser_received_cbr(&p, copy + off, n);
    }
    if (r == ESP_OK)
        http_parser_closed_cbr(&p);
    /* never more body than announced */
    if (p.has_content_length && got > p.content_length)
        abort();
    free(p.header_buffer);
    free(copy);
    return 0;
}
