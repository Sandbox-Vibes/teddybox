/* The power goes away after every single written sector while the box saves
   its settings or a figure's name. Afterwards the old or the new state must
   be there, complete, and the card must stay sound when the box goes on. */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include "fat.h"
#include <setjmp.h>
#include <stdarg.h>
#include "settings.h"
#include "tonie_names.h"

void sim_bug(const char *file, int line, const char *fmt, ...)
{
    printf("BUG %s:%d: ", file, line);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    puts("");
    exit(1);
}
void sim_log(char level, const char *tag, const char *fmt, ...) { (void)level, (void)tag, (void)fmt; }
/* the power goes away with memory in use, that is no leak */
void *sim_alloc(size_t size, const char *file, int line) { (void)file, (void)line; return malloc(size); }
void *sim_calloc(size_t size, const char *file, int line) { (void)file, (void)line; return calloc(1, size); }
void sim_free(void *p) { free(p); }
const char *__asan_default_options(void) { return "detect_leaks=0"; }
static jmp_buf off;
static void power_off(void) { longjmp(off, 1); }
static int fails, cuts;

static void filler(const char *path, int kb)
{
    static char data[1024];
    FILE *f = sim_fopen(path, "w");
    memset(data, 'x', sizeof(data));
    while (kb--)
    {
        fwrite(data, 1, sizeof(data), f);
    }
    sim_fclose(f);
}

/* --- what is saved; state 1, 2, 3 */
static void settings_put(int state)
{
    settings_t *s = settings_get_mutable();
    snprintf(s->cloud_host, sizeof(s->cloud_host), "host%d.example", state);
    s->cloud_enabled = true;
    s->volume_max = 40 + state;
    s->freshness_min = 100 + state;
    snprintf(s->mqtt_pass, sizeof(s->mqtt_pass), "%0*d", state * 7, state);
    settings_save_ini(SETTINGS_INI_PATH);
}
static int settings_state(void)
{
    memset(settings_get_mutable(), 0, sizeof(settings_t));
    settings_init();
    settings_load_ini();
    const settings_t *s = settings_get();
    int state = s->volume_max - 40;
    char host[40], pass[40];
    snprintf(host, sizeof(host), "host%d.example", state);
    snprintf(pass, sizeof(pass), "%0*d", state * 7, state);
    return !strcmp(s->cloud_host, host) && !strcmp(s->mqtt_pass, pass) && s->freshness_min == (unsigned)(100 + state) ? state : 0;
}
static void names_put(int state)
{
    char name[40];
    snprintf(name, sizeof(name), "name %d", state);
    tonie_names_set(TONIE_ALIAS_FILE, 0xE004035000000001ULL, name);
}
static int names_state(void)
{
    char name[TONIE_NAME_LEN] = "";
    int state = 0;
    tonie_name_lookup(0xE004035000000001ULL, name, sizeof(name));
    sscanf(name, "name %d", &state);
    char other[TONIE_NAME_LEN] = "";
    tonie_name_lookup(0xE004035000000002ULL, other, sizeof(other));
    return strcmp(other, "other") ? 0 : state;
}

static void every_cut(const char *what, void (*put)(int), int (*state)(void), int entries, unsigned cluster)
{
    card_new(NULL, cluster);
    char path[60];
    for (int i = 0; i < entries; i++)
    {
        /* position of the entries in the sectors of the directory */
        snprintf(path, sizeof(path), "/sdcard/F%d", i);
        filler(path, 1);
    }
    sim_mkdir("/sdcard/teddybox");
    tonie_names_set(TONIE_ALIAS_FILE, 0xE004035000000002ULL, "other");
    put(1);
    if (state() != 1)
    {
        BUG("%s: does not work at all", what);
    }
    card_journal_start();
    for (long cut = 1;; cut++)
    {
        card_mount();
        card_writes = 0;
        card_cut_at = cut;
        bool finished = false;
        if (!setjmp(off))
        {
            put(2);
            finished = true;
        }
        card_cut_at = 0;
        cuts++;
        card_mount();
        settings_recover_ini();
        tonie_names_recover();
        int s1 = state();
        char before[300];
        snprintf(before, sizeof(before), "%s", card_check(NULL));
        filler("/sdcard/A", 60); /* takes what looks free */
        int s2 = state();
        put(3);
        filler("/sdcard/B", 60);
        int s3 = state();
        const char *after = card_check(NULL);
        if (!s1 || s2 != s1 || s3 != 3 || *before || *after || (finished && s1 != 2))
        {
            printf("FAIL %s, %d entries, power off after %ld of its sectors: state %d, later %d, saved again %d; card: %s/ later: %s\n",
                   what, entries, cut, s1, s2, s3, before, after);
            fails++;
        }
        card_journal_undo(0);
        if (finished)
        {
            break;
        }
    }
}
int main(void)
{
    card_power_off = power_off;
    for (int entries = 0; entries < 17; entries++)
    {
        every_cut("settings", settings_put, settings_state, entries, 4096);
        every_cut("names", names_put, names_state, entries, 4096);
    }
    printf("%s: power off at %d points of saving\n", fails ? "FAILED" : "ok", cuts);
    return fails != 0;
}
