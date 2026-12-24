/*
 * Records discharges for the learned battery curve (discharge_model.c).
 *
 * A discharge starts when a full charge ends (charge_led.c). While awake,
 * every 2 s adds running time (playing counts more than idle); a gap since
 * the last call was deep sleep and counts almost nothing. The rest voltage
 * is noted whenever it fell another step. It ends at critical (whole curve)
 * or on the charger (upper part, once the capacity is known). Everything
 * lives in RTC memory (survives deep sleep, not a power loss); the learned
 * curve in NVS. Costs: ~300 bytes RTC memory, a few additions every 2 s, one
 * NVS write per learned discharge.
 */
#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_private/esp_clk.h"
#include "nvs.h"

#include "battery.h"
#include "settings.h"
#include "playback.h"
#include "mqtt_ha_payload.h"
#include "charge_led.h"
#include "discharge_model.h"
#include "discharge_rec.h"

static const char *TAG = "Discharge";
#define NVS_NS "TB_DIS"
#define MAGIC 0x44495332u /* "DIS2" (samples from 2 min averages) */
/* NVS key of the learned curve. "curve2" since the base curve of Dec 2026:
   curves learned before (key "curve") were biased low and are dropped once,
   so a box starts again from the new base (see discharge_model.c). */
#define CURVE_KEY "curve2"
#define OLD_CURVE_KEY "curve"
#define STEP_MV 15

static RTC_NOINIT_ATTR struct
{
    uint32_t magic;
    uint8_t active, n;
    uint16_t step, last_above;
    uint32_t units;
    int64_t last_s;
    dis_sample_t s[DIS_MAX_SAMPLES];
    dis_avg_t avg; /* the rest voltage over the last readings */
    /* seconds of the running discharge, and of the last one that ended */
    int64_t start_s;
    uint32_t play_s, idle_s, sleep_s;
    discharge_stats_t last;
} dr;

static dis_curve_t curve;

static int64_t now_s(void)
{
    return (int64_t)(esp_clk_rtc_time() / 1000000ULL);
}

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_blob(h, CURVE_KEY, &curve, sizeof(curve));
        nvs_commit(h);
        nvs_close(h);
    }
}

static void log_curve(const char *what)
{
    ESP_LOGI(TAG, "%s: %u complete, %u partial; mV above critical at 10..90 %%: %u %u %u %u %u %u %u %u %u", what,
             curve.learned, curve.partial, curve.mv[1], curve.mv[2], curve.mv[3], curve.mv[4], curve.mv[5], curve.mv[6],
             curve.mv[7], curve.mv[8], curve.mv[9]);
}

void discharge_init(void)
{
    /* the sample count is checked too: kept in RTC memory, a value past the
       array (layout moved by an update, memory not cleared) would let
       dis_note() write behind dr.s[] */
    if (dr.magic != MAGIC || dr.n > DIS_MAX_SAMPLES)
    {
        memset(&dr, 0, sizeof(dr));
        dr.magic = MAGIC;
    }
    dis_curve_default(&curve);
    nvs_handle_t h;
    size_t len = sizeof(curve);
    dis_curve_t c;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        if (nvs_get_blob(h, CURVE_KEY, &c, &len) == ESP_OK && len == sizeof(c))
        {
            curve = c;
        }
        nvs_close(h);
    }
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        if (nvs_erase_key(h, OLD_CURVE_KEY) == ESP_OK)
        {
            nvs_commit(h);
            ESP_LOGW(TAG, "Learned battery curve of an older firmware dropped (biased low), starting from the new base");
        }
        nvs_close(h);
    }
    if (curve.learned || curve.partial)
    {
        log_curve("Learned battery curve");
    }
    ha_battery_set_curve(&curve);
}

const dis_curve_t *discharge_curve(void)
{
    return &curve;
}

void discharge_reset(void)
{
    dis_curve_default(&curve);
    dr.active = 0;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_erase_key(h, CURVE_KEY);
        nvs_erase_key(h, OLD_CURVE_KEY);
        nvs_commit(h);
        nvs_close(h);
    }
    charge_reset_learned();
    ESP_LOGI(TAG, "Battery curve and charging time reset");
}

void discharge_learned(int *complete, int *partial)
{
    *complete = curve.learned;
    *partial = curve.partial;
}

/* a reading of the rest voltage: into the 2 minute average, a sample from
   the average (see dis_avg_add in discharge_model.h for why) */
static void add_reading(unsigned above)
{
    unsigned mean;
    uint32_t t_mid;
    if (dis_avg_add(&dr.avg, above, dr.units, &mean, &t_mid))
    {
        dr.n = (uint8_t)dis_note(dr.s, dr.n, &dr.step, &dr.last_above, mean, t_mid);
    }
}

