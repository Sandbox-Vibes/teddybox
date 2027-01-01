/* The box in the hands of a child: main.c, nfc.c, accel.c and the DAC driver
   on top of the playback and cloud code of sim.c. Ears, slaps, tilts, figures
   (also two at once), headphones, the sleep timer, Home Assistant and the
   battery, in random order and at the same time, also while the box switches
   off. Every start is a process, the card and the RTC memory outlive it.
   With ESP-IDF at hand its MQTT client runs too, against broker.c, and the
   remote control, the figures' names and the RTNL events of teddyCloud,
   against web.c.
     ./ops [seed] [starts] [faults: w WiFi/server, s SD card, m memory,
     q MQTT server,
     h teddyCloud's web interface, - none] [-v]
   Checked: the box obeys within its times, plays the figure that is there and
   nothing else, is silent without one, has the volume it reports, only goes
   off when told to, in time and with the card unmounted, and goes on where it
   stopped. */
#define SIM_STORY
#include "sim.c"
#include <math.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include "accel.h"
#include "bootsel.h"
#include "box_state.h"
#include "broker.h"
#include "charge_led.h"
#include "control.h"
#include "discharge_rec.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "led.h"
#include "ledman.h"
#include "lis3dh_regs.h"
#include "maint.h"
#include "mqtt_ha.h"
#include "nfc.h"
#include "ofw_patch.h"
#include "ota.h"
#include "rtnl.h"
#include "sfx.h"
#include "i2c_bus.h"
#include "tc_remote.h"
#include "tonie_names.h"
#include "tonie_seen.h"
#include "wifi.h"
#ifdef SIM_MQTT
#include "cJSON.h"
#include "crashlog.h"
#endif

void app_main(void);
extern char __start_rtc_noinit[], __stop_rtc_noinit[];
enum { OFF = 80, RESTART, ORIGINAL };
static const char *const exit_name[] = {"off", "restart", "original firmware"};
enum { E_EARS, E_HA, E_SLEEP, E_IDLE, E_BATTERY, E_RESTART, E_ORIGINAL, E_SETUP, E_HA_ORIGINAL, E_WEB, E_WEB_SETUP, E_WEB_ORIGINAL, ENDS };
static const char *const end_name[] = {"both ears", "Home Assistant", "sleep timer", "idle", "battery critical", "restart gesture",
                                       "original firmware gesture", "setup from Home Assistant", "original firmware from Home Assistant",
                                       "teddyCloud", "setup from teddyCloud", "original firmware from teddyCloud"};

/* --- what outlives a start */
static struct
{
    char rtc[512];
    bool ok, locked, kept; /* the RTC memory is valid */
    bool percent; /* the percent of a battery at rest was shown, and it was not charged since */
    int last;  /* how the last start ended */
    bool setup;
    settings_t settings;
    int volume;
    int figure, block, audio_id; /* where it stopped, figure -1: not known */
    int count[ENDS], longest_ms[ENDS], figures, resumed, not_unmounted;
    /* -oom */
    char place[200][64];
    int places;
    bool place_hit;
} *box;
#ifdef SIM_MOSQUITTO
#define MQ_STORY (mq_story >= 0)
static atomic_int box_commands; /* carried out */
void broker_watch(const char *cmd);
#else
#define MQ_STORY 0
#endif
static char scarce_place[64];
static bool scarce; /* -oom: one place gets no memory, see scarce_story() */

#ifdef SIM_MQTT
#define HAVE_MQTT 1
#else
#define HAVE_MQTT 0
void broker_command(const char *cmd, const char *payload) { (void)cmd, (void)payload; }
void broker_retain(const char *cmd) { (void)cmd; }
const char *const broker_name[B_MODES] = {""};
atomic_int broker_mode, broker_volume, broker_discoveries;
atomic_bool broker_online, broker_retained;
#endif
/* what the page of teddyCloud's plugin sends; counted: nothing may be carried out twice */
static void web_do(const char *cmd, const char *key, const char *value, int age)
{
#ifdef SIM_MQTT
    static const struct { const char *name; int cmd; } kind[] = {
        {"volume", HA_CMD_VOLUME}, {"stop", HA_CMD_STOP}, {"next", HA_CMD_NEXT}, {"prev", HA_CMD_PREV}, {"poweroff", HA_CMD_POWEROFF},
        {"original", HA_CMD_BOOT_ORIGINAL}, {"setup", HA_CMD_SETUP}, {"sleep_timer", HA_CMD_SLEEP_TIMER}, {"led", HA_CMD_LED},
        {"speaker_eq", HA_CMD_SPEAKER_EQ}, {"slap", HA_CMD_SLAP}, {"tilt", HA_CMD_TILT}, {"slap_reverse", HA_CMD_SLAP_REVERSE}};
    for (size_t i = 0; i < sizeof(kind) / sizeof(kind[0]); i++)
    {
        /* too old: only settings are carried out */
        if (!strcmp(kind[i].name, key ? key : cmd) && (key || age < 600))
        {
            web->sent[kind[i].cmd]++;
        }
    }
    NOTE("teddyCloud's page: %s %s %s%s", cmd, key ? key : "", value ? value : "", age ? ", old" : "");
    web_command(cmd, key, value, age);
#else
    (void)cmd, (void)key, (void)value, (void)age;
#endif
}

/* --- the hands */
static atomic_bool ear_big, ear_small, headphones;
static _Atomic uint64_t tag[2]; /* on the box, 0 none */
static _Atomic float roll, pitch;
static atomic_int slap_side;
static atomic_int battery = BATTERY_OK;
static atomic_bool charging;
static atomic_int expected; /* exit code, 0: the box has to stay on */
static atomic_bool closing_checked; /* no faults: the card has to be unmounted */
static atomic_bool unmounted, setup_ran;
static int64_t asked_us;

/* --- board */
bool audio_board_ear_big(void) { return ear_big; }
bool audio_board_ear_small(void) { return ear_small; }
bool audio_board_charger_present(void) { return charging; }
void audio_board_set_charge_display(bool on) { (void)on; }
void audio_board_set_battery_test(bool on) { (void)on; }
void audio_board_set_timer_wakeup(uint64_t us) { (void)us; }
/* main.c plans the night first when it switches off. A freshness check that
   starts after that holds it up (log 27, 1 Jan), except in the step that runs
   already (a connection is open). freshness_min = 0: one is always due. */
static _Atomic int64_t off_since;
void maint_schedule_next(void)
{
    off_since = connection ? 0 : esp_timer_get_time();
}
esp_err_t freshness_run(void)
{
    if (off_since && esp_timer_get_time() - off_since > 300000)
    {
        BUG("freshness check started while switching off");
    }
    return ESP_OK;
}
/* every way out of main.c (power off, the restarts) asks the cloud task to
   stop before it waits for the playback: in that wait a freshness check
   started and held up the restart by ears (log 30, 1 Jan) */
