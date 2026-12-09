/* teddybox.ini on the SD card */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include "settings.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    FILE *f = fopen(SETTINGS_INI_PATH, "wb");
    if (!f)
        return 0;
    fwrite(data, 1, size, f);
    fclose(f);
    settings_init();
    settings_load_ini();
    return 0;
}