static void stop(const char *why)
{
    dr.last.wall_s = (uint32_t)(now_s() - dr.start_s);
    dr.last.play_s = dr.play_s;
    dr.last.idle_s = dr.idle_s;
    dr.last.sleep_s = dr.sleep_s;
    dr.last.units = dr.units;
    dr.last.samples = dr.n;
    dr.last.critical = !strcmp(why, "critical");
    ESP_LOGI(TAG, "Discharge ended (%s): %u samples, %lu units; %lu min in all: %lu playing, %lu idle, %lu asleep", why,
             dr.n, (unsigned long)dr.units, (unsigned long)dr.last.wall_s / 60, (unsigned long)dr.play_s / 60,
             (unsigned long)dr.idle_s / 60, (unsigned long)dr.sleep_s / 60);
    dr.active = 0;
}

const discharge_stats_t *discharge_last(void)
{
    return dr.last.wall_s ? &dr.last : NULL;
}

/* a stay on the charger shorter than this does not end a discharge: the
   box put on the station for a moment (log 8, 18 Dec: 0 min at 06:44)
   ended a discharge from full after 6.5 h, the rest of it down to
   critical 7 h later was not recorded */
#define SHORT_CHARGE_MIN 5

void discharge_tick(void)
{
    static int64_t next;
    static int64_t charging_since; /* awake on the charger since (s), 0 = not */
    int64_t t = esp_timer_get_time();
    if (t < next)
    {
        return;
    }
    next = t + 2000000;
    int64_t now = now_s();
    bool full;
    int charged_min;
    if (charge_take_ended(&full, &charged_min))
    {
        charging_since = 0;
        if (dr.active && !full && charged_min < SHORT_CHARGE_MIN)
        {
            /* only a moment on the charger: the discharge goes on, the time
               on the charger does not count as used */
            ESP_LOGI(TAG, "Short charge (%d min): discharge continues", charged_min);
            dr.last_s = now;
            dis_avg_reset(&dr.avg);
            return;
        }
        /* charged while switched off (charging light): the discharge before
           ended on the charger */
        if (dr.active)
        {
            if (dis_learn_partial(&curve, dr.s, dr.n))
            {
                save();
                log_curve("Learned from a partial discharge");
            }
            /* also the "last discharge" of the setup page and Home Assistant:
               it was not set on this path and kept showing 0 h */
            stop("charger");
        }
        /* a new discharge; from a charge that was not full nothing can be learned */
        memset(dr.s, 0, sizeof(dr.s));
        dr.active = full;
        dr.n = 0;
        dr.units = 0;
        dr.step = STEP_MV;
        dr.last_above = 0;
        dis_avg_reset(&dr.avg);
        dr.last_s = now;
        dr.start_s = now;
        dr.play_s = dr.idle_s = dr.sleep_s = 0;
        if (full)
        {
            ESP_LOGI(TAG, "Discharge from full started");
        }
    }
    if (!dr.active)
    {
        return;
    }
    if (battery_is_charging())
    {
        /* back on the charger before critical: the upper part of the curve,
           once it stays there (a moment on the station goes on) */
        if (!charging_since)
        {
            charging_since = now;
        }
        dr.last_s = now; /* the time on the charger is not used */
        if (now - charging_since < SHORT_CHARGE_MIN * 60)
        {
            return;
        }
        charging_since = 0;
        if (dis_learn_partial(&curve, dr.s, dr.n))
        {
            save();
            log_curve("Learned from a partial discharge");
        }
        stop("charger");
        return;
    }
    if (charging_since)
    {
        ESP_LOGI(TAG, "Short charge (%lld min): discharge continues", (long long)((now - charging_since) / 60));
        charging_since = 0;
        dis_avg_reset(&dr.avg);
    }
    int64_t dt = now - dr.last_s;
    dr.last_s = now;
    if (dt > 10)
    {
        dr.units += (uint32_t)dt * DIS_UNITS_SLEEP; /* was asleep */
        dr.sleep_s += (uint32_t)dt;
        dis_avg_reset(&dr.avg); /* no average across a sleep */
    }
    else if (dt > 0)
    {
        bool play = pb_is_playing();
        dr.units += (uint32_t)dt * (play ? DIS_UNITS_PLAY : DIS_UNITS_IDLE);
        *(play ? &dr.play_s : &dr.idle_s) += (uint32_t)dt;
    }
    uint32_t rest = battery_get_rest_mv(), crit = settings_get()->bat_critical_mv;
    if (rest > crit)
    {
        add_reading(rest - crit);
    }
}

void discharge_critical(void)
{
    if (!dr.active)
    {
        return;
    }
    if (dis_learn_complete(&curve, dr.s, dr.n, dr.units))
    {
        save();
        log_curve("Learned from a complete discharge");
    }
    else
    {
        ESP_LOGW(TAG, "Discharge not used: %s", dr.n && dr.s[0].above < DIS_FULL_MIN_MV ? "did not start full" : "too short or too few points");
    }
    stop("critical");
}
