#pragma once
#include <stdint.h>
int taskwatch_add(const char *name, uint32_t timeout_ms);
void taskwatch_feed(int id);
