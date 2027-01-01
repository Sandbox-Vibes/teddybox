/* Play MP3 file from SD Card

   This example code is in the Public Domain (or CC0 licensed, at your option.)

   Unless required by applicable law or agreed to in writing, this
   software is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
   CONDITIONS OF ANY KIND, either express or implied.
*/
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "soc/rtc_cntl_reg.h"
#include "driver/rtc_io.h"
#include "soc/rtc.h"

#include "esp_log.h"
#include "i18n.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"
#include "esp_partition.h"
#include "esp_event.h"
#include "esp_sleep.h"

#include "esp_peripherals.h"
#include "periph_sdcard.h"
#include "board.h"
#include "playback.h"
#include "taf_verify.h"
#include "readahead.h"
#include "wifi.h"
#include "accel.h"
#include "ear_gestures.h"
#include "taskwatch.h"
#include "dac3100.h"
#include "ota.h"
#include "maint.h"
#include "charge_led.h"
#include "discharge_rec.h"
#include "esp_pm.h"
#include "nfc.h"
#include "cloud.h"
#include "ledman.h"
#include "led.h"
#include "memdiag.h"
#include "settings.h"
#include "sfx.h"
#include "battery.h"
#include "charger_sound.h"
#include "tones.h"
#include "bootsel.h"
#include "control.h"
#include "rtnl.h"
#include "crashlog.h"
#include "sdlog.h"
#include "sleep_timer.h"
#include "mqtt_ha.h"
#include "tc_remote.h"
#include "ofw_patch.h"
#include "factory_reset.h"
#include "tonie_names.h"
#include "setup_portal.h"

#include "config.h"


static const char *TAG = "[TB]";
static wl_handle_t s_test_wl_handle;

typedef struct
{
    uint32_t rtc_magic;
    uint32_t volume;
    uint64_t nfc_uid;
    uint32_t play_position;
    uint32_t audio_id; /* content of play_position (a new episode starts over) */
    uint32_t rtc_check; /* over everything before it */
} rtc_mem_t;

/* RTC_NOINIT: survives deep sleep and also software resets (OTA update,
   switching firmware, panic). RTC_DATA would be loaded again from the image
   on every boot except a deep sleep wake, losing the last tonie position.
   After power-on it holds garbage, magic and checksum catch that. */
static RTC_NOINIT_ATTR rtc_mem_t rtc_storage;

/* requests from other tasks, see control.h */
/* Requests from other tasks (MQTT, cloud, NFC, I/O) to the main loop: set
   by the caller, taken by the main loop with an atomic exchange, so a new
   request that comes in while the loop handles the old one is not lost. */
/* settings changed from Home Assistant are saved a few seconds after the
   last change, not once per change (28 Nov: six writes of teddybox.ini in
   six seconds while trying tilt and LED levels) */
#define SETTINGS_SAVE_DELAY_US (3 * 1000000LL)
static int64_t settings_save_at = 0;

static void settings_save_later(void)
{
    settings_save_at = esp_timer_get_time() + SETTINGS_SAVE_DELAY_US;
}

static void settings_save_now(void)
{
    if (settings_save_at)
    {
        settings_save_at = 0;
        if (settings_save_ini(SETTINGS_INI_PATH) != 0)
        {
            ESP_LOGW(TAG, "Could not save the settings");
        }
    }
}

static inline int ctrl_take(volatile int *req)
{
    return __atomic_exchange_n(req, -1, __ATOMIC_SEQ_CST);
}
static inline bool ctrl_take_flag(volatile bool *flag)
{
    return __atomic_exchange_n(flag, false, __ATOMIC_SEQ_CST);
}

static volatile int ctrl_volume_request = -1;
static volatile bool ctrl_poweroff_request = false;
static volatile int ctrl_eq_request = -1;

void ctrl_request_speaker_eq(int mode)
{
    if (mode >= 0 && mode < SPEAKER_EQ_COUNT)
    {
        ctrl_eq_request = mode;
    }
}

int ctrl_get_speaker_eq(void)
{
    return dac3100_get_speaker_eq();
}

static volatile int ctrl_led_request = -1;

void ctrl_request_led_brightness(int level)
{
    if (level >= 0 && level <= LED_BRIGHTNESS_MAX)
    {
        ctrl_led_request = level;
    }
}

int ctrl_get_led_brightness(void)
{
    return led_get_brightness();
}

static volatile bool ctrl_motion_save = false;

void ctrl_request_motion(int slap, int tilt, int reverse)
{
    /* the accel task reads the settings in every loop */
    settings_t *s = settings_get_mutable();
    if (slap >= 0 && slap <= 5)
    {
        s->slap_level = slap;
    }
    if (tilt >= 0 && tilt <= 5)
    {
        s->tilt_level = tilt;
    }
    if (reverse == 0 || reverse == 1)
    {
        s->slap_reverse = reverse;
    }
    ctrl_motion_save = true;
}

static volatile int ctrl_vmin_request = 0; /* 0 = none, else dB */
static volatile bool ctrl_save_request = false;

void ctrl_request_volume_min(int db)
{
    if (db == -64 || (db >= -40 && db <= -20))
    {
        ctrl_vmin_request = db;
    }
}

void ctrl_request_save(void)
{
    ctrl_save_request = true;
}

void ctrl_request_charge(int light, int test)
{
    settings_t *s = settings_get_mutable();
    if (light >= 0)
    {
        s->charge_led = light;
    }
    if (test >= 0)
    {
        s->battery_test = test && BATTERY_TEST_BUILT;
    }
    /* NVS copies (known before the SD card at the next wake), board flags */
    charge_led_set_enabled(s->charge_led);
    charge_set_battery_test(s->battery_test);
    audio_board_set_charge_display(s->charge_led);
    audio_board_set_battery_test(s->battery_test);
    ctrl_save_request = true;
}

int ctrl_volume_max(void)
{
    return pb_headphones_connected() ? settings_get()->volume_max_hdp : settings_get()->volume_max;
}

static volatile int ctrl_vmax_spk_request = -1, ctrl_vmax_hdp_request = -1;

void ctrl_request_volume_max(int speaker, int headphones)
{
    if (speaker >= 10 && speaker <= 100)
    {
        ctrl_vmax_spk_request = speaker;
    }
    if (headphones >= 10 && headphones <= 100)
    {
        ctrl_vmax_hdp_request = headphones;
    }
}

