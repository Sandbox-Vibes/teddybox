#include "box_state.h"
#include "battery_pct.h"
#include "esp_attr.h"
#include "charge_led.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "discharge_rec.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "board.h"
#include "battery.h"
#include "control.h"
#include "maint.h"
#include "playback.h"
#include "settings.h"
#include "taskwatch.h"
#include "tonie_names.h"
#include "wifi.h"

/* survives the deep sleep and a restart: see battery_pct.h */
static RTC_NOINIT_ATTR battery_pct_kept_t kept_pct;

static const char *TAG = "Remote";

void box_state_collect(ha_state_t *st, box_name_cache_t *names)
{
    memset(st, 0, sizeof(*st));
    st->playing = pb_is_playing();
    st->uid = st->playing ? pb_get_current_uid() : 0;
    st->audio_id = st->playing ? pb_get_current_audio_id() : 0;
    if (st->uid != names->uid || tonie_names_version() != names->version)
    {
        names->uid = st->uid;
        names->version = tonie_names_version();
        names->name[0] = 0;
        if (st->uid)
        {
            tonie_name_lookup(st->uid, names->name, sizeof(names->name));
        }
    }
    strlcpy(st->tonie_name, names->name, sizeof(st->tonie_name));
    st->chapters = st->playing ? pb_get_chapter_count() : 0;
    st->chapter = st->chapters ? pb_get_chapter() + 1 : 0;
    st->volume = ctrl_get_volume();
    st->battery_mv = battery_get_mv();
    st->battery_state = battery_state_name(battery_get_state());
    /* unknown while charging: the charger lifts the voltage. Smoothed
       (battery_pct.h); called from several tasks, hence the lock */
    int raw = battery_get_state() == BATTERY_UNKNOWN || battery_is_charging()
                  ? -1
                  : charge_limit_pct(ha_battery_percent(battery_get_rest_mv(), settings_get()->bat_critical_mv));
    {
        static battery_pct_t smooth;
        static bool prior_set;
        static int64_t last_us;
        static portMUX_TYPE pct_lock = portMUX_INITIALIZER_UNLOCKED;
        int64_t now = esp_timer_get_time();
        int64_t now_s = charge_clock_s();
        bool chg = battery_is_charging();
        portENTER_CRITICAL(&pct_lock);
        if (!prior_set)
        {
            /* the value shown before the deep sleep or the restart: shown
               while the start load pulls the voltage down (battery_pct.h).
               Not if the box was charged in between, also while it slept or
               was in setup mode. */
            int64_t t_s = 0;
            int pct = battery_pct_kept(&kept_pct, now_s, &t_s);
            battery_pct_set_prior(&smooth, pct >= 0 && !charge_since(t_s) ? pct : -1);
            prior_set = true;
        }
        float dt = last_us ? (now - last_us) / 1e6f : 0;
        last_us = now;
        if (raw < 0 && !chg && !smooth.valid)
        {
            /* not measured yet (first poll still to come) */
            st->battery_percent = smooth.has_prior ? smooth.prior : -1;
        }
        else
        {
            st->battery_percent = battery_pct_update(&smooth, raw, dt);
        }
        if (st->battery_percent >= 0 && smooth.age_s > BATTERY_PCT_WARMUP_RAW_S)
        {
            /* not the first seconds: with the start load it may be far too
               low, the value from before stays */
            battery_pct_keep(&kept_pct, st->battery_percent, now_s);
        }
        else if (chg)
        {
            battery_pct_forget(&kept_pct); /* charged in between: no prior */
        }
        portEXIT_CRITICAL(&pct_lock);
    }
    st->charging = battery_is_charging();
    st->headphones = pb_headphones_connected();
    st->speaker_eq = ctrl_get_speaker_eq();
    st->led = ctrl_get_led_brightness();
    st->slap = settings_get()->slap_level;
    st->tilt = settings_get()->tilt_level;
    st->slap_reverse = settings_get()->slap_reverse;
    st->charge_led = settings_get()->charge_led;
    st->battery_test = settings_get()->battery_test;
    st->sleep_timer = ctrl_get_sleep_timer();

    pb_progress_t p;
    pb_get_progress(&p);
    st->progress = st->playing ? p.progress : -1;
    st->chapter_progress = st->playing ? p.chapter_progress : -1;
    st->position_ds = st->playing ? p.position_ds : -1;
    st->duration_ds = st->playing ? p.duration_ds : -1;
    st->download = p.download;

    wifi_ap_record_t ap;
    st->rssi = (wifi_is_connected() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) ? ap.rssi : 0;
}

