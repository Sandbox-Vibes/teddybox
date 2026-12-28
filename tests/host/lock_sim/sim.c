/* Critical shutdown, then a box that is put on the station, taken off,
   started and left lying at random: the real charge_led.c, the wakes as in
   board.c. The lock ends after about 5 minutes on the station, not before,
   and always then. ./sim [seed] [stories] [-v] */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../../teddybox/main/charge_led.c"

int verbose;
static int64_t now_us, boot_us; /* RTC clock, start of this boot */
static bool station, ear;
static int64_t station_since, taken_off_at;
static uint32_t rest_mv;
static int red;

int64_t esp_timer_get_time(void) { return now_us - boot_us; }
uint64_t esp_clk_rtc_time(void) { return now_us; }
void vTaskDelay(int ms)
{
    now_us += ms * 1000LL;
    if (taken_off_at && now_us >= taken_off_at)
    {
        station = false;
        taken_off_at = 0;
    }
}
bool audio_board_charger_present(void) { return station; }
bool audio_board_ears_pressed(void) { return ear; }
void led_init(void) {}
void led_set_rgb(float r, float g, float b)
{
    static bool on;
    bool is = r > 0 && g == 0 && b == 0;
    red += is && !on;
    on = is;
}
bool battery_probe(uint32_t *b, uint32_t *c, bool *run) { if (run) *run = false; *b = station ? 4200 : rest_mv; *c = station ? 5000 : 0; return true; }
bool battery_is_charging(void) { return station; }
uint32_t battery_get_rest_mv(void) { return rest_mv; }
static settings_t settings = {.bat_critical_mv = 3600};
const settings_t *settings_get(void) { return &settings; }
int ha_battery_percent(uint32_t mv, uint32_t crit) { return mv <= crit ? 0 : 50; }

/* NVS */
static struct { char key[16]; int v; } nvs[8];
static int nvs_find(const char *key, bool add)
{
    for (int i = 0; i < 8; i++)
    {
        if (!strcmp(nvs[i].key, key) || (add && !nvs[i].key[0]))
        {
            strcpy(nvs[i].key, key);
            return i;
        }
    }
    return -1;
}
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h) { (void)ns, (void)mode; *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *v) { (void)h; int i = nvs_find(key, false); if (i < 0) return ESP_FAIL; *v = nvs[i].v; return ESP_OK; }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v) { (void)h; nvs[nvs_find(key, true)].v = v; return ESP_OK; }
esp_err_t nvs_get_u16(nvs_handle_t h, const char *key, uint16_t *v) { (void)h; int i = nvs_find(key, false); if (i < 0) return ESP_FAIL; *v = nvs[i].v; return ESP_OK; }
esp_err_t nvs_set_u16(nvs_handle_t h, const char *key, uint16_t v) { (void)h; nvs[nvs_find(key, true)].v = v; return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h; int i = nvs_find(key, false); if (i >= 0) nvs[i].key[0] = 0; return ESP_OK; }

#define FAIL(...) do { printf("FAILED (story %d): ", story); printf(__VA_ARGS__); puts(""); exit(1); } while (0)
static int story, light;
static int64_t next_wake; /* of the timer, 0: none */
#define MIN 60000000LL

/* one start as in app_main(): true if the box starts, else it sleeps again */
static bool boot(bool by_ear)
{
    boot_us = now_us;
    locked = -1;
    charge_init();
    charge_station(audio_board_charger_present());
    bool l = charge_locked();
    if (!by_ear && station && light)
    {
        charge_display_result_t r = charge_display(l ? charge_lock_wake_us() + 1000000 : 0);
        l = l && charge_locked();
        next_wake = r == CHARGE_DISPLAY_TIMER ? now_us + 1000000 : 0;
        by_ear = r == CHARGE_DISPLAY_START;
        if (!by_ear)
        {
            return false;
        }
    }
    next_wake = station ? now_us + (light ? 2000000 : 5 * MIN - rand() % 5000000) : 0;
    if (l && charge_lock_wake_us() && now_us + (int64_t)charge_lock_wake_us() < next_wake)
    {
        next_wake = now_us + charge_lock_wake_us();
    }
    if (!by_ear)
    {
        return false;
    }
    if (l)
    {
        red = 0;
        charge_lock_blink();
        if (red != 3)
        {
            FAIL("red %d times", red);
        }
    }
    return !l;
}
/* time passes asleep, the timer wakes the box */
static void sleep_until(int64_t t)
{
    while (now_us < t)
    {
        if (next_wake && next_wake < t)
        {
            now_us = next_wake > now_us ? next_wake : now_us;
            next_wake = 0;
            boot(false);
        }
        else
        {
            now_us = t;
        }
    }
}

