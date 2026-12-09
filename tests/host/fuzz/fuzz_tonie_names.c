/* tonie names file (written from teddyCloud's names) */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "tonie_names.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char path[64];
    snprintf(path, sizeof path, "/tmp/fuzz_names_%d", (int)getpid());
    FILE *f = fopen(path, "wb");
    if (!f)
        return 0;
    fwrite(data, 1, size, f);
    fclose(f);
    tonie_name_t a[8];
    int n = tonie_names_load(path, a, 8);
    if (n > 8)
        abort();
    if (n > 0)
        tonie_names_find(a, n, a[0].uid);
    char name[64];
    size_t k = size < sizeof name - 1 ? size : sizeof name - 1;
    memcpy(name, data, k);
    name[k] = 0;
    tonie_names_clean(name, sizeof name);
    remove(path);
    return 0;
}
