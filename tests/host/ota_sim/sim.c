/* Firmware updates and power failures: ota.c and bootsel.c with ESP-IDF's
   own esp_ota_ops.c and the bootloader's own choice of the slot (cut out of
   bootloader_utility.c), on a flash in memory. The power goes away in the
   middle of any erased sector or written page, also in the bootloader.
   Updates are good, damaged, too short, cut off by the browser, or crash at
   their first start; the box also changes to the original firmware and back.
   After every power failure the box has to start a complete firmware, the
   original one is never touched, and a version that never worked is never
   started a second time.
     ./sim [seed] [starts] [-v]      random story
     ./sim -all [n]                  every (n-th) point of one update */
#include <stdarg.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "bootsel.h"
#include "esp_app_format.h"
#include "esp_flash_partitions.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "ota.h"
#include "settings.h"
#include <zlib.h>
#include "bootloader.h"

#define SEC 4096
#define PAGE 256
#define FLASH 0x800000
#define SLOTS 3
#define MAX_IMG (12 * SEC)
enum { R_CUT = 70, R_RESTART, R_BUG };

static struct
{
    uint8_t flash[FLASH];
    long ops, cut_at; /* erased sectors and written pages; the power goes away in this one */
    int installed;    /* version last reported as installed */
    int confirmed;    /* last version that worked */
    bool want_original; /* the last choice was the original firmware */
    bool chosen;        /* ... without a power failure while choosing */
    bool in_original;   /* it runs until the box is changed back from a computer */
    uint8_t tried[4096]; /* starts of a version that crashes */
    uint8_t cut;
    int updates, refused, rollbacks, versions;
} *box;
static uint8_t original[SLOTS][MAX_IMG];
static bool verbose;
static unsigned seed;
static uint64_t rnd_s;
static unsigned rnd(unsigned n)
{
    rnd_s = rnd_s * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)(rnd_s >> 33) % n;
}
void sim_log(char l, const char *tag, const char *fmt, ...)
{
    if (!verbose)
    {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    printf("%c %6ld %s: ", l, box->ops, tag);
    vprintf(fmt, ap);
    puts("");
    va_end(ap);
}
#define NOTE(...) sim_log('*', "SIM", __VA_ARGS__)
#define BUG(...) (printf("BUG seed %u, flash access %ld: ", seed, box->ops), printf(__VA_ARGS__), puts(""), fflush(stdout), _exit(R_BUG))

/* --- flash */
static bool power_fails(void)
{
    return ++box->ops == box->cut_at;
}
static void off(void)
{
    NOTE("power failure");
    box->cut_at = 0;
    box->cut = 1;
    fflush(stdout);
    _exit(R_CUT);
}
static void erase(uint32_t a)
{
    if (power_fails())
    {
        /* some pages are erased, some still there */
        for (int i = 0, how = rnd(4); i < SEC / PAGE; i++)
        {
            if (how == 1 || (how > 1 && rnd(2)))
            {
                memset(box->flash + a + i * PAGE, 0xFF, PAGE);
            }
        }
        off();
    }
    memset(box->flash + a, 0xFF, SEC);
}
static void program(uint32_t a, const uint8_t *src, size_t len)
{
    while (len)
    {
        size_t n = PAGE - a % PAGE;
        n = n < len ? n : len;
        bool cut = power_fails();
        for (size_t i = 0, m = cut ? rnd(n + 1) : n; i < m; i++)
        {
            box->flash[a + i] &= src[i];
        }
        if (cut)
        {
            off();
        }
        a += n, src += n, len -= n;
    }
}
static const esp_partition_t parts[] = {
    {.type = ESP_PARTITION_TYPE_DATA, .subtype = 0, .address = 0x16f000, .size = 0x2000, .erase_size = SEC, .label = "otadata"},
    {.type = ESP_PARTITION_TYPE_APP, .subtype = 0x10, .address = 0x180000, .size = 0x220000, .erase_size = SEC, .label = "ota_0"},
    {.type = ESP_PARTITION_TYPE_APP, .subtype = 0x11, .address = 0x3a0000, .size = 0x220000, .erase_size = SEC, .label = "ota_1"},
    {.type = ESP_PARTITION_TYPE_APP, .subtype = 0x12, .address = 0x5c0000, .size = 0x220000, .erase_size = SEC, .label = "ota_2"},
};
#define PART(i) (&parts[1 + (i)])
const esp_partition_t *esp_partition_find_first(esp_partition_type_t t, esp_partition_subtype_t s, const char *label)
{
    for (int i = 0; i < 4; i++)
    {
        if (parts[i].type == t && (s == ESP_PARTITION_SUBTYPE_ANY || parts[i].subtype == s))
        {
            return &parts[i];
        }
    }
    return NULL;
}
esp_partition_iterator_t esp_partition_find(esp_partition_type_t t, esp_partition_subtype_t s, const char *l) { return esp_partition_find_first(t, s, l); }
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t i) { return i < &parts[3] ? i + 1 : NULL; }
static void inside(const esp_partition_t *p, size_t off, size_t len)
{
    if (off > p->size || len > p->size - off)
    {
        BUG("%s: %zu bytes at %zu are outside", p->label, len, off);
    }
}
esp_err_t esp_partition_read(const esp_partition_t *p, size_t o, void *dst, size_t len)
{
    inside(p, o, len);
    memcpy(dst, box->flash + p->address + o, len);
    return ESP_OK;
}
static int running = -1;
esp_err_t esp_partition_write(const esp_partition_t *p, size_t o, const void *src, size_t len)
{
    inside(p, o, len);
    if (running >= 0 && p == PART(running))
    {
        BUG("writes into the running firmware");
    }
    program(p->address + o, src, len);
    return ESP_OK;
}
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t o, size_t len)
{
    inside(p, o, len);
    if (o % SEC || len % SEC || (running >= 0 && p == PART(running)))
    {
        BUG("erases %zu bytes at %zu of %s", len, o, p->label);
    }
    for (; len; o += SEC, len -= SEC)
    {
        erase(p->address + o);
    }
    return ESP_OK;
}
esp_err_t esp_partition_mmap(const esp_partition_t *p, size_t o, size_t len, int m, const void **out, esp_partition_mmap_handle_t *h)
{
    inside(p, o, len);
    (void)m, *h = 0;
    *out = box->flash + p->address + o;
    return ESP_OK;
}
esp_err_t esp_partition_copy(const esp_partition_t *d, uint32_t a, const esp_partition_t *s, uint32_t b, size_t n)
{
    (void)d, (void)a, (void)s, (void)b, (void)n;
    BUG("not used by the box");
}
const settings_t *settings_get(void)
{
    static const settings_t s;
    return &s;
}
/* only for updates of the bootloader and the partition table */
void esp_image_bootloader_offset_set(const uint32_t o) { (void)o; }
esp_err_t esp_partition_table_verify(const esp_partition_info_t *t, bool log, int *n)
{
    (void)t, (void)log, (void)n;
    return ESP_FAIL;
}
size_t spi_flash_cache2phys(const void *p)
{
    (void)p;
    return PART(running)->address + 0x20;
}
static bool choosing;
void esp_restart(void)
{
    box->chosen = box->chosen || choosing;
    fflush(stdout);
    _exit(R_RESTART);
}

