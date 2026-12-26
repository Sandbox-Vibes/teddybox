#pragma once
/* before every firmware file (-include): the SD card and the heap go through
   sd.c, so both can fail and are watched */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

void *sim_alloc(size_t size, const char *file, int line);
void *sim_calloc(size_t size, const char *file, int line);
void sim_free(void *p);
char *sim_strdup(const char *s, const char *file, int line);
#ifndef SIM_INTERNAL
#define malloc(n) sim_alloc(n, __FILE__, __LINE__)
#define calloc(n, s) sim_calloc((n) * (s), __FILE__, __LINE__)
#define strdup(s) sim_strdup(s, __FILE__, __LINE__)
#define free sim_free
#define fopen sim_fopen
#define fclose sim_fclose
#define fread sim_fread
#define fwrite sim_fwrite
#define fseek sim_fseek
#define ftell sim_ftell
#define fgetc sim_fgetc
#define fflush sim_fflush
#define fsync(fd) sim_fsync(fd)
#define fileno(f) sim_fileno(f)
#define ferror(f) sim_ferror(f)
#define stat(p, st) sim_stat(p, st)
#define fstat(fd, st) sim_fstat(fd, st)
#define rename sim_rename
#define unlink sim_unlink
#define mkdir(p, m) sim_mkdir(p)
#define settimeofday(tv, tz) ((void)(tv), 0)
#endif
FILE *sim_fopen(const char *path, const char *mode);
int sim_fclose(FILE *f);
size_t sim_fread(void *p, size_t size, size_t n, FILE *f);
size_t sim_fwrite(const void *p, size_t size, size_t n, FILE *f);
int sim_fseek(FILE *f, long off, int whence);
long sim_ftell(FILE *f);
int sim_fgetc(FILE *f);
int sim_fflush(FILE *f);
int sim_fileno(FILE *f);
int sim_fsync(int fd);
int sim_ferror(FILE *f);
int(sim_stat)(const char *path, struct stat *st);
int(sim_fstat)(int fd, struct stat *st);
int sim_rename(const char *from, const char *to);
int sim_unlink(const char *path);
int sim_mkdir(const char *path);
