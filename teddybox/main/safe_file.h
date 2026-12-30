#pragma once
#include <stdbool.h>
/*
 * Replaces a small file so that a power failure at any moment leaves the old
 * or the new content. The new content is first written to tmp and closed.
 * Not done with unlink() + rename(): between the two the file is missing, and
 * FatFs' rename writes the new directory entry before it removes the old one,
 * in different sectors two files then share the same clusters.
 * Plain C (stdio), tested in tests/host/power_sim.
 */
/* copies the complete tmp over path, then removes tmp */
bool safe_file_replace(const char *tmp, const char *path);
/* after a start: finishes a replacement that was interrupted (true). FatFs enters the
   size of a file when it is closed: a tmp with a size is complete. */
bool safe_file_recover(const char *tmp, const char *path);
