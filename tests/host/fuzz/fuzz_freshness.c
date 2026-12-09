/* teddyCloud freshness check response (protobuf) */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include "freshness.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    uint64_t marked[8];
    freshness_settings_t s;
    int n = freshness_parse_response(data, size, marked, 8, &s);
    if (n > 8)
        abort();
    return 0;
}
