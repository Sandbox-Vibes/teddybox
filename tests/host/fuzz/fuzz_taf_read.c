/* Reading a figure's file while it plays: TAF header, block buffer, seeking,
   chapters, a download that is still running, SD card errors. The code is cut
   out of playback.c by the Makefile (taf_read_copy.c).
   Checks: every byte passed on is the byte of the file at that position, the
   end is reached, and the download's handle is never moved past the end of
   its file (FatFs would make the file longer). */
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "cloud.h"
#include "ogg_pos.h"
#include "pb_pipe.h"
#include "playback.h"
#include "readahead.h"
#include "sd_retry.h"
#include "taf_verify.h"

#undef ESP_LOGI
#undef ESP_LOGW
#undef ESP_LOGE
#define ESP_LOGI(t, f, ...) ((void)(t))
#define ESP_LOGW(t, f, ...) ((void)(t))
#define ESP_LOGE(t, f, ...) ((void)(t))
#undef taskENTER_CRITICAL
#undef taskEXIT_CRITICAL
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
#define portTICK_PERIOD_MS 1
#define tskNO_AFFINITY 0
#define xSemaphoreTake(s, t) ((void)(s), 1)
#define xSemaphoreGive(s) ((void)(s))

/* --- what the cut out part uses from the rest of playback.c */
static pb_progress_t pb_prog;
static int pb_prog_lock, pb_dur_lock, pb_wait_lock;
static bool pb_waiting; /* the figure plays */
static int pb_wait_chapter, pb_wait_jump;
static unsigned pb_wait_count;
static bool pb_dur_tried, pb_default_content, pb_headset;
static cloud_content_req_t *current_dl_req;
static pb_toniefile_t pb_toniefile_info;
static uint32_t pb_last_play_position;
#define PB_LAST_SET(stmt) do { stmt; } while (0)
static const char *TAG = "PB";
static bool pb_dl_running(const cloud_content_req_t *dl)
{
    return dl && dl->state != CC_STATE_FINISHED && dl->state != CC_STATE_ERROR && dl->state != CC_STATE_ABORTED;
}
static struct { bool readahead; } fake_settings;
#define settings_get() (&fake_settings)
void taf_verify_file_closed(const char *f) { (void)f; }
static int64_t esp_timer_get_time(void) { return 0; }

/* --- the input */
static const uint8_t *in;
static size_t in_len;
static uint32_t byte(void) { return in_len ? (in_len--, *in++) : 0; }

/* --- the file; a failed access breaks the handle until it is reopened */
#define FILE_MAX (14 * 4096)
static uint8_t content[FILE_MAX]; /* complete, a download delivers it bit by bit */
static size_t content_len, there;
static char path[64];
static FILE *broken, *dl_handle;
static int fault_every, accesses;
static int dl_lost; /* the download could not open its file again after this many steps */

static bool fault(FILE *f)
{
    if (!f)
        abort(); /* a crash on the box */
    if (f == broken)
        return true;
    if (fault_every && ++accesses % fault_every == 0)
    {
        broken = f;
        return true;
    }
    return false;
}
static size_t t_fread(void *p, size_t s, size_t n, FILE *f) { return fault(f) ? 0 : fread(p, s, n, f); }
static int t_ferror(FILE *f) { return f == broken || ferror(f); }
static int t_fseek(FILE *f, long off, int from)
{
    if (!f)
        abort();
    if (f == broken)
        return -1;
    if (f == dl_handle && from == SEEK_SET && (off < 0 || (size_t)off > there))
        abort(); /* the file would grow */
    return fseek(f, off, from);
}
static int t_fclose(FILE *f)
{
    if (f == broken)
        broken = NULL;
    return fclose(f);
}
static void download_more(void)
{
    cloud_content_req_t *dl = current_dl_req;
    if (!dl || !pb_dl_running(dl))
        return;
    if (dl_lost && !--dl_lost)
        dl->handle = NULL;
    size_t n = in_len ? byte() * 40 : 4096;
    if (n > content_len - there)
        n = content_len - there;
    fseek(dl_handle, there, SEEK_SET);
    fwrite(content + there, 1, n, dl_handle);
    fflush(dl_handle);
    there += n;
    dl->received = there;
    dl->state = there == content_len ? CC_STATE_FINISHED : byte() == 7 ? CC_STATE_ERROR : CC_STATE_RECEIVING;
}
#define vTaskDelay(t) download_more()
#define fread t_fread
#define fseek t_fseek
#define ferror t_ferror
#define fclose t_fclose

/* --- read-ahead without a task: has the block or not */
struct readahead { readahead_read_fn fn; void *ctx; void (*ctx_free)(void *); uint32_t limit; };
readahead_t *readahead_create(int blocks, int bs, uint32_t limit, readahead_read_fn fn, void *ctx, void (*ctx_free)(void *), int prio, int core)
{
    (void)blocks, (void)bs, (void)prio, (void)core;
    if (byte() & 1)
    {
        ctx_free(ctx);
        return NULL;
    }
    readahead_t *r = malloc(sizeof(*r));
    *r = (readahead_t){fn, ctx, ctx_free, limit};
    return r;
}
bool readahead_get(readahead_t *r, uint32_t block, uint8_t *buf)
{
    static uint8_t b[4096];
    if ((byte() & 3) == 3 || block >= r->limit || r->fn(r->ctx, block, b) != 4096)
        return false;
    memcpy(buf, b, 4096);
    return true;
}
void readahead_stats(readahead_t *r, uint32_t *h, uint32_t *m) { (void)r, *h = *m = 0; }
void readahead_destroy(readahead_t *r)
{
    r->ctx_free(r->ctx);
    free(r);
}

