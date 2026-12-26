#include "readahead.h"

#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "ReadAhead";

#include "sdkconfig.h"
#ifdef CONFIG_TEDDYBOX_SD_LOG
/* debug build: the SD log copies every line with vsnprintf on the logging
   task's stack, and SD read errors are logged from here: down to 32 bytes
   free with 3 KB */
#define RA_TASK_STACK 4608
#else
#define RA_TASK_STACK 3072 /* 1.9 KB used */
#endif
/* a block that was not there (yet): try again after */
#define RA_RETRY_US 500000
/* buffers kept during a TLS handshake (readahead_squeeze), 16 KB or 1.3 s */
#define RA_SQUEEZE_BLOCKS 4

struct readahead
{
    SemaphoreHandle_t lock;
    TaskHandle_t task;
    int n;
    int bs;
    uint32_t limit;
    int32_t *slot_block; /* -1: empty (or being filled) */
    uint8_t **slot_buf;  /* NULL: given back for a TLS handshake */
    int have;            /* slots with a buffer */
    int filling;         /* slot the task reads into right now, -1: none */
    uint32_t next; /* first block after the one the reader is at (UINT32_MAX: no block asked for yet) */
    bool quit;
    uint32_t missing_block;
    int64_t missing_until;
    uint32_t hits, misses;
    readahead_read_fn fn;
    void *ctx;
    void (*ctx_free)(void *ctx);
};

/* Block buffers are kept between tonies in a small pool instead of being
   freed: allocated while the heap is still in one piece (first tonie), they
   do not have to be found again later between the pieces a download and
   its TLS handshake leave. An instance that is still ending while the next
   starts (destroy is asynchronous) can use more than the pool: those blocks
   come from the heap and are freed as before. */
#define RA_POOL_MAX 8
static uint8_t *pool[RA_POOL_MAX];
static bool pool_used[RA_POOL_MAX];
static int pool_bs;
/* set by readahead_pool_release(): blocks given back are freed, not kept */
static bool pool_off;
static portMUX_TYPE pool_mux = portMUX_INITIALIZER_UNLOCKED;
/* read-ahead tasks still running (one may be in an SD read after destroy) */
static int ra_live;

/* > 0: a TLS handshake runs, at most RA_SQUEEZE_BLOCKS buffers */
static int squeezed;

static bool is_squeezed(void)
{
    return __atomic_load_n(&squeezed, __ATOMIC_SEQ_CST) > 0;
}

/* the read-ahead in use, for readahead_squeeze(); cur_lock keeps it from
   being destroyed meanwhile. Order: cur_lock, then ra->lock */
static readahead_t *cur;
static SemaphoreHandle_t cur_lock;
static StaticSemaphore_t cur_lock_buf;
static int cur_state; /* 0 none, 1 being created, 2 ready */

