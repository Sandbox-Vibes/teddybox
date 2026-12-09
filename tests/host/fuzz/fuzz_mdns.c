/* mDNS responder: any UDP packet on port 5353 in the home network (setup mode) */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include "mdns_min.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1)
        return 0;
    bool legacy = data[0] & 1;
    int out_size = 64 + (data[0] >> 1); /* also small output buffers */
    uint8_t *out = malloc(out_size);
    int n = mdns_min_answer(data + 1, (int)size - 1, "teddybox-5c9c", 0x0100a8c0, legacy, out, out_size);
    if (n < 0 || n > out_size)
        abort();
    free(out);
    return 0;
}