static _Atomic bool cloud_asked;
bool __real_cloud_stop(uint32_t wait_ms);
bool __wrap_cloud_stop(uint32_t wait_ms)
{
    cloud_asked = true;
    return __real_cloud_stop(wait_ms);
}
bool __real_pb_shutdown(int wait_ms);
bool __wrap_pb_shutdown(int wait_ms)
{
    if (wait_ms && !cloud_asked)
    {
        BUG("waits for the playback before the cloud task is stopped");
    }
    return __real_pb_shutdown(wait_ms);
}
bool audio_board_sleep_check(bool stay, bool must) { (void)stay, (void)must; return false; }
void audio_board_sleep_again(void) { BUG("sleep"); }
bool audio_board_battery_test_started(void) { return false; }
const char *audio_board_wake_info(void) { return ""; }
void audio_board_set_charger(bool on) { (void)on; }
bool audio_board_selftest(char *failed, size_t n) { (void)failed, (void)n; return true; }
esp_err_t audio_board_sdcard_init(esp_periph_set_handle_t set, periph_sdcard_mode_t mode)
{
    (void)set, (void)mode;
    return ESP_OK;
}
audio_hal_handle_t audio_board_get_hal(void) { return &AUDIO_CODEC_DAC3100_DEFAULT_HANDLE; }
esp_err_t audio_board_sdcard_unmount(void)
{
    if (sd_open_files())
    {
        BUG("the card is unmounted with %d open files: %s", sd_open_files(), sd_open_name());
    }
    sd_unmounted = true;
    unmounted = true;
    return ESP_OK;
}
static struct lis3dh_s lis;
static struct audio_board_handle board = {.lis3dh = &lis};
static struct trf7962a_s trf;
trf7962a_t audio_board_get_trf(void) { return &trf; }
static esp_err_t lis_fetch(lis3dh_t l, float *a)
{
    (void)l;
    float r = roll * M_PI / 180, p = pitch * M_PI / 180;
    a[2] = -sinf(p);
    a[1] = sinf(r) * cosf(p);
    a[0] = -cosf(r) * cosf(p);
    return ESP_OK;
}
audio_board_handle_t audio_board_init(void)
{
    lis.fetch = lis_fetch;
    dac3100_init(NULL);
    return &board;
}

/* accelerometer: a slap fills the FIFO and rings the click interrupt */
static void (*click)(void *);
esp_err_t gpio_isr_handler_add(gpio_num_t pin, void (*fn)(void *), void *arg)
{
    (void)arg;
    click = pin == LIS3DH_IRQ_GPIO ? fn : click;
    return ESP_OK;
}
esp_err_t lis3dh_get_reg(lis3dh_t l, uint8_t reg, uint8_t *v)
{
    (void)l;
    *v = reg == LIS3DH_FIFO_SRC_REG ? 0x40 : reg == LIS3DH_CLICK_SRC ? (slap_side ? 0x40 : 0) : 0;
    return ESP_OK;
}
esp_err_t lis3dh_read_burst(lis3dh_t l, uint8_t reg, uint8_t *buf, int len)
{
    (void)l, (void)reg;
    int16_t *s = (int16_t *)buf;
    for (int i = 0; i < len / 6; i++)
    {
        int v = i == 10 ? slap_side * 6000 : i == 14 ? slap_side * -1000 : 0;
        s[3 * i] = v / 10, s[3 * i + 1] = v, s[3 * i + 2] = v;
    }
    return ESP_OK;
}
esp_err_t lis3dh_setup_click(lis3dh_t l, uint8_t t) { (void)l, (void)t; return ESP_OK; }

/* NFC: figures in privacy mode (figure 3 is a tag without it); two at once collide */
static struct { uint64_t uid; bool powered, unlocked; } chip[2];
static uint8_t rnd16[2];
static bool field, heard_tag;
static void tags(void)
{
    for (int i = 0; i < 2; i++)
    {
        uint64_t t = tag[i];
        if (!field || chip[i].uid != t)
        {
            chip[i].uid = t;
            chip[i].unlocked = t == UID(3);
        }
        chip[i].powered = field && t;
    }
}
void trf7962a_field(trf7962a_t c, bool on) { (void)c; tags(); field = on; tags(); }
esp_err_t trf7962a_reset(trf7962a_t c) { trf7962a_field(c, false); sim_sleep(5); return ESP_OK; }
bool trf7962a_heard(trf7962a_t c) { (void)c; return heard_tag; }
esp_err_t trf7962a_xmit(trf7962a_t c, uint8_t *tx, uint8_t txl, uint8_t *rx, uint8_t *rxl)
{
    (void)c, (void)txl;
    sim_sleep(5);
    tags();
    int answers = 0;
    *rxl = 0;
    for (int i = 0; i < 2; i++)
    {
        if (!chip[i].powered)
        {
            continue;
        }
        bool plain = chip[i].uid == UID(3);
        uint8_t a[12] = {0};
        int n = 0;
        switch (tx[1])
        {
        case 0xB2:
            if (plain)
            {
                a[0] = a[1] = 1;
                n = 4;
                break;
            }
            rnd16[0] = sim_rnd(256), rnd16[1] = sim_rnd(256);
            memcpy(a + 1, rnd16, 2);
            n = 5;
            break;
        case 0xB3:
        {
            uint32_t p = (tx[4] ^ rnd16[0]) | (tx[5] ^ rnd16[1]) << 8 | (tx[6] ^ rnd16[0]) << 16 | (uint32_t)(tx[7] ^ rnd16[1]) << 24;
            chip[i].unlocked = chip[i].unlocked || p == 0x7FFD6E5B;
            n = plain ? 4 : p == 0x7FFD6E5B ? 3 : 0;
            a[0] = plain;
            break;
        }
        case 0x01:
            for (int k = 0; k < 8; k++)
            {
                a[2 + k] = chip[i].uid >> (8 * k);
            }
            n = chip[i].unlocked ? 12 : 0;
            break;
        case 0x20:
            memset(a + 1, 1, 4);
            n = chip[i].unlocked ? 7 : 0;
            break;
        }
        if (n)
        {
            answers++;
            memcpy(rx, a, n);
            *rxl = n;
        }
    }
    heard_tag = answers > 0;
    return answers == 1 ? ESP_OK : ESP_FAIL;
}

/* DAC: its registers */
static _Atomic uint8_t dac[256][128];
static atomic_int dac_page;
i2c_bus_handle_t i2c_bus_create(i2c_port_t port, i2c_config_t *cfg)
{
    (void)port, (void)cfg;
    return dac;
}
esp_err_t i2c_bus_write_bytes(i2c_bus_handle_t bus, int addr, uint8_t *reg, int reg_len, uint8_t *data, int len)
{
    (void)bus, (void)addr, (void)reg_len, (void)len;
    if (*reg == 0)
    {
        dac_page = *data;
    }
    else
    {
        dac[dac_page][*reg & 127] = *data;
    }
    return ESP_OK;
}
esp_err_t i2c_bus_read_bytes(i2c_bus_handle_t bus, int addr, uint8_t *reg, int reg_len, uint8_t *out, int len)
{
    (void)bus, (void)addr, (void)reg_len, (void)len;
    *out = dac_page == 0 && *reg == 67 ? (headphones ? 0x20 : 0) : dac[dac_page][*reg & 127];
    return ESP_OK;
}
static bool silent(void) { return dac3100_get_output() == DAC3100_OUT_SPEAKER ? dac[1][42] == 0 : !(dac[1][40] & 4); }
/* length of the last tone of the beep generator */
static int tone_ms(void) { return (dac[0][73] << 16 | dac[0][74] << 8 | dac[0][75]) / 48; }
static int dac_half_db(void) { return (int8_t)dac[0][65]; }

