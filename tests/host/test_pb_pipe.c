/* pb_pipe_own.c with its task as a pthread: random starts, stops, ends and
   errors like the playback task makes them. After pb_pipe_stop() nobody may
   use the reader any more, no event of an old run may reach the next one, and
   nothing may hang. "make test-tsan-pipe" runs it with ThreadSanitizer. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "driver/i2s_std.h"
#include "celt_stream.h"
#include "pb_pipe.h"

#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s (seed %u, run %d)\n", __LINE__, #c, seed, run_no); exit(1); } } while (0)

static unsigned seed = 1;
static int run_no;
static unsigned rnd_main;
static unsigned rnd(unsigned *s, unsigned n)
{
    *s = *s * 1103515245u + 12345u;
    return (*s >> 16) % n;
}

/* --- the file; plain variables on purpose, TSAN sees a reader that is still
   at work after a stop */
static struct { bool open; int left, pace, bad_at; unsigned rnd; int bytes; } file;

static int reader(void *ctx, char *buf, int len)
{
    CHECK(ctx == &file && file.open);
    if (file.pace && !rnd(&file.rnd, file.pace))
    {
        usleep(rnd(&file.rnd, 300));
        if (rnd(&file.rnd, 2))
        {
            return PB_PIPE_READ_AGAIN;
        }
    }
    if (file.bad_at && file.left < file.bad_at)
    {
        return -1;
    }
    if (!file.left)
    {
        return rnd(&file.rnd, 2) ? PB_PIPE_READ_DONE : 0;
    }
    int n = 1 + rnd(&file.rnd, len);
    n = n < file.left ? n : file.left;
    file.left -= n;
    file.bytes += n;
    buf[0] = 1;
    return n;
}

/* --- decoder: every read gives one frame */
struct celt_stream { celt_stream_out_t out; bool open; };
static struct celt_stream dec;
static bool no_memory;
celt_stream_t *celt_stream_create(celt_stream_out_t out, void *ctx)
{
    (void)ctx;
    dec.out = out;
    return &dec;
}
bool celt_stream_open(celt_stream_t *s)
{
    s->open = !no_memory;
    return s->open;
}
bool celt_stream_feed(celt_stream_t *s, const uint8_t *data, size_t len)
{
    static int16_t pcm[2880 * 2];
    CHECK(s->open && len && data[0] == 1);
    return s->out(NULL, pcm, sizeof(pcm));
}
int celt_stream_state_size(void) { return 0; }

/* --- I2S: takes everything, sometimes slow, sometimes full, seldom broken */
static i2s_event_callbacks_t cbs;
static volatile int i2s_breaks;
static unsigned rnd_i2s = 7;
esp_err_t i2s_new_channel(const i2s_chan_config_t *c, i2s_chan_handle_t *tx, i2s_chan_handle_t *rx)
{
    (void)rx;
    CHECK(c->auto_clear);
    *tx = &cbs;
    return ESP_OK;
}
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t *c) { return h && c ? ESP_OK : ESP_FAIL; }
esp_err_t i2s_channel_register_event_callback(i2s_chan_handle_t h, const i2s_event_callbacks_t *c, void *ctx)
{
    (void)h, (void)ctx;
    cbs = *c;
    return ESP_OK;
}
esp_err_t i2s_channel_enable(i2s_chan_handle_t h) { return h ? ESP_OK : ESP_FAIL; }
esp_err_t i2s_channel_write(i2s_chan_handle_t h, const void *src, size_t size, size_t *written, uint32_t ms)
{
    (void)h, (void)src, (void)ms;
    CHECK(size && size <= 2048);
    *written = 0;
    if (__atomic_load_n(&i2s_breaks, __ATOMIC_RELAXED) && !rnd(&rnd_i2s, 20))
    {
        return ESP_FAIL;
    }
    unsigned r = rnd(&rnd_i2s, 40);
    if (r == 0)
    {
        usleep(200);
        return ESP_ERR_TIMEOUT;
    }
    *written = r < 4 ? 1 + rnd(&rnd_i2s, size) : size;
    return r < 4 ? ESP_ERR_TIMEOUT : ESP_OK;
}

