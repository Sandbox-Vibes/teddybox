#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
/* only the estimator from battery.c */
static bool playing_now;
bool pb_is_playing(void) { return playing_now; }
#define static_assert _Static_assert
#define battery_task battery_task_unused
#define battery_init battery_init_unused
#include "battery_copy.c"
int fails;
static uint32_t filt;
/* like battery_poll: IIR (3 old + 1 new) / 4 */
static void step(bool play, uint32_t mv, int n) { playing_now = play; for (int i = 0; i < n; i++) { filt = filt ? (filt * 3 + mv) / 4 : mv; update_rest(filt); } }
static void expect(const char *what, uint32_t want)
{
    int ok = (int)rest_mv >= (int)want - 3 && (int)rest_mv <= (int)want + 3;
    fails += !ok;
    printf("%s %-50s rest %u (want %u)\n", ok ? "ok  " : "FAIL", what, rest_mv, want);
}
#include <unistd.h>
#include <sys/wait.h>
/* a fresh start in its own process: update_rest keeps its state in statics */
static int boot_scenario(void)
{
    /* power on with the rest reading of battery_init (log/HA 14 Dec): 3.82 V
       at rest; startup sound, WiFi and the tonie pull it to 3.78 V */
    seed_rest(3820);       expect("power on: rest reading before any load", 3820);
    step(true, 3780, 2);   expect("startup sound: keep the rest reading", 3820);
    step(false, 3800, 2);  expect("short pause before the tonie", 3820);
    step(true, 3780, 6);   expect("tonie starts, settling: rest reading", 3820);
    step(true, 3780, 20);  expect("tonie settled: sag measured against it", 3820);
    step(true, 3760, 30);  expect("playing, battery drains 20 mV", 3800);

    return fails;
}

int main(void)
{
    pid_t pid = fork();
    if (pid == 0)
    {
        int r = boot_scenario();
        fflush(stdout);
        _exit(r);
    }
    int wst = 0;
    waitpid(pid, &wst, 0);
    fails += WIFEXITED(wst) ? WEXITSTATUS(wst) : 1;
    /* box starts playing at once: no sag known yet -> loaded value */
    step(true, 3700, 20);  expect("boot while playing, sag unknown", 3700);
    step(false, 3760, 2);  expect("idle, still settling: last estimate", 3700);
    step(false, 3760, 20); expect("idle settled (sag measured ~60)", 3760);
    step(true, 3700, 2);   expect("playing again, settling: keep idle value", 3760);
    step(true, 3700, 20);  expect("playing, sag added back", 3760);
    step(true, 3680, 30);  expect("playing, battery drains 20 mV", 3740);
    charging = true;  step(true, 4600, 5);  expect("charging -> unknown", 0);
    charging = false; filt = 0; step(true, 4040, 30); expect("after the charger, playing: old sag used", 4100);

    /* state with confirmation, readings every 2 s through the same IIR filter */
    charging = false;
    const settings_t *st = settings_get();
    battery_state_t bs = BATTERY_UNKNOWN;
    uint32_t f = 0;
#define FEED(mv, secs) for (int i_ = 0; i_ < (secs) / 2; i_++) { f = f ? (f * 3 + (mv)) / 4 : (mv); bs = classify(bs, f, charging, st); }
#define STATE(what, want) do { int ok_ = bs == (want); fails += !ok_; printf("%s %-50s %s\n", ok_ ? "ok  " : "FAIL", what, battery_state_name(bs)); } while (0)
    /* the box from the report: 3.75 V idle, 3.65 V for ~25 s when a tonie
       starts (download, WiFi, amplifier), then 3.72 V for an hour */
    FEED(3750, 60); STATE("idle at 3.75 V", BATTERY_OK);
    FEED(3650, 26); STATE("start of a tonie: 26 s at 3.65 V", BATTERY_OK);
    FEED(3720, 3600); STATE("an hour at 3.72 V", BATTERY_OK);
    /* a really low battery: below 3.67 V for minutes */
    FEED(3650, 50); STATE("50 s at 3.65 V: not yet", BATTERY_OK);
    FEED(3650, 30); STATE("80 s at 3.65 V: low", BATTERY_LOW);
    FEED(3690, 600); STATE("idle, recovers to 3.69 V: still low (hysteresis)", BATTERY_LOW);
    FEED(3720, 30); STATE("above 3.70 V: ok again", BATTERY_OK);
    /* critical: a short dip does not shut down, a lasting one does */
    FEED(3550, 12); STATE("12 s at 3.55 V: no shutdown", BATTERY_OK);
    FEED(3650, 20);
    FEED(3550, 40); STATE("40 s at 3.55 V: critical", BATTERY_CRITICAL);
    FEED(3650, 20); STATE("stays critical below the upper threshold", BATTERY_CRITICAL);
    charging = true; FEED(4600, 4); STATE("charger: ok", BATTERY_OK);
    charging = false; f = 0; FEED(2000, 10); STATE("implausible reading: unknown", BATTERY_UNKNOWN);
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails;
}
const settings_t *settings_get(void){static settings_t s={3600,3670,3700};return &s;}