#include "taf_read_copy.c"
#undef fread
#undef fseek
#undef ferror
#undef fclose

static void make_file(uint8_t mode)
{
    if (mode & 1)
    {
        /* the file itself comes from the fuzzer */
        content_len = in_len / 2 < FILE_MAX ? in_len / 2 : FILE_MAX;
        memcpy(content, in, content_len);
        in += content_len;
        in_len -= content_len;
        return;
    }
    TonieboxAudioFileHeader h = TONIEBOX_AUDIO_FILE_HEADER__INIT;
    uint32_t chapters[8];
    int blocks = byte() % 13;
    size_t audio = blocks * 4096 - (blocks && (mode & 2) ? byte() * 16 + 1 : 0);
    h.audio_id = byte();
    h.num_bytes = mode & 4 ? byte() * 0x01010101u : audio;
    h.n_track_page_nums = byte() % 9;
    for (size_t i = 0; i < h.n_track_page_nums; i++)
        chapters[i] = mode & 8 ? byte() * 0x01010101u : byte() % 13;
    h.track_page_nums = chapters;
    static uint8_t zeros[4096];
    h.sha1_hash.data = zeros;
    h.sha1_hash.len = 20;
    h._fill.data = zeros;
    h._fill.len = 0;
    size_t n = toniebox_audio_file_header__get_packed_size(&h);
    h._fill.len = 4092 - n - 1;
    n = toniebox_audio_file_header__get_packed_size(&h);
    if (n > 4092)
        abort();
    memset(content, 0, 4096);
    content[2] = n >> 8;
    content[3] = n;
    toniebox_audio_file_header__pack(&h, content + 4);
    content_len = 4096 + audio;
    for (size_t i = 4096; i < content_len; i++)
        content[i] = (i * 31 + i / 4096 * 7) >> 1;
    for (size_t b = 4096; b + 27 < content_len; b += 4096)
    {
        memcpy(content + b, "OggS\0\0", 6);
        for (int i = 0; i < 8; i++)
            content[b + 6 + i] = mode & 16 ? byte() : i < 2 ? b >> (4 + 8 * i) : 0;
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 8)
        return 0;
    snprintf(path, sizeof(path), "/dev/shm/tb_fuzz_%d", (int)getpid());
    in = data;
    in_len = size;
    uint8_t mode = byte(), mode2 = byte();
    make_file(mode);
    broken = NULL;
    accesses = 0;
    fault_every = 0;
    fake_settings.readahead = mode2 & 1;
    pb_default_content = (mode2 & 6) == 6;
    cloud_content_req_t dl = {.state = CC_STATE_RECEIVING, .tmpname = path, .filename = path, .content_length = content_len};
    bool download = mode2 & 8;
    there = download ? (content_len < 4096 ? content_len : 4096) : content_len;
    dl_handle = fopen(path, "wb+");
    if (!dl_handle)
        abort();
    fwrite(content, 1, there, dl_handle);
    fflush(dl_handle);
    dl_lost = mode2 & 64 ? 1 + byte() % 8 : 0;
    dl.handle = mode2 & 128 ? NULL : dl_handle;
    dl.received = there;
    current_dl_req = download ? &dl : NULL;
    FILE *writer = dl_handle;
    if (!download)
        dl_handle = NULL;

    pb_toniefile_t *info = &pb_toniefile_info;
    if (pb_toniefile_open(info, path) == ESP_OK)
    {
        if (mode2 & 16)
            info->current_block = pb_last_play_position = 2 + byte() % 16;
        fault_every = mode2 & 32 ? 3 + byte() : 0;
        static uint8_t buf[2048];
        bool ended = false;
        for (int i = 0; i < 3000 && !ended; i++)
        {
            if (in_len)
            {
                uint8_t op = byte();
                if (op < 20)
                    pb_seek((int8_t)byte());
                else if (op < 40)
                    pb_seek_chapter((int8_t)byte());
                else if (op < 50)
                    pb_set_chapter((int8_t)byte());
                else if (op < 90)
                    download_more();
                else if (op < 95)
                {
                    /* a slap or an ear just while the other task closes the file */
                    TonieboxAudioFileHeader *taf = info->taf;
                    info->taf = NULL;
                    pb_seek_chapter(1);
                    pb_get_chapter_count();
                    info->taf = taf;
                }
            }
            int want = 1 + (in_len ? byte() * 8 : 2047);
            int n = pb_toniefile_read(info, (char *)buf, want);
            if (n == PB_PIPE_READ_DONE)
                ended = true;
            else if (n == PB_PIPE_READ_AGAIN)
                download_more();
            else
            {
                if (n <= 0 || n > want)
                    abort();
                size_t pos = info->current_pos - n;
                if (pos + n > there || memcmp(buf, content + pos, n))
                    abort();
                if (info->current_chapter < 0 || (info->taf->n_track_page_nums && info->current_chapter >= (int)info->taf->n_track_page_nums))
                    abort();
            }
        }
        if (!ended && !download)
            abort(); /* never comes to its end */
        if (ended && info->valid)
            abort();
        pb_toniefile_close(info);
    }
    fclose(writer);
    current_dl_req = NULL;
    unlink(path);
    return 0;
}
