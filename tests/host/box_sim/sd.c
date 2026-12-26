/* The SD card and the heap of box_sim. The card behaves like FatFs without
   file locks: 5 open files, a failed access breaks the handle until it is
   opened again, a second handle sees the size of the last sync, a seek past
   the end makes a written file longer. Removing, renaming or truncating a
   file that is open elsewhere destroys the file system: never allowed. */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include <pthread.h>
#include "freertos/FreeRTOS.h"

atomic_int sd_fault_permille, oom_nth, oom_permille, oom_over, sd_faults, oom_faults;
char sd_root[64];

/* --- heap */
typedef struct { uint32_t magic, site; size_t size; } head_t;
#define MAGIC 0x7EDD1E5u
#define SITES 200
static struct { const char *file; int line, live, mark; } site[SITES];
static int n_sites;
static pthread_mutex_t heap_mux = PTHREAD_MUTEX_INITIALIZER;

static bool oom(size_t size)
{
    int over = oom_over, p = oom_permille;
    if ((oom_nth > 0 && atomic_fetch_sub(&oom_nth, 1) == 1) || (over && size >= (size_t)over) || (p && sim_rnd(1000) < (unsigned)p))
    {
        oom_faults++;
        return true;
    }
    return false;
}

void *sim_alloc(size_t size, const char *file, int line)
{
    if (oom(size))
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

/* --- card */
#define MAX_OPEN 5
static struct open_file
{
    FILE *f;
    char path[96];
    bool write, broken;
    long limit; /* size this handle knows, -1: writes itself */
} open_files[MAX_OPEN];
#define MAX_PATHS 64
static struct { char path[96]; long synced; } sizes[MAX_PATHS];
static pthread_mutex_t mux;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static void mux_init(void)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&mux, &a);
}
static void unlock(int *x) { (void)x; pthread_mutex_unlock(&mux); }
#define LOCK() __attribute__((cleanup(unlock))) int lock_ = (pthread_once(&once, mux_init), pthread_mutex_lock(&mux)); (void)lock_

static bool fault(void)
{
    int p = sd_fault_permille;
    if (p && sim_rnd(1000) < (unsigned)p)
    {
        sd_faults++;
        errno = EIO;
        return true;
    }
    return false;
}
static const char *real(const char *path, char *buf)
{
    snprintf(buf, 200, "%s%s", sd_root, path);
    return buf;
}
static struct open_file *of(FILE *f)
{
    if (!f)
    {
        BUG("file function called with NULL");
    }
    for (int i = 0; i < MAX_OPEN; i++)
    {
        if (open_files[i].f == f)
        {
            return &open_files[i];
        }
    }
    BUG("file function called with a closed file");
}
static bool is_open(const char *path)
{
    for (int i = 0; i < MAX_OPEN; i++)
    {
        if (open_files[i].f && !strcmp(open_files[i].path, path))
        {
            return true;
        }
    }
    return false;
}
static long *synced(const char *path)
{
    int free_ = -1;
    for (int i = 0; i < MAX_PATHS; i++)
    {
        if (!strcmp(sizes[i].path, path))
        {
            return &sizes[i].synced;
        }
        if (!sizes[i].path[0])
        {
            free_ = free_ < 0 ? i : free_;
        }
    }
    if (free_ < 0)
    {
        BUG("too many files");
    }
    snprintf(sizes[free_].path, sizeof(sizes[free_].path), "%s", path);
    char b[200];
    struct stat st;
    sizes[free_].synced = stat(real(path, b), &st) == 0 ? st.st_size : 0;
    return &sizes[free_].synced;
}
static void forget(const char *path)
{
    for (int i = 0; i < MAX_PATHS; i++)
    {
        if (!strcmp(sizes[i].path, path))
        {
            sizes[i].path[0] = 0;
        }
    }
}

