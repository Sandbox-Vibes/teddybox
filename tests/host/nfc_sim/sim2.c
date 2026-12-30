/* Several tags on the reader at once (#82): nfc.c against simulated tags on a
   virtual clock. When more than one tag answers an exchange the answers
   collide: the reader gets an Rx error but "heard" something.
   "./sim2 N" runs scenario N and checks the starts. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <setjmp.h>
#include "trf7962a.h"
#include "freertos/FreeRTOS.h"

#define TONIE_PASS 0x7FFD6E5B
int sim_verbose = 0;
static double now_ms = 0, end_ms;
static bool field = false, heard = false;
static jmp_buf sim_end;
double sim_now(void) { return now_ms / 1000.0; }

typedef struct
{
    uint64_t uid;
    bool plain; /* no privacy mode, no NXP commands (answers them with an error) */
    double from, to;
    bool powered, unlocked;
} tag_t;
static tag_t tags[4];
static int n_tags;
static uint8_t rnd[2];

static bool present(tag_t *t) { return now_ms >= t->from && now_ms < t->to; }
static void tags_update(void)
{
    for (int i = 0; i < n_tags; i++)
    {
        tag_t *t = &tags[i];
        if (!present(t) || !field) { t->powered = false; t->unlocked = false; } /* no energy: privacy mode again */
        else t->powered = true;
    }
}
static void advance(double ms)
{
    now_ms += ms;
    if (now_ms >= end_ms) longjmp(sim_end, 1);
}
void vTaskDelay(TickType_t ms) { tags_update(); advance(ms); tags_update(); }
void trf7962a_field(trf7962a_t c, bool on) { field = on; tags_update(); }
bool trf7962a_heard(trf7962a_t c) { return heard; }
esp_err_t trf7962a_reset(trf7962a_t c) { field = false; tags_update(); advance(2); return ESP_OK; }

/* the answer of one tag; returns its length, 0 = silent */
static int answer(tag_t *t, uint8_t *tx, uint8_t txl, uint8_t *rx)
{
    if (!t->powered) return 0;
    if (t->plain)
    {
        t->unlocked = true;
        if (tx[1] == 0xB2 || tx[1] == 0xB3) { rx[0] = 1; rx[1] = 1; rx[2] = rx[3] = 0; return 4; }
    }
    switch (tx[1])
    {
    case 0xB2: rnd[0] = (uint8_t)now_ms; rnd[1] = (uint8_t)(now_ms / 7); rx[0] = 0; rx[1] = rnd[0]; rx[2] = rnd[1]; rx[3] = rx[4] = 0; return 5;
    case 0xB3: { uint32_t p = (tx[4] ^ rnd[0]) | (tx[5] ^ rnd[1]) << 8 | (tx[6] ^ rnd[0]) << 16 | (uint32_t)(tx[7] ^ rnd[1]) << 24;
                 if (p != TONIE_PASS) return 0; t->unlocked = true; rx[0] = 0; rx[1] = rx[2] = 0; return 3; }
    case 0x01: if (!t->unlocked) return 0;
        rx[0] = 0; rx[1] = 0; for (int i = 0; i < 8; i++) rx[2 + i] = t->uid >> (8 * i); rx[10] = rx[11] = 0; return 12;
    case 0x20: if (!t->unlocked) return 0;
        rx[0] = 0; for (int i = 0; i < 4; i++) rx[1 + i] = (uint8_t)(t->uid >> (8 * i)) ^ (uint8_t)(0x11 * (4 * tx[2] + i)); rx[5] = rx[6] = 0xCC; return 7;
    }
    return 0;
}
esp_err_t trf7962a_xmit(trf7962a_t c, uint8_t *tx, uint8_t txl, uint8_t *rx, uint8_t *rxl)
{
    advance(4); tags_update();
    uint8_t buf[16];
    int answered = 0, len = 0;
    for (int i = 0; i < n_tags; i++)
    {
        int n = answer(&tags[i], tx, txl, buf);
        if (n) { answered++; len = n; memcpy(rx, buf, n); }
    }
    /* B3 SET PASSWORD to two tonies: both accept, but their answers collide too */
    heard = answered > 0;
    if (answered != 1) { *rxl = 0; return ESP_FAIL; }
    *rxl = len;
    return ESP_OK;
}
trf7962a_t audio_board_get_trf(void) { return (trf7962a_t)1; }

