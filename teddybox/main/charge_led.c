#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_private/esp_clk.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "board.h"
#include "led.h"
#include "battery.h"
#include "settings.h"
#include "mqtt_ha_payload.h"
#include "charge_model.h"
#include "charge_led.h"

static const char *TAG = "Charge";

#define NVS_NS "TB_CHG"
#define MAGIC 0x43484732u /* "CHG2" (cap_pct added) */
/* learn from the battery level this long after the charger was taken off
   (right after charging the voltage is still lifted) */
#define LEARN_AFTER_S (30 * 60)
/* how long after a charge the percent is capped by what the charge can have
   added (#120); the raised NiMH voltage has settled by then */
#define CAP_FOR_S (60 * 60)
/* a charge that starts again this soon after the last one ended continues it */
#define RESUME_WITHIN_S 120
/* away for less than this: the voltage has not settled again (the box asleep
   notices the station only every 5 minutes) */
#define AWAY_S (15 * 60)

/* survives deep sleep (not a power loss); times in seconds of the RTC clock */
static RTC_NOINIT_ATTR struct
{
    uint32_t magic;
    int64_t start_s, end_s;
    int16_t start_pct, last_pct;
    uint8_t active, pending;
    uint8_t ended, ended_full; /* a charge ended (for discharge_rec.c), and whether it was full (FULL_...) */
    int16_t cap_pct;            /* after the last charge: at most this many percent (-1: none) */
} cs;
/* by the time alone it may be wrong (a weak USB port charges slower, a battery
   from deep empty takes 154 instead of about 90 min, #127): shown as full, but
   the discharge after it is not learned as one from full */
#define FULL_TIME 1
#define FULL_VOLTAGE 2

static int64_t now_s(void)
{
    return (int64_t)(esp_clk_rtc_time() / 1000000ULL);
}

void charge_init(void)
{
    if (cs.magic != MAGIC)
    {
        memset(&cs, 0, sizeof(cs));
        cs.magic = MAGIC;
        cs.start_pct = cs.last_pct = -1;
        cs.cap_pct = -1;
    }
}

/* the box runs with its load although the battery monitor does not (setup) */
static bool awake;

void charge_awake(void)
{
    awake = true;
}

int64_t charge_clock_s(void)
{
    return now_s();
}

bool charge_since(int64_t t_s)
{
    return cs.magic == MAGIC && (cs.active || cs.end_s >= t_s);
}

static bool nvs_ns(nvs_handle_t *h, nvs_open_mode_t mode)
{
    esp_err_t e = nvs_open(NVS_NS, mode, h);
    if (e == ESP_ERR_NVS_NOT_INITIALIZED && nvs_flash_init() == ESP_OK)
    {
        e = nvs_open(NVS_NS, mode, h);
    }
    return e == ESP_OK;
}

bool charge_led_enabled(void)
{
    nvs_handle_t h;
    uint8_t on = 0; /* off until it is shown not to hinder charging */
    if (nvs_ns(&h, NVS_READONLY))
    {
        nvs_get_u8(h, "on", &on);
        nvs_close(h);
    }
    return on != 0;
}

void charge_led_set_enabled(bool on)
{
    if (charge_led_enabled() == on)
    {
        return;
    }
    nvs_handle_t h;
    if (nvs_ns(&h, NVS_READWRITE))
    {
        nvs_set_u8(h, "on", on);
        nvs_commit(h);
        nvs_close(h);
    }
}

bool charge_battery_test_enabled(void)
{
    if (!BATTERY_TEST_BUILT)
    {
        return false;
    }
    nvs_handle_t h;
    uint8_t on = 0;
    if (nvs_ns(&h, NVS_READONLY))
    {
        nvs_get_u8(h, "test", &on);
        nvs_close(h);
    }
    return on != 0;
}

void charge_set_battery_test(bool on)
{
    on = on && BATTERY_TEST_BUILT;
    if (charge_battery_test_enabled() == on)
    {
        return;
    }
    nvs_handle_t h;
    if (nvs_ns(&h, NVS_READWRITE))
    {
        nvs_set_u8(h, "test", on);
        nvs_commit(h);
        nvs_close(h);
    }
}

