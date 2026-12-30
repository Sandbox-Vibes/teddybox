/* see fat.h. The firmware's files get these functions instead of the C
   library's (sim_io.h); fopen() gives a real FILE, so fprintf() and fgets()
   work as well. */
#define SIM_INTERNAL
#include "sim_io.h"
#include "sim.h"
#include "fat.h"
#include <pthread.h>
#include <stdarg.h>
#include <sys/mman.h>
#include "ff.h"
#include "diskio.h"

#define SECTORS (600 * 2048) /* 600 MB, only what is written takes memory */
static uint8_t *img;
long card_writes, card_cut_at;
void (*card_power_off)(void);
static FATFS fs;
PARTITION VolToPart[FF_VOLUMES] = {{0, 0}, {1, 0}};

/* --- card */
typedef struct { uint32_t sector; uint8_t old[512]; } entry_t;
static entry_t *journal;
static long journal_n, journal_max;
static bool journal_on;

DSTATUS disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS disk_status(BYTE d) { (void)d; return 0; }
DRESULT disk_read(BYTE d, BYTE *buf, LBA_t s, UINT n)
{
    (void)d;
    memcpy(buf, img + (size_t)s * 512, n * 512);
    return RES_OK;
}
DRESULT disk_write(BYTE d, const BYTE *buf, LBA_t s, UINT n)
{
    (void)d;
    for (UINT i = 0; i < n; i++, s++, buf += 512)
    {
        uint8_t *p = img + (size_t)s * 512;
        if (journal_on)
        {
            if (journal_n == journal_max)
            {
                journal_max = journal_max * 2 + 256;
                journal = realloc(journal, journal_max * sizeof(*journal));
            }
            journal[journal_n].sector = s;
            memcpy(journal[journal_n++].old, p, 512);
        }
        memcpy(p, buf, 512);
        if (++card_writes == card_cut_at)
        {
            card_power_off();
        }
    }
    return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE cmd, void *p)
{
    (void)d;
    switch (cmd)
    {
    case GET_SECTOR_COUNT: *(LBA_t *)p = SECTORS; break;
    case GET_SECTOR_SIZE: *(WORD *)p = 512; break;
    case GET_BLOCK_SIZE: *(DWORD *)p = 1; break;
    }
    return RES_OK;
}
void card_journal_start(void)
{
    journal_n = 0;
    journal_on = true;
}
void card_journal_undo(long keep)
{
    while (journal_n > keep)
    {
        journal_n--;
        memcpy(img + (size_t)journal[journal_n].sector * 512, journal[journal_n].old, 512);
    }
}

/* --- FatFs' needs */
void *ff_memalloc(UINT n) { return malloc(n); }
void ff_memfree(void *p) { free(p); }
static pthread_mutex_t vol[FF_VOLUMES + 1];
int ff_mutex_create(int v) { return pthread_mutex_init(&vol[v], NULL) == 0; }
void ff_mutex_delete(int v) { pthread_mutex_destroy(&vol[v]); }
int ff_mutex_take(int v) { return pthread_mutex_lock(&vol[v]) == 0; }
void ff_mutex_give(int v) { pthread_mutex_unlock(&vol[v]); }
DWORD get_fattime(void) { return (DWORD)(2025 - 1980) << 25 | 1 << 21 | 1 << 16; }
#define OK(call) do { FRESULT r_ = call; if (r_ != FR_OK) BUG("%s: %d", #call, r_); } while (0)

/* --- files */
#define MAX_OPEN 5
static struct open_file { FILE *f; FIL fil; char path[96]; bool used; } files[MAX_OPEN];
static pthread_mutex_t mux = PTHREAD_MUTEX_INITIALIZER;
static void unlock(int *x) { (void)x; pthread_mutex_unlock(&mux); }
#define LOCK() __attribute__((cleanup(unlock))) int lock_ = pthread_mutex_lock(&mux); (void)lock_

