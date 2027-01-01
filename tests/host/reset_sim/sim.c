/* The factory reset (factory_reset.c) on ESP-IDF's own NVS and FatFs, with
   the power going away after any sector of the card or word of the flash:
     ./sim [seed] [rounds] [-v]
     ./sim -nvs <16 KB NVS partition of a real box>   (stays unchanged)
   Every round fills a card and an NVS partition, asks for the reset with or
   without the SD card and lets the "box" start until it is done, often with
   power failures. Then exactly what is to stay must be there: files, folders
   and NVS entries. Nothing of the stored networks may be left in the flash,
   not even as an erased entry. */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include "fat.h"
#include <stdarg.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "cloud.h"
#include "crashlog.h"
#include "factory_reset.h"
#include "ff.h"
#include "nvs.h"
#include "nvs_flash.h"

#define CUT 77
#define NVS_SIZE 16384
enum { GO_ALWAYS, GO_SD, STAY, STAY_CA }; /* CA: stays if the one in flash is teddyCloud's */
static struct shared
{
    uint8_t flash[NVS_SIZE];
    struct { char path[120]; int what; bool dir; } f[400];
    int n;
    bool sd, ca_teddycloud, crash;
    int fac, fac_type; /* FAC_LANG_ID as NVS returns it */
    long writes;
} *sh;
static unsigned seed = 1, round_no;
static bool verbose;
static char card_file[64];

void sim_log(char level, const char *tag, const char *fmt, ...)
{
    if (verbose)
    {
        va_list ap;
        va_start(ap, fmt);
        printf("%c %s: ", level, tag);
        vprintf(fmt, ap);
        puts("");
        va_end(ap);
    }
}
void sim_bug(const char *file, int line, const char *fmt, ...)
{
    printf("BUG (seed %u, round %u, %s) %s:%d: ", seed, round_no, sh->sd ? "with the SD card" : "without the SD card", file, line);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    puts("");
    fflush(stdout);
    _exit(1);
}
static uint64_t rnd_s;
unsigned sim_rnd(unsigned n)
{
    rnd_s ^= rnd_s << 13, rnd_s ^= rnd_s >> 7, rnd_s ^= rnd_s << 17;
    return (rnd_s >> 11) % n;
}

/* --- flash: only an erase sets bits */
static void power_off(void) { _exit(CUT); }
static void written(void)
{
    if (++card_writes == card_cut_at)
    {
        power_off();
    }
}
static const esp_partition_t part = {.type = ESP_PARTITION_TYPE_DATA, .subtype = ESP_PARTITION_SUBTYPE_DATA_NVS, .address = 0xb000, .size = NVS_SIZE, .erase_size = 4096, .label = "nvs"};
const esp_partition_t *esp_partition_find_first(esp_partition_type_t t, esp_partition_subtype_t s, const char *label)
{
    (void)t, (void)s;
    return !label || !strcmp(label, "nvs") ? &part : NULL;
}
esp_err_t esp_partition_read(const esp_partition_t *p, size_t at, void *d, size_t n)
{
    (void)p;
    if (at + n > NVS_SIZE)
    {
        BUG("read outside of the partition");
    }
    memcpy(d, sh->flash + at, n);
    return ESP_OK;
}
esp_err_t esp_partition_write(const esp_partition_t *p, size_t at, const void *d, size_t n)
{
    (void)p;
    if (at + n > NVS_SIZE)
    {
        BUG("write outside of the partition");
    }
    for (size_t i = 0; i < n; i++)
    {
        sh->flash[at + i] &= ((const uint8_t *)d)[i];
        if (i % 4 == 3 || i == n - 1)
        {
            written();
        }
    }
    return ESP_OK;
}
esp_err_t esp_partition_read_raw(const esp_partition_t *p, size_t at, void *d, size_t n) { return esp_partition_read(p, at, d, n); }
esp_err_t esp_partition_write_raw(const esp_partition_t *p, size_t at, const void *d, size_t n) { return esp_partition_write(p, at, d, n); }
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t n)
{
    (void)p;
    memset(sh->flash + at, 0xFF, n);
    written();
    return ESP_OK;
}
uint32_t esp_partition_get_main_flash_sector_size(void) { return 4096; }

