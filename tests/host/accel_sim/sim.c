/* Tilt gestures (accel_handle_angle) against angle sequences, as the
   accelerometer task feeds them (one sample per ACCEL_LOOP_MS). A box resting
   at an angle must not seek; a tilt out of the upright position must. */
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include "accel.h"
#include "lis3dh.h"
#include "settings.h"
#include "tones.h"
#include "playback.h"

int sim_verbose;
static int seeks, chapters;
int64_t esp_timer_get_time(void) { return 0; }
/* a figure plays: 0 chapters = nothing or a system sound */
static int count = 4;
static bool waiting;
esp_err_t pb_seek(int b) { seeks += b > 0 ? 1 : -1; return ESP_OK; }
esp_err_t pb_seek_chapter(int d) { chapters += d; return ESP_OK; }
esp_err_t pb_set_chapter(int c) { (void)c; return ESP_OK; }
int pb_get_chapter_count(void) { return count; }
bool pb_is_waiting(void) { return waiting; }
void rtnl_event(int e) { (void)e; }
static settings_t st = {3, 5, 0};
const settings_t *settings_get(void) { return &st; }
esp_err_t lis3dh_get_reg(lis3dh_t a, uint8_t b, uint8_t *c) { (void)a; (void)b; (void)c; return 0; }
esp_err_t lis3dh_setup_click(lis3dh_t a, int b) { (void)a; (void)b; return 0; }
esp_err_t lis3dh_read_burst(lis3dh_t a, uint8_t b, uint8_t *c, int d) { (void)a; (void)b; (void)c; (void)d; return 0; }

void accel_handle_angle(float roll, float pitch, float tilt);

/* a hand that wobbles: n samples around (roll, pitch), smooth noise with this
   standard deviation in degrees, tilt angle of level 3 (30 degrees) */
static unsigned rnd = 1;
static double uniform(void) { return ((rnd = rnd * 1103515245u + 12345u) >> 8) % 65536 / 65536.0; }
static void hand(float roll, float pitch, double sd, int n)
{
    static double wr, wp;
    for (int i = 0; i < n; i++)
    {
        double a = 0, b = 0;
        for (int k = 0; k < 12; k++)
            a += uniform(), b += uniform();
        wr = wr * 0.9 + sd * 0.436 * (a - 6);
        wp = wp * 0.9 + sd * 0.436 * (b - 6);
        accel_handle_angle(roll + wr, pitch + wp, 30);
    }
}

/* n samples at (roll, pitch), tilt angle of level 5 (20 degrees) */
static void hold(float roll, float pitch, int n)
{
    for (int i = 0; i < n; i++)
        accel_handle_angle(roll, pitch, 20);
}

static int fails;
static void check(const char *what, int ok)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}

