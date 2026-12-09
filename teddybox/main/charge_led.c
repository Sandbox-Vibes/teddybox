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

/* survives deep sleep (not a power loss); times in seconds of the RTC clock */
static RTC_NOINIT_ATTR struct
{
    uint32_t magic;
    int64_t start_s, end_s;
    int16_t start_pct, last_pct;
    uint8_t active, pending;
    uint8_t ended, ended_full; /* a charge ended (for discharge_rec.c), and whether it was full */
    int16_t cap_pct;            /* after the last charge: at most this many percent (-1: none) */
} cs;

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

static void start_session(void)
{
    if (cs.active)
    {
        return;
    }
    cs.active = 1;
    cs.pending = 0;
    /* back on the charger within moments (box lifted, contact lost, the
       charger seen once more at the next start): the same charge goes on.
       Log 14: a new session of 0 min right after a 20 min charge replaced it. */
    if (cs.end_s && cs.start_pct >= 0 && now_s() - cs.end_s >= 0 && now_s() - cs.end_s < RESUME_WITHIN_S)
    {
        cs.ended = 0;
        cs.cap_pct = -1;
        ESP_LOGI(TAG, "Charging continued (from %d %%, %lld min so far)", cs.start_pct,
                 (long long)((cs.end_s - cs.start_s) / 60));
        return;
    }
    cs.start_s = now_s();
    cs.start_pct = cs.last_pct;
    ESP_LOGI(TAG, "Charging from %d %%, full in about %d min", cs.start_pct,
             charge_needed_min(cs.start_pct, full_min()));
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
    cs.ended_full = charge_ended_full(cs.start_pct, (int)((cs.end_s - cs.start_s) / 60), full_min());
    cs.cap_pct = (int16_t)charge_cap_pct(cs.start_pct, (int)((cs.end_s - cs.start_s) / 60), full_min(), cs.ended_full);
    if (cs.cap_pct >= 0)
    {
        ESP_LOGI(TAG, "Charged for %lld min, from %d %%: shown at most %d %% for %d min",
                 (long long)((cs.end_s - cs.start_s) / 60), cs.start_pct, cs.cap_pct, CAP_FOR_S / 60);
    }
    else
    {
        ESP_LOGI(TAG, "Charged for %lld min", (long long)((cs.end_s - cs.start_s) / 60));
    }
}

void charge_station(bool on_station)
{
    if (on_station)
    {
        start_session();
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
        nvs_handle_t h;
        if (neu != old && nvs_ns(&h, NVS_READWRITE))
        {
            nvs_set_u16(h, "full", (uint16_t)neu);
            nvs_commit(h);
            nvs_close(h);
        }
    }
}

bool charge_take_ended(bool *full)
{
    if (!cs.ended)
    {
        return false;
    }
    cs.ended = 0;
    *full = cs.ended_full;
    return true;
}

charge_display_result_t charge_display(uint64_t until_timer_us)
{
    start_session();
    const int need = charge_needed_min(cs.start_pct, full_min());
    ESP_LOGI(TAG, "Charging light: %lld of %d min", (long long)((now_s() - cs.start_s) / 60), need);
    led_init();
    const int64_t t0 = esp_timer_get_time();
    int off_station = 0;
    charge_display_result_t r;
    for (int64_t i = 0;; i++)
    {
        int64_t t = esp_timer_get_time();
        bool full = now_s() - cs.start_s >= (int64_t)need * 60;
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
