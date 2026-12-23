#pragma once
#include <stdint.h>
typedef struct OpusDecoder OpusDecoder;
#define OPUS_RESET_STATE 4028
int opus_decoder_get_size(int channels);
int opus_decoder_init(OpusDecoder *st, int rate, int channels);
int opus_decoder_ctl(OpusDecoder *st, int request, ...);
int opus_packet_get_nb_samples(const unsigned char *p, int len, int rate);
int opus_decode(OpusDecoder *st, const unsigned char *data, int len, int16_t *pcm, int frame_size, int fec);
const char *opus_strerror(int error);
