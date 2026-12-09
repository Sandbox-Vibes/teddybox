/* Ogg demuxer and granule reader: tonie audio from the SD card / download */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ogg_demux.h"
#include "ogg_pos.h"

static void on_packet(void *ctx, const uint8_t *packet, size_t len)
{
    (void)ctx;
    volatile uint8_t x = 0;
    for (size_t i = 0; i < len; i++)
        x ^= packet[i];
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1)
        return 0;
    size_t piece = 1 + data[0] * 16;
    data++;
    size--;
    uint8_t *copy = malloc(size ? size : 1);
    memcpy(copy, data, size);

    ogg_demux_t *d = malloc(sizeof *d);
    ogg_demux_init(d);
    for (size_t off = 0; off < size; off += piece)
        ogg_demux_feed(d, copy + off, size - off < piece ? size - off : piece, on_packet, NULL);
    ogg_demux_reset(d);
    free(d);

    pb_ogg_granule(copy, (int)size);
    FILE *f = fmemopen(copy, size ? size : 1, "rb");
    if (f)
    {
        uint8_t buf[4096];
        pb_ogg_total_granule(f, buf, sizeof buf);
        fclose(f);
    }
    free(copy);
    return 0;
}
