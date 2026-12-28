/* Whole charges of a simulated NiMH battery with the real charge_led.c: mains
   station and weaker USB supplies, with and without the charging light, setup
   mode first, the contact lost for a moment, a supply that gets weaker, a plug
   that switches. The box must never say "full, seen from the voltage" for a
   battery that is not full. How often it is seen is printed for each supply.
   The voltages follow the measured charges of #127 (mains station); the ones
   for a weak supply are a guess, no such charge has been measured yet.
   ./sim [seed] [charges] [-v] */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../../teddybox/main/charge_led.c"

int verbose;
static int64_t now_us, boot_us, start_us; /* RTC clock, start of this boot, of the charge */
static bool setup;

static double rnd(void) { return rand() / (RAND_MAX + 1.0); }
static double gauss(void) { return sqrt(-2 * log(1 - rnd())) * cos(6.283185 * rnd()); }

/* the battery and its supply */
static double soc;       /* 0..1, charged by the fast phase */
static double extra_min; /* on the station since it was full */
static double surface;   /* 1: the voltage has settled at the charge, 0: at rest */
static double power;     /* of the supply, 1: mains station */
static int64_t off_at[24], off_until[24], weak_at, unplug_at;
static double weak_power;
static int offs;
static double full_at = -1; /* minute the battery was full */

static bool station_at(int64_t t)
{
    for (int i = 0; i < offs; i++)
    {
        if (t >= off_at[i] && t < off_until[i])
        {
            return false;
        }
    }
    return t < unplug_at;
}

static void pass(int64_t us) /* in steps of up to 5 s */
{
    while (us > 0)
    {
        int64_t d = us < 5000000 ? us : 5000000;
        us -= d;
        now_us += d;
        double min = d / 60e6;
        if (now_us >= weak_at)
        {
            power = weak_power;
        }
        if (station_at(now_us))
        {
            surface += (1 - surface) * min / 4;
            if (soc < 1)
            {
                soc += min * power / 87;
                if (soc >= 1)
                {
                    full_at = (now_us - start_us) / 60e6;
                }
            }
            else
            {
                extra_min += min;
            }
        }
        else
        {
            surface -= surface * min / 4;
        }
    }
}

static uint32_t battery_mv(void)
{
    double p = 0.4 + 0.6 * power; /* less current, less above the rest voltage */
    double v = 4100 + 30 * soc + surface * (585 * p + (soc < 0.15 ? 60 * (soc / 0.15 - 1) : 0) + 12 * soc);
    /* the drop at the end: 12 mV in about 10 min, then slowly on; less with
       a lower current */
    v -= power * surface * (12 * (1 - exp(-extra_min / 5)) + extra_min * 0.13 * (extra_min < 120));
    v += gauss() * (setup ? 6 : 1.2) + (rnd() < 0.02 ? 8 : 0);
    return (uint32_t)(v / 4) * 4;
}

int64_t esp_timer_get_time(void) { return now_us - boot_us; }
uint64_t esp_clk_rtc_time(void) { return now_us; }
void vTaskDelay(int ms) { pass(ms * 1000LL); }
bool audio_board_charger_present(void) { return station_at(now_us); }
bool audio_board_ears_pressed(void) { return false; }
void led_init(void) {}
static bool green;
void led_set_rgb(float r, float g, float b) { (void)b; green = g > 0 && r == 0; }
bool battery_probe(uint32_t *b, uint32_t *c, bool *run)
{
    if (run)
    {
        *run = false;
    }
    *b = battery_mv();
    /* a weak port sags under the load, also after the charge ended it is back */
    *c = station_at(now_us) ? (soc >= 1 || power > 0.7 ? 5003 : 4300 + 900 * power) + rand() % 8 : 0;
    return true;
}
bool battery_is_charging(void) { return station_at(now_us); }
uint32_t battery_get_rest_mv(void) { return 3900; }
static settings_t settings = {.bat_critical_mv = 3600};
const settings_t *settings_get(void) { return &settings; }
int ha_battery_percent(uint32_t mv, uint32_t crit) { (void)mv, (void)crit; return 50; }

/* NVS: only the learned time */
static int stored;
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h) { (void)ns, (void)mode; *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *v) { (void)h, (void)key, (void)v; return ESP_FAIL; }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v) { (void)h, (void)key, (void)v; return ESP_OK; }
esp_err_t nvs_get_u16(nvs_handle_t h, const char *key, uint16_t *v) { (void)h, (void)key; *v = stored; return stored ? ESP_OK : ESP_FAIL; }
esp_err_t nvs_set_u16(nvs_handle_t h, const char *key, uint16_t v) { (void)h, (void)key; stored = v; return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h, (void)key; stored = 0; return ESP_OK; }

#define MIN 60000000LL
#define FAIL(...) do { printf("FAILED (charge %d, supply %.0f %%, %s): ", n, power0 * 100, kinds[kind]); printf(__VA_ARGS__); puts(""); exit(1); } while (0)