/* --- images: header, one segment with the app description, checksum, SHA-256 */
typedef struct { uint32_t version, len; bool crashes; } about_t;
#define DESC_AT (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t))
#define ABOUT_AT (DESC_AT + sizeof(esp_app_desc_t))
/* only has to notice changes */
static void sim_sha256(const uint8_t *b, size_t n, uint8_t out[32])
{
    for (uint32_t i = 0; i < 8; i++)
    {
        uint32_t c = crc32(i * 0x01010101u, b, n);
        memcpy(out + 4 * i, &c, 4);
    }
}
static size_t make_image(uint8_t *b, const char *project, uint32_t version, bool crashes)
{
    size_t data = 2000 + rnd(MAX_IMG - 2200);
    data &= ~3u;
    esp_image_header_t h = {.magic = ESP_IMAGE_HEADER_MAGIC, .segment_count = 1, .chip_id = ESP_CHIP_ID_ESP32S3, .hash_appended = 1};
    esp_image_segment_header_t s = {.data_len = data};
    esp_app_desc_t d = {.magic_word = ESP_APP_DESC_MAGIC_WORD};
    snprintf(d.project_name, sizeof(d.project_name), "%s", project);
    snprintf(d.version, sizeof(d.version), "v%u", version);
    memcpy(b, &h, sizeof(h));
    memcpy(b + sizeof(h), &s, sizeof(s));
    for (size_t i = 0; i < data; i++)
    {
        b[DESC_AT + i] = version * 7 + i * 13 + (i >> 8);
    }
    memcpy(b + DESC_AT, &d, sizeof(d));
    size_t n = DESC_AT + data;
    uint8_t sum = 0xEF;
    about_t a = {.version = version, .len = (n + 16) / 16 * 16 + 32, .crashes = crashes};
    memcpy(b + ABOUT_AT, &a, sizeof(a));
    for (size_t i = 0; i < data; i++)
    {
        sum ^= b[DESC_AT + i];
    }
    while (n % 16 != 15)
    {
        b[n++] = 0;
    }
    b[n++] = sum;
    sim_sha256(b, n, b + n);
    return n + 32;
}
/* what ESP-IDF's check does with such an image (the real one: tests/qemu) */
static bool image_ok(uint32_t at, uint32_t size)
{
    const uint8_t *b = box->flash + at;
    esp_image_header_t h;
    esp_image_segment_header_t s;
    memcpy(&h, b, sizeof(h));
    memcpy(&s, b + sizeof(h), sizeof(s));
    if (h.magic != ESP_IMAGE_HEADER_MAGIC || h.segment_count != 1 || h.chip_id != ESP_CHIP_ID_ESP32S3 || s.data_len > size - 200)
    {
        return false;
    }
    size_t n = DESC_AT + s.data_len;
    uint8_t sum = 0xEF, hash[32];
    for (size_t i = DESC_AT; i < n; i++)
    {
        sum ^= b[i];
    }
    n = n / 16 * 16 + 15;
    if (b[n++] != sum)
    {
        return false;
    }
    sim_sha256(b, n, hash);
    return !memcmp(hash, b + n, 32);
}
esp_err_t esp_image_verify(esp_image_load_mode_t mode, const esp_partition_pos_t *p, esp_image_metadata_t *data)
{
    (void)mode, (void)data;
    return image_ok(p->offset, p->size) ? ESP_OK : ESP_FAIL;
}