void ctrl_request_volume(int percent)
{
    int max = ctrl_volume_max();
    ctrl_volume_request = percent < 0 ? 0 : (percent > max ? max : percent);
}

uint32_t ctrl_get_volume(void)
{
    return rtc_storage.volume;
}

void ctrl_request_poweroff(void)
{
    ctrl_poweroff_request = true;
}

static volatile bool ctrl_boot_original_request = false;

void ctrl_request_boot_original(void)
{
    ctrl_boot_original_request = true;
}

static void rtc_checksum_update(void);

/* Home Assistant "Start setup": restart into setup mode; survives the
   software reset, cleared when read */
#define SETUP_REQUEST_MAGIC 0x53455455u /* "SETU" */
static RTC_NOINIT_ATTR uint32_t setup_request_magic;
/* how the last power off left the SD card, logged at the next start (the SD
   log of the debug build is already closed when the card is unmounted) */
static RTC_NOINIT_ATTR uint32_t sd_unmount_result;
#define SD_UNMOUNT_OK 0x5DC00001u
#define SD_UNMOUNT_FAILED 0x5DC00002u
static volatile bool ctrl_setup_request = false;

void ctrl_request_setup(void)
{
    ctrl_setup_request = true;
}

/* A restart by the ears is asked of the main loop first, which closes and
   unmounts the card like a power off (#181). It takes over within
   EARS_ASK_MS, else it hangs: then directly from the I/O task, as after
   EARS_LEAVE_MS if closing the card does not end. */
#define EARS_ASK_MS 3000
#define EARS_LEAVE_MS 30000
static volatile bool ctrl_restart_request = false;
/* the main loop is on its way out: restart, setup, original firmware, off */
static volatile bool leaving = false;

/* feedback for the main loop (EG_RESTART_ARMED, EG_OFW_ARMED, EG_CANCELLED) */
static volatile int ears_signal = EG_NONE;

/* gestures with both ears as in the original firmware / Hackiebox CFW, see
   ear_gestures.h. In the I/O task, not the main loop, so that restart and
   switching to the original firmware still work when the main loop hangs
   (idea from the jcarletto27/teddybox fork). Without a working
   accelerometer the long gestures also work upright. */
static void ears_step(void)
{
    static ear_gesture_t g;
    static eg_action_t leave = EG_NONE;
    static int64_t leave_asked;
    {
        int64_t now = esp_timer_get_time();
        if (leave != EG_NONE && now - leave_asked >= (leaving ? EARS_LEAVE_MS : EARS_ASK_MS) * 1000LL)
        {
            ESP_LOGE(TAG, "The main loop does not react, restarting without unmounting the SD card");
            rtc_checksum_update();
            if (leave == EG_OFW)
            {
                bootsel_boot_original();
                /* only returns on error */
                ledman_change("failed");
                leave = EG_NONE;
            }
            else
            {
                esp_restart();
            }
        }
        eg_action_t a = ear_gesture_step(&g, now, audio_board_ear_big(), audio_board_ear_small(),
                                         !accel_working() || accel_upside_down());
        switch (a)
        {
        case EG_RESTART_ARMED:
            ESP_LOGW(TAG, "Both ears held upside down 10 s: restart when let go (hold on to 20 s: original firmware)");
            ears_signal = a;
            break;
        case EG_OFW_ARMED:
            ESP_LOGW(TAG, "Both ears held upside down 20 s: original firmware when let go");
            ears_signal = a;
            break;
        case EG_CANCELLED:
            ESP_LOGW(TAG, "Both ears held too long or box turned: nothing");
            ears_signal = a;
            break;
        case EG_RESTART:
            ESP_LOGW(TAG, "Restart (both ears upside down)");
            leave = a;
            leave_asked = now;
            ctrl_restart_request = true;
            break;
        case EG_OFW:
            ESP_LOGW(TAG, "Switching to the original firmware (both ears upside down)");
            leave = a;
            leave_asked = now;
            ctrl_request_boot_original();
            break;
        case EG_POWEROFF:
            if (settings_get()->ears_poweroff)
            {
                ESP_LOGI(TAG, "Both ears pressed briefly: power off");
                ctrl_request_poweroff();
            }
            break;
        default:
            break;
        }
    }
}

/* One task for the small periodic jobs (before: own tasks for the ears,
   the accelerometer and the battery, 8.5 KB stack together): every
   ACCEL_LOOP_MS (50 ms) slap wait, tilt sample and ear gestures; every
   BATTERY_POLL_MS the battery. With_ui false (nightly update): battery only. */
#define IO_TASK_STACK 3584 /* 2.1 KB used */
static void io_task(void *arg)
{
    const bool with_ui = (bool)(uintptr_t)arg;
    int64_t next_tick = esp_timer_get_time(), next_battery = next_tick;
    while (true)
    {
        int64_t now = esp_timer_get_time();
        if (now >= next_battery)
        {
            battery_poll();
            next_battery = now + BATTERY_POLL_MS * 1000LL;
        }
        next_tick += ACCEL_LOOP_MS * 1000LL;
        if (next_tick < now)
        {
            /* fell behind (a long log line, a slow I2C read): no catching up */
            next_tick = now + ACCEL_LOOP_MS * 1000LL;
        }
        /* until the next tick: slaps act at once */
        while ((now = esp_timer_get_time()) < next_tick - 2000)
        {
            int ms = (int)((next_tick - now) / 1000);
            if (with_ui)
            {
                accel_wait(ms);
            }
            else
            {
                vTaskDelay(pdMS_TO_TICKS(ms));
            }
        }
        if (with_ui)
        {
            accel_sample();
            ears_step();
        }
    }
}

static void io_start(bool with_ui)
{
    xTaskCreatePinnedToCore(io_task, "[TB] io", IO_TASK_STACK, (void *)(uintptr_t)with_ui, 5, NULL, tskNO_AFFINITY);
}

/* sleep timer, driven by the main loop */
#define SLEEP_TIMER_GESTURE_MIN 30
#define SLEEP_TIMER_HOLD_US (2 * 1000000LL)
static sleep_timer_t sleep_timer;
static volatile int ctrl_sleep_request = -1;
/* minutes left, set by the main loop: MQTT must not read the timer itself
   (64 bit times, changed by the main loop) */
