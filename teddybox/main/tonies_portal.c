#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_timer.h"
#include "esp_log.h"
#include "i18n.h"
#include "esp_vfs_fat.h"
#include "mbedtls/sha1.h"
#include "tonies_portal.h"
#include "portal_guard.h"
#include "playback.h"
#include "freshness.h"
#include "tonie_seen.h"
#include "tonie_names.h"
#include "proto/toniebox.pb.taf-header.pb-c.h"

static const char *TAG = "Figures";
#define CONTENT_DIR "/sdcard/CONTENT"
#define LIST_MAX 300
#define UPLOAD_BUF 16384
/* consecutive receive timeouts before an upload is given up */
#define UPLOAD_TIMEOUTS_MAX 10

static void (*touch_cb)(void);

static void touch(void)
{
    if (touch_cb)
    {
        touch_cb();
    }
}

static esp_err_t send_msg(httpd_req_t *req, bool ok, const char *error, const char *extra_json)
{
    char buf[256];
    snprintf(buf, sizeof(buf), "{\"ok\":%s%s%s%s%s%s}", ok ? "true" : "false", error ? ",\"error\":\"" : "",
             error ? error : "", error ? "\"" : "", extra_json ? "," : "", extra_json ? extra_json : "");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, buf);
}

/* "?uid=E004035012345678" */
static bool query_uid(httpd_req_t *req, uint64_t *uid)
{
    char query[64] = "", val[20] = "";
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "uid", val, sizeof(val)) != ESP_OK || strlen(val) != 16)
    {
        return false;
    }
    char *end;
    *uid = strtoull(val, &end, 16);
    return *end == 0 && *uid != 0;
}

static long file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static void variant(char *out, size_t len, const char *base, const char *suffix)
{
    snprintf(out, len, "%s%s", base, suffix);
}

/* ------------------------------------------------------------- aliases */

/* names: tonie_names.h (own names here, teddyCloud's from tonie_names_tc.c) */
#define ALIAS_LEN TONIE_NAME_LEN

/* JSON string content, control characters dropped */
static void json_escape(char *out, size_t len, const char *s)
{
    size_t o = 0;
    for (; *s && o + 3 < len; s++)
    {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20)
        {
            continue;
        }
        if (c == '"' || c == '\\')
        {
            out[o++] = '\\';
        }
        out[o++] = c;
    }
    out[o] = 0;
}

static esp_err_t alias_handler(httpd_req_t *req)
{
    touch();
    uint64_t uid;
    if (!query_uid(req, &uid))
    {
        return send_msg(req, false, L("Invalid UID", "Ungültige UID"), NULL);
    }
    /* body: the new name (UTF-8), empty removes it */
    char name[ALIAS_LEN] = "";
    int len = req->content_len < sizeof(name) - 1 ? req->content_len : sizeof(name) - 1;
    int got = 0, timeouts = 0;
    while (got < len)
    {
        int r = httpd_req_recv(req, name + got, len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= UPLOAD_TIMEOUTS_MAX)
        {
            continue;
        }
        if (r <= 0)
        {
            /* not saved: nothing received would delete the name */
            return send_msg(req, false, L("Connection lost", "Verbindung abgebrochen"), NULL);
        }
        got += r;
    }
    name[got] = 0;
    tonie_names_clean(name, sizeof(name));
    bool ok = tonie_names_set(TONIE_ALIAS_FILE, uid, name);
    return send_msg(req, ok, ok ? NULL : L("Could not be saved", "Konnte nicht gespeichert werden"), NULL);
}

/* ---------------------------------------------------------------- list */

static int collect_uids(uint64_t *uids, int max)
{
    DIR *top = opendir(CONTENT_DIR);
    if (!top)
    {
        return 0;
    }
    int n = 0;
    struct dirent *de;
    while ((de = readdir(top)) && n < max)
    {
        if (strlen(de->d_name) != 8)
        {
            continue;
        }
        char dir_path[32];
        snprintf(dir_path, sizeof(dir_path), CONTENT_DIR "/%.8s", de->d_name);
        DIR *sub = opendir(dir_path);
        if (!sub)
        {
            continue;
        }
        struct dirent *fe;
        while ((fe = readdir(sub)) && n < max)
        {
            char name[9];
            snprintf(name, sizeof(name), "%.8s", fe->d_name);
            uint64_t uid;
            if (!freshness_uid_from_names(de->d_name, name, &uid))
            {
                continue;
            }
            bool dup = false;
            for (int i = 0; i < n && !dup; i++)
            {
                dup = uids[i] == uid;
            }
            if (!dup)
            {
                uids[n++] = uid;
            }
        }
        closedir(sub);
    }
    closedir(top);
    return n;
}