bool box_state_differs(const ha_state_t *a, const ha_state_t *b)
{
    return a->playing != b->playing || a->uid != b->uid || a->audio_id != b->audio_id || a->chapter != b->chapter || a->chapters != b->chapters ||
           a->volume != b->volume || a->charging != b->charging || a->headphones != b->headphones || a->speaker_eq != b->speaker_eq || a->led != b->led ||
           a->slap != b->slap || a->tilt != b->tilt || a->slap_reverse != b->slap_reverse || a->charge_led != b->charge_led || a->battery_test != b->battery_test || a->sleep_timer != b->sleep_timer ||
           strcmp(a->tonie_name, b->tonie_name) ||
           /* a value appearing or disappearing (download starts/ends, duration known) goes out at once */
           (a->download < 0) != (b->download < 0) || (a->duration_ds < 0) != (b->duration_ds < 0) ||
           (a->download == 100) != (b->download == 100) ||
           strcmp(a->battery_state ? a->battery_state : "", b->battery_state ? b->battery_state : "");
}

static const char *reset_reason_text(esp_reset_reason_t r, char *buf, size_t size)
{
    switch (r)
    {
    case ESP_RST_POWERON:
        return "power on";
    case ESP_RST_SW:
        return "restart (update, setup)";
    case ESP_RST_PANIC:
        return "crash";
    case ESP_RST_INT_WDT:
        return "interrupt watchdog";
    case ESP_RST_TASK_WDT:
        return "task watchdog";
    case ESP_RST_WDT:
        return "watchdog";
    case ESP_RST_DEEPSLEEP:
    {
        /* with the wake source: unexpected wakes */
        const char *w = audio_board_wake_info();
        snprintf(buf, size, "wake from deep sleep%s%s", *w ? ": " : "", w);
        return buf;
    }
    case ESP_RST_BROWNOUT:
        return "brownout (low voltage)";
    default:
        return "other";
    }
}

void box_diag_collect(box_diag_t *b)
{
    /* start time once the clock is set (from teddyCloud) */
    static char boot_iso[32];
    if (!boot_iso[0])
    {
        time_t now = time(NULL);
        if (now > 1700000000)
        {
            time_t boot = now - (time_t)(esp_timer_get_time() / 1000000);
            struct tm tm;
            gmtime_r(&boot, &tm);
            strftime(boot_iso, sizeof(boot_iso), "%Y-%m-%dT%H:%M:%S+00:00", &tm);
        }
    }
    snprintf(b->boot, sizeof(b->boot), "%s", boot_iso);

    /* last nightly update: "21.11. 03:12: 2 Tonie(s) aktualisiert" */
    b->update[0] = 0;
    char result[64];
    time_t last = maint_last(result, sizeof(result));
    if (last > 1700000000)
    {
        struct tm lt;
        localtime_r(&last, &lt);
        snprintf(b->update, sizeof(b->update), "%02d.%02d. %02d:%02d: %s", lt.tm_mday, lt.tm_mon + 1, lt.tm_hour, lt.tm_min, result);
    }
    /* a restart by the task watchdog names the task */
    if (*taskwatch_last_reason())
    {
        snprintf(b->reset, sizeof(b->reset), "crash: %s", taskwatch_last_reason());
    }
    else
    {
        char tmp[112];
        snprintf(b->reset, sizeof(b->reset), "%s", reset_reason_text(esp_reset_reason(), tmp, sizeof(tmp)));
    }
    const esp_partition_t *running = esp_ota_get_running_partition();
    b->d = (ha_diag_t){
        .free_kb = (int)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
        .min_free_kb = (int)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
        .boot_iso = b->boot,
        .reset = b->reset,
        .slot = running ? running->label : "",
        .update = b->update,
    };
    /* learned battery curve (discharge_rec.c). After the assignment above:
       set before it, these fields were reset to 0 and Home Assistant always
       showed no learned curve and an empty last discharge */
    {
        const dis_curve_t *c = discharge_curve();
        unsigned crit = settings_get()->bat_critical_mv;
        int n = 0;
        for (int i = 0; i < DIS_POINTS; i++)
        {
            n += snprintf(b->bat_mv + n, sizeof(b->bat_mv) - n, "%s%u", i ? "," : "", crit + c->mv[i]);
        }
        b->d.bat_learned = c->learned;
        b->d.bat_partial = c->partial;
        b->d.bat_mv = b->bat_mv;
        const discharge_stats_t *l = discharge_last();
        b->d.last_critical = l ? l->critical : -1;
        b->d.last_h10 = l ? (int)(l->wall_s / 360) : 0;
        b->d.last_play_h10 = l ? (int)(l->play_s / 360) : 0;
        b->d.last_idle_h10 = l ? (int)(l->idle_s / 360) : 0;
        b->d.last_sleep_h10 = l ? (int)(l->sleep_s / 360) : 0;
    }
}