/* --- bootloader: bootloader_utility.c on this flash */
esp_err_t bootloader_flash_erase_sector(size_t s) { erase(s * SEC); return ESP_OK; }
esp_err_t bootloader_flash_write(size_t a, void *src, size_t n, bool enc) { (void)enc; program(a, src, n); return ESP_OK; }
const void *bootloader_mmap(uint32_t a, uint32_t n) { (void)n; return box->flash + a; }
static int bootloader(void)
{
    running = -1;
    bootloader_state_t bs = {.ota_info = {parts[0].address, parts[0].size}, .app_count = SLOTS};
    for (int i = 0; i < SLOTS; i++)
    {
        bs.ota[i] = (esp_partition_pos_t){PART(i)->address, PART(i)->size};
    }
    return bootloader_choose(&bs);
}

/* --- a start */
static about_t about(int slot)
{
    about_t a;
    memcpy(&a, box->flash + PART(slot)->address + ABOUT_AT, sizeof(a));
    return a;
}
static bool is_original(int slot)
{
    return !memcmp(box->flash + PART(slot)->address + DESC_AT + offsetof(esp_app_desc_t, project_name), "toniebox-esp32-", 15);
}
static bool keep_pd;
static void originals_untouched(void)
{
    for (int i = 0; i < SLOTS; i++)
    {
        const char *p = (char *)original[i] + DESC_AT + offsetof(esp_app_desc_t, project_name);
        if (!strncmp(p, "toniebox-esp32-eu", 17) || (keep_pd && !strncmp(p, "toniebox-esp32-pd", 17)))
        {
            if (memcmp(box->flash + PART(i)->address, original[i], MAX_IMG))
            {
                BUG("the original firmware in ota_%d was changed", i);
            }
        }
    }
}
/* tools/make_otadata.py */
static void select_by_installer(int slot)
{
    esp_ota_select_entry_t e[2];
    uint32_t seq[2];
    for (int i = 0; i < 2; i++)
    {
        memcpy(&e[i], box->flash + parts[0].address + i * SEC, sizeof(e[i]));
        seq[i] = e[i].ota_seq != UINT32_MAX && e[i].crc == bootloader_common_ota_select_crc(&e[i]) ? e[i].ota_seq : 0;
    }
    int old = seq[1] < seq[0];
    esp_ota_select_entry_t n;
    memset(&n, 0xFF, sizeof(n));
    n.ota_seq = seq[!old] + 1;
    while ((n.ota_seq - 1) % SLOTS != (uint32_t)slot)
    {
        n.ota_seq++;
    }
    n.ota_state = ESP_OTA_IMG_VALID;
    n.crc = bootloader_common_ota_select_crc(&n);
    memset(box->flash + parts[0].address + old * SEC, 0xFF, SEC);
    memcpy(box->flash + parts[0].address + old * SEC, &n, sizeof(n));
}
/* as firmware_handler() and fw_fetch.c */
static void update(int kind)
{
    static uint8_t img[MAX_IMG + SEC];
    static const char *const kinds[] = {"good", "crashes", "damaged", "too short", "cut off", "original", "junk behind"};
    int v = ++box->versions;
    size_t len = make_image(img, kind == 5 ? "toniebox-esp32-eu" : "teddybox", v, kind == 1);
    if (kind == 2)
    {
        img[ABOUT_AT + 100 + rnd(len - ABOUT_AT - 100)] ^= 1 << rnd(8);
    }
    if (kind == 3)
    {
        len -= 1 + rnd(len - ABOUT_AT - 100);
    }
    if (kind == 6)
    {
        memset(img + len, 0x55, 100);
        len += 100;
    }
    size_t stop = kind == 4 ? rnd(len) : len;
    NOTE("update to version %d, %s, %zu bytes", v, kinds[kind], len);
    const char *err = NULL;
    ota_session_t ota;
    bool begun = false, pd = false;
    for (size_t got = 0; got < stop && !err; got += SEC)
    {
        size_t n = stop - got < SEC ? stop - got : SEC;
        if (kind == 4 && n < SEC)
        {
            break;
        }
        if (!begun)
        {
            esp_app_desc_t d;
            err = ota_check_header(img, n, len, &d);
            err = err ? err : ota_session_begin(&ota, len, !keep_pd, &pd);
            begun = !err;
        }
        err = err ? err : ota_session_write(&ota, img + got, n);
        ota_session_t other;
        bool other_pd;
        if (begun && !rnd(8) && !ota_session_begin(&other, len, true, &other_pd))
        {
            BUG("two updates at once"); /* browser and online update */
        }
    }
    if (!err && kind == 4)
    {
        err = "cut off";
    }
    if (!err)
    {
        /* complete on the flash: from here on it may start */
        box->installed = kind < 2 || kind == 6 ? v : box->installed;
        err = ota_session_finish(&ota);
    }
    else if (begun)
    {
        ota_session_abort(&ota);
    }
    NOTE("%s", err ? err : "installed");
    bool good = kind < 2 || kind == 6;
    if (!pd && good != !err)
    {
        BUG("update '%s': %s", kinds[kind], err ? err : "accepted");
    }
    if (err)
    {
        box->refused++;
        return;
    }
    box->updates++;
    box->want_original = false;
    esp_restart();
}
static void start(int forced)
{
    box->cut = 0;
    originals_untouched();
    int slot = bootloader();
    if (slot < 0)
    {
        BUG("the box does not start any more");
    }
    running = slot;
    if (is_original(slot))
    {
        NOTE("original firmware in ota_%d", slot);
        if (!box->want_original)
        {
            BUG("the original firmware starts without being chosen");
        }
        box->in_original = box->chosen;
        if (rnd(2))
        {
            esp_restart(); /* switched off and on: it stays */
        }
        /* and back, from a computer */
        for (int i = 0; i < SLOTS; i++)
        {
            if (!is_original(i) && image_ok(PART(i)->address, PART(i)->size) && (int)about(i).version == box->confirmed)
            {
                select_by_installer(i);
                box->in_original = false;
                esp_restart();
            }
        }
        BUG("no TeddyBox to go back to");
    }
    about_t a = about(slot);
    int v = a.version;
    NOTE("TeddyBox %d in ota_%d%s", v, slot, ota_on_probation() ? ", on probation" : "");
    box->want_original = box->chosen = false;
    if (box->in_original)
    {
        BUG("back in TeddyBox without being changed");
    }
    if (v != box->confirmed && v != box->installed)
    {
        BUG("version %d starts, not the last one that worked (%d) or the new one (%d)", v, box->confirmed, box->installed);
    }
    bootsel_init();
    if (a.crashes)
    {
        if (box->tried[v]++)
        {
            BUG("version %d crashed and is started again", v);
        }
        if (!ota_on_probation())
        {
            BUG("version %d is not on probation", v);
        }
        box->rollbacks++;
        if (rnd(2))
        {
            ota_reject_running("does not work");
            BUG("no way back");
        }
        esp_restart();
    }
    ota_confirm_running();
    if (ota_on_probation())
    {
        BUG("still on probation");
    }
    box->confirmed = v;
    int what = forced >= 0 ? forced : (int)rnd(10);
    if (what == 9)
    {
        if (bootsel_get_original())
        {
            box->want_original = true;
            ESP_LOGI("SIM", "original firmware chosen");
            choosing = true;
            bootsel_boot_original();
            BUG("original firmware not started");
        }
        esp_restart();
    }
    update(what < 7 ? what : 0);
    /* another try right away */
    if (rnd(2))
    {
        update(0);
    }
    esp_restart();
}

