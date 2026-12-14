/*
 * Battery and charger monitoring.
 *
 * Hardware (see tonies wiki, ESP32 pinout):
 *   GPIO9 = ADC1_CH8: battery voltage through R57/R58 100k/33k divider
 *   GPIO8 = ADC1_CH7: charger 5V rail through R75/R72 100k/100k divider
 *
 * Thresholds come from the original firmware's NVS (TB_SETTINGS):
 *   BAT_CRITICAL (3600 mV), BAT_LOW_LEVEL_D (3670 mV), BAT_LOW_LEVEL_U (3700 mV)
 */
#include "rtnl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"

#include "battery.h"
#include "settings.h"
#include "playback.h"

static const char *TAG = "Battery";

#define VBAT_CHANNEL ADC_CHANNEL_8 /* GPIO9 */
#define VCHG_CHANNEL ADC_CHANNEL_7 /* GPIO8 */

/* divider ratios multiplied by 1000 */
#define VBAT_RATIO_X1000 ((100 + 33) * 1000 / 33)
#define VCHG_RATIO_X1000 2000

#define CHARGER_PRESENT_MV 4000
#define SAMPLES_PER_READ 16
/* Consecutive readings (BATTERY_POLL_MS each) below a threshold before the
   state changes. Starting a tonie (amplifier, WiFi, download, SD writes)
   pulls the voltage down by up to ~100 mV for half a minute; a battery that
   is really low stays low. Seen on a box: 3.75 V idle, 3.65 V for ~20 s at
   the start of a tonie, then 3.72 V for an hour of playing, and the 6 s of
   confirmation used before gave a "battery low" warning for it. */
#define CRITICAL_CONFIRM 15 /* 30 s */
#define LOW_CONFIRM 30      /* 60 s */
#define IMPLAUSIBLE_MV 2800

static adc_oneshot_unit_handle_t adc_unit;
/* NULL if the chip has no calibration in eFuse: then a nominal full scale */
static adc_cali_handle_t cal_vbat;
static adc_cali_handle_t cal_vchg;

static volatile uint32_t vbat_mv = 0;
static volatile uint32_t vchg_mv = 0;
static volatile bool charging = false;
static volatile battery_state_t state = BATTERY_UNKNOWN;
/* estimated voltage without the load of the speaker amplifier, for the
   percentage (0 = unknown, e.g. while charging) */
static volatile uint32_t rest_mv = 0;

/* samples after a play/pause change until the filtered value has settled
   (24 s; the IIR filter below has then moved 97 % of the way) */
#define SETTLE_SAMPLES 12
#define MAX_SAG_MV 250

/* While idle the measured voltage is the rest voltage. While playing it sags
   with the amplifier load: the sag is measured at the last change between
   playing and idle (voltage before vs. after settling) and added back. */
static void update_rest(uint32_t filtered)
{
    static bool was_playing = false;
    static int settle = 0;
    static uint32_t ref_mv = 0;
    static uint32_t sag_mv = 0;
    static uint32_t last_mv = 0;

    if (charging)
    {
        /* the charger lifts the voltage; start over when it is removed */
        rest_mv = 0;
        ref_mv = 0;
        settle = 0;
        last_mv = 0;
        return;
    }

    bool playing = pb_is_playing();
    uint32_t prev_mv = last_mv;
    last_mv = filtered;
    if (playing != was_playing)
    {
        /* idle -> playing: reference is the rest voltage; playing -> idle: the
           loaded one, from before this sample (the filter already moves) */
        ref_mv = playing ? rest_mv : prev_mv;
        settle = 0;
        was_playing = playing;
    }
    if (settle < SETTLE_SAMPLES)
    {
        settle++;
        if (settle == SETTLE_SAMPLES && ref_mv)
        {
            int32_t sag = playing ? (int32_t)ref_mv - (int32_t)filtered : (int32_t)filtered - (int32_t)ref_mv;
            sag_mv = sag < 0 ? 0 : (sag > MAX_SAG_MV ? MAX_SAG_MV : sag);
            ESP_LOGI(TAG, "Voltage drop while playing: %lu mV", (unsigned long)sag_mv);
        }
        else if (rest_mv)
        {
            return; /* keep the last estimate while the voltage moves */
        }
    }
    rest_mv = playing ? filtered + sag_mv : filtered;
}

