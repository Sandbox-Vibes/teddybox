/* Charging, "full" from the voltage, the lock and the battery curve: the real
   charge_led.c, charge_model.c, discharge_rec.c, discharge_model.c and
   battery_pct.c. The input is a story, two bytes a step: time passes awake or
   asleep, the box is put on the station and taken off, any voltages, setup
   mode, restarts, power losses with anything in the RTC memory, a failing NVS. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../../teddybox/main/charge_led.c"
enum { MAGIC_CHG = MAGIC };
#undef MAGIC
#undef NVS_NS
#define TAG TAG_DIS
#define now_s now_s_dis
#include "../../../teddybox/main/discharge_rec.c"
#undef now_s
#undef TAG
#include "battery_pct.h"

#ifndef VERBOSE
#define VERBOSE 0 /* 1: the log of a story */
#endif
int verbose = VERBOSE;
#define BUG(...) do { fflush(stdout); fprintf(stderr, "BUG: " __VA_ARGS__); fputc('\n', stderr); abort(); } while (0)

static const uint8_t *in;
static size_t left;
static uint8_t byte(void) { return left ? left--, *in++ : 0; }

static int64_t clock_us, timer_us; /* of the RTC (starts again after a power loss), of esp_timer */
static bool station, ear, monitor, playing, nvs_bad;
static uint32_t batt_mv, chg_mv;
/* what was read asleep in this charge */
static int peak_seen, low_run;
static int64_t session; /* the charge they belong to */

static void pass(int64_t us) { clock_us += us; timer_us += us; }
int64_t esp_timer_get_time(void) { return timer_us; }
uint64_t esp_clk_rtc_time(void) { return clock_us; }
static int delays;
void vTaskDelay(int ms)
{
    pass(ms * 1000LL);
    if (++delays > 200000)
    {
        BUG("does not come back");
    }
}
bool audio_board_charger_present(void) { return station; }
bool audio_board_ears_pressed(void) { return ear && delays % 300 > 100; }
void led_init(void) {}
void led_set_rgb(float r, float g, float b) { (void)r, (void)g, (void)b; }
bool battery_probe(uint32_t *b, uint32_t *c, bool *run)
{
    *b = batt_mv;
    *c = station ? chg_mv : 0;
    if (run)
    {
        *run = monitor;
        if (!monitor && !awake && batt_mv)
        {
            if (cs.start_s != session)
            {
                session = cs.start_s;
                peak_seen = low_run = 0;
            }
            peak_seen = (int)batt_mv > peak_seen ? (int)batt_mv : peak_seen;
            low_run = peak_seen - (int)batt_mv >= CHARGE_DV_MV ? low_run + 1 : 0;
        }
    }
    return batt_mv != 0;
}
bool battery_is_charging(void) { return station; }
uint32_t battery_get_rest_mv(void) { return station ? 0 : batt_mv; }
bool pb_is_playing(void) { return playing; }
static settings_t settings = {.bat_critical_mv = 3600};
const settings_t *settings_get(void) { return &settings; }
void ha_battery_set_curve(const dis_curve_t *c) { (void)c; }
int ha_battery_percent(uint32_t mv, uint32_t crit) { return dis_percent(&curve, mv > crit ? mv - crit : 0); }

