/* Tilt gestures (accel_handle_angle) against angle sequences, as the
   accelerometer task feeds them (one sample per ACCEL_LOOP_MS). A box resting
   at an angle must not seek; a tilt out of the upright position must. */
#include <stdio.h>
#include <stdint.h>
#include "accel.h"
#include "lis3dh.h"
#include "settings.h"

int sim_verbose;
static int seeks, chapters;
int64_t esp_timer_get_time(void) { return 0; }
void pb_seek(int b) { seeks += b > 0 ? 1 : -1; }
void pb_seek_chapter(int d) { chapters += d; }
void pb_set_chapter(int c) { (void)c; }
void rtnl_event(int e) { (void)e; }
static settings_t st = {3, 5, 0};
const settings_t *settings_get(void) { return &st; }
esp_err_t lis3dh_get_reg(lis3dh_t a, uint8_t b, uint8_t *c) { (void)a; (void)b; (void)c; return 0; }
esp_err_t lis3dh_setup_click(lis3dh_t a, int b) { (void)a; (void)b; return 0; }
esp_err_t lis3dh_read_burst(lis3dh_t a, uint8_t b, uint8_t *c, int d) { (void)a; (void)b; (void)c; (void)d; return 0; }

void accel_handle_angle(float roll, float pitch, float tilt);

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
    hold(-22, 22, 100);
    check("upright, then tilted and held: seeks forward, repeated", seeks >= 3);
    /* 3: back upright, tilted backwards */
    hold(0, 0, 50);
    seeks = 0;
    hold(22, -22, 100);
    check("upright, then tilted the other way: seeks back", seeks <= -3);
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
    printf(fails ? "  accel_sim: %d failed\n" : "  accel_sim: all ok\n", fails);
    return fails != 0;
}