/* the DMA's interrupt and the timer that looks at the level */
static volatile bool finished;
static void *dma(void *arg)
{
    (void)arg;
    i2s_event_data_t ev = {.size = 2048};
    while (!__atomic_load_n(&finished, __ATOMIC_RELAXED))
    {
        cbs.on_sent(&cbs, &ev, NULL);
        pb_pipe_level_t l;
        if (pb_pipe_level(&l))
        {
            CHECK(l.fill >= 0 && l.fill <= 10 * 512 * 4);
        }
        usleep(50);
    }
    return NULL;
}

static void open_file(void)
{
    file.open = true;
    file.left = rnd(&rnd_main, 4) ? rnd(&rnd_main, 60000) : rnd(&rnd_main, 3000);
    file.pace = rnd(&rnd_main, 2) ? 1 + rnd(&rnd_main, 30) : 0;
    file.bad_at = rnd(&rnd_main, 8) ? 0 : 1 + rnd(&rnd_main, 20000);
    file.rnd = rnd_main;
    file.bytes = 0;
    no_memory = !rnd(&rnd_main, 25);
}

int main(int argc, char **argv)
{
    int runs = argc > 1 ? atoi(argv[1]) : 1500;
    seed = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
    rnd_main = seed;
    pb_pipe_level_t level;
    CHECK(!pb_pipe_ready() && !pb_pipe_level(&level) && !pb_pipe_busy() && pb_pipe_run() != ESP_OK);
    pb_pipe_stop();
    CHECK(pb_pipe_init(NULL, reader, &file) == ESP_OK && pb_pipe_ready());
    pthread_t t;
    pthread_create(&t, NULL, dma, NULL);

    int ended = 0, stopped = 0, errors = 0;
    for (run_no = 0; run_no < runs; run_no++)
    {
        __atomic_store_n(&i2s_breaks, !rnd(&rnd_main, 10), __ATOMIC_RELAXED);
        open_file();
        bool must_fail = no_memory;
        pb_pipe_discard_events();
        CHECK(pb_pipe_run() == ESP_OK);
        /* stop at once, after a while, or let it play to the end */
        unsigned how = rnd(&rnd_main, 4);
        int polls = how == 0 ? 0 : how == 1 ? (int)rnd(&rnd_main, 30) : 100000;
        int running = 0, format = 0, err = 0, fin = 0;
        for (int i = 0; i < polls && !fin; i++)
        {
            pb_pipe_event_t ev;
            while (pb_pipe_get_event(&ev))
            {
                CHECK(!fin && ev.output);
                running += ev.type == PB_PIPE_EV_RUNNING;
                format += ev.type == PB_PIPE_EV_FORMAT;
                err += ev.type == PB_PIPE_EV_ERROR;
                fin += ev.type == PB_PIPE_EV_FINISHED;
                CHECK(ev.type != PB_PIPE_EV_FORMAT || running);
            }
            usleep(100);
        }
        CHECK(fin || how < 2);
        CHECK(running <= 1 && format <= running && err <= 1 && fin <= 1 && (!must_fail || !running));
        if (fin)
        {
            CHECK(!must_fail || err);
            CHECK(err || file.left == 0);
            ended++;
            errors += err;
        }
        else
        {
            stopped++;
        }
        /* playback.c starts the next file right after FINISHED without a stop */
        if (!fin || rnd(&rnd_main, 2))
        {
            pb_pipe_stop();
            CHECK(!pb_pipe_busy());
            pb_pipe_event_t ev;
            CHECK(!pb_pipe_get_event(&ev));
            file.open = false;
        }
        else
        {
            while (pb_pipe_busy())
            {
                usleep(20);
            }
        }
    }
    __atomic_store_n(&finished, true, __ATOMIC_RELAXED);
    pthread_join(t, NULL);
    CHECK(ended && stopped && errors);
    printf("pb_pipe: all tests ok (%d ended, %d of them with an error, %d stopped)\n", ended, errors, stopped);
    return 0;
}
