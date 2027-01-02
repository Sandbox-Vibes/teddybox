#pragma once
/*
 * SHA-1 and SHA-256 in pieces, the same calls for ESP-IDF 5 (mbedTLS 3) and
 * ESP-IDF 6 (mbedTLS 4, where only the PSA API is left).
 *
 *     tb_sha1_t c;
 *     tb_sha1_start(&c);
 *     tb_sha1_update(&c, buf, n);
 *     if (tb_sha1_finish(&c, digest)) ...
 *
 * finish() releases the context; tb_sha1_free() is for leaving without it
 * and does no harm after it. If anything failed, finish() returns false and
 * the digest is all zeros.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_idf_version.h"
#endif

#if defined(ESP_PLATFORM) && ESP_IDF_VERSION_MAJOR >= 6
#include "psa/crypto.h"

typedef struct
{
    psa_hash_operation_t op;
    bool ok;
} tb_sha_t;
typedef tb_sha_t tb_sha1_t;
typedef tb_sha_t tb_sha256_t;

static inline void tb_sha_start(tb_sha_t *c, psa_algorithm_t alg)
{
    c->op = psa_hash_operation_init();
    c->ok = psa_hash_setup(&c->op, alg) == PSA_SUCCESS;
}
static inline void tb_sha_update(tb_sha_t *c, const void *data, size_t len)
{
    c->ok = c->ok && psa_hash_update(&c->op, (const uint8_t *)data, len) == PSA_SUCCESS;
}
static inline void tb_sha_free(tb_sha_t *c)
{
    psa_hash_abort(&c->op);
}
static inline bool tb_sha_finish(tb_sha_t *c, uint8_t *digest, size_t size)
{
    size_t len = 0;
    bool ok = c->ok && psa_hash_finish(&c->op, digest, size, &len) == PSA_SUCCESS && len == size;
    if (!ok)
    {
        memset(digest, 0, size);
    }
    tb_sha_free(c);
    return ok;
}
#define tb_sha1_start(c) tb_sha_start(c, PSA_ALG_SHA_1)
#define tb_sha1_update tb_sha_update
#define tb_sha1_finish(c, digest) tb_sha_finish(c, digest, 20)
#define tb_sha1_free tb_sha_free
#define tb_sha256_start(c) tb_sha_start(c, PSA_ALG_SHA_256)
#define tb_sha256_update tb_sha_update
#define tb_sha256_finish(c, digest) tb_sha_finish(c, digest, 32)
#define tb_sha256_free tb_sha_free

#else
/* as macros, because the host tests have only one of the two headers each */
#if __has_include("mbedtls/sha1.h")
#include "mbedtls/sha1.h"
#endif
#if __has_include("mbedtls/sha256.h")
#include "mbedtls/sha256.h"
#endif
#define tb_sha1_t mbedtls_sha1_context
#define tb_sha1_start(c) (mbedtls_sha1_init(c), (void)mbedtls_sha1_starts(c))
#define tb_sha1_update(c, data, len) ((void)mbedtls_sha1_update(c, data, len))
#define tb_sha1_finish(c, digest) ((void)mbedtls_sha1_finish(c, digest), mbedtls_sha1_free(c), true)
#define tb_sha1_free(c) mbedtls_sha1_free(c)
#define tb_sha256_t mbedtls_sha256_context
#define tb_sha256_start(c) (mbedtls_sha256_init(c), (void)mbedtls_sha256_starts(c, 0))
#define tb_sha256_update(c, data, len) ((void)mbedtls_sha256_update(c, data, len))
#define tb_sha256_finish(c, digest) ((void)mbedtls_sha256_finish(c, digest), mbedtls_sha256_free(c), true)
#define tb_sha256_free(c) mbedtls_sha256_free(c)
#endif