/* --- the parts that do not matter here */
#ifdef SIM_MQTT
const char *battery_state_name(battery_state_t s) { return s == BATTERY_OK ? "ok" : "low"; }
/* the load pulls the voltage down after a start */
static atomic_bool percent_settled; /* asked for the percent in the first 45 s and after them */
uint32_t battery_get_rest_mv(void)
{
    static _Atomic int64_t first;
    int64_t none = 0, t = esp_timer_get_time();
    atomic_compare_exchange_strong(&first, &none, t);
    percent_settled = percent_settled || t - first > 46000000;
    return esp_timer_get_time() < 30000000 ? 3610 : 3700;
}
int charge_limit_pct(int pct) { return pct; }
int64_t charge_clock_s(void) { return 1000; }
static atomic_bool charged; /* in this start, see charge_since() */
bool charge_since(int64_t t_s) { (void)t_s; return charged; }
const discharge_stats_t *discharge_last(void) { return NULL; }
const dis_curve_t *discharge_curve(void)
{
    static dis_curve_t c;
    return &c;
}
const char *taskwatch_last_reason(void) { return ""; }
time_t maint_last(char *result, size_t n) { snprintf(result, n, "-"); return 0; }
bool crashlog_delete(void) { return sim_unlink(CRASHLOG_PATH) == 0; }
void __real_box_cmd_exec(ha_cmd_t cmd, int value, const char *who);
void __wrap_box_cmd_exec(ha_cmd_t cmd, int value, const char *who)
{
    if (!strcmp(who, "teddyCloud"))
    {
        web_ran(cmd);
    }
#ifdef SIM_MOSQUITTO
    else
    {
        box_commands++;
    }
#endif
    __real_box_cmd_exec(cmd, value, who);
}
/* cJSON takes its memory from the box's heap */
static void *json_malloc(size_t n) { return sim_alloc(n, "cJSON", 1); }
#else
void mqtt_ha_init(void) {}
void mqtt_ha_shutdown(void) {}
bool mqtt_ha_flush(int timeout_ms) { (void)timeout_ms; return true; }
void tc_remote_init(void) {}
void tc_remote_shutdown(void) { sim_sleep(sim_rnd(300)); }
void rtnl_init(void) {}
void rtnl_tag(uint64_t uid, bool valid) { (void)uid, (void)valid; }
void rtnl_tag_removed(uint64_t uid) { (void)uid; }
void rtnl_volume(int v) { (void)v; }
bool tonie_names_recover(void) { return false; }
bool tonie_names_close(void) { return true; }
#endif
void tonie_seen_add(uint64_t uid) { (void)uid; }
void setup_portal_run(bool remote) { (void)remote; setup_ran = true; sim_sleep(3000); expected = OFF; }
void battery_init(void) {}
void battery_poll(void) {}
uint32_t battery_get_mv(void) { return 3500; }
bool battery_is_charging(void) { return charging; }
battery_state_t battery_get_state(void) { return battery; }
void discharge_init(void) {}
void discharge_tick(void) {}
void discharge_critical(void) {}
void charge_init(void) {}
void charge_station(bool on) { (void)on; }
/* locked after a critical shutdown: the next start has to sleep again at once */
void charge_lock(void) { box->locked = true; }
bool charge_locked(void) { return box->locked; }
uint64_t charge_lock_wake_us(void) { return 0; }
static bool blinked;
void charge_lock_blink(void) { blinked = true; }
void audio_board_sleep_unstarted(void)
{
    if (!box->locked || !blinked || watches || wifi_up || pb_is_playing())
    {
        BUG("asleep: locked %d, blinked %d, %d tasks, WiFi %d", box->locked, blinked, watches, wifi_up);
    }
    box->locked = false; /* charged */
    _exit(OFF);
}
static atomic_bool main_hangs, main_runs;
void charge_tick(void)
{
    main_runs = true;
    while (main_hangs)
    {
        sim_sleep(100);
    }
}
bool charge_led_enabled(void) { return false; }
void charge_led_set_enabled(bool on) { (void)on; }
bool charge_battery_test_enabled(void) { return false; }
void charge_set_battery_test(bool on) { (void)on; }
charge_display_result_t charge_display(uint64_t us) { (void)us; return CHARGE_DISPLAY_START; }
void maint_clock_wake(void) {}
void maint_clock_sleep(void) {}
bool maint_due(void) { return false; }
uint64_t maint_sleep_us(void) { return 0; }
void maint_run(void (*before_restart)(void)) { (void)before_restart; }
void maint_guard_start(void) {}
void maint_stage(const char *s) { (void)s; }
void maint_run_end(void) {}
void maint_log_status(void) {}
void memdiag_init(void) {}
void memdiag_enable(bool on) { (void)on; }
void memdiag_log_tasks(void) {}
void ledman_init(void) { led = "idle"; }
void ledman_set_system(led_system_t s) { (void)s; }
static atomic_int led_level = 3;
void led_set_brightness(int l) { led_level = l; }
int led_get_brightness(void) { return led_level; }
void crashlog_check(void) {}
esp_err_t sfx_install(uint8_t l) { (void)l; return ESP_OK; }
bool ofw_patch_recover(void) { return false; }
void settings_init(void) {}
void settings_load_ini(void) {}
bool settings_recover_ini(void) { return false; }
int settings_ini_exists(void) { return 1; }
esp_err_t nvs_flash_init(void) { return ESP_OK; }
bool ota_on_probation(void) { return false; }
void ota_confirm_running(void) {}
void ota_reject_running(const char *why) { BUG("%s", why); }
void bootsel_init(void) {}
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause(void) { return ESP_SLEEP_WAKEUP_EXT0; }
esp_reset_reason_t esp_reset_reason(void) { return box->last == RESTART ? ESP_RST_SW : ESP_RST_DEEPSLEEP; }
/* the WiFi needs a few seconds after the start */
static void wifi_task(void *arg)
{
    (void)arg;
    sim_sleep(1000 + sim_rnd(5000));
    wifi_up = true;
    vTaskDelete(NULL);
}
void wifi_init(void) { xTaskCreate(wifi_task, "wifi", 4096, NULL, 5, NULL); }

/* --- the box goes off */
#ifdef SIM_MQTT
static bool web_only_once;
static bool web_used(void) { return settings.tc_remote && settings.tc_web_port; }
#else
static bool web_used(void) { return false; }
#endif
static int end = -1;
static void leave(int how)
{
    static atomic_flag once = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&once))
    {
        pthread_exit(NULL);
    }
    if (!expected || (expected != how))
    {
        BUG("%s, expected: %s", exit_name[how - OFF], expected ? exit_name[expected - OFF] : "stay on");
    }
    int ms = (esp_timer_get_time() - asked_us) / 1000;
    NOTE("%s, %d ms after being asked", exit_name[how - OFF], ms);
    if (end >= 0)
    {
        box->count[end]++;
        box->longest_ms[end] = ms > box->longest_ms[end] ? ms : box->longest_ms[end];
    }
    if (!unmounted && !main_hangs)
    {
        box->not_unmounted++;
        if (closing_checked)
        {
            BUG("off without unmounting the card");
        }
    }
#ifdef SIM_MOSQUITTO
    for (int i = 0; i < 300 && broker_online; i++)
    {
        usleep(1000); /* a real server is not 50 times faster */
    }
#endif
    if (HAVE_MQTT && how == OFF && closing_checked && wifi_up && broker_online)
    {
        BUG("off, but Home Assistant was not told");
    }
#ifdef SIM_MQTT
    if (web_only_once && web->nvs_done != web->last_id)
    {
        BUG("%s, and the next start would do it again", exit_name[how - OFF]);
    }
    if (how == OFF && closing_checked && web_used() && wifi_up && web->online)
    {
        BUG("off, but teddyCloud was not told");
    }
#endif
    if (how == OFF && closing_checked && !silent())
    {
        BUG("off, but not muted");
    }
    size_t n = __stop_rtc_noinit - __start_rtc_noinit;
    if (n > sizeof(box->rtc))
    {
        BUG("%zu bytes of RTC memory", n);
    }
    memcpy(box->rtc, __start_rtc_noinit, n);
    box->settings = settings;
    box->volume = ctrl_get_volume();
    box->kept = true;
    box->percent = !charged && (box->percent || percent_settled);
    box->setup = end == E_SETUP || end == E_WEB_SETUP;
    if (scarce && !box->places)
    {
        box->places = heap_places(box->place, 200);
    }
    fflush(stdout);
    _exit(how);
}
void audio_board_poweroff(void) { leave(OFF); }
void esp_restart(void) { leave(RESTART); __builtin_unreachable(); }
esp_err_t bootsel_boot_original(void)
{
    leave(ORIGINAL);
    return ESP_OK;
}