/* the original's layout: PD, TeddyBox, EU, or two TeddyBox slots, or PD kept free */
static void new_box(int layout)
{
    memset(box, 0, sizeof(*box));
    memset(box->flash, 0xFF, FLASH);
    static const char *const names[][3] = {{"toniebox-esp32-pd", "teddybox", "toniebox-esp32-eu"},
                                           {"teddybox", "", "toniebox-esp32-eu"},
                                           {"toniebox-esp32-eu", "teddybox", "toniebox-esp32-pd"},
                                           {"teddybox", "teddybox", "teddybox"}};
    int tb = 0;
    for (int i = 0; i < SLOTS; i++)
    {
        memset(original[i], 0xFF, MAX_IMG);
        if (names[layout][i][0])
        {
            make_image(original[i], names[layout][i], 1000 + i, false);
        }
        memcpy(box->flash + PART(i)->address, original[i], MAX_IMG);
        tb = !strcmp(names[layout][i], "teddybox") ? i : tb;
    }
    box->confirmed = 1000 + tb;
    select_by_installer(tb);
}
static int one_start(int forced)
{
    fflush(stdout);
    pid_t pid = fork();
    if (!pid)
    {
        start(forced);
        _exit(R_BUG);
    }
    int st;
    waitpid(pid, &st, 0);
    rnd(1);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 0;
}
static void must(int r)
{
    if (r != R_CUT && r != R_RESTART)
    {
        printf("ota_sim: failed (%d)\n", r);
        exit(1);
    }
}
int main(int argc, char **argv)
{
    box = mmap(NULL, sizeof(*box), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    bool all = argc > 1 && !strcmp(argv[1], "-all");
    verbose = !all && argc > 3;
    if (all)
    {
        /* an update, its first start, one more: cut at every access, and
           once more at a few of the restart after it */
        long points = 0;
        int step = argc > 2 ? atoi(argv[2]) : 1;
        for (int layout = 0; layout < 4; layout++)
        {
            for (int what = 0; what < 10; what += what == 1 ? 8 : 1)
            {
                for (long cut = 1, more = 1; more; cut += step)
                {
                    for (int second = 0; second < 7; second++)
                    {
                        seed = layout * 1000003u + what * 10007 + cut * 13 + second;
                        rnd_s = layout * 100 + what;
                        new_box(layout);
                        rnd_s = seed;
                        box->cut_at = cut;
                        /* the last starts update again: that must still work */
                        int before = box->updates;
                        for (int i = 0; i < 8 || (i < 40 && box->updates < before + 3); i++)
                        {
                            int r = one_start(i == 0 ? what : 0);
                            must(r);
                            if (r == R_CUT)
                            {
                                points++;
                                box->cut_at = second && i < 4 ? box->ops + second : 0;
                            }
                        }
                        more = box->cut_at == 0;
                        if (box->updates < before + 3)
                        {
                            printf("ota_sim: only %d updates worked\n", box->updates);
                            return 1;
                        }
                        if (!more)
                        {
                            break;
                        }
                    }
                }
            }
        }
        printf("ota_sim: every point of an update%s ok: %ld power failures\n", step > 1 ? " (sample)" : "", points);
        return 0;
    }
    seed = argc > 1 ? (unsigned)atoi(argv[1]) : 1;
    int starts = argc > 2 ? atoi(argv[2]) : 2000, cuts = 0;
    rnd_s = seed * 1000003ULL;
    keep_pd = rnd(4) == 0;
    new_box(rnd(4));
    for (int i = 0; i < starts; i++)
    {
        if (!box->cut_at && rnd(3))
        {
            box->cut_at = box->ops + 1 + (rnd(2) ? rnd(12) : rnd(400));
        }
        int r = one_start(-1);
        must(r);
        cuts += r == R_CUT;
    }
    printf("ota_sim: seed %u ok: %d starts, %d power failures, %d updates, %d refused, %d rollbacks\n", seed, starts, cuts,
           box->updates, box->refused, box->rollbacks);
    return 0;
}