int main(int argc, char **argv)
{
    static const char *const kinds[] = {"undisturbed", "setup mode first", "contact lost", "supply gets weaker", "switching plug"};
    enum { PLAIN, SETUP, CONTACT, WEAKER, PLUG, KINDS };
    static const double powers[] = {1, 0.8, 0.6, 0.4};
    int seen[4][KINDS] = {0}, all[4][KINDS] = {0};
    double late = 0;
    srand(argc > 1 ? atoi(argv[1]) : 1);
    int charges = argc > 2 ? atoi(argv[2]) : 1500;
    verbose = argc > 3;
    for (int n = 1; n <= charges; n++)
    {
        int pi = rand() % 4, kind = rand() % KINDS;
        double power0 = powers[pi];
        bool light = rand() % 2;
        power = power0;
        soc = rand() % 3 ? rnd() * 0.3 : rnd();
        double soc0 = soc;
        surface = 0, extra_min = 0, full_at = -1, offs = 0;
        weak_at = INT64_MAX;
        now_us = boot_us = 1000000LL * (1000 + rand() % 1000000);
        start_us = now_us;
        stored = rand() % 2 ? 0 : 60 + rand() % 121;
        double need = (1 - soc) * 87 / power0;
        unplug_at = start_us + (int64_t)((rand() % 3 ? need + 90 + rnd() * 600 : rnd() * need) * MIN);
        if (kind == CONTACT)
        {
            offs = 1 + rand() % 3;
            for (int i = 0; i < offs; i++)
            {
                off_at[i] = start_us + (int64_t)(rnd() * need * MIN);
                off_until[i] = off_at[i] + 1000000LL * (5 + rand() % 200);
            }
        }
        else if (kind == PLUG)
        {
            for (offs = 0; offs < 24; offs++)
            {
                off_at[offs] = start_us + (5 + 6 * offs) * MIN;
                off_until[offs] = off_at[offs] + MIN;
            }
        }
        else if (kind == WEAKER)
        {
            weak_at = start_us + (int64_t)(rnd() * need * MIN);
            weak_power = power0 * (0.4 + 0.3 * rnd());
        }
        memset(&cs, 0x5a, sizeof(cs));
        memset(&vl, rand() % 2 ? 0 : 0x5a, sizeof(vl));
        awake = false;
        charge_init();
        cs.last_pct = (int16_t)(rand() % 5 ? soc * 100 : rand() % 101);
        charge_station(true);
        setup = kind == SETUP;
        if (setup)
        {
            charge_awake();
            int64_t until = now_us + (5 + rand() % 40) * MIN;
            while (now_us < until && now_us < unplug_at)
            {
                pass(500000);
                charge_station(audio_board_charger_present());
            }
            setup = false;
        }
        double voltage_full = -1;
        while (now_us < unplug_at)
        {
            boot_us = now_us;
            awake = false;
            charge_init();
            charge_station(audio_board_charger_present());
            if (light && audio_board_charger_present())
            {
                charge_display(30 * 1000000ULL + rand() % 100000000);
                if (green && soc < 1 && !dv_full() &&
                    now_s() - cs.start_s < (int64_t)charge_light_full_min(cs.start_pct, full_min()) * 60)
                {
                    FAIL("green too early");
                }
            }
            if (voltage_full < 0 && cs.active && dv_full())
            {
                voltage_full = (now_us - start_us) / 60e6;
                if (soc < 0.97)
                {
                    FAIL("full seen at %.0f min with %.0f %% (from %.0f %%)", voltage_full, soc * 100, soc0 * 100);
                }
            }
            if (!light || !audio_board_charger_present())
            {
                pass(5 * MIN - rand() % 5000000);
            }
        }
        pass(3000000);
        charge_station(false);
        bool full;
        int min;
        if (!charge_take_ended(&full, &min))
        {
            FAIL("the end of the charge is not noticed");
        }
        if (full && soc < 0.97)
        {
            FAIL("counts as surely full with %.0f %%", soc * 100);
        }
        if (stored && (stored < CHARGE_FULL_MIN_MIN || stored > CHARGE_FULL_MIN_MAX))
        {
            FAIL("learned %d min", stored);
        }
        /* long enough on the station after the end to see it */
        if (full_at >= 0 && (unplug_at - start_us) / 60e6 - full_at > 60 && need > 40)
        {
            all[pi][kind]++;
            seen[pi][kind] += full;
            if (pi == 0 && kind == PLAIN)
            {
                if (!full)
                {
                    FAIL("mains station: not seen full");
                }
                late = voltage_full - full_at > late ? voltage_full - full_at : late;
            }
        }
        if (verbose)
        {
            printf("%d: supply %.0f %%, %s, from %.0f %%: %d min, full at %.0f, seen at %.0f, learned %d\n", n, power0 * 100,
                   kinds[kind], soc0 * 100, min, full_at, voltage_full, stored);
        }
    }
    printf("charge_sim: ok, %d charges, no wrong \"full\"; mains station seen at most %.0f min late\n", charges, late);
    for (int k = 0; k < KINDS; k++)
    {
        printf("  seen from the voltage, %-19s", kinds[k]);
        for (int p = 0; p < 4; p++)
        {
            printf("  supply %3.0f %%: %3d of %3d", powers[p] * 100, seen[p][k], all[p][k]);
        }
        puts("");
    }
    return 0;
}