/* --- the story */
static void press(atomic_bool *ear, int ms)
{
    *ear = true;
    sim_sleep(ms);
    *ear = false;
}
static void put(int slot, int i)
{
    NOTE("figure %d %s", i, i < 0 ? "taken off" : slot ? "next to it" : "placed");
    tag[slot] = i < 0 ? 0 : UID(i);
}
static void slap(int side)
{
    NOTE("slap");
    slap_side = side;
    if (click)
    {
        click(NULL);
    }
}
static void tilt(float r, float p, int ms)
{
    roll = r;
    pitch = p;
    sim_sleep(ms);
    roll = pitch = 0;
}
static void plug(bool in)
{
    NOTE("headphones %s", in ? "in" : "out");
    headphones = in;
    headset_irq = true;
}
/* what the hands do at any time */
static void hands(void)
{
    static const char *const commands[][2] = {{"volume", "35"}, {"volume", "nan"}, {"next", "PRESS"}, {"prev", "PRESS"}, {"stop", "PRESS"},
                                              {"led", "1"}, {"slap", "4"}, {"sleep_timer", "30"}, {"sleep_timer", "0"}, {"speaker_eq", "x"},
                                              {"", ""}, {"volume", "123456789012345678901234567890"}, {"slap_reverse", "ON"}, {"nothing", "1"}};
    static const char *const page[][3] = {{"volume", NULL, "35"}, {"volume", NULL, "1e99"}, {"next"}, {"prev"}, {"stop"}, {"refresh"},
                                          {"sleep_timer", NULL, "30"}, {"sleep_timer", NULL, "0"}, {"sleep_timer", NULL, "-1000000"},
                                          {"set", "led", "2"}, {"set", "led", "1000000"}, {"set", "speaker_eq", "1"}, {"set", "slap", "4"},
                                          {"set", "tilt", "-3"}, {"set", "slap_reverse", "true"}, {"set", "volume_max", "80"},
                                          {"set", "volume_max_hdp", "60"}, {"set", "volume_min_db", "-64"}, {"set", "ears_poweroff", "1"},
                                          {"set", "nothing", "1"}, {"set"}, {"nothing"}, {"crash_clear"}, {"set", "idle_timeout", "9"}};
    switch (sim_rnd(HAVE_MQTT ? 23 : 17))
    {
    case 20:
    case 21:
    case 22:
        for (int n = sim_rnd(4) ? 1 : 1 + sim_rnd(12); n > 0; n--)
        {
            const char *const *c = page[sim_rnd(sizeof(page) / sizeof(page[0]))];
            web_do(c[0], c[1], c[2], 0);
        }
        if (sim_rnd(4) == 0)
        {
            web_do((const char *[]){"poweroff", "original", "setup", "stop"}[sim_rnd(4)], NULL, NULL, 700);
        }
        break;
    case 17:
    case 18:
    case 19:
    {
        const char *const *c = commands[sim_rnd(sizeof(commands) / sizeof(commands[0]))];
        broker_command(c[0], c[1]);
        break;
    }
    case 0:
    case 1:
    case 2:
        put(0, sim_rnd(FIGURES));
        break;
    case 3:
        put(0, -1);
        break;
    case 4:
        put(1, sim_rnd(3) ? -1 : (int)sim_rnd(FIGURES));
        break;
    case 5:
    case 6:
        press(&ear_big, 60 + sim_rnd(700));
        break;
    case 7:
    case 8:
        press(&ear_small, 60 + sim_rnd(700));
        break;
    case 9:
    case 10:
        slap(sim_rnd(2) ? 1 : -1);
        break;
    case 11:
        tilt(sim_rnd(2) ? 32 : -32, sim_rnd(2) ? 32 : -32, sim_rnd(3000));
        break;
    case 12:
        plug(sim_rnd(2));
        break;
    case 13:
        ctrl_request_volume(sim_rnd(101));
        ctrl_request_volume_max(sim_rnd(2) ? 30 + (int)sim_rnd(71) : -1, 30 + (int)sim_rnd(71));
        break;
    case 14:
        ctrl_request_speaker_eq(sim_rnd(SPEAKER_EQ_COUNT));
        ctrl_request_motion(1 + sim_rnd(5), 1 + sim_rnd(5), sim_rnd(2));
        ctrl_request_volume_min(sim_rnd(2) ? -64 : -20 - (int)sim_rnd(21));
        break;
    case 15:
        charging = sim_rnd(2);
        charged = charged || charging;
        battery = !charging && sim_rnd(2) ? BATTERY_LOW : BATTERY_OK; /* on the station it is never low, see battery.c */
        break;
    default:
        press(&ear_small, 2300 + sim_rnd(500)); /* sleep timer on or off */
        break;
    }
}
static void storm_step(void)
{
    if (has(faults, 'w') && sim_rnd(4) == 0)
    {
        calm = false;
        wifi_up = sim_rnd(3) != 0;
        server_mode = sim_rnd(2) ? (int)sim_rnd(S_MODES) : S_OK;
        server_kib_s = sim_rnd(3) ? 300 : 5 + sim_rnd(20);
        NOTE("WiFi %d, server: %s", wifi_up, mode_name[server_mode]);
    }
    if (has(faults, 'q') && sim_rnd(4) == 0)
    {
        broker_mode = sim_rnd(3) ? (int)sim_rnd(B_MODES) : B_OK;
        NOTE("MQTT server: %s", broker_name[broker_mode]);
    }
#ifdef SIM_MQTT
    if (has(faults, 'h') && sim_rnd(4) == 0)
    {
        web_mode = sim_rnd(3) ? (int)sim_rnd(WEB_MODES) : WEB_OK;
        NOTE("teddyCloud's web interface: %s", web_mode_name[web_mode]);
    }
#endif
    if (has(faults, 's') && sim_rnd(5) == 0)
    {
        sd_fault_permille = (int[]){0, 5, 50, 300}[sim_rnd(4)];
    }
    if (has(faults, 'm') && sim_rnd(5) == 0)
    {
        oom_permille = (int[]){0, 10, 100, 300}[sim_rnd(4)];
    }
}
static void volume_is_in(int percent, int ms, const char *when)
{
    WAIT((int)ctrl_get_volume() == percent, ms, when);
    sim_sleep(200);
    if (dac_half_db() != dac3100_volume_half_db(percent))
    {
        BUG("%s: the DAC has %d half dB, volume %d %% is %d", when, dac_half_db(), percent, dac3100_volume_half_db(percent));
    }
}
static void volume_is(int percent, const char *when) { volume_is_in(percent, 1000, when); }
/* nobody touches it: everything has to work */
static int check(void)
{
    put(0, -1);
    put(1, -1);
    battery = BATTERY_OK;
    faults_off();
    broker_mode = B_OK;
#ifdef SIM_MQTT
    web_mode = WEB_OK;
#endif
    NOTE("calm");
#ifdef SIM_MQTT
    if (web_used())
    {
        /* what the page sent in the storm still comes: 30 s until the box tries again,
           it waits for downloads and handshakes */
        WAIT(cloud_is_ready(), 180000, "cloud ready again");
        WAIT(web->cmd_done >= web->last_id && web->online, 90000, "commands of the storm");
    }
#endif
    ctrl_request_sleep_timer(0);
    settings.slap_reverse = false;
    settings.slap_level = 3;
    sim_sleep(2500);
    WAIT(nfc_get_current_uid() == 0, 5000, "figure gone");
    WAIT(idle(), 100000, "stop");
    WAIT(silent(), 3000, "muted");
    if (strcmp(led, "idle"))
    {
        BUG("no figure, but the LED shows '%s'", led);
    }
    WAIT(cloud_is_ready(), 180000, "cloud ready again");
    if (ctrl_get_sleep_timer())
    {
        BUG("the sleep timer is still on");
    }
    ctrl_request_volume_max(100, 100);
    sim_sleep(300);
    ctrl_request_volume(47);
    volume_is(47, "volume from Home Assistant");
    press(&ear_big, 250);
    volume_is(53, "volume up");
    press(&ear_small, 250);
    volume_is(47, "volume down");
    WAIT(tone_ms() == 20, 1000, "tone of the ear");
    WAIT(silent(), 1000, "muted after the ears");

    if (HAVE_MQTT)
    {
        sim_sleep(6000); /* a write to the hanging server ends now */
        WAIT(broker_online, 60000, "Home Assistant sees the box");
        WAIT(broker_volume == 47 && broker_discoveries >= 20, 60000, "state in Home Assistant");
        if (!has(faults, 'm') && !scarce)
        {
            /* without memory it stays there, ignored, until the next connect */
            WAIT(!broker_retained, 5000, "stored command deleted");
        }
        broker_command("volume", "60");
        WAIT(broker_volume == 60, 5000, "volume set by Home Assistant");
        broker_command("volume", "47");
        volume_is(47, "volume from MQTT");
    }

#ifdef SIM_MQTT
    if (web_used())
    {
        WAIT(web->volume == 47, 60000, "state in teddyCloud");
        web_do("volume", NULL, "60", 0);
        volume_is_in(60, 20000, "volume from teddyCloud");
        web_do("volume", NULL, "47", 0);
        volume_is_in(47, 20000, "volume from teddyCloud");
        WAIT(web->volume == 47 && web->cmd_done == web->last_id, 20000, "teddyCloud knows the volume");
    }
#endif

    int i = sim_rnd(FIGURES);
    pthread_mutex_lock(&heard_mux);
    memset(&heard, 0, sizeof(heard));
    pthread_mutex_unlock(&heard_mux);
    pb_set_last(0, 0, 0);
    put(0, i);
    WAIT(nfc_get_current_uid() == UID(i), 2000, "figure seen");
    WAIT(heard.id && heard.id != SOUND_ID && pb_is_playing(), 60000, "figure plays");
    if (heard.id % 16 != (uint32_t)i)
    {
        BUG("figure %d plays content %x", i, heard.id);
    }
    WAIT(!cloud_download_busy(), 60000, "download");
    box->figures++;
    if (!pb_is_playing())
    {
        return i; /* a short one, played to the end */
    }
    WAIT(!silent() || !pb_is_playing(), 1000, "sound");
    int c = pb_get_chapter();
    if (c == 0 && pb_get_chapter_count() == 4)
    {
        slap(1);
        WAIT(pb_get_chapter() > 0 || !pb_is_playing(), 1500, "chapter after the slap");
        WAIT(tone_ms() == 85 || !pb_is_playing(), 1500, "tone of the chapter");
    }
    return i;
}
static void switch_off(int figure)
{
    /* also in the middle of the storm */
    end = sim_rnd(ENDS);
    if (settings.idle_timeout_s < 100)
    {
        end = E_IDLE;
    }
    else if (end == E_IDLE)
    {
        end = E_EARS;
    }
    if (end >= E_WEB && !(web_used() && closing_checked))
    {
        end -= E_WEB - E_EARS; /* both ears, Home Assistant, sleep timer */
    }
    static const int how[] = {OFF, OFF, OFF, OFF, OFF, RESTART, ORIGINAL, RESTART, ORIGINAL, OFF, RESTART, ORIGINAL};
    int limit = 60000;
    NOTE("the end: %s", end_name[end]);
    if (end == E_RESTART || end == E_ORIGINAL)
    {
        roll = 180;
        sim_sleep(700);
        ear_big = ear_small = true;
        sim_sleep(end == E_RESTART ? 11000 : 21000);
    }
    if (figure >= 0 && nfc_get_current_uid() == UID(figure) && pb_is_playing())
    {
        box->figure = figure;
    }
    asked_us = esp_timer_get_time();
    expected = how[end];
    switch (end)
    {
    case E_EARS:
        ear_small = true;
        sim_sleep(sim_rnd(150));
        ear_big = true;
        sim_sleep(200 + sim_rnd(1000));
        break;
    case E_HA:
        if (HAVE_MQTT && closing_checked)
        {
            broker_command("poweroff", "PRESS");
            break;
        }
        ctrl_request_poweroff();
        break;
    case E_SLEEP:
        ctrl_request_sleep_timer(1);
        limit += 60000;
        break;
    case E_IDLE:
        put(0, -1);
        put(1, -1);
        limit += (settings.idle_timeout_s + 60) * 1000;
        break;
    case E_BATTERY:
        battery = BATTERY_CRITICAL;
        break;
    case E_SETUP:
        ctrl_request_setup();
        break;
    case E_HA_ORIGINAL:
        ctrl_request_boot_original();
        break;
    case E_WEB:
    case E_WEB_SETUP:
    case E_WEB_ORIGINAL:
        web_do(end == E_WEB ? "poweroff" : end == E_WEB_SETUP ? "setup" : "original", NULL, NULL, 0);
        break;
    }
    ear_big = ear_small = false;
    /* hands do not stop because the box switches off */
    bool busy_hands = end != E_IDLE && end < E_WEB && sim_rnd(2); /* the remote control waits for the start of a figure */
    int64_t t0 = esp_timer_get_time();
#ifdef SIM_MQTT
    int web_timers = web->ran[HA_CMD_SLEEP_TIMER];
#endif
    while (esp_timer_get_time() - t0 < limit * 1000LL)
    {
        if ((end == E_EARS || end == E_HA) && esp_timer_get_time() - t0 > 4000000 && !silent() && pb_is_playing())
        {
            BUG("told to switch off (%s), plays on after 4 s", end_name[end]);
        }
#ifdef SIM_MQTT
        if (end == E_SLEEP && web->ran[HA_CMD_SLEEP_TIMER] != web_timers)
        {
            /* a command from before came through late and set the timer again */
            web_timers = web->ran[HA_CMD_SLEEP_TIMER];
            sim_sleep(1000);
            ctrl_request_sleep_timer(1);
            t0 = esp_timer_get_time();
        }
#endif
        if (busy_hands && sim_rnd(4) == 0)
        {
            box->figure = -1;
            put(0, sim_rnd(2) ? (int)sim_rnd(FIGURES) : -1);
            slap(1);
        }
        sim_sleep(200);
    }
    BUG("still on %d s after: %s", limit / 1000, end_name[end]);
}
static void box_task(void *arg)
{
    (void)arg;
    app_main();
    pthread_exit(NULL);
}
static void resumes(int i)
{
    /* the figure is still there: it goes on after the start sound */
    WAIT(heard.id && heard.id != SOUND_ID && pb_is_playing(), 30000, "figure plays after the start");
    sim_sleep(500);
    if (heard.id % 16 != (uint32_t)i || (box->block > 6 && heard.jumps != 1))
    {
        BUG("figure %d, stopped at block %d: content %x, %d jumps, now at block %ld", i, box->block, heard.id, heard.jumps, heard.next / 4096);
    }
    box->resumed++;
}
/* everything once that needs memory: the start, WiFi, MQTT, downloads, a
   figure from the card, commands. Not the start of the tasks before the main
   loop: more than 200 KB are free then, and nothing works without them */