static int n_play, n_stop; static uint64_t played[8]; static double play_at[8], stop_at[8];
void pb_play_content(uint64_t uid) { if (n_play < 8) { played[n_play] = uid; play_at[n_play] = now_ms; } n_play++; if (sim_verbose) printf("%8.3fs  >> play %016llX\n", sim_now(), (unsigned long long)uid); }
void pb_play_content_token(uint64_t uid, const uint8_t *tok) {}
void pb_figure_gone(void) { if (n_stop < 8) stop_at[n_stop] = now_ms; n_stop++; if (sim_verbose) printf("%8.3fs  >> stop\n", sim_now()); }

#define A 0xE004035000112233ULL
#define B 0xE004035044556677ULL
#define C 0xE0040350AABBCCDDULL /* a tag of another maker, e.g. lying next to the box */

void nfc_mainthread(void *arg);
int main(int argc, char **argv)
{
    int sc = argc > 1 ? atoi(argv[1]) : 1;
    sim_verbose = argc > 2;
    const char *name = "";
    int want_play = 0; uint64_t want[4] = {0};
    double latest_stop = 0; /* the first stop must not come before (s) */
    switch (sc)
    {
    case 1: /* a second tonie put next to the playing one, A taken off later, B stays: B must not start */
        name = "second tonie next to it, first taken off";
        tags[0] = (tag_t){A, false, 2000, 30000}; tags[1] = (tag_t){B, false, 10000, 60000}; n_tags = 2;
        want_play = 1; want[0] = A; latest_stop = 30; break;
    case 2: /* like 1, then B taken off and put back: now B starts */
        name = "...then the second taken off and put back";
        tags[0] = (tag_t){A, false, 2000, 30000}; tags[1] = (tag_t){B, false, 10000, 40000};
        tags[2] = (tag_t){B, false, 41000, 60000}; n_tags = 3;
        want_play = 2; want[0] = A; want[1] = B; latest_stop = 30; break;
    case 3: /* a tag of another maker (no privacy mode, more range) put next to the box while A plays */
        name = "foreign tag next to the box";
        tags[0] = (tag_t){A, false, 2000, 30000}; tags[1] = (tag_t){C, true, 10000, 60000}; n_tags = 2;
        want_play = 1; want[0] = A; latest_stop = 30; break;
    case 4: /* quick swap, never there together: B starts right away */
        name = "quick swap";
        tags[0] = (tag_t){A, false, 2000, 20000}; tags[1] = (tag_t){B, false, 20300, 60000}; n_tags = 2;
        want_play = 2; want[0] = A; want[1] = B; latest_stop = 20; break;
    case 5: /* two tonies put on at once while nothing plays: nothing starts until one is taken off */
        name = "two put on at once";
        tags[0] = (tag_t){A, false, 2000, 20000}; tags[1] = (tag_t){B, false, 2000, 60000}; n_tags = 2;
        want_play = 1; want[0] = B; latest_stop = 0; break;
    default: return 2;
    }
    end_ms = 60000;
    if (!setjmp(sim_end)) nfc_mainthread((void *)1);
    int ok = n_play == want_play;
    for (int i = 0; ok && i < want_play; i++) ok = played[i] == want[i];
    /* playback of A must not stop while A is still there */
    double first_stop = -1;
    for (int i = 0; i < n_stop && i < 8; i++) if (stop_at[i] > 100) { first_stop = stop_at[i] / 1000; break; }
    if (latest_stop > 0 && first_stop >= 0 && first_stop < latest_stop) ok = 0;
    printf("  %s %-44s starts %d (want %d), first stop %.2f s\n", ok ? "ok  " : "FAIL", name, n_play, want_play, first_stop);
    for (int i = 0; i < n_play && i < 8; i++) printf("         start %016llX at %.2f s\n", (unsigned long long)played[i], play_at[i] / 1000);
    return ok ? 0 : 1;
}