/* --- the rest of the box */
void _esp_error_check_failed(esp_err_t rc, const char *file, int line, const char *function, const char *expression)
{
    (void)file, (void)function;
    BUG("NVS line %d, %s: 0x%x", line, expression, rc);
}
esp_err_t cloud_load_cert(const char *path, uint8_t **ptr, size_t *length)
{
    (void)path;
    *ptr = calloc(1, 8);
    (*ptr)[0] = sh->ca_teddycloud;
    *length = 8;
    return ESP_OK;
}
bool cloud_ca_is_teddycloud(const uint8_t *der, size_t len) { (void)len; return der[0]; }
static bool cut_in_reset;
bool crashlog_delete(void)
{
    if (cut_in_reset)
    {
        power_off();
    }
    sh->crash = false;
    return true;
}

/* --- NVS as it is in the flash */
typedef struct { char id[40]; uint8_t ns, type, span; char key[17]; const uint8_t *e; } item_t;
static int items(const uint8_t *flash, item_t *out, int max)
{
    char ns[256][17] = {{0}};
    int n = 0;
    for (int pass = 0; pass < 2; pass++)
    {
        for (const uint8_t *p = flash; p < flash + NVS_SIZE; p += 4096)
        {
            if (p[0] != 0xFE && p[0] != 0xFC)
            {
                continue;
            }
            for (int i = 0; i < 126;)
            {
                const uint8_t *e = p + 64 + i * 32;
                if ((p[32 + i / 4] >> (i % 4 * 2) & 3) != 2)
                {
                    i++;
                    continue;
                }
                if (!pass && e[0] == 0)
                {
                    memcpy(ns[e[24]], e + 8, 16);
                }
                else if (pass && e[0] && n < max)
                {
                    item_t *t = &out[n++];
                    t->ns = e[0], t->type = e[1], t->span = e[2], t->e = e;
                    memcpy(t->key, e + 8, 16);
                    t->key[16] = 0;
                    snprintf(t->id, sizeof(t->id), "%s/%s", ns[e[0]], t->key);
                }
                i += e[2] ? e[2] : 1;
            }
        }
    }
    return n;
}
static bool is_own(const char *id)
{
    static const char *const own[] = {"TB_CHG/", "TB_DIS/", "TB_MAINT/", "TB_CRASH/", "TB_SEEN/", "TB_TCSET/", "TB_TCR/", "nvs.net80211/"};
    for (int i = 0; i < 7; i++)
    {
        if (!strncmp(id, own[i], strlen(own[i])))
        {
            return true;
        }
    }
    return false;
}
static bool is_network(const char *id) { return !strncmp(id, "TB_WIFI/SSID", 12) || !strncmp(id, "TB_WIFI/PW", 10); }
/* one entry with the factory's language, of the type that the original reads */
static void check_lang(const item_t *a, int na, const item_t *b, int nb)
{
    const item_t *lang = NULL;
    int before = 0, after = 0;
    for (int i = 0; i < na; i++)
    {
        before += !strcmp(a[i].id, "TB_SETTINGS/LANG_ID");
    }
    for (int k = 0; k < nb; k++)
    {
        if (!strcmp(b[k].id, "TB_SETTINGS/LANG_ID"))
        {
            lang = &b[k];
            after++;
        }
    }
    if (!sh->fac_type)
    {
        if (before != after)
        {
            BUG("LANG_ID changed without a factory value");
        }
        return;
    }
    if (after != 1)
    {
        BUG("%d entries for LANG_ID", after);
    }
    if (lang->e[24] != sh->fac || (sh->fac_type == 4 && lang->type != 4))
    {
        BUG("LANG_ID is %d (type %02x), the factory's is %d (type %02x)", lang->e[24], lang->type, sh->fac, sh->fac_type);
    }
}
/* the values after the reset, from those before */
static void check_nvs(const uint8_t *before)
{
    static item_t a[600], b[600];
    int na = items(before, a, 600), nb = items(sh->flash, b, 600);
    check_lang(a, na, b, nb);
    for (int i = 0; i < na; i++)
    {
        const item_t *x = &a[i], *y = NULL;
        for (int k = 0; k < nb; k++)
        {
            if (!strcmp(b[k].id, x->id) && b[k].type == x->type)
            {
                if (y && x->type != 0x42)
                {
                    BUG("%s twice", x->id);
                }
                y = &b[k];
            }
        }
        if (is_own(x->id) || is_network(x->id))
        {
            if (y)
            {
                BUG("%s still there", x->id);
            }
            /* also as an erased entry */
            for (int s = 1; s < x->span; s++)
            {
                uint8_t none[32];
                memset(none, 0xFF, 32);
                if (memcmp(x->e + s * 32, none, 32) && memmem(sh->flash, NVS_SIZE, x->e + s * 32, 32))
                {
                    BUG("%s can still be read from the flash", x->id);
                }
            }
            continue;
        }
        if (!strncmp(x->id, "TB_RESET/", 9) || !strcmp(x->id, "TB_SETTINGS/LANG_ID"))
        {
            continue; /* the language: check_lang() */
        }
        if (!y)
        {
            BUG("%s (type %02x) is gone", x->id, x->type);
        }
        uint8_t want[8];
        memcpy(want, x->e + 24, 8);
        if (!strcmp(x->id, "TB_WIFI/INDEX"))
        {
            want[0] = 0;
        }
        else if (!strcmp(x->id, "TB_META/FIRST_BOOT_EU"))
        {
            want[0] = 1;
        }
        int size = x->type & 0x0F; /* the rest of the 8 bytes is not used */
        size = x->type < 0x20 && size <= 8 ? size : 8;
        if (memcmp(want, y->e + 24, size) || (x->type == 0x42 || x->type == 0x21 ? memcmp(x->e + 32, y->e + 32, (x->span - 1) * 32) : 0))
        {
            BUG("%s (type %02x) has a wrong value", x->id, x->type);
        }
    }
    for (int k = 0; k < nb; k++)
    {
        bool old = !strncmp(b[k].id, "TB_RESET/", 9) || !strcmp(b[k].id, "TB_SETTINGS/LANG_ID");
        for (int i = 0; i < na; i++)
        {
            old = old || (!strcmp(b[k].id, a[i].id) && b[k].type == a[i].type);
        }
        if (!old)
        {
            BUG("%s is new", b[k].id);
        }
    }
}

