#pragma once
/*
 * Audio element: Ogg/Opus (CELT only) decoder with libopus, like the original
 * firmware. Alternative to the ADF decoder (teddybox.ini "decoder = celt").
 */
#include "audio_element.h"

/* stack of the decoder task (libopus works on the stack): 11 KB used with
   60 ms stereo frames on the box (27 Nov), up to 16 KB measured earlier */
/* 11.7 KB used at most: "stack unused" never below 6756 of 18 KB in 4268
   readings over 20 SD card logs (v0.7.5-v0.7.7, many tonies). 14 KB keeps
   2.6 KB spare. The stack is one block allocated at every playback start:
   with 18 KB it once failed with 30 KB free but the largest block 15 KB
   (log 15, "Error creating task dec"; #88). */
#define TB_OPUS_TASK_STACK (14 * 1024)
audio_element_handle_t tb_opus_dec_init(int task_core, int task_prio);
/* microseconds spent in opus_decode() and decoded samples since start */
void tb_opus_dec_stats(uint64_t *decode_us, uint64_t *samples);
