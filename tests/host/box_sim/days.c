/* The box over weeks: placed, played, left alone, switched off, woken at
   night for the update, or awake on the charger for days, while teddyCloud
   gets new episodes and the WiFi or teddyCloud is gone for hours. The hours
   in which nobody waits for anything are skipped (20 s at a time, every task
   still runs its loop). Every start of the box is a process; the card, RTC
   memory, NVS and the clock, which drifts in deep sleep, outlive it.
     ./days [seed] [days] [uptime at the first start in days] [-v]
   Checked on top of sim.c: new versions are noticed in time, freshness checks
   are not more frequent than set, the update runs at its hour, once a night,
   and brings every figure up to date, the clock stays right, no memory is
   lost, and the box finds back to teddyCloud whatever its uptime is. */
#define SIM_STORY
#include "sim.c"
#include <sys/mman.h>
#include <sys/wait.h>
#include "charge_led.h"
#include "esp_random.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "freshness.h"
#include "maint.h"
#include "mqtt_ha_payload.h"
#include "nvs.h"
#include "toniebox.pb.freshness-check.fc-request.pb-c.h"

#define SLEPT 77
#define HOUR 3600
#define DAY (24 * HOUR)
extern char __start_rtc_noinit[], __stop_rtc_noinit[];

/* --- what outlives a start */
static struct
{
    int64_t true_us; /* the real time */
    int64_t box_us;  /* what the box's clock says */
    int ppm;         /* of the clock in deep sleep */
    esp_sleep_wakeup_cause_t wake;
    int64_t sleep_us;
    char rtc[512];
    struct { bool set; char key[16]; char value[64]; } nvs[8];
    struct { uint32_t id; int blocks; bool placed; } cloud[FIGURES];
    int64_t last_update; /* true time of the last nightly update */
    int starts, updates, figures_updated, checks, found_new, longest_awake_h;
    int early_s, late_s; /* of the update against its hour */
} *box;
static int64_t boot_true, boot_box, boot_timer;

/* --- clocks */
static int64_t awake_us(void) { return esp_timer_get_time() - boot_timer; }
static int64_t true_us(void) { return boot_true + awake_us(); }
static time_t true_time(void) { return true_us() / 1000000; }
int sim_gettimeofday(struct timeval *tv)
{
    int64_t us = boot_box + awake_us();
    *tv = (struct timeval){.tv_sec = us / 1000000, .tv_usec = us % 1000000};
    return 0;
}
int sim_settimeofday(const struct timeval *tv)
{
    boot_box = tv->tv_sec * 1000000LL + tv->tv_usec - awake_us();
    return 0;
}
time_t sim_time(time_t *t)
{
    struct timeval tv;
    sim_gettimeofday(&tv);
    if (t)
    {
        *t = tv.tv_sec;
    }
    return tv.tv_sec;
}

/* --- parts of the box */
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause(void) { return box->wake; }
uint32_t esp_random(void) { return sim_rnd(1u << 30); }
void esp_restart(void) { BUG("restart"); }
bool audio_board_ear_big(void) { return false; }
bool audio_board_ear_small(void) { return false; }
void audio_board_set_timer_wakeup(uint64_t us) { box->sleep_us = us; }
void audio_board_set_charger(bool on) { (void)on; }
void audio_board_poweroff(void) { BUG("the nightly update had to be stopped"); }
static bool charging;
bool battery_is_charging(void) { return charging; }
uint32_t battery_get_rest_mv(void) { return 3900; }
int charge_limit_pct(int pct) { return pct; }
int64_t charge_clock_s(void) { return 1000; }
bool charge_since(int64_t t_s) { (void)t_s; return false; }
int ha_battery_percent(unsigned mv, unsigned critical_mv) { return mv > critical_mv ? 70 : 0; }
void freshness_box_settings_received(const freshness_settings_t *s) { (void)s; }