#define OK(call) do { esp_err_t r_ = call; if (r_ != ESP_OK) BUG("%s: 0x%x", #call, r_); } while (0)
static nvs_handle_t ns(const char *name)
{
    nvs_handle_t h;
    OK(nvs_open(name, NVS_READWRITE, &h));
    return h;
}
/* the same key with two types, as found on a real box: this NVS does not
   write that any more, so a key is renamed in the flash */
static void rename_key(const char *from, const char *to)
{
    for (uint8_t *e = sh->flash; e + 32 <= sh->flash + NVS_SIZE; e += 32)
    {
        if (!strncmp((char *)e + 8, from, 16))
        {
            memset(e + 8, 0, 16);
            strcpy((char *)e + 8, to);
            uint32_t crc = esp_rom_crc32_le(0xFFFFFFFF, e, 4);
            crc = esp_rom_crc32_le(crc, e + 8, 24);
            memcpy(e + 4, &crc, 4);
        }
    }
}
static void read_fac(nvs_handle_t h)
{
    uint32_t v;
    uint8_t v8;
    sh->fac_type = nvs_get_u32(h, "FAC_LANG_ID", &v) == ESP_OK ? 4 : nvs_get_u8(h, "FAC_LANG_ID", &v8) == ESP_OK ? 1 : 0;
    sh->fac = sh->fac_type == 4 ? (int)v : v8;
}
static void fill_nvs(void)
{
    memset(sh->flash, 0xFF, NVS_SIZE);
    OK(nvs_flash_init_partition_ptr(&part));
    nvs_handle_t h = ns("TB_META");
    OK(nvs_set_u16(h, "VERSION", 1));
    if (sim_rnd(4))
    {
        OK(nvs_set_u8(h, "FIRST_BOOT_EU", sim_rnd(2)));
    }
    nvs_close(h);
    h = ns("TB_SETTINGS");
    OK(nvs_set_u16(h, "BAT_CRITICAL", 3600));
    OK(nvs_set_str(h, "REGION", "EU"));
    int types = sim_rnd(4);
    if (types & 1)
    {
        OK(nvs_set_u8(h, "LANG_ID", sim_rnd(4)));
        OK(nvs_set_u8(h, "FAC_LANG_ID", sim_rnd(4)));
    }
    if (types == 3)
    {
        /* the other type in another page, as on that box: in the same one
           NVS removes the first of the two when it starts */
        nvs_handle_t c = ns("TB_CHG");
        for (int i = 0; i < 126; i++)
        {
            OK(nvs_set_u8(c, "n", i));
        }
        nvs_close(c);
    }
    if (types & 2)
    {
        OK(nvs_set_u32(h, "LANG_I2", sim_rnd(4)));
        if (sim_rnd(4))
        {
            OK(nvs_set_u32(h, "FAC_LANG_I2", sim_rnd(4)));
        }
    }
    nvs_close(h);
    h = ns("TB_OTA");
    OK(nvs_set_str(h, "PD", "ota_0"));
    OK(nvs_set_str(h, "EU", "ota_2"));
    OK(nvs_set_blob(h, "PD_SHA1", "01234567890123456789", 20));
    nvs_close(h);
    static const char *const own[] = {"TB_CHG", "TB_DIS", "TB_MAINT", "TB_CRASH", "TB_SEEN", "TB_TCSET", "TB_TCR", "nvs.net80211"};
    for (int i = 0; i < 7; i++)
    {
        if (sim_rnd(5))
        {
            uint8_t blob[100];
            memset(blob, 'a' + i, sizeof(blob));
            h = ns(own[i]);
            OK(nvs_set_blob(h, "list", blob, 1 + sim_rnd(100)));
            OK(nvs_set_i64(h, "last", 0x1122334455667788LL + i));
            nvs_close(h);
        }
    }
    h = ns("ofwpatch");
    nvs_close(h);
    if (sim_rnd(8))
    {
        /* networks come and go, the old ones stay in the flash as erased */
        h = ns("TB_WIFI");
        for (int i = sim_rnd(60); i >= 0; i--)
        {
            char key[8], v[65];
            int slot = sim_rnd(7), len = snprintf(v, sizeof(v), "Home network %u", sim_rnd(1000000));
            snprintf(key, sizeof(key), "SSID%d", slot);
            OK(nvs_set_blob(h, key, v, len));
            len = snprintf(v, sizeof(v), "very secret password %u%u%u", sim_rnd(1000000), sim_rnd(1000000), sim_rnd(1000000));
            snprintf(key, sizeof(key), "PW%d", slot);
            OK(nvs_set_blob(h, key, v, len));
            OK(nvs_set_u8(h, "INDEX", slot + 1));
        }
        nvs_close(h);
    }
    OK(nvs_flash_deinit_partition("nvs"));
    rename_key("LANG_I2", "LANG_ID");
    rename_key("FAC_LANG_I2", "FAC_LANG_ID");
}

