/* Ogg/Opus stream to PCM with the CELT-only libopus, see celt_stream.h */
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "opus_rename.h" /* our libopus, not the one in ESP-ADF */
#include "opus.h"
#include "ogg_demux.h"
#include "celt_stream.h"

static const char *TAG = "CELT";

/* 60 ms stereo: the longest packet of a tonie file (teddyCloud encodes 60 ms) */
#define MAX_FRAME 2880

struct celt_stream
{
    OpusDecoder *dec;
    ogg_demux_t *demux;
    int16_t *pcm;
    celt_stream_out_t out;
    void *ctx;
    uint32_t logged_dropped, logged_sync;
    int drop_logs;
    int preskip;
    bool out_done;
    uint32_t errors;
};

static volatile uint64_t stat_us, stat_samples;

void celt_stream_stats(uint64_t *decode_us, uint64_t *samples)
{
    *decode_us = stat_us;
    *samples = stat_samples;
}

int celt_stream_state_size(void)
{
    return opus_decoder_get_size(2);
}

static void on_packet(void *ctx, const uint8_t *p, size_t n)
{
    celt_stream_t *o = ctx;
    if (o->out_done)
    {
        return;
    }
    if (n >= 8 && !memcmp(p, "OpusHead", 8))
    {
        /* stream start: samples to drop at the beginning (encoder delay) */
        o->preskip = n >= 12 ? (p[10] | p[11] << 8) : 0;
        opus_decoder_ctl(o->dec, OPUS_RESET_STATE);
        return;
    }
    if (n >= 8 && !memcmp(p, "OpusTags", 8))
    {
        return;
    }
    if (n && (p[0] >> 3) < 16)
    {
        /* SILK or hybrid (low bitrate speech): not part of this decoder */
        if (o->errors++ == 0)
        {
            ESP_LOGW(TAG, "Not a CELT packet: this file needs \"decoder = adf\" in teddybox.ini");
        }
        return;
    }
    int frames = opus_packet_get_nb_samples(p, n, 48000);
    if (frames <= 0 || frames > MAX_FRAME)
    {
        if (o->errors++ < 5)
        {
            ESP_LOGW(TAG, "Skipping packet (%d bytes, %d samples)", (int)n, frames);
        }
        return;
    }
    int64_t t0 = esp_timer_get_time();
    int s = opus_decode(o->dec, p, n, o->pcm, MAX_FRAME, 0);
    stat_us += esp_timer_get_time() - t0;
    if (s < 0)
    {
        if (o->errors++ < 5)
        {
            ESP_LOGW(TAG, "Decoding failed: %s (%d bytes)", opus_strerror(s), (int)n);
        }
        return;
    }
    stat_samples += s;
    int skip = o->preskip < s ? o->preskip : s;
    o->preskip -= skip;
    int bytes = (s - skip) * 2 * sizeof(int16_t);
    if (bytes > 0 && !o->out(o->ctx, o->pcm + skip * 2, bytes))
    {
        o->out_done = true;
    }
}

celt_stream_t *celt_stream_create(celt_stream_out_t out, void *ctx)
{
    celt_stream_t *o = calloc(1, sizeof(*o));
    if (o)
    {
        o->out = out;
        o->ctx = ctx;
    }
    return o;
}

bool celt_stream_open(celt_stream_t *o)
{
    /* each one on its own: after a failed attempt the missing ones are
       completed instead of using a NULL pointer (#179) */
    if (!o->dec)
    {
        o->dec = malloc(opus_decoder_get_size(2));
    }
    if (!o->demux)
    {
        o->demux = malloc(sizeof(ogg_demux_t));
    }
    if (!o->pcm)
    {
        o->pcm = malloc(MAX_FRAME * 2 * sizeof(int16_t));
    }
    if (!o->dec || !o->demux || !o->pcm)
    {
        ESP_LOGE(TAG, "No memory for the decoder");
        return false;
    }
    opus_decoder_init(o->dec, 48000, 2);
    ogg_demux_init(o->demux);
    o->logged_dropped = o->logged_sync = 0;
    o->drop_logs = 0;
    o->preskip = 0;
    o->out_done = false;
    o->errors = 0;
    return true;
}

bool celt_stream_feed(celt_stream_t *o, const uint8_t *data, size_t len)
{
    ogg_demux_feed(o->demux, data, len, on_packet, o);
    if ((o->demux->dropped != o->logged_dropped || o->demux->sync_lost != o->logged_sync) && o->drop_logs < 20)
    {
        o->drop_logs++;
        ESP_LOGW(TAG, "Ogg: %u packet(s) dropped, %u bytes skipped to resync (since start)",
                 (unsigned)o->demux->dropped, (unsigned)o->demux->sync_lost);
    }
    o->logged_dropped = o->demux->dropped;
    o->logged_sync = o->demux->sync_lost;
    return !o->out_done;
}

void celt_stream_destroy(celt_stream_t *o)
{
    if (o)
    {
        free(o->dec);
        free(o->demux);
        free(o->pcm);
        free(o);
    }
}
