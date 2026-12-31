/* runs the real dac3100.c against a register model and checks it against the
 * values the original firmware writes (read from the flash dump) */
#include <string.h>
#include <assert.h>
#include <pthread.h>
#include <time.h>
#include <math.h>
#include "i2c_bus.h"
#include "dac3100.h"

static uint8_t regs[256][128], page;
static int headset;
static int writes_to_coef_pages, coef_writes_while_dac_on;

/* another task asks for the overflow flags right before the n-th access to
   the DAC; it gets 1 ms, with the lock it is done only after the sequence */
static int access_no, disturb_at;
static bool disturb_running;
static volatile bool disturb_done;
static pthread_t disturber;
static void *disturb_task(void *arg)
{
    dac3100_overflow_flags();
    disturb_done = true;
    return NULL;
}
static void access_hook(void)
{
    if (disturb_running || !disturb_at || ++access_no != disturb_at) return;
    disturb_running = true;
    disturb_done = false;
    pthread_create(&disturber, NULL, disturb_task, NULL);
    for (int i = 0; i < 20 && !disturb_done; i++) nanosleep(&(struct timespec){.tv_nsec = 50000}, NULL);
}
/* the n-th transfer is disturbed (once) */
static int transfer_no, disturbed_transfer;
i2c_bus_handle_t i2c_bus_create(int port, i2c_config_t *c) { return (void *)1; }
esp_err_t i2c_bus_write_bytes(i2c_bus_handle_t h, int addr, uint8_t *reg, int rl, uint8_t *d, int dl)
{
    access_hook();
    if (++transfer_no == disturbed_transfer) return ESP_FAIL;
    assert(addr == 0x18 || addr == (0x18 << 1) || addr == 0x30);
    if (*reg == 0) page = *d; else regs[page][*reg & 0x7f] = *d;
    if (page >= 8 && page <= 9 && *reg) { writes_to_coef_pages++; if (regs[0][63] & 0xC0) coef_writes_while_dac_on++; }
    return ESP_OK;
}
esp_err_t i2c_bus_read_bytes(i2c_bus_handle_t h, int addr, uint8_t *reg, int rl, uint8_t *d, int dl)
{
    access_hook();
    if (++transfer_no == disturbed_transfer) return ESP_FAIL;
    *d = (page == 0 && *reg == 67) ? (headset ? 0x20 : 0) : regs[page][*reg & 0x7f];
    return ESP_OK;
}
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    audio_hal_codec_config_t cfg = {0};
    dac3100_init(&cfg);
    CHECK(dac3100_get_output() == DAC3100_OUT_SPEAKER, "speaker after init");
    CHECK(regs[0][60] == 0x19, "PRB_P25");
    /* clocks within the data sheet limits at BCLK 1.536 MHz: PLL 98.3, DAC_CLK 49.152, DAC_MOD_CLK 6.144 MHz */
    CHECK(regs[0][4] == 0x07 && regs[0][5] == 0x92 && regs[0][6] == 0x20, "PLL BCLK x 2 x 32");
    CHECK(regs[0][11] == 0x82 && regs[0][12] == 0x88 && regs[0][13] == 0x00 && regs[0][14] == 0x80, "NDAC 2, MDAC 8, DOSR 128");
    CHECK(regs[0][63] == 0xFD, "speaker mono mix 0x%02x", regs[0][63]);
    CHECK(regs[1][32] == 0x86, "class-D on");
    CHECK(regs[1][31] == 0x00, "HP drivers off, got 0x%02x", regs[1][31]);
    CHECK(regs[1][38] == 0x92, "speaker analog -9 dB");
    CHECK(regs[1][42] == 0x00, "muted after init");
    dac3100_set_mute(false);
    CHECK(regs[1][42] == 0x04, "speaker driver 6 dB unmuted, got 0x%02x", regs[1][42]);

    /* the 16 steps of the original: walk them like the ears do */
    static const int8_t spk[16] = {-40, -37, -34, -31, -28, -25, -22, -18, -15, -12, -9, -6, -3, 0, 3, 5};
    static const int8_t hp[16] = {-40, -36, -32, -28, -26, -24, -22, -20, -18, -16, -14, -12, -10, -8, -6, -4};
    int v = 0, steps = 0;
    dac3100_set_volume(v);
    CHECK((int8_t)regs[0][65] == -40, "min -20 dB");
    while ((v = dac3100_volume_step(v, 1)) >= 0)
    {
        steps++;
        dac3100_set_volume(v);
        CHECK((int8_t)regs[0][65] == spk[steps] && regs[0][66] == regs[0][65], "step %d: %d %% -> %d", steps, v, (int8_t)regs[0][65]);
        if (steps == 15) CHECK(v == 100, "top step is 100 %%, got %d", v);
    }
    CHECK(steps == 15, "15 steps up, got %d", steps);
    CHECK(dac3100_volume_step(100, 1) == -1 && dac3100_volume_step(0, -1) == -1, "limits");
    for (int p = 0; p <= 100; p++) CHECK(dac3100_volume_index(dac3100_volume_percent(dac3100_volume_index(p))) == dac3100_volume_index(p), "round trip %d", p);
    int down = 100, n = 0; while ((down = dac3100_volume_step(down, -1)) >= 0) n++;
    CHECK(n == 15, "15 steps down");
    /* a HA value between steps moves to the neighbouring step */
    CHECK(dac3100_volume_step(55, 1) == dac3100_volume_percent(9), "55 %% up -> step 9");

    /* headphones: other path off, stereo, own table, mute state kept */
    dac3100_set_volume(100);
    dac3100_set_output(DAC3100_OUT_HEADPHONE);
    CHECK(regs[0][63] == 0xD5, "HP stereo");
    CHECK(regs[1][32] == 0x00 && regs[1][42] == 0x00, "speaker off");
    CHECK(regs[1][31] == 0xC2 && regs[1][36] == 0x92 && regs[1][37] == 0x92, "HP on");
    CHECK(regs[1][40] == 0x06 && regs[1][41] == 0x06, "HP unmuted (was unmuted)");
    CHECK((int8_t)regs[0][65] == hp[15], "HP max -2 dB, got %d", (int8_t)regs[0][65]);
    dac3100_set_mute(true);
    CHECK(regs[1][40] == 0x02 && regs[1][41] == 0x02 && regs[1][42] == 0, "HP muted");
    dac3100_set_output(DAC3100_OUT_SPEAKER);
    CHECK(regs[1][42] == 0x00 && regs[1][32] == 0x86 && regs[1][31] == 0, "back to speaker, still muted");
    CHECK((int8_t)regs[0][65] == spk[15], "speaker table again");

    /* beep: right follows left, level follows volume */
    dac3100_tone(800, 20, false);
    CHECK(regs[0][72] == 0x80 && (regs[0][71] & 0x80), "beep start");
    CHECK((regs[0][71] & 0x3F) == 0, "beep at +2.5 dB volume -> level 0");
    dac3100_set_volume(0); dac3100_tone(800, 20, false);
    CHECK((regs[0][71] & 0x3F) == 42, "beep at -20 dB -> 42, got %d", regs[0][71] & 0x3F);

    /* headset at boot */
    memset(regs, 0, sizeof(regs)); headset = 1;
    dac3100_init(&cfg);
    CHECK(dac3100_get_output() == DAC3100_OUT_HEADPHONE && regs[0][63] == 0xD5 && regs[1][32] == 0, "headset at boot");

    CHECK(coef_writes_while_dac_on == 0, "coefficients only written with the DAC off (%d)", coef_writes_while_dac_on);

    /* EQ: speaker gets the designed biquads (left = right), headphones the flat defaults */
    headset = 0; memset(regs, 0, sizeof(regs)); dac3100_init(&cfg);
    dac3100_biquad_t bq[SPEAKER_EQ_BIQUADS];
    speaker_eq_design(SPEAKER_EQ_DEFAULT, 48000, bq);
    CHECK(dac3100_get_speaker_eq() == SPEAKER_EQ_DEFAULT, "default EQ");
    CHECK((int16_t)(regs[8][2] << 8 | regs[8][3]) == bq[0].n0 && (int16_t)(regs[8][10] << 8 | regs[8][11]) == bq[0].d2 && (int16_t)(regs[8][8] << 8 | regs[8][9]) == bq[0].d1, "biquad A left");
    CHECK((int16_t)(regs[8][66] << 8 | regs[8][67]) == bq[0].n0 && (int16_t)(regs[8][104] << 8 | regs[8][105]) == bq[3].d2, "right = left");
    CHECK(regs[0][63] == 0xFD, "DAC back on after EQ");
    dac3100_set_output(DAC3100_OUT_HEADPHONE);
    CHECK(regs[8][2] == 0x7F && regs[8][3] == 0xFF && regs[8][4] == 0 && regs[8][12] == 0x7F, "headphones flat");
    dac3100_set_output(DAC3100_OUT_SPEAKER);
    dac3100_set_mute(false);
    dac3100_set_speaker_eq(SPEAKER_EQ_OFF);
    CHECK(regs[8][2] == 0x7F && regs[8][3] == 0xFF, "EQ off on the fly");
    CHECK(regs[0][63] == 0xFD && regs[1][42] == 0x04, "playing again, unmuted");
    dac3100_set_speaker_eq(SPEAKER_EQ_LOWCUT);
    speaker_eq_design(SPEAKER_EQ_LOWCUT, 48000, bq);
    CHECK((int16_t)(regs[8][12] << 8 | regs[8][13]) == bq[1].n0 && regs[8][22] == 0x7F, "lowcut: A,B set, C flat");
    CHECK(coef_writes_while_dac_on == 0, "still never written with the DAC on");
    CHECK(dac3100_set_speaker_eq(7) != ESP_OK, "invalid mode");

    /* lowest step: down to -40 dB (lower is clamped), "silent" only for step 0 */
    dac3100_set_volume_min(DAC3100_VOL_MIN_DEFAULT);
    int orig7 = dac3100_volume_half_db(7), orig50 = dac3100_volume_half_db(50);
    CHECK(dac3100_volume_half_db(0) == -40 && orig7 == -37, "original steps: %d %d", dac3100_volume_half_db(0), orig7);
    dac3100_set_volume_min(-80);
    CHECK(dac3100_volume_half_db(0) == -80 && dac3100_volume_half_db(50) == orig50, "-40 dB: lowest -80, middle unchanged");
    dac3100_set_volume_min(-126);
    CHECK(dac3100_volume_half_db(0) == -80, "below -40 dB clamped, got %d", dac3100_volume_half_db(0));
    dac3100_set_volume_min(DAC3100_VOL_MIN_MUTE);
    CHECK(dac3100_volume_half_db(0) == -127 && dac3100_volume_half_db(7) == orig7, "silent: step 0 off, step 1 as the original (%d)",
          dac3100_volume_half_db(7));
    dac3100_set_volume_min(DAC3100_VOL_MIN_DEFAULT);

    /* output switched while another task uses the DAC, at every point: the
       same registers as without it */
    static uint8_t want[2][256][128];
    int wrong = 0, points = 0;
    dac3100_set_volume(50);
    for (int hp = 0; hp < 2; hp++)
    {
        dac3100_set_output(hp ? DAC3100_OUT_SPEAKER : DAC3100_OUT_HEADPHONE);
        dac3100_set_output(hp ? DAC3100_OUT_HEADPHONE : DAC3100_OUT_SPEAKER);
        memcpy(want[hp], regs, sizeof(regs));
    }
    for (int hp = 0; hp < 2; hp++)
    {
        for (int at = 1;; at++)
        {
            disturb_at = 0;
            dac3100_set_output(hp ? DAC3100_OUT_SPEAKER : DAC3100_OUT_HEADPHONE);
            memcpy(regs, want[!hp], sizeof(regs));
            access_no = 0;
            disturb_at = at;
            dac3100_set_output(hp ? DAC3100_OUT_HEADPHONE : DAC3100_OUT_SPEAKER);
            bool hit = disturb_running;
            if (!hit) break;
            pthread_join(disturber, NULL);
            disturb_running = false;
            points++;
            wrong += memcmp(regs, want[hp], sizeof(regs)) != 0;
        }
    }
    CHECK(points > 300 && wrong == 0, "output switched with another task in between: %d of %d points wrong", wrong, points);
    /* every single transfer disturbed once while the output is switched: the
       registers have to be the same as without */
    static uint8_t whole[256][128];
    int transfers = 0;
    for (int n = 0; n == 0 || n <= transfers; n++)
    {
        headset = 0;
        dac3100_set_output(DAC3100_OUT_SPEAKER);
        transfer_no = 0, disturbed_transfer = n;
        dac3100_set_output(DAC3100_OUT_HEADPHONE);
        dac3100_set_output(DAC3100_OUT_SPEAKER);
        disturbed_transfer = 0;
        if (n == 0) { memcpy(whole, regs, sizeof(whole)); transfers = transfer_no; }
        CHECK(!memcmp(whole, regs, sizeof(whole)), "transfer %d of %d disturbed", n, transfers);
    }
    CHECK(transfers > 50, "%d transfers", transfers);
    /* tones of the charger sound (#112): sin/cos, length, fade as the original */
    dac3100_set_volume(50);
    uint32_t t1 = dac3100_tone(587, 95, false);
    int len = regs[0][73] << 16 | regs[0][74] << 8 | regs[0][75], lvl = regs[0][71] & 0x3F;
    CHECK(len == 95 * 48 && lvl > 0 && lvl < 0x3F, "tone length %d, level %d", len, lvl);
    double f = atan2((int16_t)(regs[0][76] << 8 | regs[0][77]), (int16_t)(regs[0][78] << 8 | regs[0][79])) * 48000 / 2 / M_PI;
    CHECK(fabs(f - 587) < 0.5, "tone 1: %.2f Hz", f);
    uint32_t t2 = dac3100_tone(880, 1470, false);
    f = atan2((int16_t)(regs[0][76] << 8 | regs[0][77]), (int16_t)(regs[0][78] << 8 | regs[0][79])) * 48000 / 2 / M_PI;
    CHECK(fabs(f - 880) < 0.5, "tone 2: %.2f Hz", f);
    CHECK((regs[0][73] << 16 | regs[0][74] << 8 | regs[0][75]) == 1470 * 48, "tone 2 length");
    CHECK(!dac3100_tone_fade(t1, 10, 1470), "tone 1 is over");
    CHECK(dac3100_tone_fade(t2, 0, 1470) && regs[0][71] == (0x80 | lvl), "fade starts at the beep level");
    int prev = lvl;
    for (int ms = 20; ms < 1470; ms += 20)
    {
        CHECK(dac3100_tone_fade(t2, ms, 1470) && (regs[0][71] & 0x3F) >= prev && (regs[0][71] & 0x3F) - prev <= 1, "fade at %d ms", ms);
        prev = regs[0][71] & 0x3F;
    }
    CHECK(prev >= 0x3E, "fade ends at the lowest level, got %d", prev);
    dac3100_tone(800, 20, false);
    int beep = regs[0][71];
    CHECK(!dac3100_tone_fade(t2, 500, 1470) && regs[0][71] == beep, "an ear beep ends the fade");
    /* soft tones: the level of three volume steps lower, as the original for winding */
    for (int step = 0; step < DAC3100_VOL_STEPS; step++)
    {
        dac3100_set_volume(dac3100_volume_percent(step > 3 ? step - 3 : 0));
        dac3100_tone(784, 100, false);
        int want = regs[0][71];
        dac3100_set_volume(dac3100_volume_percent(step));
        dac3100_tone(784, 100, true);
        CHECK(regs[0][71] == want, "soft tone at step %d: %02X, want %02X", step, regs[0][71], want);
    }
    printf("dac3100: %s\n", fails ? "FAILED" : "all tests ok");
    return fails != 0;
}