static char *nvs_at(const char *k, bool make)
{
    for (int i = 0; i < 8; i++)
    {
        if (box->nvs[i].set && !strcmp(box->nvs[i].key, k))
        {
            return box->nvs[i].value;
        }
        if (!box->nvs[i].set && make)
        {
            box->nvs[i].set = true;
            snprintf(box->nvs[i].key, sizeof(box->nvs[i].key), "%s", k);
            return box->nvs[i].value;
        }
    }
    return NULL;
}
static esp_err_t nvs_put(const char *k, const void *v, size_t n)
{
    if (n > 64 || strlen(k) > 15)
    {
        BUG("NVS: %s", k);
    }
    memcpy(nvs_at(k, true), v, n);
    return ESP_OK;
}
static esp_err_t nvs_take(const char *k, void *v, size_t n)
{
    const char *p = nvs_at(k, false);
    return p ? (memcpy(v, p, n), ESP_OK) : ESP_ERR_NOT_FOUND;
}
esp_err_t nvs_open(const char *n, int m, nvs_handle_t *h) { (void)n, (void)m, *h = 1; return ESP_OK; }
esp_err_t nvs_set_i64(nvs_handle_t h, const char *k, int64_t v) { (void)h; return nvs_put(k, &v, sizeof(v)); }
esp_err_t nvs_get_i64(nvs_handle_t h, const char *k, int64_t *v) { (void)h; return nvs_take(k, v, sizeof(*v)); }
esp_err_t nvs_set_i32(nvs_handle_t h, const char *k, int32_t v) { (void)h; return nvs_put(k, &v, sizeof(v)); }
esp_err_t nvs_get_i32(nvs_handle_t h, const char *k, int32_t *v) { (void)h; return nvs_take(k, v, sizeof(*v)); }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { (void)h; return nvs_put(k, v, strlen(v) + 1); }
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *len)
{
    (void)h;
    const char *p = nvs_at(k, false);
    if (!p || strlen(p) >= *len)
    {
        return ESP_ERR_NOT_FOUND;
    }
    strcpy(v, p);
    return ESP_OK;
}

/* --- teddyCloud: which of the box's figures have a new version? */
static int64_t checks_us[3]; /* the last ones */
static int boot_checks;
static int freshness_answer(esp_tls_t *t)
{
    box->checks++;
    boot_checks++;
    checks_us[2] = checks_us[1], checks_us[1] = checks_us[0], checks_us[0] = esp_timer_get_time();
    if (t->mode == S_404 || t->mode == S_500)
    {
        return 500;
    }
    const char *body = strstr(t->request, "\r\n\r\n") + 4;
    TonieFreshnessCheckRequest *r = tonie_freshness_check_request__unpack(NULL, t->request + t->request_len - body, (const uint8_t *)body);
    if (!r)
    {
        BUG("freshness check: broken request");
    }
    t->body = calloc(1, 9 * FIGURES + 1);
    for (size_t i = 0; i < r->n_tonie_infos; i++)
    {
        int f = r->tonie_infos[i]->uid - UID(0);
        if (f < 0 || f >= FIGURES)
        {
            BUG("freshness check of an unknown figure");
        }
        if (r->tonie_infos[i]->audio_id != box->cloud[f].id)
        {
            t->body[t->body_len] = 1 << 3 | 1;
            memcpy(t->body + t->body_len + 1, &r->tonie_infos[i]->uid, 8);
            t->body_len += 9;
            box->found_new++;
        }
    }
    tonie_freshness_check_request__free_unpacked(r, NULL);
    if (!t->body_len)
    {
        /* one box setting, an empty answer has no length */
        memcpy(t->body, (uint8_t[]){3 << 3, 3}, 2);
        t->body_len = 2;
    }
    t->event_at = sim_rnd(t->body_len + 1);
    return 200;
}
static void episode(int i)
{
    NOTE("new episode for figure %d", i);
    new_content(i, figure[i].id + 16);
    box->cloud[i].id = figure[i].id;
    box->cloud[i].blocks = figure[i].blocks;
}

/* --- time passes */
static bool quiet(void)
{
    return !connection && !pb_is_busy() && !cloud_download_busy() && !cloud_tls_busy() && !taf_verify_running() &&
           !sim_queue_count(playback_requests);
}
static void pass(int64_t s)
{
    int64_t end = esp_timer_get_time() + s * 1000000LL;
    for (int64_t left; (left = end - esp_timer_get_time()) > 0;)
    {
        if (quiet() && left > 100000)
        {
            sim_skipped_us += left < 20000000 ? left : 20000000;
        }
        /* at least one turn of the cloud task (100 ms) */
        sim_sleep(110);
    }
}