static void scarce_story(void)
{
    static const char *const cmd[][2] = {{"volume", "35"}, {"next", "PRESS"}, {"led", "1"}, {"sleep_timer", "30"}, {"sleep_timer", "0"}, {"speaker_eq", "0"}};
    memcpy(oom_place, scarce_place, sizeof(oom_place));
    put(0, 0);
    sim_sleep(12000);
    slap(1);
    sim_sleep(3000);
    put(0, 1);
    sim_sleep(6000);
    for (int i = 0; i < 6; i++)
    {
        broker_command(cmd[i][0], cmd[i][1]);
        sim_sleep(500);
    }
    press(&ear_big, 200);
    plug(true);
    sim_sleep(1000);
    plug(false);
    put(0, 3);
    sim_sleep(8000);
    put(0, 0);
    sim_sleep(3000);
    put(0, -1);
    sim_sleep(8000);
    box->place_hit = oom_place_hit;
    oom_place[0] = 0;
}
#ifdef SIM_MOSQUITTO
/* every command: once, twice, stored on the server while the box is there,
   stored while it is not, after a restart of the server */
static const char *const mq_cmd[][3] = {{"volume", "61", "47"}, {"led", "1", "3"}, {"slap", "2", "4"}, {"tilt", "2", "4"}, {"sleep_timer", "30", "0"},
                                        {"speaker_eq", "Bass cut only", "Like original"}, {"slap_reverse", "ON", "OFF"}, {"charge_led", "ON", "OFF"},
                                        {"battery_test", "ON", "OFF"}, {"stop", "PRESS", ""}, {"next", "PRESS", ""}, {"prev", "PRESS", ""},
                                        {"setup", "PRESS", ""}, {"original", "PRESS", ""}, {"poweroff", "PRESS", ""}};