static volatile int sleep_timer_left_min = 0;

void ctrl_request_sleep_timer(int minutes)
{
    ctrl_sleep_request = minutes < 0 ? 0 : minutes;
}

int ctrl_get_sleep_timer(void)
{
    return sleep_timer_left_min;
}

static uint32_t rotl32a(uint32_t x, uint32_t n)
{
    return (x << n) | (x >> (32 - n));
}

static uint32_t rtc_checksum_calc()
{
    uint8_t *buf = (uint8_t *)&rtc_storage;
    /* everything before the checksum (sizeof - 4 would include it once the
       struct has padding at the end, as with the audio ID) */
    uint32_t len = offsetof(rtc_mem_t, rtc_check);
    uint32_t chk = 0x55AA5A5A;

    for (int pos = 0; pos < len; pos++)
    {
        chk ^= buf[pos];
        chk = rotl32a(chk, 3);
        chk += buf[pos];
        chk = rotl32a(chk, 7);
    }
    return chk;
}

static void rtc_checksum_update()
{
    rtc_storage.rtc_check = rtc_checksum_calc();
}

static bool rtc_checksum_valid()
{
    return rtc_storage.rtc_check == rtc_checksum_calc();
}

/* factory reset: the RTC memory of all modules (last figure and volume,
   nightly update, charge and discharge records) as after a new battery */
static void rtc_forget(void)
{
    extern char _rtc_noinit_start[], _rtc_noinit_end[];
    memset(_rtc_noinit_start, 0, _rtc_noinit_end - _rtc_noinit_start);
}

/* settings the board takes directly: EQ, lowest volume step, LED */
/* LED colours by the state of the box, once a second: battery low (orange)
   wins over no WiFi (red pulse when idle); WiFi only counts as missing after
   30 s, so a start or a short drop shows nothing */
#ifdef CONFIG_TEDDYBOX_DAC_CLIP_LOG
/* debug build: did the DAC clip? Overflow flags once a second while playing,
   the first one at once, then a summary per minute */
static void clip_tick(void)
{
    static int64_t next, summary_at;
    static int seconds, total, last_step = -1;
    static uint64_t last_uid;
    int64_t now = esp_timer_get_time();
    if (now < next)
    {
        return;
    }
    next = now + 1000000;
    if (!pb_is_playing())
    {
        dac3100_overflow_flags(); /* clear what the startup or a beep left */
        return;
    }
    uint8_t f = dac3100_overflow_flags();
    int step = dac3100_volume_index(rtc_storage.volume);
    uint64_t uid = nfc_get_current_uid();
    if (f)
    {
        total++;
        if (seconds++ == 0 || step != last_step || uid != last_uid)
        {
            ESP_LOGW(TAG, "DAC overflow (%s%s%s) at volume step %d/16, %s, figure %llX", f & DAC3100_OVF_LEFT ? "L" : "",
                     f & DAC3100_OVF_RIGHT ? "R" : "", f & DAC3100_OVF_SHIFTER ? " shifter" : "", step + 1,
                     dac3100_get_output() == DAC3100_OUT_HEADPHONE ? "headphones" : "speaker", (unsigned long long)uid);
            summary_at = now + 60000000;
        }
        last_step = step;
        last_uid = uid;
    }
    if (seconds && now >= summary_at)
    {
        ESP_LOGW(TAG, "DAC overflow in %d s of the last minute (step %d/16), %d s since start", seconds, last_step + 1, total);
        seconds = 0;
    }
}
#else
static inline void clip_tick(void) {}
#endif

static void led_system_tick(void)
{
    static int64_t next, wifi_lost;
    int64_t now = esp_timer_get_time();
    if (now < next)
    {
        return;
    }
    next = now + 1000000;
    battery_state_t b = battery_get_state();
    if (wifi_is_connected())
    {
        wifi_lost = 0;
    }
    else if (!wifi_lost)
    {
        wifi_lost = now;
    }
    bool offline = wifi_lost && now - wifi_lost > 30000000;
    ledman_set_system(b == BATTERY_CRITICAL ? LED_SYSTEM_EMPTY
                      : b == BATTERY_LOW    ? LED_SYSTEM_LOWBATT
                      : offline             ? LED_SYSTEM_OFFLINE
                                            : LED_SYSTEM_NORMAL);
}

static void apply_board_settings(void)
{
    const settings_t *s = settings_get();
    dac3100_set_speaker_eq(s->speaker_eq);
    dac3100_set_volume_min(s->volume_min_db <= -64 ? DAC3100_VOL_MIN_MUTE : s->volume_min_db * 2);
    led_set_brightness(s->led_brightness);
    /* kept in NVS: known at the next wake before the SD card is up */
    charge_led_set_enabled(s->charge_led);
    audio_board_set_charge_display(s->charge_led);
    charge_set_battery_test(s->battery_test);
    audio_board_set_battery_test(s->battery_test);
}

/* Before the box powers off or restarts: playback, file check, cloud task
   and read-ahead stop using the SD card, settings are saved, the SD log
   ends and the card is unmounted (kept mounted if something still reads
   it). Also before the restarts into setup mode and into the original
   firmware: those restarted after a fixed 300 ms, with a download, the
   file check or the .tmp rename of a finished download possibly still
   writing (log 6, 17 Dec: check started right before the restart). */
