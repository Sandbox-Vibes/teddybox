#pragma once
#include "lis3dh.h"
esp_err_t pb_seek(int blocks);
esp_err_t pb_seek_chapter(int d);
esp_err_t pb_set_chapter(int c);
int pb_get_chapter_count(void);
bool pb_is_waiting(void);
