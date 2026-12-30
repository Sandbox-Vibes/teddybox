/* The heap of box_sim: allocations fail on demand, what is lost is found by
   the place that allocated it. And the switches of all faults. */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include <pthread.h>

atomic_int sd_fault_permille, oom_nth, oom_permille, oom_over, sd_faults, oom_faults;

typedef struct { uint32_t magic, site; size_t size; } head_t;
#define MAGIC 0x7EDD1E5u
#define SITES 200
static struct { const char *file; int line, live, mark; } site[SITES];
static int n_sites;
static pthread_mutex_t heap_mux = PTHREAD_MUTEX_INITIALIZER;

bool sim_oom(size_t size)
{
    int over = oom_over, p = oom_permille;
    if ((oom_nth > 0 && atomic_fetch_sub(&oom_nth, 1) == 1) || (over && size >= (size_t)over) || (p && sim_rnd(1000) < (unsigned)p))
    {
        oom_faults++;
        return true;
    }
    return false;
}

/* one place fails: "file:line", from its first use on for a while (us of the PC; 0: only
   its skip-th use) */
char oom_place[64];
int oom_place_skip, oom_place_us;
atomic_bool oom_place_hit;
static bool place_fails(const char *file, int line)
{
    static int64_t until;
    static int used;
    char here[64];
    const char *base = strrchr(file, '/');
    if (!oom_place[0])
    {
        return false;
    }
    snprintf(here, sizeof(here), "%s:%d", base ? base + 1 : file, line);
    if (strcmp(here, oom_place))
    {
        return false;
    }
    pthread_mutex_lock(&heap_mux);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t now = ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
    bool fails;
    if (oom_place_us)
    {
        until = until ? until : now + oom_place_us;
        fails = now < until;
    }
    else
    {
        fails = used++ == oom_place_skip;
    }
    pthread_mutex_unlock(&heap_mux);
    if (fails)
    {
        oom_place_hit = true;
        oom_faults++;
    }
    return fails;
}
int heap_places(char (*out)[64], int max)
{
    int n = 0;
    for (; n < n_sites && n < max; n++)
    {
        const char *base = strrchr(site[n].file, '/');
        snprintf(out[n], 64, "%s:%d", base ? base + 1 : site[n].file, site[n].line);
    }
    return n;
}

void *sim_alloc(size_t size, const char *file, int line)
{
    if (sim_oom(size) || place_fails(file, line))
    {
        return NULL;
    }
    head_t *h = malloc(sizeof(*h) + size);
    memset(h + 1, 0xA5, size);
    pthread_mutex_lock(&heap_mux);
    int i = 0;
    while (i < n_sites && (site[i].line != line || strcmp(site[i].file, file)))
    {
        i++;
    }
    if (i == n_sites)
    {
        if (++n_sites > SITES)
        {
            BUG("too many allocation sites");
        }
        site[i].file = file;
        site[i].line = line;
    }
    site[i].live++;
    pthread_mutex_unlock(&heap_mux);
    *h = (head_t){MAGIC, i, size};
    return h + 1;
}
void *sim_calloc(size_t size, const char *file, int line)
{
    void *p = sim_alloc(size, file, line);
    return p ? memset(p, 0, size) : NULL;
}
void sim_free(void *p)
{
    if (!p)
    {
        return;
    }
    head_t *h = (head_t *)p - 1;
    if (h->magic != MAGIC)
    {
        BUG("free() of something else");
    }
    h->magic = 0;
    pthread_mutex_lock(&heap_mux);
    site[h->site].live--;
    pthread_mutex_unlock(&heap_mux);
    free(h);
}
/* always moves */
void *sim_realloc(void *p, size_t size, const char *file, int line)
{
    void *n = sim_alloc(size, file, line);
    if (n && p)
    {
        size_t old = ((head_t *)p - 1)->size;
        memcpy(n, p, old < size ? old : size);
        sim_free(p);
    }
    return n;
}
char *sim_strdup(const char *s, const char *file, int line)
{
    char *p = sim_alloc(strlen(s) + 1, file, line);
    return p ? strcpy(p, s) : NULL;
}
void heap_mark(void)
{
    pthread_mutex_lock(&heap_mux);
    for (int i = 0; i < n_sites; i++)
    {
        site[i].mark = site[i].live;
    }
    pthread_mutex_unlock(&heap_mux);
}
int heap_live(void)
{
    int n = 0;
    pthread_mutex_lock(&heap_mux);
    for (int i = 0; i < n_sites; i++)
    {
        n += site[i].live > site[i].mark ? site[i].live - site[i].mark : 0;
    }
    pthread_mutex_unlock(&heap_mux);
    return n;
}
void heap_check(const char *when)
{
    for (int i = 0; i < n_sites; i++)
    {
        if (site[i].live > site[i].mark)
        {
            BUG("%s: %d block(s) more than before from %s:%d", when, site[i].live - site[i].mark, site[i].file, site[i].line);
        }
    }
}
