#pragma once
/* not SHA-1: a byte sum, enough to tell a good file from a damaged one */
#include <stddef.h>
#include <string.h>
typedef struct
{
    unsigned sum;
} mbedtls_sha1_context;
#define mbedtls_sha1_init(c) ((c)->sum = 0)
#define mbedtls_sha1_starts(c) ((c)->sum = 0)
#define mbedtls_sha1_free(c) ((void)(c))
static inline int mbedtls_sha1_update(mbedtls_sha1_context *c, const unsigned char *p, size_t n)
{
    while (n--)
    {
        c->sum += *p++;
    }
    return 0;
}
static inline int mbedtls_sha1_finish(mbedtls_sha1_context *c, unsigned char out[20])
{
    memset(out, 0, 20);
    memcpy(out, &c->sum, sizeof(c->sum));
    return 0;
}