/* The reading at start, before the startup sound, WiFi and the tonie load the
   battery, is the rest voltage. Without it the estimate began with the loaded
   value: the box plays from the first second, so the first idle -> playing
   change had no rest value to measure the sag against ("Voltage drop while
   playing: 0 mV"), and the percent read 20-40 points low for the whole of a
   short session (Home Assistant, 14 Dec: 76 -> 52, 72 -> 39, 52 -> 35 at
   each power on). With it, the estimate keeps this value while the voltage
   settles, and the sag of the first tonie is measured against it. */
static void seed_rest(uint32_t mv)
{
    rest_mv = mv;
}

static uint32_t read_mv(adc_channel_t ch, adc_cali_handle_t cal, uint32_t full_scale_mv, uint32_t ratio_x1000)
{
    uint32_t sum = 0;
    int n = 0;
    for (int i = 0; i < SAMPLES_PER_READ; i++)
    {
        int raw;
        if (adc_oneshot_read(adc_unit, ch, &raw) == ESP_OK)
        {
            sum += raw;
            n++;
        }
    }
    if (!n)
    {
        return 0;
    }
    int pin_mv;
    if (!cal || adc_cali_raw_to_voltage(cal, sum / n, &pin_mv) != ESP_OK)
    {
        pin_mv = (sum / n) * full_scale_mv / 4095;
    }
    return (uint32_t)pin_mv * ratio_x1000 / 1000;
}

static adc_cali_handle_t battery_cali(adc_channel_t ch, adc_atten_t atten)
{
    adc_cali_handle_t h = NULL;
    adc_cali_curve_fitting_config_t c = {.unit_id = ADC_UNIT_1, .chan = ch, .atten = atten, .bitwidth = ADC_BITWIDTH_12};
    if (adc_cali_create_scheme_curve_fitting(&c, &h) != ESP_OK)
    {
        ESP_LOGW(TAG, "No ADC calibration in eFuse, voltages are less accurate");
        return NULL;
    }
    return h;
}

/* one sample, every BATTERY_POLL_MS from the I/O task (main.c) */
static int below_critical;
static int below_low;
static uint32_t filtered;

/* next state from one filtered reading; LOW and CRITICAL only after they
   held for LOW_CONFIRM / CRITICAL_CONFIRM readings, back to OK above the
   upper threshold (hysteresis) */
static battery_state_t classify(battery_state_t cur, uint32_t mv, bool chg, const settings_t *s)
{
    if (mv < IMPLAUSIBLE_MV)
    {
        /* never read this low while the ESP32 still runs: measurement problem
           or no battery, so never shut down because of it */
        below_critical = below_low = 0;
        return BATTERY_UNKNOWN;
    }
    if (chg)
    {
        /* voltage is lifted while charging, never warn on the station */
        below_critical = below_low = 0;
        return BATTERY_OK;
    }
    below_critical = mv < s->bat_critical_mv ? below_critical + 1 : 0;
    below_low = mv < s->bat_low_down_mv ? below_low + 1 : 0;
    if (below_critical >= CRITICAL_CONFIRM)
    {
        return BATTERY_CRITICAL;
    }
    if (below_low >= LOW_CONFIRM)
    {
        return cur == BATTERY_CRITICAL ? cur : BATTERY_LOW;
    }
    if (mv > s->bat_low_up_mv || cur == BATTERY_UNKNOWN)
    {
        return BATTERY_OK;
    }
    return cur;
}

void battery_poll(void)
{
    const settings_t *s = settings_get();
    {
        uint32_t mv = read_mv(VBAT_CHANNEL, cal_vbat, 1750, VBAT_RATIO_X1000);
        uint32_t chg = read_mv(VCHG_CHANNEL, cal_vchg, 3100, VCHG_RATIO_X1000);
        vchg_mv = chg;

        /* simple IIR filter, initialize with the first value */
        filtered = filtered ? (filtered * 3 + mv) / 4 : mv;
        vbat_mv = filtered;

        bool was_charging = charging;
        charging = chg > CHARGER_PRESENT_MV;
        if (charging != was_charging)
        {
            ESP_LOGI(TAG, "Charger %s (%lu mV)", charging ? "connected" : "removed", (unsigned long)chg);
            rtnl_event(charging ? RTNL3_CHARGER_ON : RTNL3_CHARGER_OFF);
        }

        battery_state_t prev = state;
        state = classify(state, filtered, charging, s);

        if (filtered >= IMPLAUSIBLE_MV)
        {
            update_rest(filtered);
        }

        if (state != prev)
        {
            ESP_LOGI(TAG, "%s -> %s at %lu mV", battery_state_name(prev), battery_state_name(state), (unsigned long)filtered);
        }

    }
}

