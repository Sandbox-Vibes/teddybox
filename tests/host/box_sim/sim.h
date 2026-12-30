#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* something the box must never do: prints the last log lines and the stack */
#define BUG(...) sim_bug(__FILE__, __LINE__, __VA_ARGS__)
void sim_bug(const char *file, int line, const char *fmt, ...) __attribute__((noreturn, format(printf, 3, 4)));
unsigned sim_rnd(unsigned n);

/* faults, 0 = none */
extern atomic_int sd_fault_permille; /* of the accesses fail */
extern atomic_int oom_permille;      /* of the allocations fail */
extern atomic_int oom_over;          /* allocations of this size and more fail */
extern atomic_int oom_nth;           /* only the n-th allocation from now on fails */
extern atomic_bool sd_unmounted;
extern atomic_int sim_open_ms;       /* a slow card: so long to open a file for reading */
extern atomic_int sd_faults, oom_faults;
bool sim_oom(size_t size);
extern _Atomic int64_t sim_skipped_us;
void sim_sleep(long long ms);
/* sd.c: a directory of the PC as the card; ../power_sim/fat.c: FatFs */
void sd_new(void);
void sd_remove(void);
int sd_open_files(void);
const char *sd_open_name(void);
/* heap.c: one allocating place fails, see there */
extern char oom_place[64];
extern int oom_place_skip, oom_place_us;
extern atomic_bool oom_place_hit;
int heap_places(char (*out)[64], int max);
void heap_mark(void);
void heap_check(const char *when);
int heap_live(void);