static void storage_stop(void)
{
    /* until the stop is done, not only until playback ended: a finished
       download is renamed from .tmp to the tonie file during the stop
       (log 15 Dec: power off right after "Check file '...tmp'"). Nothing
       starts after it: a figure placed while the box switched off played on
       from the card that was to be unmounted. */
    if (!pb_shutdown(3000))
    {
        ESP_LOGW(TAG, "Playback still running after 3 s, going on");
    }
    bool verify_idle = taf_verify_stop(); /* a background check reading the card ends first */
    settings_save_now();
    /* the cloud task finishes its step (a download its block, a freshness
       check its request) and starts no new one before the card goes away */
    bool cloud_idle = cloud_stop(10000);
    /* Anything still reading the card keeps it mounted: power off without
       unmounting is better than the crash an unmount under it causes, which
       restarts the box instead of switching it off. The playback is asked
       again here, it had the cloud wait to finish its stop. Logged before
       the SD log stops, so the reason is in it. */
    bool pb_idle = pb_shutdown(0);
    /* the read-ahead task of the stopped playback ends on its own once its
       SD read returns (readahead_destroy does not wait) */
    for (int t = 0; t < 20 && readahead_busy(); t++)
    {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    bool ra_idle = !readahead_busy();
    bool names_idle = tonie_names_close();
    for (int t = 0; t < 20 && !names_idle; t++)
    {
        vTaskDelay(pdMS_TO_TICKS(50));
        names_idle = tonie_names_close();
    }
    bool unmount = cloud_idle && pb_idle && verify_idle && ra_idle && names_idle;
    if (!unmount)
    {
        ESP_LOGW(TAG, "SD card not unmounted, still busy:%s%s%s%s%s", cloud_idle ? "" : " cloud task", pb_idle ? "" : " playback",
                 verify_idle ? "" : " file check", ra_idle ? "" : " read-ahead", names_idle ? "" : " names");
    }
    sdlog_stop();
    if (unmount)
    {
        sd_unmount_result = audio_board_sdcard_unmount() == ESP_OK ? SD_UNMOUNT_OK : SD_UNMOUNT_FAILED;
    }
    else
    {
        sd_unmount_result = SD_UNMOUNT_FAILED;
    }
}

static tones_t tones;
/* when the driver is muted again after a tone, 0 = not planned */
static int64_t remute_time;

/* only from the main loop; other tasks: tones_request() */
static void tone_play(tones_id_t id)
{
    int64_t now = esp_timer_get_time();
    dac3100_set_mute(false);
    tones_start(&tones, id, now);
    remute_time = now + (tones_length_ms(id) + 100) * 1000LL;
}

static void tones_run(void)
{
    static uint32_t tone;
    int id = tones_take(remute_time != 0);
    if (id >= 0)
    {
        tone_play(id);
    }
    switch (tones_step(&tones, esp_timer_get_time()))
    {
    case TONES_ACT_START:
        tone = dac3100_tone(tones.tone->hz, tones.tone->ms, tones.tone->flags & TONES_SOFT);
        break;
    case TONES_ACT_FADE:
        dac3100_tone_fade(tone, tones.fade_ms, tones.tone->ms);
        break;
    default:
        break;
    }
}

/* the main loop's 100 ms; it starts the tones asked for and, while some play,
   looks every 10 ms */
static void loop_wait(void)
{
    int64_t until = esp_timer_get_time() + 100000;
    tones_run();
    while (esp_timer_get_time() < until)
    {
        vTaskDelay(pdMS_TO_TICKS(tones_active(&tones) ? 10 : 20));
        tones_run();
    }
}

void app_main(void)
{
    bool remotes_on = false; /* Home Assistant and teddyCloud's remote control run */
    sdlog_init(); /* debug build: the log also to the SD card */
    /* a timer wake is the charger check or the nightly update; everything
       else than a due update goes straight back to sleep */
    maint_clock_wake();
    charge_init();
    /* on the station or not, for the charge session (needed for the battery
       curve and the cap after a short charge, also with the charging light
       off). At every start, not only from deep sleep: after the restart from
       the setup page a charge would otherwise only be noticed by the main
       loop, and one that ended in between not at all (log 13, #120). */
    charge_station(audio_board_charger_present());
    const bool charge_light = charge_led_enabled();
    audio_board_set_charge_display(charge_light);
    const bool battery_test = charge_battery_test_enabled();
    audio_board_set_battery_test(battery_test);
    bool battery_test_start = false;
    const char *timer_wake = "timer (charger check)";
    /* switched off because the battery was empty, and not charged since: no
       start and no nightly update (#173). A new firmware on probation has to
       start, see below. */
    bool locked = charge_locked() && !ota_on_probation();
    const bool maint_mode = !locked && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER && maint_due();
    /* locked: no wake for an update that is overdue */
    audio_board_set_timer_wakeup(locked ? charge_lock_wake_us() : maint_sleep_us());
    /* 28 Nov: a test firmware, installed and then put on the charger, went
       straight back to sleep before it had confirmed itself; the next start
       rolled it back to the previous one. On probation: always start. */
    if (audio_board_sleep_check(maint_mode, ota_on_probation()))
    {
        /* switched off on the station: charging light until an ear is
           pressed (then start normally), the box is taken off or the nightly
           update is due (both: sleep) */
        charge_display_result_t r = charge_display(locked ? charge_lock_wake_us() + 1000000 : maint_sleep_us());
        locked = locked && charge_locked();
        if (r == CHARGE_DISPLAY_START)
        {
            timer_wake = "ear (charging light)"; /* the sleep before ended earlier, by the timer */
        }
        else if (r == CHARGE_DISPLAY_REMOVED)
        {
            timer_wake = "taken off the charger";
        }
        /* battery test: taken off (the station lost power), start and play */
        if (r == CHARGE_DISPLAY_REMOVED && battery_test)
        {
            battery_test_start = true;
        }
        if (r != CHARGE_DISPLAY_START && !(r == CHARGE_DISPLAY_REMOVED && battery_test))
        {
            audio_board_set_timer_wakeup(r == CHARGE_DISPLAY_TIMER ? 1000000ULL : locked ? charge_lock_wake_us() : maint_sleep_us());
            audio_board_sleep_again();
        }
    }
    if (locked)
    {
        ESP_LOGW(TAG, "Battery empty, not charged yet: not starting");
        charge_lock_blink();
        audio_board_set_timer_wakeup(charge_lock_wake_us());
        audio_board_sleep_unstarted();
    }
    battery_test_start = battery_test_start || audio_board_battery_test_started();

    esp_log_level_set("*", ESP_LOG_WARN);
    esp_log_level_set(TAG, ESP_LOG_INFO);
    /* battery learning: one line per charge / discharge; without these the
       learned curve and charge time never showed in the log (#110) */
    esp_log_level_set("Discharge", ESP_LOG_INFO);
    esp_log_level_set("Charge", ESP_LOG_INFO);
    /* what Home Assistant and teddyCloud changed (box_state.c, #143) */
    esp_log_level_set("Remote", ESP_LOG_INFO);
    memdiag_init();
    {
        esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
        ESP_LOGI(TAG, "Wake cause: %s", cause == ESP_SLEEP_WAKEUP_EXT0   ? "wake line"
                                        : cause == ESP_SLEEP_WAKEUP_EXT1 ? "ear"
                                        : cause == ESP_SLEEP_WAKEUP_TIMER ? (maint_mode ? "timer (nightly update)" : timer_wake)
                                        : cause == ESP_SLEEP_WAKEUP_UNDEFINED ? "power on / reset"
                                                                           : "other");
        if (*audio_board_wake_info())
        {
            ESP_LOGI(TAG, "Wake: %s", audio_board_wake_info());
        }
        if (sd_unmount_result == SD_UNMOUNT_OK || sd_unmount_result == SD_UNMOUNT_FAILED)
        {
            ESP_LOGI(TAG, "Last power off: SD card %s", sd_unmount_result == SD_UNMOUNT_OK ? "unmounted" : "unmount FAILED");
        }
        sd_unmount_result = 0;
    }

    /* The NVS partition belongs to the original firmware (WiFi, OTA slot table,
       hardware revision, settings). Never erase it, even if it looks unusable. */
    esp_err_t ret = nvs_flash_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "NVS init failed (%s), continuing without stored settings", esp_err_to_name(ret));
    }
    settings_init();
    bootsel_init();
    discharge_init();