static int full_min(void)
{
    nvs_handle_t h;
    uint16_t v = CHARGE_FULL_MIN_DEFAULT;
    if (nvs_ns(&h, NVS_READONLY))
    {
        nvs_get_u16(h, "full", &v);
        nvs_close(h);
    }
    return charge_full_min_stored(v);
}

/* while charging: the battery and station voltage about every 5 minutes, to
   see where the charger ends the fast charge (the current falls from about
   1 A to a trickle, so the voltage should drop; #110). Kept in RTC memory:
   on the station the box mostly sleeps or shows the charging light without
   the SD card, the log of those wakes is lost. The next normal start writes
   the samples to the log. Not in cs, so its layout stays and an update does
   not forget a running charge. */
#define VLOG_MAGIC 0x564C4733u /* "VLG3" (-dV state with the station voltage) */
#define VLOG_N 48
#define VLOG_EVERY_S (4 * 60 + 30) /* the 5 min wakes come a little early */
static RTC_NOINIT_ATTR struct
{
    uint32_t magic;
    int64_t start_s; /* the session these samples belong to */
    int64_t last_s;
    uint32_t every_s; /* doubles when the samples are thinned out */
    uint8_t n, dumped;
    uint16_t min[VLOG_N];
    uint16_t vbat[VLOG_N];
    uint16_t vchg[VLOG_N];
    charge_dv_t dv;      /* "full" from the voltage, charge_model.h */
    int16_t full_at_min; /* minute it was seen full, -1 not yet */
    int64_t back_s;      /* back on the station after a moment, 0: was not away */
} vl;

static const char *pct_text(int pct)
{
    static char t[16];
    snprintf(t, sizeof(t), "%d %%", pct);
    return pct < 0 ? "an unknown level" : t;
}

static void start_session(void)
{
    if (cs.active)
    {
        return;
    }
    cs.active = 1;
    cs.pending = 0;
    vl.back_s = cs.end_s && now_s() - cs.end_s < AWAY_S ? now_s() : 0;
    /* back on the charger within moments (box lifted, contact lost, the
       charger seen once more at the next start): the same charge goes on.
       Log 14: a new session of 0 min right after a 20 min charge replaced it. */
    if (cs.end_s && cs.start_pct >= 0 && now_s() - cs.end_s >= 0 && now_s() - cs.end_s < RESUME_WITHIN_S)
    {
        cs.ended = 0;
        cs.cap_pct = -1;
        /* the voltage was down without the charger and climbs again: that is
           no drop at the end of the charge */
        charge_dv_reset(&vl.dv);
        ESP_LOGI(TAG, "Charging continued (from %s, %lld min so far)", pct_text(cs.start_pct),
                 (long long)((cs.end_s - cs.start_s) / 60));
        return;
    }
    cs.start_s = now_s();
    cs.start_pct = cs.last_pct;
    ESP_LOGI(TAG, "Charging from %s, full in about %d min", pct_text(cs.start_pct),
             charge_light_full_min(cs.start_pct, full_min()));
}

/* this charge was seen full from its voltage (-dV, #110) */
static bool dv_full(void)
{
    return vl.magic == VLOG_MAGIC && vl.start_s == cs.start_s && vl.full_at_min >= 0;
}

/* the time of a full charge from this one, -1: none. Not if the station was
   away for a moment: "full" was then seen later. */
static int dv_full_min(void)
{
    return dv_full() && !vl.back_s ? charge_full_min_from_dv(cs.start_pct, vl.full_at_min) : -1;
}

