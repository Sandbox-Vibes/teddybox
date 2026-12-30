
#pragma once

#include <stdio.h>
#include "esp_peripherals.h"
#include "toniebox.pb.taf-header.pb-c.h"

#define PB_TASK_PRIO 10
/* 2500 overflowed when a tonie was placed during the start jingle (stopping
   the pipeline, then stat/fopen/TAF header parsing on the same stack) */
#define PB_TASK_STACK 4096
#define PB_QUEUE_SIZE 10

/* minimum number of blocks to download before playback starts */
#define PB_MIN_DL_BLOCKS 20

#define CONTENT_DEFAULT_STARTUP 0x00000000
#define CONTENT_DEFAULT_TADA 0x00000001
#define CONTENT_DEFAULT_TADUM 0x00000002
#define CONTENT_DEFAULT_LOW_BATTERY_WARN 0x00000003
#define CONTENT_DEFAULT_EMPTY1 0x00000004
#define CONTENT_DEFAULT_EMPTY2 0x00000005
#define CONTENT_DEFAULT_DOWNLOAD_DONE 0x00000006
#define CONTENT_DEFAULT_OFFLINE_ON 0x00000007
#define CONTENT_DEFAULT_OFFLINE_OFF 0x00000008
#define CONTENT_DEFAULT_LOW_BATTERY_SHUTDOWN 0x00000009
#define CONTENT_DEFAULT_CODE_KOALA 0x0000000A
#define CONTENT_DEFAULT_INSTALLATION 0x0000000B
#define CONTENT_DEFAULT_EMPTY3 0x0000000C
#define CONTENT_DEFAULT_ON_CHARGER 0x0000000D
#define CONTENT_DEFAULT_LIMIT_REACHED 0x0000000E
#define CONTENT_DEFAULT_NETWORK_ERROR 0x0000000F
#define CONTENT_DEFAULT_BOX_READY 0x00000010
#define CONTENT_DEFAULT_CODE_TURTLE 0x00000011
#define CONTENT_DEFAULT_CODE_MARMOT 0x00000012
#define CONTENT_DEFAULT_WRONG_PASSWORD 0x00000013
#define CONTENT_DEFAULT_CODE_HEDGEHOG 0x00000014
#define CONTENT_DEFAULT_CODE_ANT 0x00000015
#define CONTENT_DEFAULT_CODE_MEERKAT 0x00000016
#define CONTENT_DEFAULT_CODE_OWL 0x00000017
#define CONTENT_DEFAULT_CODE_ELEPHANT 0x00000018

#define TONIEFILE_FRAME_SIZE 4096
#define TONIEFILE_MAX_CHAPTERS 100
#define TONIEFILE_PAD_END 64

#define PB_ERR_GOOD_FILE 0x8100
#define PB_ERR_NO_FILE 0x8101
#define PB_ERR_EMPTY_FILE 0x8102
#define PB_ERR_CORRUPTED_FILE 0x8103
#define PB_ERR_PARTIAL_FILE 0x8104

#define PB_REQ_TYPE_PLAY 1
#define PB_REQ_TYPE_PLAY_TOKEN 2
#define PB_REQ_TYPE_STOP 3
#define PB_REQ_TYPE_DEFAULT 4

typedef struct 
{
    uint32_t type;
} pb_req_t;

typedef struct 
{
    pb_req_t hdr;
    uint32_t voiceline;
} pb_req_default_t;

typedef struct 
{
    pb_req_t hdr;
    uint64_t uid;
} pb_req_play_t;

typedef struct 
{
    pb_req_t hdr;
    uint64_t uid;
    uint8_t token[32];
} pb_req_play_token_t;

typedef struct 
{
    pb_req_t hdr;
    /* the figure is gone from the reader, maybe only for a moment: its
       download goes on for PB_DL_LINGER_MS */
    bool figure_gone;
} pb_req_stop_t;