#define MQ_CMDS 15
static int mq_story = -1;
static int commands_done(void) { return atomic_load(&box_commands); }
static void all_commands(void)
{
    const char *cmd = mq_cmd[mq_story][0], *v = mq_cmd[mq_story][1], *back = mq_cmd[mq_story][2];
    bool ends = mq_story >= MQ_CMDS - 3;
    WAIT(broker_online && broker_volume >= 0, 60000, "Home Assistant sees the box");
    put(0, 0);
    WAIT(pb_is_playing() && heard.id != SOUND_ID, 60000, "figure plays");
    int n = commands_done();
    if (!ends)
    {
        NOTE("%s", cmd);
        broker_send(cmd, v, false);
        WAIT(commands_done() == n + 1, 3000, "command done");
        broker_send(cmd, v, false);
        broker_send(cmd, back[0] ? back : v, false);
        WAIT(commands_done() == n + 3, 3000, "both commands done");
        n += 3;
        NOTE("%s, stored while the box is there", cmd);
        broker_send(cmd, v, true);
        WAIT(commands_done() == n + 1, 3000, "command done");
        broker_send(cmd, back[0] ? back : v, false);
        WAIT(commands_done() == n + 2, 3000, "command back");
        n += 2;
        sim_sleep(2000);
        /* it is still stored there: the next connect must not bring it */
    }
    else
    {
        NOTE("%s, stored while the box is away", cmd);
        wifi_up = false;
        sim_sleep(500);
        broker_send(cmd, v, true);
        sim_sleep(500);
        wifi_up = true;
    }
    atomic_store(&broker_retained, true);
    broker_watch(cmd);
    NOTE("restart of the server");
    broker_online = false;
    broker_restart();
    WAIT(broker_online, 60000, "the box is back");
    WAIT(!broker_retained, 10000, "stored command deleted");
    sim_sleep(10000);
    if (commands_done() != n)
    {
        BUG("%s: a stored command was carried out", cmd);
    }
    NOTE("restart of the server, a command at once");
    broker_restart();
    broker_send(ends ? "volume" : cmd, ends ? "47" : v, false); /* the box is not there yet: gone or carried out, not more */
    sim_sleep(20000);
    WAIT(broker_online, 60000, "the box is back");
    if (commands_done() > n + 1)
    {
        BUG("%s: %d commands", cmd, commands_done() - n);
    }
    if (ends)
    {
        static const int how[] = {RESTART, ORIGINAL, OFF};
        NOTE("%s, twice", cmd);
        end = -1;
        asked_us = esp_timer_get_time();
        expected = how[mq_story - (MQ_CMDS - 3)];
        broker_send(cmd, v, false);
        broker_send(cmd, v, false);
        sim_sleep(20000);
        BUG("%s: still on", cmd);
    }
    closing_checked = true;
    switch_off(-1);
}
#endif
/* one case after the other, for errors that were found */
enum { CASE_WARNING = 1, CASE_RESTART_HANGS, CASE_ORIGINAL_HANGS, CASE_WEB, CASE_WEB_LATE, CASE_CRASH_OFF, CASE_CRASH_SETUP, CASE_NAME_SETUP, CASE_WEB_SETUP, CASE_LATE_FIGURE, CASES = CASE_LATE_FIGURE + 10 };
static int case_no;
static void both_ears_upside_down(int ms)
{
    roll = 180;
    sim_sleep(700);
    ear_big = ear_small = true;
    sim_sleep(ms);
    asked_us = esp_timer_get_time();
    ear_big = ear_small = false;
}
#ifdef SIM_MQTT
/* Home Assistant and the remote control ask at any time */
static void names_task(void *arg)
{
    (void)arg;
    char name[96];
    while (true)
    {
        tonie_name_lookup(UID(0), name, sizeof(name));
        sim_sleep(5);
    }
}
/* the card is unmounted while the remote control has the crash log open, or reads a name */
static void unmount_case(void)
{
    WAIT(cloud_is_ready(), 60000, "cloud");
    if (case_no == CASE_WEB_SETUP)
    {
        web->nvs_ms = 1500;
        web_only_once = true;
        asked_us = esp_timer_get_time();
        expected = RESTART;
        web_do("setup", NULL, NULL, 0);
        sim_sleep(30000);
        BUG("still on");
    }
    if (case_no == CASE_NAME_SETUP)
    {
        WAIT(web->online, 60000, "status in teddyCloud");
        tonie_names_set(TONIE_TCNAME_FILE, UID(1), "Name");
        tonie_names_set(TONIE_ALIAS_FILE, UID(1), "Name");
        sim_open_ms = 100;
        for (int i = 0; i < 3; i++)
        {
            /* one has a file open at any time */
            xTaskCreate(names_task, "names", 4096, NULL, 5, NULL);
            sim_sleep(30);
        }
    }
    else
    {
        web_mode_next = WEB_SILENT;
        WAIT(web->online, 60000, "status in teddyCloud");
        sim_sleep(500);
    }
    closing_checked = case_no != CASE_CRASH_OFF; /* teddyCloud is not told there: silent */
    asked_us = esp_timer_get_time();
    expected = case_no == CASE_CRASH_OFF ? OFF : RESTART;
    if (case_no == CASE_CRASH_OFF)
    {
        ctrl_request_poweroff();
    }
    else
    {
        ctrl_request_setup();
    }
    sim_sleep(30000);
    BUG("still on");
}
/* every way between the box and teddyCloud once: status, commands, crash log, names, events */
static void web_case(void)
{
    char want[96];
    pthread_mutex_lock(&content_mux);
    for (int i = 0; i < FIGURES; i++)
    {
        /* long enough for a status while it plays */
        free(figure[i].data);
        figure[i] = make_content(0x2000 + i, 400);
    }
    pthread_mutex_unlock(&content_mux);
    /* the first requests fail: the library has no folder for the box yet */
    web_mode = case_no == CASE_WEB_LATE ? WEB_500 : WEB_OK;
    WAIT(cloud_is_ready(), 60000, "cloud");
    if (case_no == CASE_WEB_LATE)
    {
        sim_sleep(20000);
        if (web->refused > 14)
        {
            BUG("%d requests in 20 s to a server that refuses them", web->refused);
        }
        NOTE("%d requests refused", web->refused);
        web_mode = WEB_OK;
    }
    WAIT(web->online, 60000, "status in teddyCloud");
    WAIT(web->crash_len, 30000, "crash log in teddyCloud");
    if (web->crash_len > 8192 || memcmp(web->crash + web->crash_len - 9, "crash 400\n" + 1, 9))
    {
        BUG("crash log of %d bytes, ends with '%.9s'", web->crash_len, web->crash + web->crash_len - 9);
    }
    web_do("crash_clear", NULL, NULL, 0);
    WAIT(!web->crash_len, 20000, "crash log deleted");
    struct stat st;
    if ((sim_stat)(CRASHLOG_PATH, &st) == 0)
    {
        BUG("the crash log is still on the card");
    }
    for (int i = 0; i < FIGURES; i++)
    {
        put(0, i);
        WAIT(pb_is_playing() && heard.id != SOUND_ID && heard.id % 16 == (uint32_t)i, 60000, "figure plays");
        WAIT(rtnl_last_tag == UID(i) && rtnl_last_audio == heard.id, 60000, "figure and content over RTNL");
        web_figure_name(i, want, sizeof(want));
        /* it waits while RTNL is connected, the figure may have ended by then */
        char name[96] = "";
        WAIT(!want[0] || tonie_name_lookup(UID(i), name, sizeof(name)), 200000, "name of the figure");
        if (strcmp(name, want))
        {
            BUG("the name is '%s', not '%s'", name, want);
        }
        put(0, -1);
        sim_sleep(2000);
        put(0, i);
        WAIT(pb_is_playing() && heard.id != SOUND_ID, 30000, "figure plays again");
        WAIT(!strcmp(web->name, want), 30000, "name of the figure in the status");
    }
    put(0, -1);
    press(&ear_big, 250);
    WAIT(rtnl_last_removed == UID(FIGURES - 1) && (rtnl_types & 1 << RTNL3_EAR_BIG) && rtnl_volumes, 60000, "events");
    NOTE("the web interface is gone for a while");
    web_mode = WEB_REFUSE;
    sim_sleep(40000);
    web_do("volume", NULL, "33", 0);
    web_do("original", NULL, NULL, 700);
    web_mode = WEB_OK;
    volume_is_in(33, 45000, "volume from teddyCloud");
    WAIT(web->cmd_done == web->last_id && web->volume == 33, 10000, "done");
    closing_checked = true;
    asked_us = esp_timer_get_time();
    expected = OFF;
    web_do("poweroff", NULL, NULL, 0);
    sim_sleep(30000);
    BUG("still on");
}
#endif
static void one_case(void)
{
#ifdef SIM_MQTT
    if (case_no == CASE_WEB || case_no == CASE_WEB_LATE)
    {
        web_case();
    }
    if (case_no >= CASE_CRASH_OFF && case_no <= CASE_WEB_SETUP)
    {
        unmount_case();
    }
#else
    if (case_no >= CASE_WEB && case_no <= CASE_WEB_SETUP)
    {
        _exit(OFF); /* needs ESP-IDF */
    }
#endif
    if (case_no >= CASE_LATE_FIGURE)
    {
        int before = 40 * (case_no - CASE_LATE_FIGURE);
        NOTE("case: power off %d ms before a new figure's token is stored", before);
        sim_sleep(3000);
        token_save_ms = 1000;
        put(0, 0);
        WAIT(token_saving, 10000, "token");
        expected = OFF;
        sim_sleep(1000 - before);
        ctrl_request_poweroff();
        sim_sleep(20000);
        BUG("still on");
    }
    if (case_no != CASE_WARNING)
    {
        NOTE("case: both ears with a hanging main loop (#181)");
        expected = case_no == CASE_RESTART_HANGS ? RESTART : ORIGINAL;
        sim_sleep(3000);
        main_hangs = true;
        both_ears_upside_down(case_no == CASE_RESTART_HANGS ? 11000 : 21000);
        sim_sleep(5000);
        BUG("still on");
    }
    NOTE("case: battery low and nothing to hear while a figure waits for its download (#178, #193)");
    pthread_mutex_lock(&content_mux);
    free(figure[0].data);
    figure[0] = make_content(0x2000, 600);
    pthread_mutex_unlock(&content_mux);
    WAIT(cloud_is_ready(), 60000, "cloud");
    calm = false;
    server_kib_s = 40;
    put(0, 0);
    WAIT(pb_is_playing() && heard.id == 0x2000, 30000, "figure plays");
    sim_sleep(3000);
    put(0, -1);
    WAIT(idle(), 20000, "stop");
    pb_set_last(UID(0), 301, 0x2000); /* had jumped to the middle */
    memset(&heard, 0, sizeof(heard));
    put(0, 0);
    WAIT(pb_is_waiting(), 5000, "waits");
    battery = BATTERY_LOW;
    int64_t t0 = esp_timer_get_time();
    WAIT(heard.id, 100000, "sound");
    if (heard.id != 0x2000 || esp_timer_get_time() - t0 < 15000000)
    {
        BUG("heard %x after %d s", heard.id, (int)((esp_timer_get_time() - t0) / 1000000));
    }
    /* a warning queued during the wait stopped it after 0.2 s (#193) */
    sim_sleep(6000);
    if (heard.id != 0x2000 || !pb_is_playing())
    {
        BUG("figure stopped by %x", heard.id);
    }
    put(0, -1);
    WAIT(heard.id == SOUND_ID, 15000, "battery warning when idle");
    box->ok = true;
    expected = OFF;
    WAIT(false, 60000, "off when idle");
}

