#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * One TLS connection at a time, for its whole life (handshake, transfer,
 * close). A connection holds 10-25 KB of internal RAM; two of them, or one
 * handshake next to another open connection, did not fit next to the
 * playback (#148, log 14: the time request, the freshness check and the
 * RTNL handshake overlapped at a start, alloc(4770) failed, and the heap
 * stayed fragmented for the whole session).
 *
 * Users: the requests of the cloud task (time, freshness, claim, content
 * downloads), the RTNL connection, the connection check of the setup page
 * and the firmware download from GitHub. The figure names (plain HTTP) take
 * it too, their buffers do not fit next to a handshake.
 *
 * tls_slot_take() waits at most wait_ms and returns whether the slot was
 * taken; pass that to tls_slot_give(). A long holder (the RTNL connection)
 * checks tls_slot_wanted() and closes when someone else waits.
 */
bool tls_slot_take(const char *who, uint32_t wait_ms);
void tls_slot_give(bool taken);
/* another task waits for the slot */
bool tls_slot_wanted(void);
/* who holds the slot right now, NULL if free */
const char *tls_slot_holder(void);
