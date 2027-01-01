#pragma once
#include <arpa/inet.h>
#include <netdb.h>
/* the DNS of sim.c */
int sim_getaddrinfo(const char *host, const char *service, const struct addrinfo *hints, struct addrinfo **res);
void sim_freeaddrinfo(struct addrinfo *res);
#define getaddrinfo sim_getaddrinfo
#define freeaddrinfo sim_freeaddrinfo