/* --- checks */
static bool on_card(int i, const char *suffix)
{
    char path[72];
    char *name = pb_build_filename(UID(i));
    snprintf(path, sizeof(path), "%s%s", name, suffix);
    sim_free(name);
    struct stat st;
    return sim_stat(path, &st) == 0;
}
static uint32_t card_id(int i)
{
    char *name = pb_build_filename(UID(i));
    FILE *f = sim_fopen(name, "rb");
    sim_free(name);
    uint32_t id = 0;
    if (f)
    {
        TonieboxAudioFileHeader *taf = pb_toniefile_get_header(f);
        id = taf ? taf->audio_id : 0;
        if (taf)
        {
            toniebox_audio_file_header__free_unpacked(taf, NULL);
        }
        sim_fclose(f);
    }
    return id;
}
/* the network was good for longer than the interval: every old version is
   noticed (put aside as .old) */
static void check_noticed(void)
{
    for (int i = 0; i < FIGURES; i++)
    {
        uint32_t id = card_id(i);
        if (id && id != box->cloud[i].id)
        {
            BUG("figure %d: version %x still counts as current, teddyCloud has %x", i, id, box->cloud[i].id);
        }
    }
}
static int64_t trouble_us; /* last time a check could fail and be repeated */
static void check_often(void)
{
    int64_t now = esp_timer_get_time();
    if (checks_us[2] && checks_us[2] > trouble_us && now - trouble_us > 0)
    {
        int64_t min = (checks_us[0] - checks_us[2]) / 60000000;
        int expect = settings.freshness_min < FRESHNESS_AFTER_PLAY_MIN ? settings.freshness_min : FRESHNESS_AFTER_PLAY_MIN;
        if (min < 2 * expect - 2)
        {
            BUG("3 freshness checks within %d min, set: every %d min", (int)min, settings.freshness_min);
        }
    }
}
static void check_clock(int limit_s, const char *when)
{
    int64_t off = (boot_box - boot_true) / 1000000;
    if (off > limit_s || off < -limit_s)
    {
        BUG("%s: the clock is %+lld s off", when, (long long)off);
    }
}

