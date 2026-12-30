#pragma once
#include <sys/socket.h>
#include <sys/time.h>
int sim_setsockopt(int fd, int option, const struct timeval *tv);
#define setsockopt(fd, level, option, value, len) ((void)(level), sim_setsockopt(fd, option, value))
