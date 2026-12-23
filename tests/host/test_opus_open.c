/* tb_opus_dec.c, opening the decoder with too little memory (#179): every
   allocation fails once, the next open completes what was missing */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "audio_element.h"
#include "audio_mem.h"
#include "opus.h"
#include "tb_opus_dec.h"

static int fails, allocs, fail_at;
static audio_element_cfg_t cfg;
static void *element_data;
static int decoder_inits;

static void check(int ok, const char *name, int n)
{
    printf("%s %s %d\n", ok ? "ok  " : "FAIL", name, n);
    fails += !ok;
}

void *audio_malloc(size_t size) { return ++allocs == fail_at ? NULL : malloc(size); }
audio_element_handle_t audio_element_init(audio_element_cfg_t *c)
{
    static int el;
    cfg = *c;
    return (audio_element_handle_t)&el;
}
esp_err_t audio_element_setdata(audio_element_handle_t el, void *data) { (void)el; element_data = data; return ESP_OK; }
void *audio_element_getdata(audio_element_handle_t el) { (void)el; return element_data; }
audio_element_state_t audio_element_get_state(audio_element_handle_t el) { (void)el; return AEL_STATE_INIT; }
esp_err_t audio_element_set_byte_pos(audio_element_handle_t el, int64_t pos) { (void)el; (void)pos; return ESP_OK; }
esp_err_t audio_element_set_music_info(audio_element_handle_t el, int r, int c, int b) { (void)el; (void)r; (void)c; (void)b; return ESP_OK; }
esp_err_t audio_element_report_info(audio_element_handle_t el) { (void)el; return ESP_OK; }
int audio_element_input(audio_element_handle_t el, char *buf, int len) { (void)el; (void)buf; (void)len; return 0; }
int audio_element_output(audio_element_handle_t el, char *buf, int len) { (void)el; (void)buf; return len; }
int opus_decoder_get_size(int channels) { return 1000 * channels; }
int opus_decoder_init(OpusDecoder *st, int rate, int channels)
{
    (void)rate;
    memset(st, 0, opus_decoder_get_size(channels)); /* crashes on NULL like the real one */
    decoder_inits++;
    return 0;
}
int opus_decoder_ctl(OpusDecoder *st, int request, ...) { (void)st; (void)request; return 0; }
int opus_packet_get_nb_samples(const unsigned char *p, int len, int rate) { (void)p; (void)len; (void)rate; return 0; }
int opus_decode(OpusDecoder *st, const unsigned char *d, int len, int16_t *pcm, int n, int fec)
{
    (void)st; (void)d; (void)len; (void)pcm; (void)n; (void)fec;
    return 0;
}
const char *opus_strerror(int error) { (void)error; return ""; }

int main(void)
{
    for (fail_at = 1; fail_at <= 3; fail_at++)
    {
        allocs = decoder_inits = 0;
        audio_element_handle_t el = tb_opus_dec_init(1, 5);
        check(cfg.open(el) != ESP_OK && decoder_inits == 0, "open fails without memory for buffer", fail_at);
        check(cfg.open(el) == ESP_OK && decoder_inits == 1, "the next open works, buffer", fail_at);
        check(allocs == 4, "only the missing one is taken again, buffer", fail_at);
        cfg.close(el);
        check(cfg.open(el) == ESP_OK && allocs == 4, "kept for the next file, buffer", fail_at);
        cfg.destroy(el);
    }
    printf(fails ? "opus_open: %d FAILED\n" : "opus_open: all ok\n", fails);
    return fails != 0;
}
