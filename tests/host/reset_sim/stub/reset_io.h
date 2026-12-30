#pragma once
/* before factory_reset.c: its files and folders are those of ../power_sim */
#include "sim_io.h"
#include "../power_sim/fat.h"
#undef opendir
#undef malloc
#undef calloc
#undef strdup
#undef free
#define opendir(p) ((DIR *)card_opendir(p))
#define readdir(d) card_readdir((struct card_dir *)(d))
#define closedir(d) card_closedir((struct card_dir *)(d))
#define rmdir sim_unlink /* FatFs has one function for both */