static const char *drive(const char *path, char *buf)
{
    if (strncmp(path, "/sdcard", 7))
    {
        /* the flash of the box: nothing there */
        return "0:/nothing/here";
    }
    snprintf(buf, 200, "0:%s", path[7] ? path + 7 : "/");
    return buf;
}
static bool is_open(const char *path)
{
    for (int i = 0; i < MAX_OPEN; i++)
    {
        if (files[i].used && !strcasecmp(files[i].path, path))
        {
            return true;
        }
    }
    return false;
}
static int err(FRESULT r)
{
    if (r == FR_OK)
    {
        return 0;
    }
    if (r == FR_INT_ERR || r == FR_DISK_ERR || r == FR_NO_FILESYSTEM)
    {
        BUG("the file system is damaged (FatFs error %d): %s", r, card_check(NULL));
    }
    errno = r == FR_NO_FILE || r == FR_NO_PATH ? ENOENT : r == FR_EXIST ? EEXIST : r == FR_DENIED ? EACCES : EIO;
    return -1;
}
static ssize_t c_read(void *c, char *buf, size_t n)
{
    UINT got;
    return err(f_read(&((struct open_file *)c)->fil, buf, n, &got)) ? -1 : (ssize_t)got;
}
static ssize_t c_write(void *c, const char *buf, size_t n)
{
    UINT got;
    return err(f_write(&((struct open_file *)c)->fil, buf, n, &got)) ? 0 : (ssize_t)got;
}
static int c_seek(void *c, off64_t *off, int whence)
{
    FIL *f = &((struct open_file *)c)->fil;
    off64_t to = *off + (whence == SEEK_CUR ? (off64_t)f_tell(f) : whence == SEEK_END ? (off64_t)f_size(f) : 0);
    *off = to;
    return err(f_lseek(f, to));
}
static int c_close(void *c)
{
    int r = err(f_close(&((struct open_file *)c)->fil));
    ((struct open_file *)c)->used = false;
    return r;
}
FILE *sim_fopen(const char *path, const char *mode)
{
    char b[200];
    LOCK();
    int i = 0;
    while (i < MAX_OPEN && files[i].used)
    {
        i++;
    }
    if (i == MAX_OPEN)
    {
        BUG("more than %d files open: %s", MAX_OPEN, path);
    }
    bool plus = strchr(mode, '+');
    BYTE m = mode[0] == 'r' ? FA_READ | (plus ? FA_WRITE : 0)
             : mode[0] == 'w' ? FA_CREATE_ALWAYS | FA_WRITE | (plus ? FA_READ : 0)
                              : FA_OPEN_APPEND | FA_WRITE;
    if (mode[0] == 'w' && is_open(path))
    {
        BUG("truncates '%s' while it is open", path);
    }
    if (err(f_open(&files[i].fil, drive(path, b), m)))
    {
        return NULL;
    }
    files[i].used = true;
    snprintf(files[i].path, sizeof(files[i].path), "%s", path);
    files[i].f = fopencookie(&files[i], plus ? "r+" : mode[0] == 'r' ? "r" : mode[0] == 'w' ? "w" : "a",
                             (cookie_io_functions_t){c_read, c_write, c_seek, c_close});
    /* newlib's buffer on the box is small, too */
    setvbuf(files[i].f, NULL, m & FA_WRITE && !plus ? _IOFBF : _IONBF, 128);
    return files[i].f;
}
int sim_fclose(FILE *f)
{
    LOCK();
    return fclose(f);
}
size_t sim_fread(void *p, size_t size, size_t n, FILE *f) { return fread(p, size, n, f); }
int sim_fgetc(FILE *f) { return fgetc(f); }
size_t sim_fwrite(const void *p, size_t size, size_t n, FILE *f) { return fwrite(p, size, n, f); }
int sim_fseek(FILE *f, long off, int whence) { return fseek(f, off, whence); }
long sim_ftell(FILE *f) { return ftell(f); }
int sim_fflush(FILE *f) { return fflush(f); }
int sim_ferror(FILE *f) { return ferror(f); }
int sim_fileno(FILE *f)
{
    LOCK();
    for (int i = 0; i < MAX_OPEN; i++)
    {
        if (files[i].used && files[i].f == f)
        {
            return i;
        }
    }
    BUG("fileno of a closed file");
}
int sim_fsync(int fd) { return err(f_sync(&files[fd].fil)); }
int(sim_fstat)(int fd, struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_mode = S_IFREG;
    st->st_size = f_size(&files[fd].fil);
    return 0;
}
int(sim_stat)(const char *path, struct stat *st)
{
    char b[200];
    FILINFO i;
    if (err(f_stat(drive(path, b), &i)))
    {
        return -1;
    }
    memset(st, 0, sizeof(*st));
    st->st_mode = i.fattrib & AM_DIR ? S_IFDIR : S_IFREG;
    st->st_size = i.fsize;
    return 0;
}
int sim_rename(const char *from, const char *to)
{
    char a[200], b[200];
    LOCK();
    if (is_open(from) || is_open(to))
    {
        BUG("renames '%s' to '%s' while it is open", from, to);
    }
    return err(f_rename(drive(from, a), drive(to, b)));
}
int sim_unlink(const char *path)
{
    char b[200];
    LOCK();
    if (is_open(path))
    {
        BUG("removes '%s' while it is open", path);
    }
    return err(f_unlink(drive(path, b)));
}
int sim_mkdir(const char *path)
{
    char b[200];
    return err(f_mkdir(drive(path, b)));
}