#if CONFIG_TEDDYBOX_OWN_PIPELINE
    /* no esp_periph task; its init also installs the GPIO interrupt service,
       which the NFC reader needs */
    esp_periph_set_handle_t set = NULL;
    ESP_ERROR_CHECK_WITHOUT_ABORT(gpio_install_isr_service(ESP_INTR_FLAG_LEVEL2));
#else
    esp_periph_config_t periph_cfg = DEFAULT_ESP_PERIPH_SET_CONFIG();
    esp_periph_set_handle_t set = esp_periph_set_init(&periph_cfg);
#endif

    ESP_LOGI(TAG, "Board init");
    audio_board_handle_t board_handle = audio_board_init();
    apply_board_settings(); /* defaults until teddybox.ini is read below */
    ledman_init();

    /* big ear held while switching on: open the setup page */
    bool setup_requested = false, setup_remote = false;
    if (audio_board_ear_big())
    {
        int held = 0;
        while (audio_board_ear_big() && held < SETUP_EAR_HOLD_MS)
        {
            vTaskDelay(pdMS_TO_TICKS(100));
            held += 100;
        }
        setup_requested = held >= SETUP_EAR_HOLD_MS;
    }
    /* or the Home Assistant button "Start setup" before the restart */
    if (setup_request_magic == SETUP_REQUEST_MAGIC && esp_reset_reason() == ESP_RST_SW)
    {
        setup_remote = !setup_requested;
        setup_requested = true;
    }
    setup_request_magic = 0;

    ESP_LOGI(TAG, "Mount sdcard");
    audio_board_sdcard_init(set, SD_MODE_4_LINE);

    /* A just installed firmware first checks the hardware: a new framework
       version could break a driver (SD, I2S/DAC, I2C, SPI). Then it goes back
       to the previous firmware instead of confirming itself. */
    {
        char failed[48];
        if (!audio_board_selftest(failed, sizeof(failed)))
        {
            ESP_LOGE(TAG, "Hardware check failed: %s", failed);
            if (ota_on_probation())
            {
                ota_reject_running(failed);
            }
        }
    }

    ESP_LOGI(TAG, "Mount assets");
    esp_vfs_fat_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 3};
    if (esp_vfs_fat_spiflash_mount_rw_wl("/spiflash", NULL, &mount_config, &s_test_wl_handle) != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to mount assets partition");
    }

    /* first boot: no settings file yet */
    bool ini = settings_recover_ini(), names = tonie_names_recover(), ca = ofw_patch_recover();
    if (ini || names || ca)
    {
        ESP_LOGW(TAG, "Finished what was being saved when the power failed:%s%s%s", ini ? " settings" : "",
                 names ? " names" : "", ca ? " CA in flash" : "");
    }
    /* before the settings are read and the log is opened */
    if (factory_reset_pending())
    {
        ledman_change("fadeblink blue-orange");
        if (factory_reset_run())
        {
            audio_board_sdcard_unmount(); /* nothing else uses it yet */
            rtc_forget();
            esp_restart();
        }
    }
    bool setup_mode = setup_requested || !settings_ini_exists() || factory_reset_incomplete(NULL);
    settings_load_ini();
    sdlog_start();
    /* 28 Nov: LED brightness, EQ and lowest step were set before the SD
       card was mounted and stayed at their defaults after every restart */
    apply_board_settings();
    setenv("TZ", settings_get()->timezone, 1);
    tzset();
    maint_log_status();
    crashlog_check();
    /* fixed CPU clock from teddybox.ini (power management only for that, no light sleep) */
    {
        int mhz = settings_get()->cpu_mhz;
        if (!settings_get()->decoder_celt && mhz < 240)
        {
            /* the ESP-ADF decoder stuttered at 160 MHz on some tonies */
            ESP_LOGW(TAG, "decoder = adf needs 240 MHz, ignoring cpu_mhz = %d", mhz);
            mhz = 240;
        }
        esp_pm_config_t pm = {.max_freq_mhz = mhz, .min_freq_mhz = mhz, .light_sleep_enable = false};
        esp_err_t err = esp_pm_configure(&pm);
        ESP_LOGI(TAG, "CPU clock %d MHz%s", mhz, err == ESP_OK ? "" : " (failed)");
    }
    memdiag_enable(settings_get()->mem_log);
    sfx_install(settings_get()->lang_id);

    ESP_LOGI(TAG, "Start codec chip");
    audio_hal_ctrl_codec(audio_board_get_hal(), AUDIO_HAL_CODEC_MODE_DECODE, AUDIO_HAL_CTRL_START);

    ESP_LOGI(TAG, "Start handlers");

    pb_init(set);


    if (rtc_storage.rtc_magic != 0xDEADC0DE || !rtc_checksum_valid())
    {
        ESP_LOGE(TAG, "RTC memory corrupted, reinit");
        memset(&rtc_storage, 0x00, sizeof(rtc_storage));
        rtc_storage.rtc_magic = 0xDEADC0DE;
        rtc_storage.volume = settings_get()->volume_default;
        rtc_storage.play_position = 0;
        rtc_checksum_update();
    }
    else if (rtc_storage.nfc_uid)
    {
        if (battery_test_start)
        {
            /* every discharge of the battery test plays the tonie from the start
               (a 12 h test file would otherwise run out in the second one) */
            rtc_storage.play_position = 0;
            rtc_checksum_update();
        }
        ESP_LOGI(TAG, "Inform playback handler UID %16llX / %d", rtc_storage.nfc_uid, rtc_storage.play_position);
        pb_set_last(rtc_storage.nfc_uid, rtc_storage.play_position, rtc_storage.audio_id);
    }

    if (rtc_storage.volume > ctrl_volume_max())
    {
        rtc_storage.volume = ctrl_volume_max();
        rtc_checksum_update();
    }
    audio_hal_set_volume(audio_board_get_hal(), rtc_storage.volume);

    dac3100_set_mute(true);

    if (setup_mode)
    {
        ESP_LOGI(TAG, "Setup mode%s", setup_requested ? " (requested)" : " (no settings yet)");
        /* the setup mode must be visible even with the LED switched off */
        if (led_get_brightness() == 0)
        {
            led_set_brightness(1);
        }
        ledman_change(SETUP_LED_PATTERN);
        /* "Hallo, nicht erschrecken ... brauche ich Hilfe bei der Installation" */
        dac3100_set_mute(false);
        pb_play_default(CONTENT_DEFAULT_INSTALLATION);
        /* returns only if nobody used it, restarts after saving */
        setup_portal_run(setup_remote);
        goto shutdown;
    }

    if (maint_mode)
    {
        /* silent: no sound, LED off, no NFC (a tonie on the box is not played) */
        ESP_LOGI(TAG, "Nightly update");
        ledman_change("off");
        battery_init();
        io_start(false);
        wifi_init();
        cloud_init();
        mqtt_ha_init();
        tc_remote_init();
        maint_guard_start();
        maint_run(storage_stop);
        /* Home Assistant shows the result (WiFi needs a few seconds, the run
           may have ended right away, e.g. battery too low) */
        maint_stage(L("result to Home Assistant", "Ergebnis an Home Assistant"));
        if (!mqtt_ha_flush(30000) && settings_get()->mqtt_host[0])
        {
            ESP_LOGW(TAG, "Result not sent to Home Assistant (MQTT not connected)");
        }
        tc_remote_shutdown();
        mqtt_ha_shutdown();
        maint_stage(L("switching off", "Ausschalten"));
        goto shutdown;
    }

    /* before the startup sound: its first reading is taken at rest (low battery at once on the LED) */
    battery_init();
    pb_play_default(CONTENT_DEFAULT_STARTUP);

    bool ear_big_prev = false;
    bool ear_small_prev = false;

    accel_init(board_handle);
    io_start(true);
    wifi_init();
    nfc_init();
    cloud_init();
    rtnl_init();
    mqtt_ha_init();
    tc_remote_init();
    /* already too much memory consumption, do not enable by default */
    /* updates come through the setup page, see ota.h */

    int64_t last_activity_time = esp_timer_get_time();
    /* small ear held alone: sleep timer on/off */
    int64_t small_ear_since = 0;
    uint32_t small_ear_volume = 0;
    bool small_ear_used = false;
    /* volume applied while the sleep timer fades, -1 = none */
    int sleep_fade_volume = -1;
    uint32_t sleep_fade_base = 0;
    /* a new firmware runs on probation until it confirms itself, see ota.h */
    const int64_t confirm_time = esp_timer_get_time() + OTA_CONFIRM_AFTER_US;
    bool confirmed = false;
    bool low_battery_warned = false;
    int64_t playing_until = 0;
    const int64_t poweroff_timeout = (int64_t)settings_get()->idle_timeout_s * 1000000LL;
    int64_t memdiag_next = esp_timer_get_time() + MEMDIAG_INTERVAL_US;

    charger_sound_t charger_sound = {0};

    int tw_main = taskwatch_add("main loop", 30000);
    while (1)
    {
        loop_wait();
        taskwatch_feed(tw_main);
        charge_tick();
        discharge_tick();
        led_system_tick();
        clip_tick();
        int64_t cur_time = esp_timer_get_time();

        if (cur_time >= memdiag_next)
        {
            memdiag_next = cur_time + MEMDIAG_INTERVAL_US;
            memdiag_log_tasks();
        }

        bool ear_big = audio_board_ear_big();
        bool ear_small = audio_board_ear_small();

        if (charger_sound_step(&charger_sound, cur_time, battery_is_charging()))
        {
            ESP_LOGI(TAG, "Charger connected, sound");
            tone_play(TONES_CHARGER);
        }

        if (ear_big && !ear_big_prev)
        {
            rtnl_event(RTNL3_EAR_BIG);
            int vol_up = dac3100_volume_step(rtc_storage.volume, 1);
            if (vol_up >= 0 && vol_up <= ctrl_volume_max())
            {
                ESP_LOGI(TAG, "Volume up");
                rtc_storage.volume = vol_up;
                audio_hal_set_volume(audio_board_get_hal(), rtc_storage.volume);
                rtnl_volume(rtc_storage.volume);
                tone_play(TONES_VOLUME_UP);
            }
            else
            {
                ESP_LOGI(TAG, "Volume up (limit)");
                tone_play(TONES_VOLUME_MAX);
            }
        }

        if (ear_small && !ear_small_prev)
        {
            small_ear_since = cur_time;
            small_ear_volume = rtc_storage.volume;
            small_ear_used = false;
            rtnl_event(RTNL3_EAR_SMALL);
            int vol_down = dac3100_volume_step(rtc_storage.volume, -1);
            if (vol_down >= 0)
            {
                ESP_LOGI(TAG, "Volume down");
                rtc_storage.volume = vol_down;
                audio_hal_set_volume(audio_board_get_hal(), rtc_storage.volume);
                rtnl_volume(rtc_storage.volume);
                tone_play(TONES_VOLUME_DOWN);
            }
            else
            {
                ESP_LOGI(TAG, "Volume down (limit)");
                tone_play(TONES_VOLUME_MIN);
            }
        }

        /* hold the small ear alone for 2 s: sleep timer on (30 min) or off;
           the volume step of the press is taken back */
        if (ear_small && !ear_big && !small_ear_used && small_ear_since &&
            cur_time - small_ear_since >= SLEEP_TIMER_HOLD_US)
        {
            small_ear_used = true;
            rtc_storage.volume = small_ear_volume;
            audio_hal_set_volume(audio_board_get_hal(), rtc_storage.volume);
            ctrl_request_sleep_timer(sleep_timer_active(&sleep_timer) ? 0 : SLEEP_TIMER_GESTURE_MIN);
        }
        if (!ear_small || ear_big)
        {
            small_ear_since = 0;
        }

        int sleep_req = ctrl_take(&ctrl_sleep_request);
        if (sleep_req >= 0)
        {
            bool was_active = sleep_timer_active(&sleep_timer);
            sleep_timer_set(&sleep_timer, cur_time, sleep_req);
            if (sleep_req)
            {
                ESP_LOGI(TAG, "Sleep timer: %d min", sleep_timer_remaining_min(&sleep_timer, cur_time));
                tone_play(TONES_SLEEP_ON);
            }
            else if (was_active)
            {
                ESP_LOGI(TAG, "Sleep timer off");
                tone_play(TONES_SLEEP_OFF);
            }
            if (sleep_fade_volume >= 0)
            {
                /* fade stopped (timer off or restarted): full volume again */
                sleep_fade_volume = -1;
                audio_hal_set_volume(audio_board_get_hal(), rtc_storage.volume);
            }
        }
        sleep_timer_left_min = sleep_timer_remaining_min(&sleep_timer, cur_time);
        if (sleep_timer_active(&sleep_timer))
        {
            int level = sleep_timer_level(&sleep_timer, cur_time);
            if (level < 0)
            {
                ESP_LOGI(TAG, "Sleep timer: time is up, switching off");
                pb_shutdown(0);
                break;
            }
            if (level < 1000)
            {
                int vol = (int)(rtc_storage.volume * level / 1000);
                /* also when the volume was changed meanwhile (ears, Home Assistant) */
                if (vol != sleep_fade_volume || rtc_storage.volume != sleep_fade_base)
                {
                    sleep_fade_volume = vol;
                    sleep_fade_base = rtc_storage.volume;
                    audio_hal_set_volume(audio_board_get_hal(), vol);
                }
            }
        }

        if (!confirmed && cur_time > confirm_time)
        {
            ota_confirm_running();
            confirmed = true;
        }

        int vol_req = ctrl_take(&ctrl_volume_request);
        if (vol_req >= 0)
        {
            ESP_LOGI(TAG, "Volume set to %d", vol_req);
            rtc_storage.volume = vol_req;
            audio_hal_set_volume(audio_board_get_hal(), rtc_storage.volume);
            rtnl_volume(rtc_storage.volume);
            last_activity_time = cur_time;
        }
        int vmax_spk = ctrl_take(&ctrl_vmax_spk_request), vmax_hdp = ctrl_take(&ctrl_vmax_hdp_request);
        if (vmax_spk >= 0 || vmax_hdp >= 0)
        {
            settings_t *ms = settings_get_mutable();
            if (vmax_spk >= 0)
            {
                ms->volume_max = vmax_spk;
            }
            if (vmax_hdp >= 0)
            {
                ms->volume_max_hdp = vmax_hdp;
            }
            if (ms->volume_default > ms->volume_max)
            {
                ms->volume_default = ms->volume_max;
            }
            ESP_LOGI(TAG, "Max volume: speaker %u %%, headphones %u %%", ms->volume_max, ms->volume_max_hdp);
            settings_save_later();
        }
        /* lower limit (new limit, headphones plugged in): turn down */
        if (rtc_storage.volume > (uint32_t)ctrl_volume_max())
        {
            rtc_storage.volume = ctrl_volume_max();
            ESP_LOGI(TAG, "Volume lowered to the limit %u %%", (unsigned)rtc_storage.volume);
            audio_hal_set_volume(audio_board_get_hal(), rtc_storage.volume);
        }
        int led_req = ctrl_take(&ctrl_led_request);
        if (led_req >= 0)
        {
            ESP_LOGI(TAG, "LED brightness: %d", led_req);
            led_set_brightness(led_req);
            if (settings_get()->led_brightness != led_req)
            {
                settings_get_mutable()->led_brightness = led_req;
                settings_save_later();
            }
        }

        int vmin_req = __atomic_exchange_n(&ctrl_vmin_request, 0, __ATOMIC_SEQ_CST);
        if (vmin_req)
        {
            ESP_LOGI(TAG, "Lowest volume step: %d dB", vmin_req);
            settings_get_mutable()->volume_min_db = vmin_req;
            apply_board_settings();
            settings_save_later();
        }
        if (ctrl_take_flag(&ctrl_save_request))
        {
            settings_save_later();
        }

        if (ctrl_take_flag(&ctrl_motion_save))
        {
            ESP_LOGI(TAG, "Slap %d%s, tilt %d", settings_get()->slap_level, settings_get()->slap_reverse ? " (reversed)" : "",
                     settings_get()->tilt_level);
            settings_save_later();
        }

        int eq_req = ctrl_take(&ctrl_eq_request);
        if (eq_req >= 0)
        {
            ESP_LOGI(TAG, "Speaker EQ: %s", speaker_eq_name(eq_req));
            dac3100_set_speaker_eq(eq_req);
            if (settings_get()->speaker_eq != eq_req)
            {
                settings_get_mutable()->speaker_eq = eq_req;
                settings_save_later();
            }
        }
        if (settings_save_at && cur_time >= settings_save_at)
        {
            settings_save_now();
        }
        if (ctrl_poweroff_request)
        {
            ESP_LOGI(TAG, "Power off requested");
            break;
        }

        if (remute_time != 0 && cur_time > remute_time)
        {
            remute_time = 0;
            dac3100_set_mute(!pb_is_playing());
        }
        /* a figure taken off: the end of its playback does not mute, the
           amplifier stayed on until the next sound */
        if (remute_time == 0 && !pb_is_playing() && !dac3100_is_muted())
        {
            dac3100_set_mute(true);
        }

        /* waiting for its download is not idle: the box switched off with a
           figure on it (#178) */
        if (pb_is_playing() || pb_is_waiting() || ear_big || ear_small)
        {
            last_activity_time = cur_time;
        }

        /* also after the playback ended: a tonie played to the end continues
           from the start, after deep sleep too */
        uint64_t last_uid;
        uint32_t last_pos, last_aid;
        pb_get_last(&last_uid, &last_pos, &last_aid);
        if (last_uid)
        {
            rtc_storage.nfc_uid = last_uid;
            rtc_storage.play_position = last_pos;
            rtc_storage.audio_id = last_aid;
        }

        /* feedback for the gestures with both ears; they are evaluated by
           the I/O task (ears_step), so restart and original firmware work even when this
           loop hangs */
        int ears_sig = ears_signal;
        if (ears_sig != EG_NONE)
        {
            ears_signal = EG_NONE;
            if (ears_sig == EG_RESTART_ARMED || ears_sig == EG_OFW_ARMED)
            {
                if (ears_sig == EG_RESTART_ARMED)
                {
                    pb_stop();
                }
                else
                {
                    ledman_change("fadeblink blue");
                }
                tone_play(TONES_CONFIRM);
            }
            else if (ears_sig == EG_CANCELLED)
            {
                ledman_change("idle");
            }
        }
        if (ctrl_take_flag(&ctrl_restart_request))
        {
            ESP_LOGW(TAG, "Restarting");
            leaving = true;
            dac3100_set_mute(true);
            storage_stop();
            rtc_checksum_update();
            vTaskDelay(pdMS_TO_TICKS(100));
            esp_restart();
        }
        if (ctrl_take_flag(&ctrl_setup_request))
        {
            leaving = true;
            ESP_LOGW(TAG, "Restarting into setup mode (Home Assistant)");
            dac3100_set_mute(true);
            storage_stop();
            rtc_checksum_update();
            setup_request_magic = SETUP_REQUEST_MAGIC;
            vTaskDelay(pdMS_TO_TICKS(100));
            esp_restart();
        }
        if (ctrl_take_flag(&ctrl_boot_original_request))
        {
            ESP_LOGW(TAG, "Switching to the original firmware");
            leaving = true;
            dac3100_set_mute(true);
            storage_stop();
            rtc_checksum_update();
            bootsel_boot_original();
            /* only returns on error; the card is unmounted by now, so
               start TeddyBox again instead of running on without it */
            ledman_change("failed");
            vTaskDelay(pdMS_TO_TICKS(2000));
            esp_restart();
        }

        battery_state_t bat = battery_get_state();
        if (bat == BATTERY_CRITICAL)
        {
            ESP_LOGW(TAG, "Battery critical (%lu mV), shutting down", (unsigned long)battery_get_mv());
            discharge_critical();
            charge_lock();
            ledman_set_system(LED_SYSTEM_EMPTY); /* red until off */
            /* no new cloud step: with the tonie stopped the freshness check
               started next to the announcement (log 8, 18 Dec: TLS failed
               for lack of memory) */
            cloud_stop(0);
            pb_play_default(CONTENT_DEFAULT_LOW_BATTERY_SHUTDOWN);
            /* Give the announcement time to start and finish: until the
               playback was quiet for 2 s, at most 12 s. A fixed 1 s and then
               "while playing" cut it after 0.4 s when its first start failed
               and the retry came 1.2 s later (log 8, #84). */
            int quiet_ms = 0;
            for (int t = 0; t < 12000 && quiet_ms < 2000; t += 100)
            {
                vTaskDelay(100 / portTICK_PERIOD_MS);
                quiet_ms = pb_is_busy() ? 0 : quiet_ms + 100;
            }
            break;
        }
        /* idle for 3 s: right after the startup sound the tonie on the box
           is about to start (~0.2 s later); a warning queued in that gap
           stopped it again (seen with "low at start") */
        /* a figure whose start was asked for, or that waits for its download:
           the warning stopped it, and then the box stayed silent (#193) */
        if (pb_is_playing() || pb_is_waiting() || pb_settling())
        {
            playing_until = cur_time;
        }
        if (bat == BATTERY_LOW && !low_battery_warned && !pb_is_playing() && cur_time - playing_until >= 3000000)
        {
            /* do not interrupt a story, warn as soon as the box is idle */
            ESP_LOGW(TAG, "Battery low (%lu mV)", (unsigned long)battery_get_mv());
            pb_play_default(CONTENT_DEFAULT_LOW_BATTERY_WARN);
            low_battery_warned = true;
        }
        else if (battery_is_charging())
        {
            /* warn once per discharge: a reading just above the upper
               threshold (hysteresis) does not count as recharged */
            low_battery_warned = false;
        }

        if ((cur_time - last_activity_time) > poweroff_timeout)
        {
            break;
        }

        ear_big_prev = ear_big;
        ear_small_prev = ear_small;

        /* keep it valid at all times, a software reset can come anytime */
        rtc_checksum_update();
    }

    remotes_on = true;