static void start(void)
{
    settings = box->settings;
    if (box->kept)
    {
        memcpy(__start_rtc_noinit, box->rtc, __stop_rtc_noinit - __start_rtc_noinit);
    }
    else
    {
        memset(__start_rtc_noinit, 0xA5, __stop_rtc_noinit - __start_rtc_noinit);
    }
    faults_off();
    wifi_up = false;
#ifdef SIM_MOSQUITTO
    broker_start();
#endif
    if (HAVE_MQTT && !MQ_STORY && sim_rnd(4) == 0)
    {
        /* somebody published it with the retain flag */
        broker_retain((const char *[]){"poweroff", "original", "setup", "stop"}[sim_rnd(4)]);
    }
#ifdef SIM_MQTT
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = json_malloc, .free_fn = sim_free});
    web_mode = WEB_OK;
    settings.rtnl = sim_rnd(5) != 0;
    settings.tc_remote = MQ_STORY ? false : sim_rnd(5) != 0;
    settings.tc_web_port = sim_rnd(8) ? 80 : 0;
    if (case_no || scarce)
    {
        settings.rtnl = settings.tc_remote = true;
        settings.tc_web_port = 80;
    }
    if ((case_no >= CASE_WEB && case_no <= CASE_CRASH_SETUP) || sim_rnd(3) == 0)
    {
        FILE *f = sim_fopen(CRASHLOG_PATH, "w");
        for (int n = case_no ? 1 : 1 + sim_rnd(400); n <= 400; n++)
        {
            sim_fprintf(f, "TeddyBox, crash %d\n", n);
        }
        sim_fclose(f);
    }
#endif
    settings.idle_timeout_s = case_no >= CASE_WEB && case_no <= CASE_WEB_SETUP ? 100000 : case_no ? 10 : !scarce && !MQ_STORY && sim_rnd(6) == 0 ? 40 : 100000;
    esp_timer_handle_t w;
    esp_timer_create(&(esp_timer_create_args_t){.callback = check_watch}, &w);
    esp_timer_start_periodic(w, 500000);
    int resume = box->figure;
    box->figure = -1;
    if (resume >= 0)
    {
        put(0, resume);
    }
    if (box->locked)
    {
        xTaskCreate(box_task, "main", 8192, NULL, 1, NULL);
        sim_sleep(10000);
        BUG("starts with an empty battery");
    }
    if (box->setup)
    {
        xTaskCreate(box_task, "main", 8192, NULL, 1, NULL);
        WAIT(setup_ran, 20000, "setup page");
        sim_sleep(60000);
        BUG("still on after the setup");
    }
    xTaskCreate(box_task, "main", 8192, NULL, 1, NULL);
    WAIT(watches >= 3 && main_runs, 20000, "main loop");
    if (box->kept && (int)ctrl_get_volume() != box->volume && (int)ctrl_get_volume() != ctrl_volume_max())
    {
        BUG("volume %u after the start, %d before", ctrl_get_volume(), box->volume);
    }
#ifdef SIM_MQTT
    if (box->kept && box->percent)
    {
        /* #171 */
        static box_name_cache_t names;
        ha_state_t st;
        box_state_collect(&st, &names);
        int before = ha_battery_percent(3700, settings.bat_critical_mv);
        if (abs(st.battery_percent - before) > 3 && !charged && esp_timer_get_time() < 30000000)
        {
            BUG("%d %% after the start, %d %% before", st.battery_percent, before);
        }
    }