typedef struct
{
    bool valid;
    char *filename;
    FILE *fd;
    int32_t current_block;
    uint8_t current_block_buffer[TONIEFILE_FRAME_SIZE];
    int32_t current_block_avail;
    int32_t current_pos;
    int32_t target_pos;
    int32_t current_chapter;
    int32_t chapter_count; /* for other tasks, taf is only safe in the reader's */
    int32_t target_chapter;
    int32_t seek_blocks;
    bool initialized;
    /* Ogg granule position (48 kHz samples) of the block being read, and of
       the last page of the file (0 = unknown, e.g. while it downloads) */
    uint64_t granule;
    uint64_t total_granule;
    TonieboxAudioFileHeader *taf;
    /* read-ahead task (tonies only, not the system sounds) */
    struct readahead *ra;
} pb_toniefile_t;

void pb_init(esp_periph_set_handle_t set);
void pb_mainthread(void *arg);
esp_err_t pb_seek(int32_t blocks);
esp_err_t pb_seek_chapter(int32_t chapters);
esp_err_t pb_set_chapter(int32_t chapter);
int32_t pb_get_chapter(void);
int32_t pb_get_chapter_count(void);
/* reads and decodes the TAF header at the current position of fd, NULL on error */
TonieboxAudioFileHeader *pb_toniefile_get_header(FILE *fd);
bool pb_headphones_connected(void);

esp_err_t pb_play_default_lang(uint32_t lang, uint32_t id);
esp_err_t pb_play_default(uint32_t id);
esp_err_t pb_play_content(uint64_t nfc_uid);
esp_err_t pb_play_content_token(uint64_t nfc_uid, const uint8_t *token);
esp_err_t pb_stop();
/* the reader does not see the figure any more */
esp_err_t pb_figure_gone(void);
/* before the box goes off: stops and starts nothing any more; true once that
   is done and the card is no longer used, within wait_ms */
bool pb_shutdown(int wait_ms);
bool pb_is_playing();
/* a figure is on the box and waits for WiFi or for its download: no sound
   yet, but not idle either (#178, #193). Chapter jumps count already. */
bool pb_is_waiting(void);
/* playing, or a stop still closing the file / renaming a finished download */
bool pb_is_busy(void);
/* a tonie start was asked for less than PB_SETTLE_MS ago, or the decoder
   is still starting: RTNL and the tonie names wait, so their TLS and HTTP
   buffers do not land between the decoder, the read-ahead and the
   pipeline in the heap (#148) */
#define PB_SETTLE_MS 8000
bool pb_settling(void);
char *pb_build_filename(uint64_t id);
/* PB_ERR_GOOD_FILE if the TAF file is complete */
esp_err_t pb_check_file(const char *filename);
/* "<filename>.tmp" is a complete download: rename it to filename (true) */
bool pb_finish_tmp(const char *filename);
/* teddyCloud stream (radio, live source): its TAF header announces a length
   that is no multiple of 4096 (encode.stream_max_size); such a file is
   never complete, resumed or kept */
#define PB_IS_STREAM_LENGTH(len) (((len) % 4096) != 0)
bool pb_file_is_stream(const char *filename);
/* audio ID from a TAF header on the card, 0 if there is none (yet) */
uint32_t pb_file_audio_id(const char *path);
/* bytes of the complete file, also if only its start is there; 0: no header */
uint32_t pb_file_whole_length(const char *path);
/* uploaded on the setup page ("<filename>.own" exists): teddyCloud's
   freshness check and the nightly update leave it alone */
bool pb_file_is_own(const char *filename);
/* audio ID of the tonie playing (or played last), 0 if none */
uint32_t pb_get_current_audio_id(void);
uint64_t pb_get_current_uid();
void pb_set_last(uint64_t nfc_uid, uint32_t play_position, uint32_t audio_id);
/* UID, resume position and audio ID of the last tonie, read together */
void pb_get_last(uint64_t *nfc_uid, uint32_t *play_position, uint32_t *audio_id);

/* playback and download progress, -1 = unknown / nothing playing */
typedef struct
{
    int progress;         /* whole tonie, % */
    int chapter_progress; /* current chapter, % */
    int position_ds;      /* played time, 1/10 s */
    int duration_ds;      /* total time, 1/10 s (unknown while downloading) */
    int download;         /* running download, % */
} pb_progress_t;
void pb_get_progress(pb_progress_t *p);