/* --- card */
static void add(const char *path, int what, int size)
{
    char p[140];
    snprintf(p, sizeof(p), "/sdcard%s", path);
    if (size < 0)
    {
        if (sim_mkdir(p))
        {
            BUG("mkdir %s", p);
        }
    }
    else
    {
        static char data[70000];
        FILE *f = sim_fopen(p, "w");
        if (!f || (size && fwrite(data, 1, size, f) != (size_t)size))
        {
            BUG("write %s", p);
        }
        sim_fclose(f);
    }
    snprintf(sh->f[sh->n].path, sizeof(sh->f[0].path), "%s", path);
    sh->f[sh->n].dir = size < 0;
    sh->f[sh->n++].what = what;
}
#define MAYBE if (sim_rnd(4))
/* a long name in front of a file, as a PC writes it: the entries of empty
   files are turned into those of the name. The firmware's FatFs only knows
   16 characters. */
static void long_name(const char *dir, const char *shown, bool odd)
{
    char p[100];
    snprintf(p, sizeof(p), "%s/QQLFN2", dir);
    add(p, GO_SD, 0);
    snprintf(p, sizeof(p), "%s/QQLFN1", dir);
    add(p, GO_SD, 0);
    sh->n -= 2;
    snprintf(p, sizeof(p), "%s/%s", dir, shown);
    add(p, GO_SD, sim_rnd(9000));
    f_mount(NULL, "0:", 0);
    uint8_t *img = card_image(), sum = 0;
    char sfn[12] = "           ";
    const char *dot = strchr(shown, '.');
    memcpy(sfn, shown, dot - shown);
    memcpy(sfn + 8, dot + 1, 3);
    for (int i = 0; i < 11; i++)
    {
        sum = (sum << 7 | sum >> 1) + (uint8_t)sfn[i];
    }
    static const uint8_t pos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    int found = 0;
    for (long s = 0; s < 40 * 2048L * 512; s += 32)
    {
        uint8_t *e = img + s;
        if (!memcmp(e, "QQLFN", 5) && (e[5] == '1' || e[5] == '2') && !memcmp(e + 6, "     ", 5))
        {
            int ord = e[5] - '0';
            memset(e, 0, 32);
            e[0] = ord | (ord == 2 ? 0x40 : 0);
            e[11] = 0x0F;
            e[13] = sum;
            for (int i = 0; i < 13; i++)
            {
                e[pos[i]] = 'a' + i;
                e[pos[i] + 1] = odd ? 0x4E : 0; /* a Chinese name */
            }
            found++;
        }
    }
    if (found != 2)
    {
        BUG("%d entries for the long name", found);
    }
    card_mount();
}
static void fill_card(void)
{
    char p[100];
    sh->n = 0;
    card_new(card_file, sim_rnd(2) ? 4096 : 512 << sim_rnd(4));
    MAYBE add("/teddybox.ini", GO_ALWAYS, 3000);
    MAYBE add("/teddybox.ini.tmp", GO_ALWAYS, sim_rnd(3000));
    MAYBE add("/tb_log.txt", GO_ALWAYS, sim_rnd(70000));
    MAYBE add("/tb_log.old.txt", GO_ALWAYS, sim_rnd(70000));
    MAYBE add("/tb_crash.txt", GO_ALWAYS, 200);
    MAYBE add("/tb_alias.txt", GO_SD, 200);
    MAYBE add("/badblock", STAY, 100);
    MAYBE
    {
        add("/TOKENS", GO_ALWAYS, -1);
        for (int i = sim_rnd(40); i > 0; i--)
        {
            snprintf(p, sizeof(p), "/TOKENS/%08X", i * 77777);
            add(p, GO_ALWAYS, 32);
        }
    }
    MAYBE
    {
        add("/teddybox", STAY_CA, -1);
        MAYBE add("/teddybox/ca.der", GO_ALWAYS, 700);
        MAYBE add("/teddybox/boxine-ca.der", STAY_CA, 700);
        MAYBE add("/teddybox/other", GO_SD, 7);
    }
    MAYBE
    {
        add("/teddybox_backup", GO_SD, -1);
        add("/teddybox_backup/aabbccddeeff", GO_SD, -1);
        add("/teddybox_backup/aabbccddeeff/flash.bin", GO_SD, 70000);
        add("/teddybox_backup/aabbccddeeff/private.der", GO_SD, 1200);
    }
    MAYBE
    {
        add("/update", STAY, -1);
        add("/update/sfx.bin", STAY, 5000);
    }
    MAYBE
    {
        add("/CONTENT", STAY, -1);
        for (int i = 0; i < 6; i++)
        {
            MAYBE
            {
                snprintf(p, sizeof(p), "/CONTENT/%08X", i);
                bool dir = sim_rnd(10);
                add(p, dir && i < 4 ? STAY : GO_SD, dir ? -1 : 10);
                for (int k = dir ? sim_rnd(5) : 0; k > 0; k--)
                {
                    snprintf(p, sizeof(p), "/CONTENT/%08X/%08X", i, k);
                    add(p, i < 4 ? STAY : GO_SD, sim_rnd(20000));
                }
            }
        }
        for (int i = sim_rnd(40); i > 0; i--)
        {
            snprintf(p, sizeof(p), "/CONTENT/%08X", 0x01000000 * i + 0x5A);
            add(p, GO_SD, -1);
            strcat(p, "/500304E0");
            add(p, GO_SD, sim_rnd(20000));
            MAYBE
            {
                strcat(p, ".tmp");
                add(p, GO_SD, sim_rnd(2000));
            }
        }
    }
    MAYBE
    {
        /* somebody's own files */
        strcpy(p, "/Photos");
        add(p, GO_SD, -1);
        long_name("/Photos", "HOLIDA~1.JPG", false);
        long_name("/Photos", "1234~1.JPG", true);
        add("/Photos/locked", GO_SD, 100);
        f_chmod("0:/Photos/locked", AM_RDO, AM_RDO);
        for (int i = sim_rnd(9); i > 0; i--)
        {
            strcat(p, "/deeper");
            add(p, GO_SD, -1);
        }
        f_chmod("0:/Photos", AM_RDO, AM_RDO);
    }
}
static bool stays(int i)
{
    int w = sh->f[i].what;
    return w == STAY || (!sh->sd && w != GO_ALWAYS) || (w == STAY_CA && sh->ca_teddycloud);
}
static void check_dir(char *path, int *n)
{
    struct card_dir *d = card_opendir(path);
    size_t len = strlen(path);
    struct dirent *e;
    while ((e = card_readdir(d)))
    {
        snprintf(path + len, 200 - len, "/%s", e->d_name);
        bool known = false;
        for (int i = 0; i < sh->n; i++)
        {
            known = known || (!strcasecmp(sh->f[i].path, path + 7) && sh->f[i].dir == (e->d_type == DT_DIR) && stays(i));
        }
        if (!known)
        {
            BUG("%s is still there", path);
        }
        ++*n;
        if (e->d_type == DT_DIR)
        {
            check_dir(path, n);
        }
        path[len] = 0;
    }
    card_closedir(d);
}
static void check_card(void)
{
    const char *text = card_check(NULL);
    if (*text)
    {
        BUG("file system: %s", text);
    }
    char path[200] = "/sdcard";
    int n = 0, want = 0;
    check_dir(path, &n);
    for (int i = 0; i < sh->n; i++)
    {
        want += stays(i);
        struct stat st;
        snprintf(path, sizeof(path), "/sdcard%s", sh->f[i].path);
        if (stays(i) && (sim_stat)(path, &st) != 0)
        {
            BUG("%s is gone", path);
        }
    }
    if (n != want)
    {
        BUG("%d files and folders left, not %d", n, want);
    }
}

