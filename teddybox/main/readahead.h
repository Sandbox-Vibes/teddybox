#pragma once
/* Read-ahead of whole file blocks in an own task, like the original
   firmware's separate SD task: the SD card sometimes stops answering for
   1-2 s, the decoder then still gets data from the blocks read before.

   Only complete blocks are kept (while a download runs, the block at its end
   is read by the caller itself). The reader announces each block it needs
   with readahead_get(); the task then fills the following blocks. */
#include <stdbool.h>
#include <stdint.h>

typedef struct readahead readahead_t;

/* reads block "block" into buf, may block for seconds; returns the number of
   bytes read (less than a block: not there (yet), retried later) */
typedef int (*readahead_read_fn)(void *ctx, uint32_t block, uint8_t *buf);

/* "blocks" buffers of "block_size" bytes, blocks >= "limit" are never read.
   ctx_free(ctx) is called by the task when it ends. NULL if out of memory
   (ctx is then freed as well). */
readahead_t *readahead_create(int blocks, int block_size, uint32_t limit, readahead_read_fn fn, void *ctx,
                              void (*ctx_free)(void *ctx), int prio, int core);

/* the reader needs "block" now: copies it to buf if it is buffered (true),
   and lets the task fill the blocks after it */
bool readahead_get(readahead_t *ra, uint32_t block, uint8_t *buf);

/* hits/misses of readahead_get */
void readahead_stats(readahead_t *ra, uint32_t *hits, uint32_t *misses);

/* does not wait: a task stuck in an SD read ends (and frees everything)
   when the read returns */
void readahead_destroy(readahead_t *ra);
/* a read-ahead task still runs (also one destroyed but still in an SD
   read): the power off keeps the card mounted then */
bool readahead_busy(void);

/* frees the block buffers kept between tonies, and blocks still in use
   when they are given back, until the next read-ahead starts. For a
   download during playback: it gets no read-ahead, and the 32 KB the pool
   keeps are what the decoder task and the TLS record buffer need. */
void readahead_pool_release(void);

/* true before a TLS handshake, false after it: half of the block buffers
   (16 KB) go back to the heap meanwhile, those furthest ahead. A handshake
   takes about 24 KB, next to a playback from the card with all buffers
   15 KB were left in the release build, 4 KB in the debug build (#148) */
void readahead_squeeze(bool on);
