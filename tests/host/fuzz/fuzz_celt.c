/* Decoder of the figures' audio (celt_stream.c with the real libopus). The
   input is either a raw Ogg stream or packets that are put into valid pages,
   so that the fuzzer gets behind the demuxer.
   Checks: PCM only in the documented size, a packet that libopus decodes in
   one go gives the same PCM frame by frame, no output after a refusal. */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "celt_stream.h"
#include "opus_rename.h"
#include "opus.h"

#define OUT_MAX (1 << 22)
static uint8_t *pcm, *ref;
static size_t pcm_len;
static int calls, refuse_at; /* the output wants no more from this call on, 0: never */

static bool on_pcm(void *ctx, const int16_t *p, int bytes)
{
    (void)ctx;
    if (bytes <= 0 || bytes > 960 * 4 || bytes % 4)
        abort();
    if (refuse_at && calls >= refuse_at)
        abort(); /* called again after a refusal */
    if (pcm_len + bytes <= OUT_MAX)
    {
        memcpy(pcm + pcm_len, p, bytes);
        pcm_len += bytes;
    }
    return ++calls != refuse_at;
}

static size_t put_page(uint8_t *h, uint32_t seq, const uint8_t *p, size_t len)
{
    size_t segs = len / 255 + 1;
    memset(h, 0, 27);
    memcpy(h, "OggS", 4);
    h[18] = seq;
    h[19] = seq >> 8;
    h[26] = segs;
    memset(h + 27, 255, segs);
    h[27 + segs - 1] = len % 255;
    memcpy(h + 27 + segs, p, len);
    return 27 + segs + len;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static celt_stream_t *s;
    static OpusDecoder *dec;
    static uint8_t *ogg;
    if (!s)
    {
        s = celt_stream_create(on_pcm, NULL);
        dec = malloc(opus_decoder_get_size(2));
        pcm = malloc(OUT_MAX);
        ref = malloc(OUT_MAX);
        ogg = malloc(OUT_MAX);
    }
    if (size < 3 || size > 65536 || !celt_stream_open(s))
        return 0;
    uint8_t mode = data[0];
    size_t piece = 1 + data[1] * 9;
    data += 2;
    size -= 2;
    pcm_len = 0;
    calls = 0;
    refuse_at = mode & 2 ? mode >> 2 : 0;

    size_t n = 0, ref_len = 0;
    bool compare = (mode & 1) && !refuse_at;
    if (mode & 1)
    {
        /* length (2 bytes), packet, ... */
        opus_decoder_init(dec, 48000, 2);
        for (uint32_t seq = 0; size > 2; seq++)
        {
            size_t len = data[0] | (data[1] & 7) << 8;
            data += 2;
            size -= 2;
            if (len > size)
                len = size;
            n += put_page(ogg + n, seq, data, len);
            int samples = len ? opus_packet_get_nb_samples(data, len, 48000) : 0;
            /* what celt_stream decodes: CELT, at most 60 ms */
            if (len && data[0] >> 3 >= 16 && samples > 0 && samples <= 2880 && ref_len + 2880 * 4 <= OUT_MAX)
            {
                int got = opus_decode(dec, data, len, (int16_t *)(ref + ref_len), 2880, 0);
                if (got < 0)
                    compare = false; /* celt_stream may have played its first frames */
                else
                    ref_len += got * 4;
            }
            if (len >= 4 && !memcmp(data, "Opus", 4))
                compare = false;
            data += len;
            size -= len;
        }
    }
    else
    {
        memcpy(ogg, data, size);
        n = size;
    }
    for (size_t off = 0; off < n; off += piece)
    {
        size_t k = n - off < piece ? n - off : piece;
        /* exactly as long as given: reads behind it are noticed */
        uint8_t *part = malloc(k);
        memcpy(part, ogg + off, k);
        bool more = celt_stream_feed(s, part, k);
        free(part);
        if (more != !(refuse_at && calls >= refuse_at))
            abort();
    }
    if (compare && (pcm_len != ref_len || memcmp(pcm, ref, ref_len)))
        abort();
    return 0;
}