#endif
    if (case_no)
    {
        one_case();
    }
    if (settings.idle_timeout_s < 100)
    {
        expected = OFF;
    }
    if (resume >= 0)
    {
        resumes(resume);
    }
    int figure = -1;
#ifdef SIM_MOSQUITTO
    if (MQ_STORY)
    {
        settings.idle_timeout_s = 100000;
        all_commands();
    }
#endif
    if (scarce)
    {
        scarce_story();
        figure = check();
        sim_sleep(5000);
        closing_checked = true;
    }
    else if (settings.idle_timeout_s > 100)
    {
        for (int n = 5 + sim_rnd(25); n > 0; n--)
        {
            storm_step();
            hands();
            sim_sleep(sim_rnd(3) ? sim_rnd(1000) : sim_rnd(8000));
        }
        if (sim_rnd(4))
        {
            figure = check();
            sim_sleep(sim_rnd(15000));
            closing_checked = true;
        }
    }
    switch_off(figure);
}

/* one start in a process of its own */
static int one_start(void)
{
    pid_t pid = fork();
    if (pid == 0)
    {
        sim_rnd_reset();
        esp_timer_get_time();
        start();
    }
    int status;
    waitpid(pid, &status, 0);
    if (WIFSIGNALED(status))
    {
        printf("ops: killed by signal %d at start %u\n", WTERMSIG(status), round_no);
    }
    int how = WIFEXITED(status) ? WEXITSTATUS(status) : 0;
    return how < OFF || how > ORIGINAL ? 0 : how;
}
static void fresh_card(void)
{
    if (box->places)
    {
        sd_remove();
    }
    new_card();
#ifdef SIM_MQTT
    memset(web, 0, sizeof(*web));
    /* without a certificate no RTNL */
    sim_mkdir("/spiflash");
    sim_mkdir("/spiflash/cert");
    for (int i = 0; i < 3; i++)
    {
        FILE *f = sim_fopen((const char *[]){"/spiflash/cert/ca.der", "/spiflash/cert/client.der", "/spiflash/cert/private.der"}[i], "w");
        sim_fprintf(f, "certificate");
        sim_fclose(f);
    }
#endif
    for (int i = 0; i < FIGURES; i++)
    {
        new_content(i, 0x1000 + i);
    }
    box->kept = box->setup = box->locked = false;
    box->figure = -1;
}
/* every place that asks for memory gets none once: at its first, second or
   third use, or for 20 s. Afterwards everything has to work by itself */
static int every_place(const char *only)
{
    /* "1/4": the first of four parts */
    int part = 0, parts = 1;
    if (only && sscanf(only, "%d/%d", &part, &parts) == 2)
    {
        part--;
        only = NULL;
    }
    int runs = 0, bad = 0;
    scarce = true;
    if (!one_start())
    {
        puts("ops: failed without a fault");
        return 1;
    }
    int n = box->places;
    static const int how_long[] = {0, 1, 2, 20000000};
    for (int i = 0; i < n; i++)
    {
        for (int k = 0; k < 4; k++)
        {
            if ((only && strcmp(only, box->place[i])) || i % parts != part)
            {
                continue;
            }
            snprintf(scarce_place, sizeof(scarce_place), "%s", box->place[i]);
            oom_place_skip = how_long[k];
            oom_place_us = k == 3 ? how_long[k] / SIM_SPEED : 0;
            box->place_hit = false;
            round_no++;
            seed++;
            fresh_card();
            NOTE("no memory at %s, %s", scarce_place, k == 3 ? "20 s" : k == 2 ? "3rd use" : k ? "2nd use" : "1st use");
            bool ok = one_start();
            runs += box->place_hit || !ok;
            if (verbose && k == 0)
            {
                printf("place %s%s\n", box->place[i], box->place_hit ? "" : ", not used");
            }
            if (!ok)
            {
                bad++;
                printf("FAILED: no memory at %s, %s\n", scarce_place, k == 3 ? "20 s" : k == 2 ? "3rd use" : k ? "2nd use" : "1st use");
            }
        }
    }
    printf("ops: no memory at any of %d places: %d starts, %d failed\n", n, runs, bad);
    sd_remove();
    return bad > 0;
}

int main(int argc, char **argv)
{
    bool places = argc > 1 && !strcmp(argv[1], "-oom");
    unsigned first = argc > 1 && !places ? (unsigned)atoi(argv[1]) : 1;
    int starts_ = argc > 2 ? atoi(argv[2]) : 20;
    faults = argc > 3 && !places ? argv[3] : "w";
    if (argc > 1 && !strcmp(argv[1], "-mqtt"))
    {
        faults = "-";
    }
    verbose = argc > (places || (argc > 1 && !strcmp(argv[1], "-mqtt")) ? 3 : 4);
    setvbuf(stdout, NULL, _IOLBF, 0);
    seed = first * 1000;
    tmp_may_stay = true;
    box = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
#ifdef SIM_MQTT
    web = mmap(NULL, sizeof(*web), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
#endif
    settings.volume_max = settings.volume_max_hdp = 100;
    settings.volume_default = 50;
    settings.bat_critical_mv = 3600;
    settings.volume_min_db = -20;
    settings.slap_level = settings.tilt_level = 3;
    settings.ears_poweroff = true;
    settings.led_brightness = 3;
    settings.cpu_mhz = 160;
    settings.freshness_min = 0;
    snprintf(settings.mqtt_host, sizeof(settings.mqtt_host), "homeassistant");
    snprintf(settings.ha_discovery_prefix, sizeof(settings.ha_discovery_prefix), "homeassistant");
    snprintf(settings.timezone, sizeof(settings.timezone), "CET-1CEST,M3.5.0,M10.5.0/3");
    box->settings = settings;
    box->figure = -1;
    fresh_card();
#ifdef SIM_MOSQUITTO
    broker_setup();
    atexit(broker_end);
    if (argc > 1 && !strcmp(argv[1], "-mqtt"))
    {
        settings.idle_timeout_s = 100000;
        for (mq_story = 0; mq_story < MQ_CMDS; mq_story++)
        {
            round_no++;
            seed++;
            int how = one_start();
            if (!how)
            {
                printf("ops: failed with '%s'\n", mq_cmd[mq_story][0]);
                return 1;
            }
            box->setup = false;
            box->figure = -1;
        }
        printf("ops: all %d commands ok with a real MQTT server\n", MQ_CMDS);
        sd_remove();
        return 0;
    }
#endif
    if (argc > 1 && !strcmp(argv[1], "-cases"))
    {
        verbose = argc > 2;
        for (case_no = 1; case_no < CASES; case_no++)
        {
            round_no = case_no;
            if (!one_start() || (case_no == CASE_WARNING && !box->ok))
            {
                printf("ops: case %d failed\n", case_no);
                return 1;
            }
            fresh_card();
        }
        puts("ops: all cases ok");
        sd_remove();
        return 0;
    }
    if (places)
    {
        return every_place(argc > 2 ? argv[2] : NULL);
    }
    for (round_no = 1; round_no <= (unsigned)starts_; round_no++)
    {
        seed = first * 1000 + round_no;
        int how = one_start();
        if (!how)
        {
            printf("ops: seed %u failed at start %u\n", first, round_no);
            return 1;
        }
        box->last = how;
    }
    printf("ops: seed %u ok: %d starts, %d figures checked, %d went on where they stopped, card not unmounted %d times; longest", first,
           starts_, box->figures, box->resumed, box->not_unmounted);
    for (int i = 0; i < ENDS; i++)
    {
        if (box->count[i])
        {
            printf(", %s %.1f s", end_name[i], box->longest_ms[i] / 1000.0);
        }
    }
    puts("");
    sd_remove();
    return 0;
}
