#pragma once

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "cloud_http.h"

typedef struct
{
    const char *host;
    uint16_t port;
    const char *path;
    const char *auth;
    uint32_t range_start;
    /* with range_start: the TAF's audio id as If-Range, like the original
       firmware; teddyCloud then resumes the same TAF of a random pool. 0 = none */
    uint32_t if_range;
    /* optional request body, turns the request into a POST */
    const uint8_t *body;
    size_t body_len;
    /* optional: more header lines, each with its \r\n */
    const char *headers;
    /* set once sending began: from then on the server may have acted on it */
    bool sent;
    /* optional: the request ends within a second once this is true, also
       while the server sends nothing */
    const bool *abort;
    /* seconds without any data until the request is given up, 0: 60 */
    int idle_s;
    esp_err_t (*data_received_cbr)(void *ctx, uint8_t *data, size_t length);
    void *data_received_ctx;
    esp_err_t (*connection_closed_cbr)(void *ctx);
    void *connection_closed_ctx;
} cloud_req_t;

/* report a placed tonie (/v1/claim), sent a few seconds later: to teddyCloud
   with claim = 1, to the Boxine cloud with boxine_claim = 1 */
void cloud_claim(uint64_t uid, const uint8_t token[32]);
void cloud_claim_path(uint64_t uid, char *path, size_t size);

typedef enum
{
    CC_STATE_INIT,
    CC_STATE_CONNECTING,
    CC_STATE_CONNECTED,
    CC_STATE_RECEIVING,
    /* connection lost midway: the cloud task resumes it with Range (still running) */
    CC_STATE_RESUMING,
    CC_STATE_ABORTED,
    CC_STATE_FINISHED,
    CC_STATE_ERROR
} cloud_content_state_t;


typedef struct
{
    /* input fields filled by requester */
    uint64_t nfc_uid;
    /* not an original tonie (cloud_tag_is_custom): never asked at Boxine */
    bool custom;
    bool abort;
    /* set by the cloud task as its very last access, only then the requester may free it */
    volatile bool done;

    /* working variables for the download handler */
    char *location;
    char *filename;
    /* the download goes here and is renamed to filename when complete (as the
       original firmware does), so a partial download never looks like a tonie */
    char *tmpname;
    char *auth;
    SemaphoreHandle_t update_sem;

    cloud_content_state_t state;
    uint32_t status_code;
    uint32_t content_length;
    uint32_t received;
    /* for the speed in the log: when this connection started and at which byte */
    int64_t speed_start_us;
    uint32_t speed_start_bytes;
    /* data is written in 4 KB blocks aligned to the file (= TAF blocks):
       fewer SD accesses, no partial sectors, the file lock is held less often.
       "received" only counts what is in the file; whatever is still in wbuf
       when a download is cut off is fetched again on resume */
    uint8_t *wbuf;
    uint32_t wbuf_len;
    int64_t sd_write_us; /* time spent writing to SD since the last log line */
    int64_t next_block_us; /* rate limit while playing: next block not before */
    /* FATFS only writes the file size to the directory entry on fsync/fclose.
       A file opened again sees that size, so it is synced regularly; after an
       SD error the download never seeks beyond it (that would extend the file
       with whatever is in the new clusters) */
    uint32_t synced;
    /* automatic resume after a lost connection: number of the attempt, and
       bytes to drop when the server ignored the Range and sends from 0 */
    int resume_attempt;
    /* audio id of the partial file, for If-Range; 0 = not known yet */
    uint32_t audio_id;
    /* teddyCloud stream (Content-Length no multiple of 4096): never resumed
       with Range, the .tmp is deleted afterwards */
    bool is_stream;
    /* the partial file belongs to other content than the server has now
       (#201): one new request from the start. started_over: that happened,
       the position in the old content does not count */
    bool start_over, started_over;
    int64_t end_us; /* when the transfer ended (esp_timer), 0 while running */
    uint32_t skip_left;
    SemaphoreHandle_t file_sem;
    FILE *handle;
} cloud_content_req_t;

void cloud_init(void);
/* TLS connection to teddyCloud's API port with the box certificate, for
   RTNL; NULL while teddyCloud is not the backend in use (never Boxine) */
struct esp_tls;
struct esp_tls *cloud_connect_teddycloud(void);
/* POST from the cloud task context, response body must fit into resp */
esp_err_t cloud_post(const char *path, const uint8_t *body, size_t body_len, uint8_t *resp, size_t resp_size, size_t *resp_len);
esp_err_t cloud_set_time(void);
cloud_content_req_t *cloud_content_download(uint64_t nfc_uid, const uint8_t *nfc_token);
/* downloads configured at all (teddyCloud or the Boxine fallback) */
bool cloud_is_enabled(void);
/* WiFi connected and a backend reachable: a download can start now */
bool cloud_is_ready(void);
/* a content download is queued or running: background work that needs RAM
   (file check, RTNL connection) waits, the download and the decoder next to
   it need nearly all of it */
bool cloud_download_busy(void);
/* power off: the cloud task starts nothing new and the running step (which
   may use the SD card) ends; true once it has, within wait_ms */
bool cloud_stop(uint32_t wait_ms);
/* a download or any other TLS request of the cloud task (freshness check,
   time, claim) is running: the RTNL connection steps aside for it */
bool cloud_tls_busy(void);
/* the Boxine cloud (opt-in fallback) is the backend in use, not teddyCloud */
bool cloud_backend_is_boxine(void);
/* teddyCloud answered (time) and is the backend in use */
bool cloud_teddycloud_up(void);
/* a DER certificate that teddyCloud made (its root CA), not Boxine's */
bool cloud_ca_is_teddycloud(const uint8_t *der, size_t len);
/* reads a file (certificate) into a new buffer */
esp_err_t cloud_load_cert(const char *path, uint8_t **ptr, size_t *length);
/* where the Boxine CA is kept on the SD card (upload on the setup page, or
   the copy of the one in flash) */
#define CLOUD_BOXINE_CA_FILE "/sdcard/teddybox/boxine-ca.der"
/* with the Boxine fallback on and the CA still the one in flash: if that is
   the original Boxine CA (box not patched for teddyCloud), keep a copy on
   the SD card and use it, so a later teddyCloud patch of the flash does not
   break the fallback. True if boxine_ca was changed (save the settings) */
bool cloud_boxine_ca_keep(void);
/* setup mode only, where the cloud task does not run: makes the Boxine cloud
   the backend of cloud_request(), whether or not the fallback is on. Never
   teddyCloud: its CA is refused, wherever it is. */
typedef enum
{
    CLOUD_BOXINE_READY,
    CLOUD_BOXINE_NO_CA,   /* only teddyCloud's CA, or none */
    CLOUD_BOXINE_NO_CERT, /* box certificate or key missing */
    CLOUD_BOXINE_BUSY,    /* the cloud task runs */
} cloud_boxine_ready_t;
cloud_boxine_ready_t cloud_boxine_prepare(void);
/* a tag that is not an original tonie, by the same rules as teddyCloud
   (cloud.markCustomTagByUid / markCustomTagByPass): the UID does not start
   with E0:04:03 or the token is all zeros (token NULL: not checked). Such
   tags are never asked for at the Boxine cloud. */
bool cloud_tag_is_custom(uint64_t uid, const uint8_t *token);
cloud_content_state_t cloud_content_get_state(cloud_content_req_t *req);
void cloud_content_cleanup(cloud_content_req_t *req);
