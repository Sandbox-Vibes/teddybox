#pragma once
#include <stdatomic.h>
#include <stdbool.h>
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
extern atomic_int sd_faults, oom_faults;
extern char sd_root[64];
void heap_mark(void);
void heap_check(const char *when);
int heap_live(void);
