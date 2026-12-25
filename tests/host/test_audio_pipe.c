/* Host test of the own pipeline's sequence (audio_pipe.c): order of the
   events, complete PCM, end, stop at every point, errors */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_pipe.h"

#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static audio_pipe_t p;
static char in_buf[64];
static int src_len, src_pos, again, read_error_at, stop_at_call, calls;
static int write_max, write_zero, write_error_at, out_len, silent_tail;
static bool open_ok, no_room;
static char out[100000];
static audio_pipe_event_t ev[16];
static int n_ev;

static void call(void)
{
    if (stop_at_call >= 0 && calls == stop_at_call)
    {
        audio_pipe_request_stop(&p);
    }
    calls++;
}

static int t_read(void *ctx, char *buf, int len)
{
    call();
    if (again > 0)
    {
        again--;
        return AUDIO_PIPE_READ_AGAIN;
    }
    if (read_error_at >= 0 && src_pos >= read_error_at)
    {
        return -1;
    }
    int n = src_len - src_pos < len ? src_len - src_pos : len;
    if (!n)
    {
        return AUDIO_PIPE_READ_DONE;
    }
    for (int i = 0; i < n; i++)
    {
        buf[i] = 1 + (src_pos + i) % 100;
    }
    src_pos += n;
    return n;
}

static bool t_open(void *ctx)
{
    call();
    return open_ok;
}

/* "decoder": every byte twice, in pieces, goes on after a refusal like a
   demuxer that still has packets in its buffer */
static void t_feed(void *ctx, const char *data, int len)
{
    char pcm[2];
    for (int i = 0; i < len; i++)
    {
        pcm[0] = pcm[1] = data[i];
        bool ok = audio_pipe_output(&p, pcm, 2);
        CHECK(ok || p.stop || p.failed);
    }
}

static int t_write(void *ctx, const char *pcm, int len)
{
    call();
    if (no_room)
    {
        return 0;
    }
    if (write_error_at >= 0 && out_len >= write_error_at)
    {
        return -1;
    }
    /* now and then no room, but never often enough to give up */
    if (write_zero && calls % 3)
    {
        return 0;
    }
    int n = len < write_max ? len : write_max;
    CHECK(out_len + n <= (int)sizeof(out));
    memcpy(out + out_len, pcm, n);
    out_len += n;
    return n;
}

static void t_event(void *ctx, audio_pipe_event_t e)
{
    CHECK(n_ev < 16);
    ev[n_ev++] = e;
}

static void setup(int len)
{
    src_len = len;
    src_pos = again = calls = out_len = n_ev = write_zero = 0;
    read_error_at = stop_at_call = write_error_at = -1;
    write_max = 1000;
    open_ok = true;
    no_room = false;
    silent_tail = 150;
    p = (audio_pipe_t){.ops = {t_read, t_open, t_feed, t_write, t_event, NULL},
                       .in_buf = in_buf,
                       .in_len = sizeof(in_buf),
                       .drain = silent_tail};
    audio_pipe_prepare(&p);
}

static void check_pcm(int len)
{
    for (int i = 0; i < len; i++)
    {
        CHECK(out[i] == 1 + (i / 2) % 100);
    }
}

static void check_events(int n, const audio_pipe_event_t *want)
{
    CHECK(n_ev == n && !memcmp(ev, want, n * sizeof(*want)));
}

int main(void)
{
    const audio_pipe_event_t normal[] = {AUDIO_PIPE_EV_RUNNING, AUDIO_PIPE_EV_FORMAT, AUDIO_PIPE_EV_FINISHED};
    /* complete, with the silence after it, for several sizes and a slow output */
    for (int len = 1; len < 400; len += 7)
    {
        setup(len);
        again = len % 4;
        write_max = 1 + len % 5;
        write_zero = len % 2;
        audio_pipe_run(&p);
        check_events(3, normal);
        CHECK(out_len == 2 * len + silent_tail && p.written == (uint32_t)(2 * len));
        check_pcm(2 * len);
        for (int i = 2 * len; i < out_len; i++)
        {
            CHECK(out[i] == 0);
        }
    }

    /* empty file: ends, no format */
    setup(0);
    audio_pipe_run(&p);
    const audio_pipe_event_t empty[] = {AUDIO_PIPE_EV_RUNNING, AUDIO_PIPE_EV_FINISHED};
    check_events(2, empty);

    /* no memory for the decoder: no RUNNING, but an end */
    setup(100);
    open_ok = false;
    audio_pipe_run(&p);
    const audio_pipe_event_t err[] = {AUDIO_PIPE_EV_ERROR, AUDIO_PIPE_EV_FINISHED};
    check_events(2, err);
    CHECK(src_pos == 0 && out_len == 0);

    /* read error, output error, output stuck: ERROR, then FINISHED */
    const audio_pipe_event_t failed[] = {AUDIO_PIPE_EV_RUNNING, AUDIO_PIPE_EV_FORMAT, AUDIO_PIPE_EV_ERROR,
                                         AUDIO_PIPE_EV_FINISHED};
    setup(300);
    read_error_at = 128;
    audio_pipe_run(&p);
    check_events(4, failed);
    CHECK(out_len == 256);
    setup(300);
    write_error_at = 100;
    audio_pipe_run(&p);
    check_events(4, failed);
    CHECK(out_len == 100);
    setup(300);
    no_room = true;
    audio_pipe_run(&p);
    check_events(4, failed);
    CHECK(calls < AUDIO_PIPE_WRITE_TRIES + 5);

    /* a stop at every single call: returns at once, never FINISHED or ERROR,
       and the next run is a clean one */
    setup(100);
    audio_pipe_run(&p);
    int total = calls;
    for (int at = 0; at < total; at++)
    {
        setup(100);
        stop_at_call = at;
        audio_pipe_run(&p);
        CHECK(calls == at + 1 && n_ev <= 2);
        for (int i = 0; i < n_ev; i++)
        {
            CHECK(ev[i] == AUDIO_PIPE_EV_RUNNING || ev[i] == AUDIO_PIPE_EV_FORMAT);
        }
        stop_at_call = -1;
        src_pos = out_len = n_ev = 0;
        audio_pipe_prepare(&p);
        audio_pipe_run(&p);
        check_events(3, normal);
        check_pcm(200);
    }

    /* stop before the task got going: nothing happens */
    setup(100);
    audio_pipe_request_stop(&p);
    audio_pipe_run(&p);
    CHECK(n_ev == 0 && calls == 0);

    /* level of the DMA buffers */
    CHECK(audio_pipe_level_add(0, -2048, 16384) == 0);
    CHECK(audio_pipe_level_add(2048, 1000, 16384) == 3048);
    CHECK(audio_pipe_level_add(16000, 2048, 16384) == 16384);

    printf("audio_pipe: ok (%d stop points)\n", total);
    return 0;
}