void box_cmd_exec(ha_cmd_t cmd, int value, const char *who)
{
    switch (cmd)
    {
    case HA_CMD_VOLUME:
        ESP_LOGI(TAG, "%s: volume %d", who, value);
        ctrl_request_volume(value);
        break;
    case HA_CMD_STOP:
        ESP_LOGI(TAG, "%s: stop", who);
        pb_stop();
        break;
    case HA_CMD_NEXT:
        ESP_LOGI(TAG, "%s: next chapter", who);
        pb_seek_chapter(1);
        break;
    case HA_CMD_PREV:
        ESP_LOGI(TAG, "%s: previous chapter", who);
        pb_seek_chapter(-1);
        break;
    case HA_CMD_SPEAKER_EQ:
        ESP_LOGI(TAG, "%s: speaker EQ %d", who, value);
        ctrl_request_speaker_eq(value);
        break;
    case HA_CMD_LED:
        ESP_LOGI(TAG, "%s: LED brightness %d", who, value);
        ctrl_request_led_brightness(value);
        break;
    case HA_CMD_SLAP:
        ESP_LOGI(TAG, "%s: slap level %d", who, value);
        ctrl_request_motion(value, -1, -1);
        break;
    case HA_CMD_TILT:
        ESP_LOGI(TAG, "%s: tilt level %d", who, value);
        ctrl_request_motion(-1, value, -1);
        break;
    case HA_CMD_SLAP_REVERSE:
        ESP_LOGI(TAG, "%s: slap reverse %d", who, value);
        ctrl_request_motion(-1, -1, value);
        break;
    case HA_CMD_CHARGE_LED:
        ESP_LOGI(TAG, "%s: charging light %d", who, value);
        ctrl_request_charge(value, -1);
        break;
    case HA_CMD_BATTERY_TEST:
        ESP_LOGI(TAG, "%s: battery test mode %d", who, value);
        ctrl_request_charge(-1, value);
        break;
    case HA_CMD_SLEEP_TIMER:
        ESP_LOGI(TAG, "%s: sleep timer %d min", who, value);
        ctrl_request_sleep_timer(value);
        break;
    case HA_CMD_BOOT_ORIGINAL:
        ESP_LOGW(TAG, "%s: start the original firmware", who);
        ctrl_request_boot_original();
        break;
    case HA_CMD_SETUP:
        ESP_LOGW(TAG, "%s: start setup", who);
        ctrl_request_setup();
        break;
    case HA_CMD_POWEROFF:
        ESP_LOGI(TAG, "%s: power off", who);
        ctrl_request_poweroff();
        break;
    default:
        break;
    }
}