/* --- a start of the box */
static void trouble(void)
{
    calm = false;
    wifi_up = sim_rnd(2);
    server_mode = sim_rnd(S_MODES);
    NOTE("WiFi %d, server %s", wifi_up, mode_name[server_mode]);
}
static void switch_off(void)
{
    /* as the end of app_main() */
    placed = 0;
    pb_stop();
    maint_schedule_next();
    audio_board_set_timer_wakeup(maint_sleep_us());
    maint_clock_sleep();
    WAIT(idle(), 60000, "playback ends");
    if (!cloud_stop(30000))
    {
        BUG("the cloud task does not end");
    }
    /* RTC time of the start of the sleep: a bit later than maint_clock_sleep() */
    maint_run_end();
    box->true_us = true_us();
    box->box_us = boot_box + awake_us();
    int h = awake_us() / 1000000 / HOUR;
    box->longest_awake_h = h > box->longest_awake_h ? h : box->longest_awake_h;
    size_t n = __stop_rtc_noinit - __start_rtc_noinit;
    if (n > sizeof(box->rtc))
    {
        BUG("%zu bytes of RTC memory", n);
    }
    memcpy(box->rtc, __start_rtc_noinit, n);
    _exit(SLEPT);
}
static void nightly_update(void)
{
    NOTE("nightly update");
    bool good = sim_rnd(4) != 0;
    if (!good)
    {
        trouble();
    }
    time_t now = true_time();
    struct tm tm;
    localtime_r(&now, &tm);
    /* planned within the first half of the hour; the drift is measured first */
    int s = (tm.tm_hour - settings.update_hour) * HOUR + tm.tm_min * 60 + tm.tm_sec;
    if (nvs_at("drift_ppm", false))
    {
        if (settings.update_hour == 2 && tm.tm_hour == 3 && tm.tm_mon == 2 && tm.tm_mday > 24)
        {
            s -= HOUR; /* no 2 h in this night: summer time begins */
        }
        box->early_s = s < box->early_s ? s : box->early_s;
        box->late_s = s > box->late_s ? s : box->late_s;
        if (s < -300 || s > 35 * 60)
        {
            BUG("nightly update at %02d:%02d, set %d h", tm.tm_hour, tm.tm_min, settings.update_hour);
        }
    }
    if (box->last_update && now - box->last_update < 20 * HOUR)
    {
        BUG("second update after %d min", (int)(now - box->last_update) / 60);
    }
    box->last_update = now;
    bool old[FIGURES];
    for (int i = 0; i < FIGURES; i++)
    {
        old[i] = box->cloud[i].placed && card_id(i) != box->cloud[i].id;
    }
    maint_run(NULL);
    char result[64];
    maint_last(result, sizeof(result));
    NOTE("update: %s", result);
    box->updates++;
    for (int i = 0; i < FIGURES; i++)
    {
        box->figures_updated += old[i] && card_id(i) == box->cloud[i].id;
        if (good && box->cloud[i].placed && (card_id(i) != box->cloud[i].id || on_card(i, ".old") || on_card(i, ".tmp")))
        {
            BUG("figure %d not up to date after the nightly update: %s (on the card %x%s%s, teddyCloud %x)", i, result, card_id(i), on_card(i, ".old") ? " .old" : "", on_card(i, ".tmp") ? " .tmp" : "", box->cloud[i].id);
        }
    }
    if (good)
    {
        check_clock(3, "after the update");
    }
}
static void play_something(void)
{
    int i = sim_rnd(FIGURES);
    bool good = cloud_is_ready() && wifi_up && server_mode == S_OK;
    place(i);
    sim_sleep(sim_rnd(20000));
    take_off();
    WAIT(idle(), 100000, "stop");
    if (good && (card_id(i) || on_card(i, ".tmp") || on_card(i, ".old")))
    {
        /* not if it was taken off before its download could begin */
        box->cloud[i].placed = true;
    }
}
static void start(int day, bool first)
{
    boot_true = box->true_us;
    boot_box = box->box_us;
    boot_timer = esp_timer_get_time();
    memcpy(__start_rtc_noinit, box->rtc, __stop_rtc_noinit - __start_rtc_noinit);
    for (int i = 0; i < FIGURES; i++)
    {
        figure[i] = make_content(box->cloud[i].id, box->cloud[i].blocks);
    }
    /* weeks on the charger, or an hour on battery */
    charging = first || sim_rnd(8) == 0;
    int64_t until = charging ? (1 + sim_rnd(first ? 1 : 4)) * DAY : 600 + sim_rnd(2 * HOUR);
    maint_clock_wake();
    bool update = box->wake == ESP_SLEEP_WAKEUP_TIMER && maint_due();
    audio_board_set_timer_wakeup(maint_sleep_us());
    if (box->wake == ESP_SLEEP_WAKEUP_TIMER && !update)
    {
        /* straight back to sleep (audio_board_sleep_check()) */
        NOTE("woken too early, sleeping again");
        memcpy(box->rtc, __start_rtc_noinit, __stop_rtc_noinit - __start_rtc_noinit);
        box->true_us = true_us();
        box->box_us = boot_box + awake_us();
        _exit(SLEPT);
    }
    maint_log_status();
    NOTE("day %d, start, %s, battery %d", day, update ? "for the update" : "by hand", !charging);
    switch_on();
    if (update)
    {
        nightly_update();
        switch_off();
    }
    after_the_storm();
    check_clock(3, "after the start");
    pass(10 * 60);
    heap_mark();
    trouble_us = esp_timer_get_time();
    while (awake_us() / 1000000 < until)
    {
        faults_off();
        for (int n = sim_rnd(3); n > 0; n--)
        {
            episode(sim_rnd(FIGURES));
        }
        if (sim_rnd(3) == 0)
        {
            /* no WiFi for hours, or teddyCloud answers strangely for minutes */
            trouble();
            pass(60 + sim_rnd(wifi_up ? 6 * 60 : 20 * HOUR));
            play_something();
            pass(sim_rnd(60));
            faults_off();
            trouble_us = esp_timer_get_time();
        }
        WAIT(cloud_is_ready(), 120000, "back at teddyCloud");
        if (sim_rnd(2))
        {
            play_something();
        }
        pass(sim_rnd(4) ? sim_rnd(2 * HOUR) : sim_rnd(14 * HOUR));
        check_often();
        if (esp_timer_get_time() - trouble_us > (settings.freshness_min + 5) * 60000000LL)
        {
            pass((settings.freshness_min + 5) * 60);
            check_noticed();
            check_often();
        }
        if (sim_rnd(3) == 0)
        {
            after_the_storm();
        }
    }
    WAIT(idle() && !taf_verify_running() && !cloud_tls_busy() && !readahead_busy(), 60000, "background work done");
    readahead_pool_release();
    pass(60);
    WAIT(quiet() && heap_live() == 0, 60000, "memory given back");
    switch_off();
}