int main(int argc, char **argv)
{
    sim_verbose = argc > 1;
    /* 1: resting at an angle from the start (the box in a bed) */
    hold(-22, 22, 2000);
    check("resting tilted from the start: no seek", seeks == 0 && chapters == 0);
    /* 2: upright, then tilted on purpose and held: seeks forward, repeated */
    hold(0, 0, 50);
    seeks = 0;
    hold(-22, 22, 101);
    check("upright, then tilted and held: seeks forward, one step a second", seeks == 5);
    /* 3: back upright, tilted backwards */
    hold(0, 0, 50);
    seeks = 0;
    hold(22, -22, 101);
    check("upright, then tilted the other way: seeks back", seeks == -5);
    /* 4: chapter gesture still works */
    hold(0, 0, 50);
    chapters = 0;
    hold(-22, -22, 50);
    check("upright, then tilted forward: one chapter on", chapters == 1);
    /* 5: lifted, then put down at an angle (not via upright) */
    hold(0, 0, 50);
    hold(-60, 70, 60); /* carried for 3 s */
    seeks = 0;
    hold(-22, 22, 1000);
    check("carried and put down at an angle: no seek", seeks == 0);
    /* 6: a slow but deliberate tilt (through intermediate angles in 0.5 s) */
    hold(0, 0, 50);
    seeks = 0;
    hold(-8, 6, 5);
    hold(-15, 14, 5);
    hold(-22, 22, 100);
    check("slow deliberate tilt (0.5 s): seeks", seeks >= 3);
    /* 7: the tones of the original (#214), one per jump and step */
    tones_take(false);
    hold(0, 0, 50);
    check("upright: no tone", tones_take(false) == -1);
    hold(-22, 22, ACCEL_STABLE_DELAY + 5);
    check("wind forward: tone", tones_take(false) == TONES_WIND_FORWARD);
    hold(-22, 22, ACCEL_SEEK_REPEAT + 1);
    check("next step: tone again", tones_take(false) == TONES_WIND_FORWARD);
    hold(0, 0, 50);
    tones_take(false);
    hold(22, -22, ACCEL_STABLE_DELAY + 5);
    check("wind back: tone", tones_take(false) == TONES_WIND_BACK);
    hold(0, 0, 50);
    tones_take(false);
    hold(-22, -22, 50);
    check("next chapter: tone", tones_take(false) == TONES_CHAPTER_NEXT);
    hold(0, 0, 50);
    hold(22, 22, 50);
    check("previous chapter: tone", tones_take(false) == TONES_CHAPTER_PREV);
    count = 0;
    hold(0, 0, 50);
    hold(-22, -22, 50);
    check("no figure or a system sound: no tone", tones_take(false) == -1);
    waiting = true;
    hold(0, 0, 50);
    hold(-22, -22, 50);
    check("figure waits for its download: tone", tones_take(false) == TONES_CHAPTER_NEXT);
    /* 8: a hand does not hold the angle: winding goes on through a wobble,
       both ways (log 29: one step, then nothing until upright again) */
    count = 4;
    for (int dir = 1; dir >= -1; dir -= 2)
    {
        int steps = 0, steep = 0, wrong = 0, short_ok = 0;
        for (int t = 0; t < 200; t++)
        {
            hand(0, 0, 2, 40);
            seeks = chapters = 0;
            hand(-25 * dir, 25 * dir, 6, 100);
            steps += seeks * dir;
            wrong += chapters != 0;
            hand(0, 0, 2, 40);
            seeks = 0;
            hand(-30 * dir, 30 * dir, 3, 20);
            hand(-48 * dir, 48 * dir, 3, 80); /* steeper than the window */
            steep += seeks * dir;
            /* upright again ends it at once: several short tilts in a row */
            for (int k = 0; k < 4; k++)
            {
                hand(0, 0, 3, 12);
                seeks = 0;
                hand(-30 * dir, 30 * dir, 3, 18);
                short_ok += seeks * dir == 1;
            }
        }
        if (sim_verbose)
            printf("  %+d: wobble %.2f steps, steep %.2f, wrong %d, short %d/800\n", dir, steps / 200.0, steep / 200.0, wrong, short_ok);
        check(dir > 0 ? "wobbling hand, 5 s forward: 4 to 5 steps" : "wobbling hand, 5 s back: 4 to 5 steps", steps >= 800 && steps <= 1000 && wrong == 0);
        check("held steeper: goes on", steep >= 800);
        check("short tilts in a row: one step each", short_ok >= 760);
    }
    /* 9: winding ends upright or when the box is carried away */
    hold(0, 0, 50);
    hold(-22, 22, 30);
    hold(0, 0, 2 + ACCEL_WIND_TOLERANCE);
    seeks = 0;
    hold(0, 0, 200);
    hold(-22, 22, ACCEL_STABLE_DELAY + 5);
    hold(-100, 30, 10);
    seeks = 0;
    hold(-100, 30, 100);
    hold(-22, 22, 200);
    check("upright, or carried and put down at an angle: winding ends", seeks == 0);
    /* 10: put down after winding, without being upright (log 31: wound on to
       the end). On its side: roll 90, pitch 45, a little noise. */
    for (int dir = 1; dir >= -1; dir -= 2)
    {
        int on_side = 0, slanted = 0, endless = 0, far = 0;
        for (int t = 0; t < 200; t++)
        {
            hand(0, 0, 2, 40);
            hand(-30 * dir, 30 * dir, 4, 60);
            for (int k = 1; k <= 8; k++)
                hand(-(30 + 7.5 * k) * dir, (30 + 1.9 * k) * dir, 2, 1);
            seeks = 0;
            hand(-(88 + t % 5) * dir, (43 + t % 5) * dir, 0.3, 600);
            on_side += seeks * dir;
            /* against a cushion, still tilted to that side: only the noise of
               the sensor (4 mg, 0.25 degrees), each sample on its own */
            float r = -20 - t % 40, p = 20 + t % 25;
            hand(0, 0, 2, 40);
            hand(-30 * dir, 30 * dir, 4, 60);
            seeks = 0;
            for (int i = 0; i < 600; i++)
                accel_handle_angle((r + 0.6 * (uniform() - uniform())) * dir, (p + 0.6 * (uniform() - uniform())) * dir, 30);
            slanted = seeks * dir > slanted ? seeks * dir : slanted;
            seeks = 0;
            for (int i = 0; i < 1000; i++)
                accel_handle_angle((r + 0.6 * (uniform() - uniform())) * dir, (p + 0.6 * (uniform() - uniform())) * dir, 30);
            endless += seeks != 0;
            /* a very calm hand for a minute, drifting 0.25 degrees a second
               as in log 32, where the first version stopped after 5 steps */
            hand(0, 0, 2, 40);
            seeks = 0;
            r = -30, p = 30;
            for (int i = 0; i < 1200; i++)
            {
                if (i % 20 == 0)
                {
                    r += 0.6 * (uniform() - uniform()) + (-30 - r) * 0.02;
                    p += 0.6 * (uniform() - uniform()) + (30 - p) * 0.02;
                }
                accel_handle_angle(r * dir, p * dir, 30);
            }
            far += seeks * dir >= 59;
        }
        if (sim_verbose)
            printf("  %+d: on its side %d in 200, slanted at most %d, endless %d, a minute in a calm hand %d/200\n", dir, on_side, slanted, endless, far);
        check("put down on its side after winding: ends at once", on_side <= 20);
        check("put down slanted after winding: ends after about 20 s", slanted <= 23 && endless == 0);
        check("calm hand for a minute: goes on", far >= 195);
    }
    printf(fails ? "  accel_sim: %d failed\n" : "  accel_sim: all ok\n", fails);
    return fails != 0;
}
