#pragma once
/*
 * Core of our own audio pipeline (CONFIG_TEDDYBOX_OWN_PIPELINE, #115): one
 * task reads the file, decodes and writes the PCM straight to the I2S DMA.
 * ESP-ADF needs a second task, a copy buffer and a ring buffer for that.
 *
 * Only the sequence is in here (start, end, stop, errors), no ESP-IDF: it is
 * tested on the PC (tests/host/test_audio_pipe.c). The hardware side is in
 * pb_pipe_own.c.
 */
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* results of read() besides a number of bytes > 0; 0 is the end as well */
#define AUDIO_PIPE_READ_DONE (-2)
#define AUDIO_PIPE_READ_AGAIN (-4) /* nothing yet (download), ask again */

typedef enum
{
    AUDIO_PIPE_EV_RUNNING, /* decoder ready, reading starts */
    AUDIO_PIPE_EV_FORMAT,  /* first PCM is there */
    AUDIO_PIPE_EV_ERROR,   /* followed by FINISHED */
    AUDIO_PIPE_EV_FINISHED /* played to the end; not sent after a stop */
} audio_pipe_event_t;

typedef struct
{
    int (*read)(void *ctx, char *buf, int len);
    /* prepares the decoder for a new stream, false: no memory */
    bool (*dec_open)(void *ctx);
    /* decodes and passes the PCM on with audio_pipe_output() */
    void (*dec_feed)(void *ctx, const char *data, int len);
    /* waits a limited time (about 100 ms) for room, returns the bytes taken,
       0: no room, < 0: error */
    int (*write)(void *ctx, const char *pcm, int len);
    void (*event)(void *ctx, audio_pipe_event_t ev);
    void *ctx;
} audio_pipe_ops_t;

/* the output took nothing this many times in a row: give up */
#define AUDIO_PIPE_WRITE_TRIES 20

typedef struct
{
    audio_pipe_ops_t ops;
    char *in_buf;
    int in_len;
    int drain; /* bytes of silence after the end: the last PCM leaves the DMA */
    atomic_bool stop; /* set by another task */
    bool failed;
    bool format_sent;
    volatile uint32_t written; /* PCM bytes since the start, wraps after 6 h */
} audio_pipe_t;

/* plays one file from start to end, returns after the end, an error or
   audio_pipe_request_stop() */
void audio_pipe_run(audio_pipe_t *p);
/* before audio_pipe_run() of the next file, not by audio_pipe_run() itself:
   a stop requested before the task got going must not be lost */
void audio_pipe_prepare(audio_pipe_t *p);
/* from any task; takes effect after the current read or write */
void audio_pipe_request_stop(audio_pipe_t *p);
/* from dec_feed(): PCM to the output, false: stopped or failed, no more */
bool audio_pipe_output(audio_pipe_t *p, const char *pcm, int len);

/* PCM waiting in the DMA buffers, from the bytes written and sent. While
   nothing is written the DMA sends silence, so it never goes below 0. */
static inline int32_t audio_pipe_level_add(int32_t level, int32_t bytes, int32_t capacity)
{
    level += bytes;
    return level < 0 ? 0 : level > capacity ? capacity : level;
}
