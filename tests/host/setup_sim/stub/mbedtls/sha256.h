#pragma once
#include <stdint.h>
#include <string.h>
/* not SHA-256: a sum that notices every changed or missing byte */
typedef struct { uint64_t s; } mbedtls_sha256_context;
#define mbedtls_sha256_init(c) ((c)->s = 0)
#define mbedtls_sha256_starts(c, is224) ((c)->s = 0xcbf29ce484222325ull)
#define mbedtls_sha256_free(c) ((void)(c))
static inline void mbedtls_sha256_update(mbedtls_sha256_context *c, const uint8_t *d, size_t n) { while (n--) c->s = (c->s ^ *d++) * 0x100000001b3ull; }
static inline void mbedtls_sha256_finish(mbedtls_sha256_context *c, uint8_t out[32]) { memset(out, 0x5A, 32), memcpy(out, &c->s, 8); }