int main(int argc, char **argv)
{
    unsigned first = argc > 1 ? (unsigned)atoi(argv[1]) : 1;
    int days = argc > 2 ? atoi(argv[2]) : 7;
    double uptime = argc > 3 ? atof(argv[3]) : 0;
    verbose = argc > 4;
    seed = first * 1000;
    setvbuf(stdout, NULL, _IOLBF, 0);
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    tmp_may_stay = true;
    static const int minutes[] = {15, 60, 357, 358, 720};
    settings.freshness_min = minutes[sim_rnd(5)];
    settings.update_hour = (int[]){3, 2, 0, 23}[sim_rnd(4)];
    settings.update_battery = 30;
    box = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    /* into a change of the clocks: 18 Oct or 21 Mar */
    int64_t begin = (sim_rnd(2) ? 1792310400 : 1805587200) + sim_rnd(DAY);
    box->true_us = begin * 1000000;
    box->ppm = (int)sim_rnd(20000) - 10000;
    memset(box->rtc, 0xA5, sizeof(box->rtc));
    new_card();
    for (int i = 0; i < FIGURES; i++)
    {
        new_content(i, 0x1000 + i);
        box->cloud[i].id = figure[i].id;
        box->cloud[i].blocks = figure[i].blocks;
    }
    int day;
    for (round_no = 1; (day = (box->true_us / 1000000 - begin) / DAY) < days; round_no++)
    {
        seed = first * 1000 + round_no;
        pid_t pid = fork();
        if (pid == 0)
        {
            sim_rnd_reset();
            esp_timer_get_time();
            sim_skipped_us = round_no == 1 ? (int64_t)(uptime * DAY * 1e6) : 0;
            start(day, round_no == 1);
        }
        int status;
        waitpid(pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != SLEPT)
        {
            printf("days: seed %u failed at start %u, day %d\n", first, round_no, day);
            return 1;
        }
        box->starts++;
        /* asleep until an ear is pressed or the timer rings; the timer and
           the clock run on the drifting oscillator */
        int64_t by_hand = (sim_rnd(3) ? sim_rnd(12 * HOUR) : sim_rnd(3 * DAY)) * 1000000LL + 1000000;
        int64_t timer = box->sleep_us ? (int64_t)(box->sleep_us / (1 + box->ppm / 1e6)) : INT64_MAX;
        int64_t sleep = timer < by_hand ? timer : by_hand;
        box->wake = timer < by_hand ? ESP_SLEEP_WAKEUP_TIMER : ESP_SLEEP_WAKEUP_EXT0;
        box->true_us += sleep;
        box->box_us += (int64_t)(sleep * (1 + box->ppm / 1e6));
    }
    sd_remove();
    printf("days: seed %u ok: %d days, %d starts, awake for up to %d h, checks every %d min: %d, new versions found %d,"
           " nightly updates %d (%d to %d s after the hour, clock %+d ppm), figures updated %d\n",
           first, day, box->starts, box->longest_awake_h, settings.freshness_min, box->checks, box->found_new, box->updates,
           box->early_s, box->late_s, box->ppm, box->figures_updated);
    fflush(stdout);
    _exit(0);
}
