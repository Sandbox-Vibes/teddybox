#include <string.h>
#include "audio_pipe.h"

void audio_pipe_prepare(audio_pipe_t *p)
{
    p->stop = false;
    p->failed = false;
    p->format_sent = false;
    p->written = 0;
}

void audio_pipe_request_stop(audio_pipe_t *p)
{
    p->stop = true;
}

static bool write_all(audio_pipe_t *p, const char *pcm, int len, bool count)
{
    int tries = 0;
    while (len > 0)
    {
        if (p->stop || p->failed)
        {
            return false;
        }
        int w = p->ops.write(p->ops.ctx, pcm, len);
        if (w < 0 || (w == 0 && ++tries >= AUDIO_PIPE_WRITE_TRIES))
        {
            p->failed = true;
            return false;
        }
        if (w > 0)
        {
            tries = 0;
            pcm += w;
            len -= w;
            if (count)
            {
                p->written += w;
            }
        }
    }
    return true;
}

bool audio_pipe_output(audio_pipe_t *p, const char *pcm, int len)
{
    if (p->stop || p->failed)
    {
        return false;
    }
    if (!p->format_sent)
    {
        p->format_sent = true;
        p->ops.event(p->ops.ctx, AUDIO_PIPE_EV_FORMAT);
    }
    return write_all(p, pcm, len, true);
}

void audio_pipe_run(audio_pipe_t *p)
{
    void *ctx = p->ops.ctx;
    if (p->stop)
    {
        return;
    }
    if (!p->ops.dec_open(ctx))
    {
        p->failed = true;
    }
    else
    {
        p->ops.event(ctx, AUDIO_PIPE_EV_RUNNING);
    }
    while (!p->stop && !p->failed)
    {
        int r = p->ops.read(ctx, p->in_buf, p->in_len);
        if (r > 0)
        {
            p->ops.dec_feed(ctx, p->in_buf, r);
        }
        else if (r == 0 || r == AUDIO_PIPE_READ_DONE)
        {
            break;
        }
        else if (r != AUDIO_PIPE_READ_AGAIN)
        {
            p->failed = true;
        }
    }
    if (!p->stop && !p->failed)
    {
        /* the input buffer is free now */
        memset(p->in_buf, 0, p->in_len);
        for (int left = p->drain; left > 0; left -= p->in_len)
        {
            if (!write_all(p, p->in_buf, left < p->in_len ? left : p->in_len, false))
            {
                break;
            }
        }
    }
    if (p->stop)
    {
        return;
    }
    if (p->failed)
    {
        p->ops.event(ctx, AUDIO_PIPE_EV_ERROR);
    }
    p->ops.event(ctx, AUDIO_PIPE_EV_FINISHED);
}
