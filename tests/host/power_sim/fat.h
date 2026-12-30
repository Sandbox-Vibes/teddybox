#pragma once
/* a card in memory with ESP-IDF's FatFs on it; every written sector counts
   and the power can go away after any of them */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
void card_new(const char *file, unsigned cluster); /* file: shared with later processes, NULL: only here */
void card_open(const char *file);                  /* as it was left */
void card_mount(void);                             /* also after power came back */
extern long card_writes;                           /* sectors written so far */
extern long card_cut_at;                           /* power goes after this many, 0 = never */
extern void (*card_power_off)(void);               /* does not return */
/* everything written from here on can be taken back */
void card_journal_start(void);
void card_journal_undo(long keep); /* only the first writes stay */
/* problems of the file system as text, "" if there are none that harm files;
   clusters that belong to no file only cost space */
const char *card_check(long *lost_clusters);
/* folders and the raw sectors, for ../reset_sim */
struct dirent;
struct card_dir;
struct card_dir *card_opendir(const char *path);
struct dirent *card_readdir(struct card_dir *d);
int card_closedir(struct card_dir *d);
uint8_t *card_image(void);
