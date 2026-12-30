#pragma once
typedef struct { int subject; } mbedtls_x509_crt;
#define mbedtls_x509_crt_init(c) ((void)(c))
#define mbedtls_x509_crt_free(c) ((void)(c))
#define mbedtls_x509_crt_parse_der(c, d, l) ((void)(d), (void)(l), -1)
#define mbedtls_x509_dn_gets(b, s, n) ((void)(b), (void)(n), 0)
