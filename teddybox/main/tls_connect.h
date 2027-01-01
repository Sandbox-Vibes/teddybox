#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_tls.h"

/* Where the last connection worked, kept by the caller (zero at the start) */
typedef struct
{
    uint32_t ip;    /* IPv4 address used last, tried first the next time */
    bool next;      /* set by the caller: that one connected, but nothing came over it */
    bool patient;   /* no address answered in the short time: wait longer */
} tls_connect_t;

/* TLS connection to host:port over any of its IPv4 addresses. esp-tls only
   takes the first one of the DNS answer; Tailscale Funnel has several entry
   servers under one name, and with one of them down the box stayed at it until
   the DNS answer expired (1 Jan 2027).
   cfg must have common_name or skip_common_name set, timeout_ms is set here.
   stop (may be NULL) is asked before each further address.
   Returns 1 if connected. *tls is then the connection, otherwise the last one
   that failed (for its error) or NULL; the caller destroys it. */
int tls_connect_any(const char *host, uint16_t port, esp_tls_cfg_t *cfg, tls_connect_t *state,
                    bool (*stop)(void *), void *ctx, esp_tls_t **tls);