/* created once, by whichever task comes first (as in mempeak.c) */
static void cur_take(void)
{
    if (__atomic_load_n(&cur_state, __ATOMIC_ACQUIRE) != 2)
    {
        int expected = 0;
        if (__atomic_compare_exchange_n(&cur_state, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            cur_lock = xSemaphoreCreateMutexStatic(&cur_lock_buf);
            __atomic_store_n(&cur_state, 2, __ATOMIC_RELEASE);
        }
        while (__atomic_load_n(&cur_state, __ATOMIC_ACQUIRE) != 2)
        {
            vTaskDelay(1);
        }
    }
    xSemaphoreTake(cur_lock, portMAX_DELAY);
}

bool readahead_busy(void)
{
    return __atomic_load_n(&ra_live, __ATOMIC_SEQ_CST) > 0;
}

static uint8_t *block_get(int bs)
{
    taskENTER_CRITICAL(&pool_mux);
    /* a read-ahead starts: no download needs the memory any more */
    pool_off = false;
    for (int i = 0; i < RA_POOL_MAX && bs == pool_bs; i++)
    {
        if (pool[i] && !pool_used[i])
        {
            pool_used[i] = true;
            taskEXIT_CRITICAL(&pool_mux);
            return pool[i];
        }
    }
    taskEXIT_CRITICAL(&pool_mux);
    uint8_t *p = heap_caps_malloc(bs, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p)
    {
        return NULL;
    }
    /* a free place in the pool: keep this block from now on */
    taskENTER_CRITICAL(&pool_mux);
    if (!pool_bs)
    {
        pool_bs = bs;
    }
    for (int i = 0; i < RA_POOL_MAX && bs == pool_bs; i++)
    {
        if (!pool[i])
        {
            pool[i] = p;
            pool_used[i] = true;
            break;
        }
    }
    taskEXIT_CRITICAL(&pool_mux);
    return p;
}

static void block_put(uint8_t *p)
{
    if (!p)
    {
        return;
    }
    taskENTER_CRITICAL(&pool_mux);
    for (int i = 0; i < RA_POOL_MAX; i++)
    {
        if (pool[i] == p)
        {
            pool_used[i] = false;
            if (pool_off)
            {
                pool[i] = NULL;
                break;
            }
            taskEXIT_CRITICAL(&pool_mux);
            return;
        }
    }
    taskEXIT_CRITICAL(&pool_mux);
    free(p);
}

/* back to the heap, not kept in the pool */
static void block_drop(uint8_t *p)
{
    taskENTER_CRITICAL(&pool_mux);
    for (int i = 0; i < RA_POOL_MAX; i++)
    {
        if (pool[i] == p)
        {
            pool[i] = NULL;
            pool_used[i] = false;
            break;
        }
    }
    taskEXIT_CRITICAL(&pool_mux);
    free(p);
}

static void ra_free(readahead_t *ra)
{
    if (ra->slot_buf)
    {
        for (int i = 0; i < ra->n; i++)
        {
            block_put(ra->slot_buf[i]);
        }
    }
    free(ra->slot_buf);
    free(ra->slot_block);
    if (ra->lock)
    {
        vSemaphoreDelete(ra->lock);
    }
    if (ra->ctx_free)
    {
        ra->ctx_free(ra->ctx);
    }
    free(ra);
}

static bool ra_has(readahead_t *ra, uint32_t block)
{
    for (int i = 0; i < ra->n; i++)
    {
        if (ra->slot_block[i] == (int32_t)block)
        {
            return true;
        }
    }
    return false;
}

/* with ra->lock: gives buffers back until RA_SQUEEZE_BLOCKS are left, empty
   ones and those of blocks already read first, then the furthest ahead. The
   one the task reads into stays */
static void ra_shrink(readahead_t *ra)
{
    while (ra->have > RA_SQUEEZE_BLOCKS)
    {
        int victim = -1;
        uint32_t far = 0;
        for (int i = 0; i < ra->n; i++)
        {
            if (!ra->slot_buf[i] || i == ra->filling)
            {
                continue;
            }
            int32_t b = ra->slot_block[i];
            /* blocks before "next" wrap around: the furthest of all */
            uint32_t d = b < 0 ? UINT32_MAX : (uint32_t)b - ra->next;
            if (victim < 0 || d > far)
            {
                victim = i;
                far = d;
            }
        }
        if (victim < 0)
        {
            return;
        }
        block_drop(ra->slot_buf[victim]);
        ra->slot_buf[victim] = NULL;
        ra->slot_block[victim] = -1;
        ra->have--;
    }
}

/* with ra->lock: one buffer more, once the handshake is over */
static void ra_grow(readahead_t *ra)
{
    for (int i = 0; i < ra->n; i++)
    {
        if (!ra->slot_buf[i])
        {
            ra->slot_buf[i] = block_get(ra->bs);
            if (ra->slot_buf[i])
            {
                ra->have++;
            }
            return;
        }
    }
}

static void ra_task(void *arg)
{
    readahead_t *ra = arg;

    for (;;)
    {
        int slot = -1;
        uint32_t want = 0;
        TickType_t wait = pdMS_TO_TICKS(1000);

        xSemaphoreTake(ra->lock, portMAX_DELAY);
        if (ra->quit)
        {
            xSemaphoreGive(ra->lock);
            break;
        }
        if (ra->have < ra->n && !is_squeezed())
        {
            ra_grow(ra);
        }
        uint32_t next = ra->next;
        for (uint32_t b = next; next != UINT32_MAX && b < next + ra->have && b < ra->limit; b++)
        {
            if (!ra_has(ra, b))
            {
                want = b;
                slot = 0;
                break;
            }
        }
        if (slot == 0 && want == ra->missing_block && esp_timer_get_time() < ra->missing_until)
        {
            wait = pdMS_TO_TICKS((ra->missing_until - esp_timer_get_time()) / 1000 + 1);
            slot = -1;
        }
        if (slot == 0)
        {
            /* an empty slot or one outside the window [next, next + have):
               there is one, since a block of the window is missing */
            slot = -1;
            for (int i = 0; i < ra->n && slot < 0; i++)
            {
                int32_t b = ra->slot_block[i];
                if (ra->slot_buf[i] && (b < 0 || (uint32_t)b < next || (uint32_t)b >= next + ra->have))
                {
                    slot = i;
                }
            }
            if (slot >= 0)
            {
                ra->slot_block[slot] = -1;
                ra->filling = slot;
            }
        }
        xSemaphoreGive(ra->lock);

        if (slot < 0)
        {
            ulTaskNotifyTake(pdTRUE, wait);
            continue;
        }

        /* without the lock: this may take seconds when the SD card hangs */
        int got = ra->fn(ra->ctx, want, ra->slot_buf[slot]);

        xSemaphoreTake(ra->lock, portMAX_DELAY);
        ra->filling = -1;
        if (got == ra->bs)
        {
            ra->slot_block[slot] = want;
        }
        else
        {
            ra->missing_block = want;
            ra->missing_until = esp_timer_get_time() + RA_RETRY_US;
        }
        xSemaphoreGive(ra->lock);
    }

    ra_free(ra);
    __atomic_sub_fetch(&ra_live, 1, __ATOMIC_SEQ_CST);
    vTaskDelete(NULL);
}

readahead_t *readahead_create(int blocks, int block_size, uint32_t limit, readahead_read_fn fn, void *ctx,
                              void (*ctx_free)(void *ctx), int prio, int core)
{
    esp_log_level_set(TAG, ESP_LOG_INFO);
    readahead_t *ra = calloc(1, sizeof(*ra));
    if (!ra)
    {
        if (ctx_free)
        {
            ctx_free(ctx);
        }
        return NULL;
    }
    ra->n = blocks;
    ra->bs = block_size;
    ra->limit = limit;
    ra->fn = fn;
    ra->ctx = ctx;
    ra->ctx_free = ctx_free;
    ra->missing_block = UINT32_MAX;
    ra->next = UINT32_MAX;
    ra->filling = -1;
    ra->lock = xSemaphoreCreateMutex();
    ra->slot_block = malloc(blocks * sizeof(*ra->slot_block));
    ra->slot_buf = calloc(blocks, sizeof(*ra->slot_buf));
    bool ok = ra->lock && ra->slot_block && ra->slot_buf;
    for (int i = 0; ok && i < blocks; i++)
    {
        ra->slot_block[i] = -1;
        if (i >= RA_SQUEEZE_BLOCKS && is_squeezed())
        {
            continue; /* the task gets them after the handshake */
        }
        /* single blocks instead of one large buffer: fits into a fragmented heap */
        ra->slot_buf[i] = block_get(block_size);
        ra->have += ra->slot_buf[i] != NULL;
        ok = ra->slot_buf[i] != NULL;
    }
    if (ok)
    {
        /* counted before the task can end */
        __atomic_add_fetch(&ra_live, 1, __ATOMIC_SEQ_CST);
        if (xTaskCreatePinnedToCore(ra_task, "[TB] readahead", RA_TASK_STACK, ra, prio, &ra->task, core) != pdPASS)
        {
            __atomic_sub_fetch(&ra_live, 1, __ATOMIC_SEQ_CST);
            ok = false;
        }
    }
    if (!ok)
    {
        ESP_LOGW(TAG, "Not enough memory, reading without read-ahead");
        ra_free(ra);
        return NULL;
    }
    cur_take();
    cur = ra;
    if (is_squeezed())
    {
        /* began while the buffers were allocated */
        xSemaphoreTake(ra->lock, portMAX_DELAY);
        ra_shrink(ra);
        xSemaphoreGive(ra->lock);
    }
    xSemaphoreGive(cur_lock);
    return ra;
}

void readahead_squeeze(bool on)
{
    if (!on)
    {
        /* the task takes the buffers back with its next blocks */
        __atomic_sub_fetch(&squeezed, 1, __ATOMIC_SEQ_CST);
        return;
    }
    __atomic_add_fetch(&squeezed, 1, __ATOMIC_SEQ_CST);
    cur_take();
    if (cur)
    {
        xSemaphoreTake(cur->lock, portMAX_DELAY);
        ra_shrink(cur);
        xSemaphoreGive(cur->lock);
    }
    else
    {
        /* nothing plays: from the blocks kept for the next figure */
        uint8_t *f[RA_POOL_MAX];
        int nf = 0, kept = 0;
        taskENTER_CRITICAL(&pool_mux);
        for (int i = 0; i < RA_POOL_MAX; i++)
        {
            if (pool[i] && !pool_used[i] && ++kept > RA_SQUEEZE_BLOCKS)
            {
                f[nf++] = pool[i];
                pool[i] = NULL;
            }
        }
        taskEXIT_CRITICAL(&pool_mux);
        for (int i = 0; i < nf; i++)
        {
            free(f[i]);
        }
    }
    xSemaphoreGive(cur_lock);
}

bool readahead_get(readahead_t *ra, uint32_t block, uint8_t *buf)
{
    bool hit = false;

    xSemaphoreTake(ra->lock, portMAX_DELAY);
    ra->next = block + 1;
    for (int i = 0; i < ra->n; i++)
    {
        if (ra->slot_block[i] == (int32_t)block)
        {
            memcpy(buf, ra->slot_buf[i], ra->bs);
            hit = true;
            break;
        }
    }
    if (hit)
    {
        ra->hits++;
    }
    else
    {
        ra->misses++;
    }
    xSemaphoreGive(ra->lock);
    xTaskNotifyGive(ra->task);
    return hit;
}

void readahead_stats(readahead_t *ra, uint32_t *hits, uint32_t *misses)
{
    xSemaphoreTake(ra->lock, portMAX_DELAY);
    *hits = ra->hits;
    *misses = ra->misses;
    xSemaphoreGive(ra->lock);
}

void readahead_pool_release(void)
{
    uint8_t *f[RA_POOL_MAX];
    int nf = 0;
    taskENTER_CRITICAL(&pool_mux);
    pool_off = true;
    for (int i = 0; i < RA_POOL_MAX; i++)
    {
        if (pool[i] && !pool_used[i])
        {
            f[nf++] = pool[i];
            pool[i] = NULL;
        }
    }
    taskEXIT_CRITICAL(&pool_mux);
    for (int i = 0; i < nf; i++)
    {
        free(f[i]);
    }
    if (nf)
    {
        ESP_LOGI(TAG, "%d kept block(s) freed for a download", nf);
    }
}

void readahead_destroy(readahead_t *ra)
{
    if (!ra)
    {
        return;
    }
    cur_take();
    if (cur == ra)
    {
        cur = NULL;
    }
    xSemaphoreGive(cur_lock);
    xSemaphoreTake(ra->lock, portMAX_DELAY);
    ra->quit = true;
    /* still holding the lock: the task cannot have ended yet */
    xTaskNotifyGive(ra->task);
    /* after this the task may free ra at any time */
    xSemaphoreGive(ra->lock);
}