FILE *sim_fopen(const char *path, const char *mode)
{
    char b[200];
    LOCK();
    if (!path)
    {
        BUG("fopen(NULL)");
    }
    if (fault() || oom(600))
    {
        return NULL;
    }
    int i = 0;
    while (i < MAX_OPEN && open_files[i].f)
    {
        i++;
    }
    if (i == MAX_OPEN)
    {
        BUG("more than %d files open: %s", MAX_OPEN, path);
    }
    bool write = strchr(mode, 'w') || strchr(mode, '+');
    if (strchr(mode, 'w') && is_open(path))
    {
        BUG("truncates '%s' while it is open", path);
    }
    FILE *f = fopen(real(path, b), mode);
    if (!f)
    {
        return NULL;
    }
    setvbuf(f, NULL, _IONBF, 0);
    if (strchr(mode, 'w'))
    {
        *synced(path) = 0;
    }
    /* an "rb+" of a file whose last part was never synced loses it */
    long known = *synced(path);
    if (write && !strchr(mode, 'w') && !is_open(path) && ftruncate(fileno(f), known) != 0)
    {
        BUG("ftruncate");
    }
    open_files[i] = (struct open_file){.f = f, .write = write, .limit = write ? -1 : known};
    snprintf(open_files[i].path, sizeof(open_files[i].path), "%s", path);
    return f;
}
static void sync_(struct open_file *o)
{
    struct stat st;
    if (o->write && !o->broken && fstat(fileno(o->f), &st) == 0)
    {
        *synced(o->path) = st.st_size;
    }
}
int sim_fclose(FILE *f)
{
    LOCK();
    struct open_file *o = of(f);
    bool bad = o->broken || (o->write && fault());
    if (!bad)
    {
        sync_(o);
    }
    o->f = NULL;
    fclose(f);
    return bad ? EOF : 0;
}
static bool broken(struct open_file *o)
{
    o->broken = o->broken || fault();
    return o->broken;
}
size_t sim_fread(void *p, size_t size, size_t n, FILE *f)
{
    LOCK();
    struct open_file *o = of(f);
    if (broken(o))
    {
        return 0;
    }
    if (o->limit >= 0)
    {
        long left = o->limit - ftell(f);
        n = left <= 0 ? 0 : (size_t)left / size < n ? (size_t)left / size : n;
    }
    return n ? fread(p, size, n, f) : 0;
}
int sim_fgetc(FILE *f)
{
    uint8_t c;
    return sim_fread(&c, 1, 1, f) == 1 ? c : EOF;
}
size_t sim_fwrite(const void *p, size_t size, size_t n, FILE *f)
{
    LOCK();
    struct open_file *o = of(f);
    if (!o->write)
    {
        BUG("write to a file opened for reading");
    }
    if (broken(o))
    {
        return 0;
    }
    return fwrite(p, size, n, f);
}
int sim_fseek(FILE *f, long off, int whence)
{
    LOCK();
    struct open_file *o = of(f);
    if (broken(o))
    {
        return -1;
    }
    struct stat st;
    fstat(fileno(f), &st);
    if (o->write && whence == SEEK_SET && off > st.st_size)
    {
        BUG("seek to %ld makes '%s' longer (%ld)", off, o->path, (long)st.st_size);
    }
    if (o->limit >= 0 && whence == SEEK_END)
    {
        return fseek(f, o->limit + off, SEEK_SET);
    }
    return fseek(f, off, whence);
}
long sim_ftell(FILE *f)
{
    LOCK();
    of(f);
    return ftell(f);
}
int sim_fflush(FILE *f)
{
    LOCK();
    return broken(of(f)) ? EOF : fflush(f);
}
int sim_fileno(FILE *f)
{
    LOCK();
    return (int)(of(f) - open_files);
}
int sim_fsync(int fd)
{
    LOCK();
    struct open_file *o = &open_files[fd];
    if (broken(of(o->f)))
    {
        return -1;
    }
    sync_(o);
    return 0;
}
int sim_ferror(FILE *f)
{
    LOCK();
    return of(f)->broken;
}
int(sim_stat)(const char *path, struct stat *st)
{
    char b[200];
    LOCK();
    if (fault() || stat(real(path, b), st) != 0)
    {
        return -1;
    }
    if (S_ISREG(st->st_mode))
    {
        st->st_size = *synced(path);
    }
    return 0;
}
int(sim_fstat)(int fd, struct stat *st)
{
    LOCK();
    struct open_file *o = &open_files[fd];
    of(o->f);
    int r = fstat(fileno(o->f), st);
    if (o->limit >= 0)
    {
        st->st_size = o->limit;
    }
    return r;
}
int sim_rename(const char *from, const char *to)
{
    char a[200], b[200];
    LOCK();
    if (is_open(from) || is_open(to))
    {
        BUG("renames '%s' to '%s' while it is open", from, to);
    }
    struct stat st;
    if (fault() || stat(real(from, a), &st) != 0 || stat(real(to, b), &st) == 0)
    {
        return -1; /* FatFs does not replace an existing file */
    }
    long s = *synced(from);
    if (truncate(a, s) != 0 || rename(a, b) != 0)
    {
        BUG("rename");
    }
    forget(from);
    forget(to);
    *synced(to) = s;
    return 0;
}
int sim_unlink(const char *path)
{
    char b[200];
    LOCK();
    if (is_open(path))
    {
        BUG("removes '%s' while it is open", path);
    }
    if (fault())
    {
        return -1;
    }
    forget(path);
    return unlink(real(path, b));
}
int sim_mkdir(const char *path)
{
    char b[200];
    return mkdir(real(path, b), 0700);
}