/* --- one start of the box as in main.c */
static void start(long cut)
{
    card_open(card_file);
    card_mount();
    card_power_off = power_off;
    card_writes = 0;
    card_cut_at = cut;
    OK(nvs_flash_init_partition_ptr(&part));
    for (int n = 0; factory_reset_pending(); n++)
    {
        if (n > 6)
        {
            BUG("starts again and again");
        }
        if (!factory_reset_run())
        {
            break;
        }
    }
    card_cut_at = 0;
    sh->writes = card_writes;
}
static int in_child(void (*fn)(void))
{
    fflush(stdout);
    pid_t pid = fork();
    if (!pid)
    {
        alarm(60);
        fn();
        fflush(stdout);
        _exit(0);
    }
    int st;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
static uint8_t before[NVS_SIZE];
static long cut;
static void prepare(void)
{
    fill_nvs();
    fill_card();
}
static void ask(void)
{
    OK(nvs_flash_init_partition_ptr(&part));
    nvs_handle_t h = ns("TB_SETTINGS");
    read_fac(h);
    nvs_close(h);
    OK(factory_reset_request(sh->sd));
    if (!factory_reset_pending())
    {
        BUG("not noted");
    }
}
static void go(void) { start(cut); }
static void done(void)
{
    start(0);
    if (factory_reset_incomplete(NULL))
    {
        BUG("incomplete");
    }
    check_nvs(before);
    check_card();
    if (sh->crash)
    {
        BUG("the core dump is still there");
    }
}
#define RUN(fn, ...) do { int r_ = in_child(fn); if (!(r_ == 0 __VA_ARGS__)) { printf("reset_sim: seed %u failed in round %u, %s: %d\n", seed, round_no, #fn, r_); return 1; } } while (0)

/* --- what cannot be deleted: told, and no endless restarts */
static void too_deep(void)
{
    card_new(card_file, 4096);
    char p[120] = "/sdcard/d";
    for (int i = 0; i < 16; i++)
    {
        sim_mkdir(p);
        strcat(p, "/d");
    }
    sh->n = 0;
    add("/teddybox.ini", GO_ALWAYS, 100);
    add("/z", GO_SD, 100);
    fill_nvs();
    memcpy(before, sh->flash, NVS_SIZE);
    sh->sd = true;
    ask();
    if (!factory_reset_run())
    {
        BUG("not tried");
    }
    bool sd = false;
    if (!factory_reset_incomplete(&sd) || !sd || factory_reset_pending())
    {
        BUG("the failure is not shown");
    }
    struct stat st;
    if ((sim_stat)("/sdcard/teddybox.ini", &st) == 0 || (sim_stat)("/sdcard/z", &st) == 0)
    {
        BUG("ended at the first error");
    }
    check_nvs(before);
    factory_reset_dismiss();
    if (factory_reset_incomplete(NULL))
    {
        BUG("still shown");
    }
}
/* in the reset itself: a power failure before, while NVS tidies up a page, is
   not counted as a try */
static void always_cut(void)
{
    cut_in_reset = true;
    start(0);
}
static void given_up(void)
{
    start(0);
    if (!factory_reset_incomplete(NULL) || factory_reset_pending())
    {
        BUG("not given up");
    }
}

int main(int argc, char **argv)
{
    sh = mmap(NULL, sizeof(*sh), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    snprintf(card_file, sizeof(card_file), "/dev/shm/tb_reset_%d", (int)getpid());
    if (argc > 2 && !strcmp(argv[1], "-nvs"))
    {
        FILE *f = fopen(argv[2], "rb");
        rnd_s = 1;
        fill_card();
        if (!f || fread(sh->flash, 1, NVS_SIZE, f) != NVS_SIZE)
        {
            printf("%s: not readable\n", argv[2]);
            return 1;
        }
        memcpy(before, sh->flash, NVS_SIZE);
        sh->crash = true;
        RUN(ask);
        RUN(done);
        unlink(card_file);
        printf("reset_sim: %s ok\n", argv[2]);
        return 0;
    }
    seed = argc > 1 ? (unsigned)atoi(argv[1]) : 1;
    unsigned rounds = argc > 2 ? (unsigned)atoi(argv[2]) : 150, cuts = 0;
    verbose = argc > 3;
    for (round_no = 1; round_no <= rounds; round_no++)
    {
        rnd_s = seed * 1000003ull + round_no;
        for (int i = 0; i < 10; i++)
        {
            sim_rnd(2);
        }
        sh->sd = sim_rnd(3);
        sh->ca_teddycloud = sim_rnd(2);
        sh->crash = true;
        RUN(prepare);
        memcpy(before, sh->flash, NVS_SIZE);
        RUN(ask);
        long most = round_no == 1 ? 1000 : sh->writes ? sh->writes * 2 : 100;
        for (int n = sim_rnd(5); n > 0; n--) /* as often as it is tried */
        {
            cut = 1 + sim_rnd(sim_rnd(2) ? 60 : most);
            int r = in_child(go);
            if (r != 0 && r != CUT)
            {
                printf("reset_sim: seed %u failed in round %u after a power failure: %d\n", seed, round_no, r);
                return 1;
            }
            cuts += r == CUT;
        }
        sh->writes = 0;
        RUN(done);
    }
    RUN(too_deep);
    RUN(prepare);
    RUN(ask);
    for (int i = 0; i < 5; i++)
    {
        if (in_child(always_cut) != CUT)
        {
            puts("reset_sim: no power failure");
            return 1;
        }
    }
    RUN(given_up);
    unlink(card_file);
    printf("reset_sim: seed %u ok: %u resets, %u power failures in them\n", seed, rounds, cuts);
    return 0;
}