void battery_init(void)
{
    esp_log_level_set(TAG, ESP_LOG_INFO);

    adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &adc_unit));
    /* battery: max ~4.5V / 4.03 = 1.12V at the pin -> 6dB (up to ~1.75V) */
    adc_oneshot_chan_cfg_t vbat = {.atten = ADC_ATTEN_DB_6, .bitwidth = ADC_BITWIDTH_12};
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_unit, VBAT_CHANNEL, &vbat));
    /* charger: 5V / 2 = 2.5V at the pin -> 12dB (up to ~3.1V) */
    adc_oneshot_chan_cfg_t vchg = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_unit, VCHG_CHANNEL, &vchg));

    cal_vbat = battery_cali(VBAT_CHANNEL, ADC_ATTEN_DB_6);
    cal_vchg = battery_cali(VCHG_CHANNEL, ADC_ATTEN_DB_12);

    /* One reading at start, before the startup sound, WiFi and playback load
       the battery: below the low threshold at rest the battery is low for
       sure, so it counts at once (LED orange from the start, warning when
       idle). The 60 s confirmation is for the dip when a tonie starts, there
       is none yet. Critical still needs its confirmation. */
    const settings_t *s = settings_get();
    uint32_t mv = read_mv(VBAT_CHANNEL, cal_vbat, 1750, VBAT_RATIO_X1000);
    uint32_t chg = read_mv(VCHG_CHANNEL, cal_vchg, 3100, VCHG_RATIO_X1000);
    if (mv >= IMPLAUSIBLE_MV)
    {
        filtered = vbat_mv = mv;
        charging = chg > CHARGER_PRESENT_MV;
        if (!charging)
        {
            seed_rest(mv);
        }
        if (!charging && mv < s->bat_low_down_mv)
        {
            below_low = LOW_CONFIRM;
            state = BATTERY_LOW;
            ESP_LOGI(TAG, "Low at start (%lu mV at rest)", (unsigned long)mv);
        }
    }

}

bool battery_probe(uint32_t *vbat, uint32_t *vchg)
{
    if (adc_unit)
    {
        /* the monitor runs: its readings (filtered, with the load) */
        *vbat = vbat_mv;
        *vchg = vchg_mv;
        return *vbat != 0;
    }
    /* before battery_init (charging light, wakes on the station): one
       reading of its own, the unit is given back afterwards */
    adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    if (adc_oneshot_new_unit(&unit, &adc_unit) != ESP_OK)
    {
        adc_unit = NULL;
        return false;
    }
    adc_oneshot_chan_cfg_t vb = {.atten = ADC_ATTEN_DB_6, .bitwidth = ADC_BITWIDTH_12};
    adc_oneshot_chan_cfg_t vc = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    bool ok = adc_oneshot_config_channel(adc_unit, VBAT_CHANNEL, &vb) == ESP_OK &&
              adc_oneshot_config_channel(adc_unit, VCHG_CHANNEL, &vc) == ESP_OK;
    if (ok)
    {
        adc_cali_handle_t cb = battery_cali(VBAT_CHANNEL, ADC_ATTEN_DB_6);
        adc_cali_handle_t cc = battery_cali(VCHG_CHANNEL, ADC_ATTEN_DB_12);
        *vbat = read_mv(VBAT_CHANNEL, cb, 1750, VBAT_RATIO_X1000);
        *vchg = read_mv(VCHG_CHANNEL, cc, 3100, VCHG_RATIO_X1000);
        if (cb)
        {
            adc_cali_delete_scheme_curve_fitting(cb);
        }
        if (cc)
        {
            adc_cali_delete_scheme_curve_fitting(cc);
        }
    }
    adc_oneshot_del_unit(adc_unit);
    adc_unit = NULL;
    return ok && *vbat != 0;
}

uint32_t battery_get_mv(void)
{
    return vbat_mv;
}

uint32_t battery_get_rest_mv(void)
{
    return rest_mv;
}

bool battery_is_charging(void)
{
    return charging;
}

battery_state_t battery_get_state(void)
{
    return state;
}

const char *battery_state_name(battery_state_t s)
{
    switch (s)
    {
    case BATTERY_OK:
        return "ok";
    case BATTERY_LOW:
        return "low";
    case BATTERY_CRITICAL:
        return "critical";
    default:
        return "unknown";
    }
}