static void entry_json(char *out, size_t len, uint64_t uid, const char *alias, const char *tc_name)
{
    char *file = pb_build_filename(uid);
    if (!file)
    {
        /* no memory for the file name: listed without a file ("none") */
        snprintf(out, len, "{\"uid\":\"%016llX\",\"alias\":\"\",\"tc_name\":\"\",\"state\":\"none\",\"size\":-1,\"tmp\":-1,"
                 "\"audio_id\":0,\"chapters\":0,\"own\":false,\"bad\":false,\"stream\":false}",
                 (unsigned long long)uid);
        return;
    }
    char p[72];
    long size = file_size(file);
    uint32_t audio_id = 0;
    int chapters = 0;
    long long num_bytes = -1;
    bool stream = false;
    if (size >= 0)
    {
        FILE *f = fopen(file, "rb");
        TonieboxAudioFileHeader *taf = f ? pb_toniefile_get_header(f) : NULL;
        if (f)
        {
            fclose(f);
        }
        if (taf)
        {
            audio_id = taf->audio_id;
            chapters = (int)taf->n_track_page_nums;
            num_bytes = (long long)taf->num_bytes;
            stream = PB_IS_STREAM_LENGTH(taf->num_bytes);
            toniebox_audio_file_header__free_unpacked(taf, NULL);
        }
    }
    bool complete = size >= 0 && num_bytes >= 0 && size == num_bytes + TONIEFILE_FRAME_SIZE;
    variant(p, sizeof(p), file, ".tmp");
    long tmp = file_size(p);
    variant(p, sizeof(p), file, ".old");
    bool old = file_size(p) >= 0;
    variant(p, sizeof(p), file, ".bad");
    bool bad = file_size(p) >= 0;
    bool own = pb_file_is_own(file);
    free(file);

    const char *state = complete ? (old ? "ok_old" : "ok") : tmp >= 0 || size >= 0 ? "partial" : bad ? "bad" : old ? "old" : "none";
    char name[ALIAS_LEN * 2] = "", tcn[ALIAS_LEN * 2] = "";
    if (alias)
    {
        json_escape(name, sizeof(name), alias);
    }
    if (tc_name)
    {
        json_escape(tcn, sizeof(tcn), tc_name);
    }
    snprintf(out, len,
             "{\"uid\":\"%016llX\",\"alias\":\"%s\",\"tc_name\":\"%s\",\"state\":\"%s\",\"size\":%ld,\"tmp\":%ld,\"audio_id\":%lu,\"chapters\":%d,"
             "\"own\":%s,\"bad\":%s,\"stream\":%s}",
             (unsigned long long)uid, name, tcn, state, size, tmp, (unsigned long)audio_id, chapters, own ? "true" : "false",
             bad ? "true" : "false", stream ? "true" : "false");
}