int main(int argc, char **argv)
{
    srand(argc > 1 ? atoi(argv[1]) : 1);
    int stories = argc > 2 ? atoi(argv[2]) : 3000, unlocks = 0, blinks = 0;
    verbose = argc > 3;
    for (story = 1; story <= stories; story++)
    {
        light = rand() % 2;
        memset(nvs, 0, sizeof(nvs));
        memset(&cs, rand() % 2 ? 0 : 0x5a, sizeof(cs));
        now_us = 1000000LL * (rand() % 1000000);
        station = false;
        next_wake = 0;
        rest_mv = 3700;
        if (!boot(true))
        {
            FAIL("not empty, but locked");
        }
        /* empty while it plays, sometimes right after a long charge (a
           defective battery) */
        if (rand() % 3 == 0)
        {
            station = true;
            for (int i = 0; i < 30; i++)
            {
                now_us += MIN;
                charge_tick();
            }
            station = false;
            now_us += 3000000;
            charge_tick();
        }
        now_us += (rand() % 100) * 1000000LL;
        charge_lock();
        rest_mv = 3574;
        bool open = false;
        for (int step = 0; step < 12 && !open; step++)
        {
            switch (rand() % 5)
            {
            case 0:
                /* left alone, off the station */
                now_us += (rand() % 1000) * MIN;
                break;
            case 1:
                /* the power was away (battery taken out): RTC memory lost */
                memset(&cs, 0x77, sizeof(cs));
                lock_s = ((int64_t)rand() << 20) - rand();
                now_us = 1000000;
                break;
            case 2:
                /* somebody tries it, off the station */
                if (boot(true))
                {
                    FAIL("starts without a charge");
                }
                blinks++;
                break;
            default:
            {
                /* on the station: minutes, seconds, in several goes */
                int64_t s = (rand() % 3 ? rand() % 290 : 330 + rand() % 7200) * 1000000LL;
                station = true;
                station_since = now_us;
                taken_off_at = light ? now_us + s : 0; /* the light runs until then */
                boot(false);
                if (rand() % 4 == 0 && s > 60000000 && !light)
                {
                    /* tried while it is on the station */
                    sleep_until(now_us + rand() % (s - 1000000));
                    int64_t on = now_us - station_since;
                    bool starts = boot(true);
                    if (starts && on < (CHARGE_UNLOCK_S - 1) * 1000000LL)
                    {
                        FAIL("starts after %lld s on the station", (long long)(on / 1000000));
                    }
                    open = open || starts;
                }
                sleep_until(station_since + s);
                station = false;
                taken_off_at = 0;
                /* the box notices at the next wake: by the timer or an ear */
                if (light)
                {
                    next_wake = 0;
                }
                now_us += (rand() % 400) * 1000000LL;
                sleep_until(now_us + 1);
                rest_mv = 3650;
                bool starts = boot(true);
                if (starts && s < (CHARGE_UNLOCK_S - 1) * 1000000LL && !open)
                {
                    FAIL("starts after a charge of %lld s", (long long)(s / 1000000));
                }
                if (!starts && s >= 330000000)
                {
                    FAIL("locked after a charge of %lld s", (long long)(s / 1000000));
                }
                open = starts;
                break;
            }
            }
            /* two goes within 2 minutes are one charge, see RESUME_WITHIN_S */
            now_us += 130 * 1000000LL;
        }
        if (!open)
        {
            /* another battery, or charged elsewhere */
            rest_mv = 4050;
            if (!boot(true))
            {
                FAIL("a charged battery, but locked");
            }
        }
        unlocks += open;
        if (!boot(true))
        {
            FAIL("locked again");
        }
    }
    printf("lock_sim: ok, %d stories, %d unlocked by charging, %d tries refused\n", stories, unlocks, blinks);
    return 0;
}