/* folders, for ../reset_sim */
struct card_dir { FF_DIR d; struct dirent e; };
struct card_dir *card_opendir(const char *path)
{
    char b[400];
    struct card_dir *d = calloc(1, sizeof(*d));
    if (err(f_opendir(&d->d, drive(path, b))))
    {
        free(d);
        return NULL;
    }
    return d;
}
struct dirent *card_readdir(struct card_dir *d)
{
    FILINFO i;
    if (err(f_readdir(&d->d, &i)) || !i.fname[0])
    {
        return NULL;
    }
    d->e.d_type = i.fattrib & AM_DIR ? DT_DIR : DT_REG;
    snprintf(d->e.d_name, sizeof(d->e.d_name), "%s", i.fname);
    return &d->e;
}
int card_closedir(struct card_dir *d)
{
    int r = err(f_closedir(&d->d));
    free(d);
    return r;
}
uint8_t *card_image(void) { return img; }

/* --- the card as a whole */
void card_open(const char *file)
{
    if (img)
    {
        munmap(img, SECTORS * 512L);
    }
    journal_on = false;
    journal_n = 0;
    int fd = file ? open(file, O_RDWR | O_CREAT, 0600) : -1;
    if (file && (fd < 0 || ftruncate(fd, SECTORS * 512L) != 0))
    {
        BUG("%s", file);
    }
    img = mmap(NULL, SECTORS * 512L, PROT_READ | PROT_WRITE, file ? MAP_SHARED : MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, fd, 0);
    if (img == MAP_FAILED)
    {
        BUG("no memory for the card");
    }
    if (fd >= 0)
    {
        close(fd);
    }
}
void card_mount(void)
{
    /* whoever held them when the power went away */
    memset(files, 0, sizeof(files));
    pthread_mutex_init(&mux, NULL);
    memset(vol, 0, sizeof(vol));
    memset(&fs, 0, sizeof(fs));
    OK(f_mount(&fs, "0:", 1));
}
void card_new(const char *file, unsigned cluster)
{
    static BYTE work[4096];
    MKFS_PARM opt = {.fmt = FM_FAT32, .au_size = cluster};
    card_open(file);
    OK(f_mkfs("0:", &opt, work, sizeof(work)));
    card_mount();
}

/* --- check, without FatFs */
static struct { uint32_t part, fat, data, spc, clusters; uint8_t *owner; char text[2000]; int found; } ck;
static uint32_t rd(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static uint32_t fat_entry(uint32_t c) { return rd(img + (size_t)ck.fat * 512 + c * 4, 4) & 0x0FFFFFFF; }
static void problem(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    size_t n = strlen(ck.text);
    vsnprintf(ck.text + n, sizeof(ck.text) - n, fmt, ap);
    va_end(ap);
}
static void walk(uint32_t first, long size, const char *path, int depth)
{
    uint32_t have = 0;
    for (uint32_t c = first; c; have++)
    {
        if (c < 2 || c >= ck.clusters + 2 || !fat_entry(c))
        {
            problem("%s: cluster %u is not in use; ", path, c);
            break;
        }
        if (ck.owner[c])
        {
            problem("%s: shares cluster %u with another file; ", path, c);
            break;
        }
        ck.owner[c] = 1;
        ck.found++;
        if (size < 0)
        {
            const uint8_t *d = img + ((size_t)ck.data + (size_t)(c - 2) * ck.spc) * 512;
            for (uint32_t i = 0; i < ck.spc * 16; i++, d += 32)
            {
                if (!d[0] || d[0] == 0xE5 || d[0] == '.' || (d[11] & 0x3F) == 0x0F || d[11] & 8)
                {
                    if (!d[0])
                    {
                        break;
                    }
                    continue;
                }
                char sub[200];
                snprintf(sub, sizeof(sub), "%.150s/%.8s.%.3s", path, d, d + 8);
                walk(rd(d + 20, 2) << 16 | rd(d + 26, 2), d[11] & 0x10 ? -1 : (long)rd(d + 28, 4), sub, depth + 1);
            }
        }
        uint32_t next = fat_entry(c);
        c = next >= 0x0FFFFFF8 ? 0 : next;
    }
    if (size >= 0 && (long)have * ck.spc * 512 < size)
    {
        problem("%s: %ld bytes, only %u clusters; ", path, size, have);
    }
}
const char *card_check(long *lost)
{
    ck.part = rd(img + 0x36, 1) == 'F' || !memcmp(img + 82, "FAT32", 5) ? 0 : rd(img + 446 + 8, 4);
    const uint8_t *b = img + (size_t)ck.part * 512;
    ck.spc = b[13];
    ck.fat = ck.part + rd(b + 14, 2);
    uint32_t fatsz = rd(b + 36, 4), total = rd(b + 32, 4);
    ck.data = ck.fat + b[16] * fatsz;
    ck.clusters = (total - (ck.data - ck.part)) / ck.spc;
    ck.owner = calloc(1, ck.clusters + 2);
    ck.text[0] = 0;
    ck.found = 0;
    walk(rd(b + 44, 4), -1, "", 0);
    if (lost)
    {
        *lost = -ck.found;
        for (uint32_t c = 2; c < ck.clusters + 2; c++)
        {
            *lost += fat_entry(c) != 0;
        }
    }
    free(ck.owner);
    return ck.text;
}
