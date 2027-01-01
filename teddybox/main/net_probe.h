#pragma once
#include <stdbool.h>
#include <stdint.h>

/* true if something accepts TCP connections at host:port within timeout_ms (the
   name lookup comes on top). Says nothing about who answers. */
bool net_probe(const char *host, uint16_t port, int timeout_ms);
