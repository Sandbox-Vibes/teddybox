#pragma once
/*
 * Ogg/Opus (CELT only) stream to PCM with our libopus: demuxer, decoder and
 * PCM buffer. Used by the ESP-ADF element (tb_opus_dec.c) and by our own
 * pipeline (pb_pipe_own.c).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 48 kHz, 16 bit, stereo; false: no more PCM wanted for this stream */
typedef bool (*celt_stream_out_t)(void *ctx, const int16_t *pcm, int bytes);

typedef struct celt_stream celt_stream_t;

/* small; the decoder buffers (about 26 KB) come with the first open */
celt_stream_t *celt_stream_create(celt_stream_out_t out, void *ctx);
void celt_stream_destroy(celt_stream_t *s);
/* new stream; the buffers stay allocated after the first time */
bool celt_stream_open(celt_stream_t *s);
/* false: out() wanted no more */
bool celt_stream_feed(celt_stream_t *s, const uint8_t *data, size_t len);
int celt_stream_state_size(void);
/* microseconds spent in opus_decode() and decoded samples since start */
void celt_stream_stats(uint64_t *decode_us, uint64_t *samples);