/* NVS */
static struct { bool set; uint8_t v; } nvs_lock;
static struct { bool set; uint16_t v; } nvs_full;
static struct { bool set; dis_curve_t v; } nvs_curve;
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h) { (void)ns, (void)mode; *h = 1; return nvs_bad ? ESP_FAIL : ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; if (strcmp(k, LOCK_KEY) || !nvs_lock.set) return ESP_FAIL; *v = nvs_lock.v; return ESP_OK; }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; if (!strcmp(k, LOCK_KEY)) nvs_lock.set = true, nvs_lock.v = v; return ESP_OK; }
esp_err_t nvs_get_u16(nvs_handle_t h, const char *k, uint16_t *v) { (void)h, (void)k; if (!nvs_full.set) return ESP_FAIL; *v = nvs_full.v; return ESP_OK; }
esp_err_t nvs_set_u16(nvs_handle_t h, const char *k, uint16_t v)
{
    (void)h, (void)k;
    if (v < CHARGE_FULL_MIN_MIN || v > CHARGE_FULL_MIN_MAX)
    {
        BUG("learned %u min", v);
    }
    nvs_full.set = true, nvs_full.v = v;
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { (void)h; if (!strcmp(k, "full")) nvs_full.set = false; else if (!strcmp(k, CURVE_KEY)) nvs_curve.set = false; else return ESP_FAIL; return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n)
{
    (void)h, (void)k;
    if (!nvs_curve.set || *n < sizeof(nvs_curve.v))
    {
        return ESP_FAIL;
    }
    memcpy(v, &nvs_curve.v, *n = sizeof(nvs_curve.v));
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) { (void)h, (void)k; memcpy(&nvs_curve.v, v, n); nvs_curve.set = true; return ESP_OK; }

static bool was_full;
static void check(void)
{
    if (cs.magic != MAGIC_CHG)
    {
        return;
    }
    if (cs.cap_pct > 100 || cs.last_pct > 100 || cs.start_pct > 100 || cs.cap_pct < -1 || cs.last_pct < -1 || cs.start_pct < -1)
    {
        BUG("percent: cap %d, last %d, start %d", cs.cap_pct, cs.last_pct, cs.start_pct);
    }
    for (int p = -1; p <= 100; p += 101)
    {
        int l = charge_limit_pct(p);
        if (l > p || l < -1 || (p >= 0 && l < 0))
        {
            BUG("%d %% limited to %d", p, l);
        }
    }
    bool full = dv_full();
    if (full && !was_full && session == cs.start_s && (low_run < CHARGE_DV_READINGS || vl.full_at_min < CHARGE_FULL_SESSION_MIN))
    {
        BUG("full at %d min, %d readings below the peak of %d", vl.full_at_min, low_run, peak_seen);
    }
    was_full = full;
    if (vl.magic == VLOG_MAGIC && (vl.n > VLOG_N || vl.dumped > vl.n))
    {
        BUG("%u voltages, %u written", vl.n, vl.dumped);
    }
    if (charge_lock_wake_us() > (CHARGE_UNLOCK_S + 2) * 1000000ULL)
    {
        BUG("locked, wakes in %llu s", (unsigned long long)charge_lock_wake_us() / 1000000);
    }
    for (int i = 1; i < DIS_POINTS; i++)
    {
        if (curve.mv[i] <= curve.mv[i - 1] || curve.mv[i] > 3000)
        {
            BUG("curve: %u mV at %d %%, %u before", curve.mv[i], i * 10, curve.mv[i - 1]);
        }
    }
    if (dr.n > DIS_MAX_SAMPLES)
    {
        BUG("%u samples", dr.n);
    }
}

static void start(void)
{
    locked = -1;
    awake = monitor = playing = false;
    charge_init();
    charge_station(station);
    if (charge_locked() && charge_lock_wake_us() == 0 && station)
    {
        BUG("locked on the station, no wake for it");
    }
    discharge_init();
}

static void percent(battery_pct_t *p, battery_pct_kept_t *kept)
{
    uint8_t a = byte(), b = byte();
    int raw = a % 103 - 1;
    raw = raw > 100 ? -1 : raw;
    float dt = b < 200 ? b / 10.0f : (b - 200) * 30.0f;
    bool settled = p->valid && p->age_s > 45;
    int before = p->shown, shown = battery_pct_update(p, raw, dt);
    if (raw < 0 ? shown != -1 : shown < 0 || shown > 100)
    {
        BUG("raw %d, shown %d", raw, shown);
    }
    if (raw >= 0 && settled && p->age_s > 90 && shown > before && shown < before + BATTERY_PCT_UP_MIN)
    {
        BUG("rises from %d to %d", before, shown);
    }
    if (shown >= 0)
    {
        int64_t t;
        battery_pct_keep(kept, shown, clock_us / 1000000);
        if (battery_pct_kept(kept, clock_us / 1000000, &t) != shown)
        {
            BUG("%d not kept", shown);
        }
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    in = data, left = size;
    clock_us = 1000000;
    station = ear = nvs_bad = was_full = false;
    delays = peak_seen = low_run = 0, session = -1;
    batt_mv = 3900, chg_mv = 5003;
    nvs_lock.set = nvs_full.set = nvs_curve.set = false;
    memset(&cs, 0, sizeof(cs));
    memset(&vl, 0, sizeof(vl));
    memset(&dr, 0, sizeof(dr));
    lock_s = 0;
    pass(3000000); /* the static next of the ticks */
    battery_pct_t pct = {0};
    battery_pct_kept_t kept = {0};
    start();
    while (left)
    {
        uint8_t op = byte(), v = byte();
        switch (op % 16)
        {
        case 0: /* asleep, the wakes every 5 min on the station */
        case 1:
        case 2:
            for (int i = 0; i <= v % 8; i++)
            {
                pass(station ? 298000000 : 600000000LL * (1 + v));
                start();
                /* readings within the ADC's steps around it */
                batt_mv += (op >> 4) % 4 == 1 ? 4 : (op >> 4) % 4 == 2 ? -4 : 0;
                batt_mv = batt_mv < 2000 ? 2000 : batt_mv > 5200 ? 5200 : batt_mv;
                check();
            }
            break;
        case 3: /* awake */
        case 4:
            monitor = true;
            playing = v & 1;
            for (int i = 0; i < 1 + v / 2; i++)
            {
                pass(2000000);
                batt_mv -= !station && (op & 16) && batt_mv > 3000 && i % 4 == 0;
                charge_tick();
                discharge_tick();
            }
            break;
        case 5:
            station = !station;
            if (v & 1)
            {
                pass(v * 1000000LL);
                start();
            }
            break;
        case 6:
            batt_mv = 2800 + v * 9;
            break;
        case 7:
            batt_mv += (int8_t)v;
            batt_mv = batt_mv < 2000 ? 2000 : batt_mv > 5200 ? 5200 : batt_mv;
            break;
        case 8:
            chg_mv = 4000 + v * 5;
            break;
        case 9: /* the charging light */
            ear = v & 1;
            if (station)
            {
                delays = 0;
                charge_display(1000000ULL + v * 2000000ULL);
            }
            ear = false;
            break;
        case 10: /* critical */
            discharge_critical();
            charge_lock();
            break;
        case 11: /* the power was away */
            if (v & 1)
            {
                memset(&cs, v, sizeof(cs));
                memset(&vl, v, sizeof(vl));
                memset(&dr, v, sizeof(dr));
                lock_s = (int64_t)(int8_t)byte() * (1LL << (v % 40));
                clock_us = 1000000;
                session = -1;
                was_full = false;
            }
            start();
            break;
        case 12:
            nvs_bad = v % 4 == 0;
            break;
        case 13: /* setup mode */
            monitor = false;
            charge_awake();
            for (int i = 0; i < v; i++)
            {
                pass(20000000);
                charge_station(station);
            }
            break;
        case 14:
            percent(&pct, &kept);
            break;
        case 15:
            if (v % 8 == 0)
            {
                discharge_reset();
            }
            else if (v % 8 == 1)
            {
                memset(&pct, 0, sizeof(pct));
                int64_t t;
                battery_pct_set_prior(&pct, battery_pct_kept(&kept, clock_us / 1000000, &t));
            }
            else
            {
                /* a curve or time from an older firmware */
                nvs_full.set = true, nvs_full.v = v * 5;
            }
            break;
        }
        check();
    }
    return 0;
}
