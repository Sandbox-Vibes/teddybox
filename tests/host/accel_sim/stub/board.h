#pragma once
#include "lis3dh.h"
struct audio_board_s { lis3dh_t lis3dh; };
typedef struct audio_board_s *audio_board_handle_t;
#define LIS3DH_IRQ_GPIO 0
