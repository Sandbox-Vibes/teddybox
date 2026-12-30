#pragma once
#include <stdbool.h>
#include <stdint.h>
bool board_headset_irq(void);
bool audio_board_ear_big(void);
bool audio_board_ear_small(void);
void audio_board_set_timer_wakeup(uint64_t us);
void audio_board_set_charger(bool on);
void audio_board_poweroff(void);
