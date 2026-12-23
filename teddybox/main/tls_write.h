#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_tls.h"

/*
 * Writes all of buf. Gives up when nothing could be sent for
 * TLS_WRITE_STALL_MS: with a dead peer the socket's send timeout (10 s,
 * timeout_ms of the connection) comes back as WANT_WRITE again and again.
 * Repeated without a limit, the caller would keep the TLS slot (tls_slot.h)
 * and block every other connection. Since one write can already take the
 * 10 s, a stalled connection is given up after about that long, within the
 * 20 s a cloud request waits for the slot.
 */
#define TLS_WRITE_STALL_MS 5000
bool tls_write_all(esp_tls_t *tls, const void *buf, size_t len);
