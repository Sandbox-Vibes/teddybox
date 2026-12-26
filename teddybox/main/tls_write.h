#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_tls.h"

/*
 * Sending on a TLS connection that may be dead (peer gone without a word,
 * WiFi out of range): give it up instead of keeping the TLS slot
 * (tls_slot.h), which blocks every other connection.
 *
 * With a dead peer the socket's send timeout comes back as WANT_WRITE again
 * and again. tls_write_all() gives up when nothing could be sent for
 * TLS_WRITE_STALL_MS. lwIP uses the send timeout three times on the way: for
 * the rest of a partly sent record, for the next try, and in close(). With
 * the 10 s of esp-tls (timeout_ms) that took 44 s in QEMU, longer than the
 * 20 s a cloud request waits for the slot. So after connecting,
 * tls_send_timeout() makes it short; receiving has its own, tls_receive_timeout().
 */
#define TLS_WRITE_STALL_MS 5000
#define TLS_SEND_TIMEOUT_MS 2000
/* after a successful connect */
void tls_send_timeout(esp_tls_t *tls);
/* esp_tls_conn_read() comes back with WANT_READ after ms without data */
void tls_receive_timeout(esp_tls_t *tls, int ms);
bool tls_write_all(esp_tls_t *tls, const void *buf, size_t len);
