/* The SD card of box_sim. It behaves like FatFs without
   file locks: 5 open files, a failed access breaks the handle until it is
   opened again, a second handle sees the size of the last sync, a seek past
   the end makes a written file longer. Removing, renaming or truncating a
   file that is open elsewhere destroys the file system: never allowed. */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include <pthread.h>
#include <stdarg.h>
#include "freertos/FreeRTOS.h"

static char sd_root[64];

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
    /* full: a closed file has its real size on the card anyway */
    for (int i = 0; i < MAX_PATHS && free_ < 0; i++)
    {
        free_ = is_open(sizes[i].path) ? -1 : i;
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

atomic_int sim_open_ms;
atomic_bool sd_unmounted; /* nothing may open a file any more */
static FILE *open_it(const char *path, const char *mode);
FILE *sim_fopen(const char *path, const char *mode)
{
    int ms = mode[0] == 'r' ? sim_open_ms : 0;
    if (ms)
    {
        sim_sleep(ms / 2);
    }
    FILE *f = open_it(path, mode);
    if (ms)
    {
        sim_sleep(ms / 2);
    }
    return f;
}
static FILE *open_it(const char *path, const char *mode)
{
    char b[200];
    LOCK();
    if (!path)
    {
        BUG("fopen(NULL)");
    }
    if (sd_unmounted)
    {
        BUG("opens '%s' after the unmount", path);
    }
    if (fault() || sim_oom(600))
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
    /* the name files are read while they are written again: a wrong name for
       a moment, the reader looks again after the change */
    if (strchr(mode, 'w') && is_open(path) && strncmp(path, "/sdcard/tb_names.", 17))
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
char *sim_fgets(char *s, int size, FILE *f)
{
    int n = 0, c = 0;
    while (n < size - 1 && c != '\n' && (c = sim_fgetc(f)) != EOF)
    {
        s[n++] = c;
    }
    s[n] = 0;
    return n ? s : NULL;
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
int sim_fprintf(FILE *f, const char *fmt, ...)
{
    char s[400];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(s, sizeof(s), fmt, ap);
    va_end(ap);
    return n < (int)sizeof(s) && sim_fwrite(s, 1, n, f) == (size_t)n ? n : -1;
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
DIR *sim_opendir(const char *path)
{
    char b[200];
    return fault() ? NULL : opendir(real(path, b));
}

void sd_new(void)
{
    snprintf(sd_root, sizeof(sd_root), "/dev/shm/tb_sim_XXXXXX");
    if (!mkdtemp(sd_root))
    {
        BUG("%s", sd_root);
    }
    sim_mkdir("/sdcard");
}
void sd_remove(void)
{
    char b[100];
    snprintf(b, sizeof(b), "rm -r '%s'", sd_root);
    if (system(b) != 0)
    {
        BUG("%s", b);
    }
}

/* FatFs would write into freed memory for a file that is still open */
const char *sd_open_name(void)
{
    LOCK();
    for (int i = 0; i < MAX_OPEN; i++)
    {
        if (open_files[i].f)
        {
            return open_files[i].path;
        }
    }
    return "none";
}
int sd_open_files(void)
{
    LOCK();
    int n = 0;
    for (int i = 0; i < MAX_OPEN; i++)
    {
        n += open_files[i].f != NULL;
    }
    return n;
}
