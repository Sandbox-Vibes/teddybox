/* readahead.c: during a TLS handshake (readahead_squeeze) half of the block
   buffers go back to the heap, the reader still gets every block right */
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "readahead.h"

#define BS 4096
#define BLOCKS 8
#define LIMIT 100000

static int fails;
static void check(int ok, const char *name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    fails += !ok;
}

int64_t esp_timer_get_time(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

/* the block buffers that are allocated right now */
static pthread_mutex_t mux = PTHREAD_MUTEX_INITIALIZER;
static void *live[64];
static int max_blocks = 64;

static int count(void)
{
    int n = 0;
    pthread_mutex_lock(&mux);
    for (int i = 0; i < 64; i++)
    {
        n += live[i] != NULL;
    }
    pthread_mutex_unlock(&mux);
    return n;
}
void *heap_caps_malloc(size_t size, unsigned caps)
{
    (void)caps;
    if (count() >= max_blocks)
    {
        return NULL;
    }
    void *p = malloc(size);
    pthread_mutex_lock(&mux);
    for (int i = 0; i < 64; i++)
    {
        if (!live[i])
        {
            live[i] = p;
            break;
        }
    }
    pthread_mutex_unlock(&mux);
    return p;
}
void __real_free(void *p);
void __wrap_free(void *p)
{
    pthread_mutex_lock(&mux);
    for (int i = 0; p && i < 64; i++)
    {
        if (live[i] == p)
        {
            live[i] = NULL;
        }
    }
    pthread_mutex_unlock(&mux);
    __real_free(p);
}

static volatile int hang_ms;
static int fill(void *ctx, uint32_t block, uint8_t *buf)
{
    (void)ctx;
    usleep(hang_ms * 1000);
    for (int i = 0; i < BS; i += 4)
    {
        memcpy(buf + i, &block, 4);
    }
    return BS;
}

static bool wait_count(int n)
{
    for (int t = 0; t < 2000 && count() != n; t++)
    {
        usleep(1000);
    }
    return count() == n;
}

/* reads n blocks from *pos: false when a block from the buffer is wrong */
static bool read_blocks(readahead_t *ra, uint32_t *pos, int n, int *hits)
{
    uint8_t buf[BS];
    bool ok = true;
    for (int k = 0; k < n; k++, (*pos)++)
    {
        if (readahead_get(ra, *pos, buf))
        {
            uint32_t first, last;
            memcpy(&first, buf, 4);
            memcpy(&last, buf + BS - 4, 4);
            ok &= first == *pos && last == *pos;
            (*hits)++;
        }
        usleep(3000);
    }
    return ok;
}

static readahead_t *create(void)
{
    return readahead_create(BLOCKS, BS, LIMIT, fill, NULL, NULL, 6, 0);
}

static volatile bool stress;
static void *squeezer(void *arg)
{
    (void)arg;
    while (stress)
    {
        readahead_squeeze(true);
        usleep(500);
        readahead_squeeze(false);
        usleep(700);
    }
    return NULL;
}

int main(void)
{
    uint32_t pos = 0;
    int hits = 0;
    readahead_t *ra = create();
    check(ra && count() == 8, "8 buffers");
    read_blocks(ra, &pos, 1, &hits);
    usleep(50000);

    readahead_squeeze(true);
    check(count() == 4, "a handshake: 4 buffers left at once");
    hits = 0;
    /* the blocks next in line must have been kept */
    hang_ms = 300;
    uint8_t buf[BS];
    for (int i = 0; i < 4; i++)
    {
        hits += readahead_get(ra, pos++, buf);
    }
    check(hits == 4, "the next 4 blocks are still there");
    hang_ms = 0;
    usleep(320000);
    hits = 0;
    check(read_blocks(ra, &pos, 50, &hits) && hits >= 45, "reading goes on with 4 buffers");
    check(count() == 4, "none taken back during the handshake");
    readahead_squeeze(false);
    check(wait_count(8), "8 buffers again after it");

    /* while the task is in a read: its buffer must not be freed */
    hang_ms = 100;
    read_blocks(ra, &pos, 9, &hits);
    readahead_squeeze(true);
    check(count() == 4, "4 left also while a read hangs");
    hang_ms = 0;
    usleep(120000);
    check(read_blocks(ra, &pos, 20, &hits), "blocks right after the hanging read");

    /* figure change during the handshake */
    readahead_destroy(ra);
    for (int t = 0; t < 2000 && readahead_busy(); t++)
    {
        usleep(1000);
    }
    ra = create();
    check(ra && count() == 4, "started during a handshake: 4 buffers");
    max_blocks = 5;
    readahead_squeeze(false);
    check(wait_count(5) && read_blocks(ra, &pos, 20, &hits), "heap too full for all: goes on with fewer");
    max_blocks = 64;
    check(wait_count(8), "the others follow later");

    /* nothing plays: from the pool */
    readahead_destroy(ra);
    for (int t = 0; t < 2000 && readahead_busy(); t++)
    {
        usleep(1000);
    }
    check(count() == 8, "8 kept in the pool between figures");
    readahead_squeeze(true);
    check(count() == 4, "a handshake without playback: 4 kept");
    readahead_squeeze(false);

    /* handshakes, seeks and figure changes at random */
    stress = true;
    pthread_t t;
    pthread_create(&t, NULL, squeezer, NULL);
    bool ok = true;
    for (int i = 0; i < 40; i++)
    {
        ra = create();
        pos = i * 1000;
        ok &= read_blocks(ra, &pos, 5, &hits);
        pos -= 3;
        ok &= read_blocks(ra, &pos, 5, &hits);
        readahead_destroy(ra);
    }
    stress = false;
    pthread_join(t, NULL);
    for (int i = 0; i < 2000 && readahead_busy(); i++)
    {
        usleep(1000);
    }
    check(ok, "40 figure changes next to handshakes: every block right");
    readahead_pool_release();
    check(count() == 0, "no buffer lost");
    return fails != 0;
}