static esp_err_t list_handler(httpd_req_t *req)
{
    touch();
    uint64_t *uids = malloc(sizeof(uint64_t) * LIST_MAX);
    if (!uids)
    {
        return send_msg(req, false, L("Out of memory", "Kein Speicher frei"), NULL);
    }
    int n = collect_uids(uids, LIST_MAX);
    tonie_name_t *al = calloc(TONIE_NAMES_MAX, sizeof(tonie_name_t));
    int an = al ? tonie_names_load(TONIE_ALIAS_FILE, al, TONIE_NAMES_MAX) : 0;
    tonie_name_t *tn = calloc(TONIE_NAMES_MAX, sizeof(tonie_name_t));
    int tnn = tn ? tonie_names_load(TONIE_TCNAME_FILE, tn, TONIE_NAMES_MAX) : 0;
    httpd_resp_set_type(req, "application/json");
    char buf[720];
    uint64_t total = 0, free_b = 0;
    esp_vfs_fat_info("/sdcard", &total, &free_b);
    snprintf(buf, sizeof(buf), "{\"total_mb\":%llu,\"free_mb\":%llu,\"tonies\":[", (unsigned long long)(total >> 20),
             (unsigned long long)(free_b >> 20));
    httpd_resp_send_chunk(req, buf, HTTPD_RESP_USE_STRLEN);
    for (int i = 0; i < n; i++)
    {
        if (i)
        {
            httpd_resp_send_chunk(req, ",", 1);
        }
        entry_json(buf, sizeof(buf), uids[i], tonie_names_find(al, an, uids[i]), tonie_names_find(tn, tnn, uids[i]));
        httpd_resp_send_chunk(req, buf, HTTPD_RESP_USE_STRLEN);
    }
    free(uids);
    httpd_resp_send_chunk(req, "],\"seen\":[", HTTPD_RESP_USE_STRLEN);
    tonie_seen_t seen[TONIE_SEEN_MAX];
    int s = tonie_seen_get(seen);
    for (int i = 0; i < s; i++)
    {
        char name[ALIAS_LEN * 2] = "";
        const char *alias = tonie_names_find(al, an, seen[i].uid);
        if (!alias)
        {
            alias = tonie_names_find(tn, tnn, seen[i].uid);
        }
        if (alias)
        {
            json_escape(name, sizeof(name), alias);
        }
        snprintf(buf, sizeof(buf), "%s{\"uid\":\"%016llX\",\"alias\":\"%s\",\"time\":%lu}", i ? "," : "",
                 (unsigned long long)seen[i].uid, name, (unsigned long)seen[i].time);
        httpd_resp_send_chunk(req, buf, HTTPD_RESP_USE_STRLEN);
    }
    free(al);
    free(tn);
    httpd_resp_send_chunk(req, "]}", HTTPD_RESP_USE_STRLEN);
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* -------------------------------------------------------------- delete */

/* all variants of a tonie file; keep_own (upload): not .own and .upl */
static void remove_all(const char *file, bool keep_own)
{
    static const char *suffix[] = {"", ".tmp", ".old", ".bad", ".upl", ".own"};
    char p[72];
    for (int i = 0; i < 6; i++)
    {
        /* upload: keep the marker and the new file itself */
        if (keep_own && (!strcmp(suffix[i], ".own") || !strcmp(suffix[i], ".upl")))
        {
            continue;
        }
        variant(p, sizeof(p), file, suffix[i]);
        unlink(p);
    }
}

static esp_err_t delete_handler(httpd_req_t *req)
{
    touch();
    uint64_t uid;
    if (!query_uid(req, &uid))
    {
        return send_msg(req, false, L("Invalid UID", "Ungültige UID"), NULL);
    }
    char *file = pb_build_filename(uid);
    if (!file)
    {
        return send_msg(req, false, L("Out of memory", "Kein Speicher frei"), NULL);
    }
    remove_all(file, false);
    free(file);
    ESP_LOGI(TAG, "%016llX deleted", (unsigned long long)uid);
    return send_msg(req, true, NULL, NULL);
}

/* ---------------------------------------------------------- protection */

static esp_err_t own_handler(httpd_req_t *req)
{
    touch();
    uint64_t uid;
    char query[64] = "", on[4] = "";
    httpd_req_get_url_query_str(req, query, sizeof(query));
    httpd_query_key_value(query, "on", on, sizeof(on));
    if (!query_uid(req, &uid))
    {
        return send_msg(req, false, L("Invalid UID", "Ungültige UID"), NULL);
    }
    char *file = pb_build_filename(uid);
    if (!file)
    {
        return send_msg(req, false, L("Out of memory", "Kein Speicher frei"), NULL);
    }
    char p[72];
    variant(p, sizeof(p), file, ".own");
    bool ok;
    if (!strcmp(on, "1"))
    {
        FILE *f = file_size(file) >= 0 ? fopen(p, "w") : NULL;
        ok = f != NULL;
        if (f)
        {
            fputs("uploaded or protected on the TeddyBox setup page\n", f);
            fclose(f);
        }
    }
    else
    {
        unlink(p);
        ok = true;
    }
    free(file);
    return send_msg(req, ok, ok ? NULL : L("No file for this figure", "Keine Datei für diese Figur"), NULL);
}

/* -------------------------------------------------------------- upload */

/* checks the 4 KB TAF header; NULL if fine */
static const char *check_header(const uint8_t *buf, size_t total, uint8_t sha1[20], uint32_t *audio_id, int *chapters)
{
    uint32_t len = (uint32_t)buf[0] << 24 | buf[1] << 16 | buf[2] << 8 | buf[3];
    if (len == 0 || len > TONIEFILE_FRAME_SIZE - 4)
    {
        return L("Not a TAF file (header)", "Keine TAF-Datei (Header)");
    }
    TonieboxAudioFileHeader *taf = toniebox_audio_file_header__unpack(NULL, len, buf + 4);
    if (!taf)
    {
        return L("Not a TAF file (header unreadable)", "Keine TAF-Datei (Header nicht lesbar)");
    }
    const char *err = NULL;
    if (PB_IS_STREAM_LENGTH(taf->num_bytes))
    {
        err = L("Stream files cannot be uploaded", "Stream-Dateien können nicht hochgeladen werden");
    }
    else if (taf->num_bytes + TONIEFILE_FRAME_SIZE != total)
    {
        err = L("File length does not match the header (incomplete?)", "Dateilänge passt nicht zum Header (unvollständig?)");
    }
    else if (taf->sha1_hash.len != 20)
    {
        err = L("Header without SHA-1", "Header ohne SHA-1");
    }
    else
    {
        memcpy(sha1, taf->sha1_hash.data, 20);
        *audio_id = taf->audio_id;
        *chapters = (int)taf->n_track_page_nums;
    }
    toniebox_audio_file_header__free_unpacked(taf, NULL);
    return err;
}

static esp_err_t upload_handler(httpd_req_t *req)
{
    touch();
    uint64_t uid;
    if (!query_uid(req, &uid))
    {
        return send_msg(req, false, L("Invalid UID", "Ungültige UID"), NULL);
    }
    size_t total = req->content_len;
    if (total < TONIEFILE_FRAME_SIZE * 2)
    {
        return send_msg(req, false, L("File too small", "Datei zu klein"), NULL);
    }
    uint64_t sd_total = 0, sd_free = 0;
    esp_vfs_fat_info("/sdcard", &sd_total, &sd_free);
    if (sd_free < (uint64_t)total + 64 * 1024)
    {
        return send_msg(req, false, L("Not enough space on the SD card", "Nicht genug Platz auf der SD-Karte"), NULL);
    }

    char *file = pb_build_filename(uid);
    if (!file)
    {
        return send_msg(req, false, L("Out of memory", "Kein Speicher frei"), NULL);
    }
    char dir[32], upl[72];
    snprintf(dir, sizeof(dir), "%.24s", file); /* /sdcard/CONTENT/XXXXXXXX */
    mkdir(CONTENT_DIR, 0777);
    mkdir(dir, 0777);
    variant(upl, sizeof(upl), file, ".upl");

    uint8_t *buf = malloc(UPLOAD_BUF);
    FILE *f = buf ? fopen(upl, "wb") : NULL;
    const char *err = !buf ? L("Out of memory", "Kein Speicher frei") : !f ? L("Cannot create the file", "Datei kann nicht angelegt werden") : NULL;
    uint8_t sha1[20], digest[20];
    uint32_t audio_id = 0;
    int chapters = 0;
    mbedtls_sha1_context ctx;
    mbedtls_sha1_init(&ctx);
    mbedtls_sha1_starts(&ctx);
    size_t got = 0;
    int timeouts = 0;
    int64_t t0 = esp_timer_get_time();

    while (!err && got < total)
    {
        /* the first block is exactly the 4 KB header */
        size_t want = got == 0 ? TONIEFILE_FRAME_SIZE : (total - got < UPLOAD_BUF ? total - got : UPLOAD_BUF);
        size_t fill = 0;
        while (fill < want && !err)
        {
            int r = httpd_req_recv(req, (char *)buf + fill, want - fill);
            if (r == HTTPD_SOCK_ERR_TIMEOUT)
            {
                if (++timeouts > UPLOAD_TIMEOUTS_MAX)
                {
                    err = L("Timeout", "Zeitüberschreitung");
                }
                continue;
            }
            if (r <= 0)
            {
                err = L("Connection lost", "Verbindung abgebrochen");
                break;
            }
            timeouts = 0;
            fill += r;
        }
        if (err)
        {
            break;
        }
        touch();
        if (got == 0)
        {
            err = check_header(buf, total, sha1, &audio_id, &chapters);
        }
        else
        {
            mbedtls_sha1_update(&ctx, buf, fill);
        }
        if (!err && fwrite(buf, 1, fill, f) != fill)
        {
            err = L("Write error on the SD card", "Schreibfehler auf der SD-Karte");
        }
        got += fill;
    }
    mbedtls_sha1_finish(&ctx, digest);
    mbedtls_sha1_free(&ctx);
    if (f && fclose(f) != 0 && !err)
    {
        err = L("Write error on the SD card", "Schreibfehler auf der SD-Karte");
    }
    free(buf);
    if (!err && memcmp(digest, sha1, 20))
    {
        err = L("SHA-1 does not match, file damaged", "SHA-1 stimmt nicht, Datei beschädigt");
    }

    if (err)
    {
        ESP_LOGE(TAG, "Upload %016llX failed: %s", (unsigned long long)uid, err);
        unlink(upl);
        /* drain the rest so the browser gets the answer */
        char tmp[256];
        while (got < total)
        {
            int r = httpd_req_recv(req, tmp, sizeof(tmp));
            if (r <= 0)
            {
                break;
            }
            got += r;
        }
        free(file);
        return send_msg(req, false, err, NULL);
    }

    /* replace whatever was there, mark as own */
    remove_all(file, true);
    char own[72];
    variant(own, sizeof(own), file, ".own");
    bool ok = rename(upl, file) == 0;
    FILE *o = ok ? fopen(own, "w") : NULL;
    if (o)
    {
        fputs("uploaded on the TeddyBox setup page\n", o);
        fclose(o);
    }
    else if (ok)
    {
        ESP_LOGW(TAG, "Not marked as own file, an update may replace it");
    }
    free(file);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    ESP_LOGI(TAG, "Upload %016llX: %u bytes, audio id %08lX, %d chapters, %d.%d s", (unsigned long long)uid,
             (unsigned)total, (unsigned long)audio_id, chapters, ms / 1000, ms % 1000 / 100);
    char extra[96];
    snprintf(extra, sizeof(extra), "\"audio_id\":%lu,\"chapters\":%d,\"seconds\":%d", (unsigned long)audio_id, chapters,
             ms / 1000);
    return send_msg(req, ok, ok ? NULL : L("Renaming failed", "Umbenennen fehlgeschlagen"), extra);
}

/* TAF conversion in the browser: the worker and libopus from flash (gzip).
   The page asks for them with ?v=<firmware version>: cached for long. */
extern const uint8_t taf_worker_js_start[] asm("_binary_taf_worker_js_gz_start");
extern const uint8_t taf_worker_js_end[] asm("_binary_taf_worker_js_gz_end");
extern const uint8_t opusenc_js_gz_start[] asm("_binary_opusenc_js_gz_start");
extern const uint8_t opusenc_js_gz_end[] asm("_binary_opusenc_js_gz_end");

static esp_err_t send_static(httpd_req_t *req, const uint8_t *data, size_t len)
{
    touch();
    httpd_resp_set_type(req, "text/javascript");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=31536000, immutable");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    /* in pieces: the send buffer of the server is small */
    for (size_t o = 0; o < len; o += 8192)
    {
        size_t n = len - o < 8192 ? len - o : 8192;
        if (httpd_resp_send_chunk(req, (const char *)data + o, n) != ESP_OK)
        {
            httpd_resp_send_chunk(req, NULL, 0);
            return ESP_FAIL;
        }
        touch();
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t worker_handler(httpd_req_t *req)
{
    return send_static(req, taf_worker_js_start, taf_worker_js_end - taf_worker_js_start);
}

static esp_err_t opusenc_handler(httpd_req_t *req)
{
    return send_static(req, opusenc_js_gz_start, opusenc_js_gz_end - opusenc_js_gz_start);
}

esp_err_t tonies_portal_register(httpd_handle_t server, void (*touch_fn)(void))
{
    esp_log_level_set(TAG, ESP_LOG_INFO);
    touch_cb = touch_fn;
    const httpd_uri_t uris[] = {
        {.uri = "/api/tonies", .method = HTTP_GET, .handler = list_handler},
        {.uri = "/api/tonie/upload", .method = HTTP_POST, .handler = upload_handler},
        {.uri = "/api/tonie/delete", .method = HTTP_POST, .handler = delete_handler},
        {.uri = "/api/tonie/own", .method = HTTP_POST, .handler = own_handler},
        {.uri = "/api/tonie/alias", .method = HTTP_POST, .handler = alias_handler},
        {.uri = "/taf_worker.js", .method = HTTP_GET, .handler = worker_handler},
        {.uri = "/opusenc.js", .method = HTTP_GET, .handler = opusenc_handler},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++)
    {
        esp_err_t e = portal_register(server, &uris[i]);
        if (e != ESP_OK)
        {
            return e;
        }
    }
    return ESP_OK;
}