shutdown:
    leaving = true;
    /* plan the nightly update (needs the clock, set from teddyCloud) */
    maint_schedule_next();
    audio_board_set_timer_wakeup(maint_sleep_us());
    maint_clock_sleep();
    ledman_change("poweroff");
    /* silent at once, and the playback stops reading the card (and aborts
       its download) before it is unmounted. Before, a tonie went on playing
       for the 10 s the cloud wait took, with the LED already off (log 27) */
    dac3100_set_mute(true);
    if (remotes_on)
    {
        /* after the mute: with a broker that does not answer this takes
           seconds, in which the box seemed to ignore the ears */
        pb_shutdown(0);
        /* no new cloud step either: with the tonie stopped a freshness check
           started here and held up the power off, about 10 s over a slow
           connection (log 27, 1 Jan). storage_stop() waits for its end. */
        cloud_stop(0);
        tc_remote_shutdown();
        mqtt_ha_shutdown();
    }
    storage_stop();
    rtc_checksum_update();

    ESP_LOGI(TAG, "Poweroff");
    /* switched off normally (ears, idle, battery) within the first seconds
       of a new firmware: it worked, a deep sleep on probation would roll it
       back (a crash or a failed hardware check never gets here) */
    ota_confirm_running();
    maint_run_end();
    audio_board_set_charger(battery_is_charging());
    vTaskDelay(500 / portTICK_PERIOD_MS);
    audio_board_poweroff();

    ESP_LOGE(TAG, "back, quite unexpected...");
}