static void store_full_min(int neu)
{
    nvs_handle_t h;
    if (nvs_ns(&h, NVS_READWRITE))
    {
        nvs_set_u16(h, "full", (uint16_t)neu);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void end_session(void)
{
    if (!cs.active)
    {
        return;
    }
    cs.active = 0;
    cs.end_s = now_s();
    cs.pending = cs.start_pct >= 0;
    cs.ended = 1;
    cs.ended_full = dv_full() ? FULL_VOLTAGE
                    : charge_ended_full(cs.start_pct, (int)((cs.end_s - cs.start_s) / 60), full_min()) ? FULL_TIME
                                                                                                       : 0;
    if (dv_full_min() > 0)
    {
        cs.pending = 0; /* the charge time was learned from the voltage already */
    }
    cs.cap_pct = (int16_t)charge_cap_pct(cs.start_pct, (int)((cs.end_s - cs.start_s) / 60), full_min(), cs.ended_full);
    if (cs.cap_pct >= 0)
    {
        ESP_LOGI(TAG, "Charged for %lld min, from %d %%: shown at most %d %% for %d min",
                 (long long)((cs.end_s - cs.start_s) / 60), cs.start_pct, cs.cap_pct, CAP_FOR_S / 60);
    }
    else
    {
        ESP_LOGI(TAG, "Charged for %lld min%s", (long long)((cs.end_s - cs.start_s) / 60),
                 cs.ended_full == FULL_VOLTAGE ? ", full (seen from the voltage)"
                 : cs.ended_full               ? ", full by the time only: the discharge is not used for the battery curve"
                                               : "");
    }
}

static void charge_vlog(void)
{
    int64_t now = now_s();
    if (!cs.active)
    {
        return;
    }
    if (vl.magic != VLOG_MAGIC || vl.start_s != cs.start_s || vl.n > VLOG_N || vl.dumped > vl.n)
    {
        int64_t back = vl.magic == VLOG_MAGIC ? vl.back_s : 0;
        memset(&vl, 0, sizeof(vl));
        vl.back_s = back;
        vl.magic = VLOG_MAGIC;
        vl.start_s = cs.start_s;
        vl.every_s = VLOG_EVERY_S;
        charge_dv_reset(&vl.dv);
        vl.full_at_min = -1;
    }
    else if (vl.n && now - vl.last_s < (int64_t)vl.every_s && now >= vl.last_s)
    {
        return;
    }
    uint32_t vbat = 0, vchg = 0;
    bool running = false;
    if (!battery_probe(&vbat, &vchg, &running))
    {
        return;
    }
    if (vl.n == VLOG_N)
    {
        /* full: keep every other sample, half as often from now on */
        for (int i = 0; i < VLOG_N / 2; i++)
        {
            vl.min[i] = vl.min[2 * i];
            vl.vbat[i] = vl.vbat[2 * i];
            vl.vchg[i] = vl.vchg[2 * i];
        }
        vl.n = VLOG_N / 2;
        vl.dumped = (uint8_t)((vl.dumped + 1) / 2);
        vl.every_s *= 2;
    }
    int64_t m = (now - cs.start_s) / 60;
    vl.min[vl.n] = (uint16_t)(m < 0 ? 0 : m > 65535 ? 65535 : m);
    vl.vbat[vl.n] = (uint16_t)(vbat > 65535 ? 65535 : vbat);
    vl.vchg[vl.n] = (uint16_t)(vchg > 65535 ? 65535 : vchg);
    vl.n++;
    vl.last_s = now;
    ESP_LOGI(TAG, "Charging %lld min: battery %lu mV, station %lu mV", (long long)m, (unsigned long)vbat,
             (unsigned long)vchg);
    if (vl.full_at_min < 0 && charge_dv_step(&vl.dv, (int)vbat, (int)vchg, (int)m, running || awake) &&
        (!vl.back_s || now - vl.back_s >= CHARGE_DV_QUIET_S))
    {
        vl.full_at_min = (int16_t)m;
        int est = dv_full_min();
        int old = full_min();
        int neu = est > 0 ? (old + est) / 2 : old;
        ESP_LOGI(TAG, "Full after %lld min (voltage %d mV below its peak of %d mV); full charge %d -> %d min",
                 (long long)m, vl.dv.peak_mv - (int)vbat, vl.dv.peak_mv, old, neu);
        if (neu != old)
        {
            store_full_min(neu);
        }
    }
}

/* the samples not yet in the log, as "min:battery/station" (mV) */
static void charge_vlog_dump(void)
{
    if (vl.magic != VLOG_MAGIC || vl.n > VLOG_N || vl.dumped >= vl.n)
    {
        return;
    }
    char buf[200];
    size_t len = 0;
    for (int i = vl.dumped; i < vl.n; i++)
    {
        int w = snprintf(buf + len, sizeof(buf) - len, " %u:%u/%u", vl.min[i], vl.vbat[i], vl.vchg[i]);
        if (w < 0 || (size_t)w >= sizeof(buf) - len)
        {
            ESP_LOGI(TAG, "Charge voltages (min:battery/station mV):%s", buf);
            len = 0;
            i--;
            continue;
        }
        len += (size_t)w;
    }
    if (len)
    {
        ESP_LOGI(TAG, "Charge voltages (min:battery/station mV):%s", buf);
    }
    vl.dumped = vl.n;
}

#define LOCK_KEY "empty"
/* a battery at rest this far above the critical level is charged; right after
   a critical shutdown it recovered by less than 100 mV in 17 h */
#define LOCK_CHARGED_MV 300
static RTC_NOINIT_ATTR int64_t lock_s;
static int8_t locked = -1; /* as in NVS, -1: not read yet */

static bool lock_read(void)
{
    if (locked < 0)
    {
        nvs_handle_t h;
        uint8_t on = 0;
        if (nvs_ns(&h, NVS_READONLY))
        {
            nvs_get_u8(h, LOCK_KEY, &on);
            nvs_close(h);
        }
        locked = on != 0;
    }
    return locked == 1;
}

static void lock_write(bool on)
{
    nvs_handle_t h;
    if (nvs_ns(&h, NVS_READWRITE))
    {
        nvs_set_u8(h, LOCK_KEY, on);
        nvs_commit(h);
        nvs_close(h);
    }
    locked = on;
}

void charge_lock(void)
{
    lock_s = now_s();
    lock_write(true);
    ESP_LOGW(TAG, "Battery empty: locked until it was on the charger for 5 min");
}

/* while the box is seen on the station */
static void lock_tick(void)
{
    if (lock_read() && charge_unlocks(cs.start_s, lock_s, now_s()))
    {
        ESP_LOGI(TAG, "Charged for 5 min after the battery was empty: unlocked");
        lock_write(false);
    }
}

bool charge_locked(void)
{
    if (!lock_read())
    {
        return false;
    }
    uint32_t vbat = 0, vchg = 0;
    if (!cs.active && battery_probe(&vbat, &vchg, NULL) && vbat >= settings_get()->bat_critical_mv + LOCK_CHARGED_MV)
    {
        ESP_LOGI(TAG, "Battery at %lu mV: charged, unlocked", (unsigned long)vbat);
        lock_write(false);
        return false;
    }
    return true;
}

uint64_t charge_lock_wake_us(void)
{
    if (!lock_read() || !cs.active)
    {
        return 0;
    }
    int64_t now = now_s(), from = lock_s > cs.start_s && lock_s <= now ? lock_s : cs.start_s;
    int64_t left = CHARGE_UNLOCK_S - (now - from);
    return (uint64_t)((left > 0 ? left : 0) + 2) * 1000000ULL;
}

void charge_lock_blink(void)
{
    led_init();
    for (int i = 0; i < 3; i++)
    {
        led_set_rgb(20, 0, 0);
        vTaskDelay(pdMS_TO_TICKS(250));
        led_set_rgb(0, 0, 0);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    /* a held ear would wake the box again at once */
    for (int i = 0; i < 100 && audio_board_ears_pressed(); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void charge_station(bool on_station)
{
    if (on_station)
    {
        start_session();
        lock_tick();
        charge_vlog();
    }
    else
    {
        end_session();
    }
}

void charge_reset_learned(void)
{
    nvs_handle_t h;
    if (nvs_ns(&h, NVS_READWRITE))
    {
        nvs_erase_key(h, "full");
        nvs_commit(h);
        nvs_close(h);
    }
    cs.pending = 0;
}

int charge_limit_pct(int pct)
{
    if (pct < 0 || cs.magic != MAGIC || cs.active || cs.cap_pct < 0 || now_s() - cs.end_s >= CAP_FOR_S)
    {
        return pct;
    }
    return pct > cs.cap_pct ? cs.cap_pct : pct;
}

void charge_tick(void)
{
    static bool dumped;
    if (!dumped)
    {
        /* a normal start: the samples of the time on the station to the log */
        dumped = true;
        charge_vlog_dump();
    }
    static int64_t next;
    int64_t t = esp_timer_get_time();
    if (t < next)
    {
        return;
    }
    next = t + 2000000;
    bool chg = battery_is_charging();
    uint32_t rest = battery_get_rest_mv();
    if (chg)
    {
        start_session();
        lock_tick();
        charge_vlog();
        return;
    }
    /* end the session first: its cap must already apply to the level noted
       here. Log 14: taken off and switched off 5 ms later, the level noted was
       the uncapped 100 % of the raised voltage, and the next charge started
       "from 100 %", counted as full at once and started a discharge from full. */
    end_session();
    if (rest)
    {
        cs.last_pct = (int16_t)charge_limit_pct(ha_battery_percent(rest, settings_get()->bat_critical_mv));
    }
    if (cs.pending && rest && now_s() - cs.end_s >= LEARN_AFTER_S)
    {
        cs.pending = 0;
        int dur = (int)((cs.end_s - cs.start_s) / 60);
        int old = full_min(), neu = charge_learn(old, cs.start_pct, cs.last_pct, dur);
        ESP_LOGI(TAG, "Last charge: %d %% -> %d %% in %d min; full charge %d -> %d min", cs.start_pct, cs.last_pct,
                 dur, old, neu);
        if (neu != old)
        {
            store_full_min(neu);
        }
    }
}

bool charge_take_ended(bool *full, int *minutes)
{
    if (!cs.ended)
    {
        return false;
    }
    cs.ended = 0;
    *full = cs.ended_full == FULL_VOLTAGE;
    *minutes = (int)((cs.end_s - cs.start_s) / 60);
    return true;
}

charge_display_result_t charge_display(uint64_t until_timer_us)
{
    start_session();
    const int need = charge_light_full_min(cs.start_pct, full_min());
    ESP_LOGI(TAG, "Charging light: %lld of %d min", (long long)((now_s() - cs.start_s) / 60), need);
    led_init();
    const int64_t t0 = esp_timer_get_time();
    int off_station = 0;
    charge_display_result_t r;
    for (int64_t i = 0;; i++)
    {
        int64_t t = esp_timer_get_time();
        bool full = now_s() - cs.start_s >= (int64_t)need * 60 || dv_full();
        if (full)
        {
            led_set_rgb(0, 3, 0); /* percent of full brightness: dim */
        }
        else
        {
            /* steady, not pulsing: NiMH chargers end the charge on a small
               voltage drop (-dV), a load that rises and falls every few
               seconds may look like one (a night with the pulsing light
               charged the battery only half) */
            led_set_rgb(3, 1, 0);
        }
        if (i % 10 == 0)
        {
            charge_vlog();
            if (!off_station)
            {
                lock_tick();
            }
            if (audio_board_ears_pressed())
            {
                r = CHARGE_DISPLAY_START;
                break;
            }
            /* three misses in a row: contacts can flicker */
            off_station = audio_board_charger_present() ? 0 : off_station + 1;
            if (off_station >= 3)
            {
                end_session();
                r = CHARGE_DISPLAY_REMOVED;
                break;
            }
            if (until_timer_us && (uint64_t)(t - t0) >= until_timer_us)
            {
                r = CHARGE_DISPLAY_TIMER;
                break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    led_set_rgb(0, 0, 0);
    return r;
}
