#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>

#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"

#include "speaker_eq.h"
#include "settings.h"
#include "safe_file.h"

static const char *TAG = "Settings";

static settings_t settings = {
    .lang_id = 0,
    .region = "EU",
    .bat_critical_mv = 3600,
    .bat_low_down_mv = 3670,
    .bat_low_up_mv = 3700,
    /* off until a host is configured: talking to the Boxine cloud with a
       non-original firmware could get the box certificate blocked */
    .cloud_enabled = false,
    .cloud_host = "",
    .cloud_port = 443,
    .cloud_host_away = "",
    .cloud_port_away = 443,
    .tc_web_port = 80,
    .ca_path = "/spiflash/cert/ca.der",
    .boxine_fallback = false,
    .boxine_host = "prod.de.tbs.toys",
    .boxine_ca = "/spiflash/cert/ca.der",
    .user_agent_original = false,
    .volume_max = 100,
    .volume_max_hdp = 100,
    .tc_box_settings = true,
    .volume_default = 50,
    .volume_min_db = -20,
    .idle_timeout_s = 60,
    .speaker_eq = SPEAKER_EQ_DEFAULT,
    .led_brightness = 3,
    .slap_level = 3,
    .slap_reverse = false,
    .tilt_level = 3,
    .mem_log = true,
    .update_hour = 3,
    .update_battery = 30,
    .freshness_min = 60,
    .claim = false,
    .readahead = true,
    .ears_poweroff = true,
    .charge_led = false, /* off until shown not to hinder charging */
    .text_de = false,
    .rtnl = true,
    .tc_remote = true,
    .tc_log = false,
    .tc_firmware = false,
    .decoder_celt = true,
    .cpu_mhz = 160,
    .dl_playing_kib_s = 0,
    .timezone = "CET-1CEST,M3.5.0,M10.5.0/3",
    .mqtt_host = "",
    .mqtt_port = 1883,
    .mqtt_user = "",
    .mqtt_pass = "",
    .mqtt_topic = "",
    .ha_discovery_prefix = "homeassistant",
};

const settings_t *settings_get(void)
{
    return &settings;
}

settings_t *settings_get_mutable(void)
{
    return &settings;
}

int settings_ini_exists(void)
{
    FILE *f = fopen(SETTINGS_INI_PATH, "r");
    if (f)
    {
        fclose(f);
    }
    return f != NULL;
}

/* the login may begin or end with a blank, which the INI file loses: "..."
   around it then, and only then */
static bool blank_ends(const char *s, size_t n)
{
    return n && (s[0] == ' ' || s[n - 1] == ' ');
}

static const char *quote(const char *s)
{
    return blank_ends(s, strlen(s)) ? "\"" : "";
}

static char *unquote(char *s)
{
    size_t n = strlen(s);
    if (n > 2 && s[0] == '"' && s[n - 1] == '"' && blank_ends(s + 1, n - 2))
    {
        s[n - 1] = 0;
        return s + 1;
    }
    return s;
}

int settings_save_ini(const char *path)
{
    char tmp[72];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
    {
        ESP_LOGE(TAG, "Cannot write %s", tmp);
        return -1;
    }

    const settings_t *s = &settings;
    int ok = fprintf(f,
                     "# TeddyBox settings, written by the setup page (hold the big ear while switching on)\n"
                     "\n"
                     "# teddyCloud, cloud is off while cloud_host is empty\n"
                     "cloud_host = %s\n"
                     "cloud_port = %u\n"
                     "# the same teddyCloud from outside the home network, used while cloud_host does not answer\n"
                     "cloud_host_away = %s\n"
                     "cloud_port_away = %u\n"
                     "# teddyCloud's web interface (HTTP) for the names of the figures, 0 = do not ask\n"
                     "tc_web_port = %u\n"
                     "ca_path = %s\n"
                     "%s"
                     "\n"
                     "# manufacturer cloud directly when teddyCloud is missing or down (box certificate could be blocked)\n"
                     "boxine_fallback = %d\n"
                     "boxine_host = %s\n"
                     "# CA of the manufacturer cloud; on a box patched for teddyCloud the original one\n"
                     "# (teddyCloud: certs/client/ca.der) on the SD card\n"
                     "boxine_ca = %s\n"
                     "# original firmware user agent instead of toniebox-esp32-teddybox\n"
                     "user_agent_original = %d\n"
                     "\n"
                     "# Home Assistant / MQTT, off while mqtt_host is empty\n"
                     "mqtt_host = %s\n"
                     "mqtt_port = %u\n"
                     "mqtt_user = %s%s%s\n"
                     "mqtt_pass = %s%s%s\n"
                     "%s%s%s"
                     "ha_discovery_prefix = %s\n"
                     "\n"
                     "# box\n"
                     "lang_id = %u\n"
                     "volume_max = %u\n"
                     "# max volume with headphones plugged in\n"
                     "volume_max_hdp = %u\n"
                     "volume_default = %u\n"
                     "# lowest volume step in dB: -20 (original) down to -63, -64 = silent\n"
                     "volume_min_db = %d\n"
                     "idle_timeout = %u\n"
                     "# speaker EQ: off, lowcut (high-pass 150 Hz) or full (plus cuts at 470 Hz, 1.65 kHz and 6.3 kHz, measured)\n"
                     "speaker_eq = %s\n"
                     "# LED brightness: 0 (off) to 3 (full)\n"
                     "led_brightness = %u\n"
                     "# both ears pressed and let go within 2 s: power off (as Hackiebox CFW), 1 on, 0 off\n"
                     "ears_poweroff = %u\n"
                     "# switched off on the charging station: LED dimmed orange, dimmed green when the\n"
                     "# learned charging time has passed (estimate, the battery cannot be measured there), 1 on, 0 off\n"
                     "charge_led = %u\n"
                     "# battery test (smart plug on the station, see README): when the station loses power the box\n"
                     "# starts by itself and plays the figure on it; 1 on, 0 off\n"
                     "battery_test = %u\n"
                     "# slap on the side for the next/previous chapter: 0 (off), 1 (firm) to 5 (light), 3 like the original\n"
                     "slap = %u\n"
                     "slap_reverse = %u\n"
                     "# tilt for chapter/seek: 0 (off), 1 (tilt far) to 5 (tilt a little), 3 = 30 degrees\n"
                     "tilt = %u\n"
                     "# memory lines in the serial log (diagnostics): 1 on, 0 off\n"
                     "mem_log = %u\n"
                     "# nightly update of the figures (new versions, unfinished downloads): hour 0-23, -1 off\n"
                     "update_hour = %d\n"
                     "# nightly update on battery from this charge (10-100 %%), -1 = only on the charger\n"
                     "update_battery = %d\n"
                     "# local time (POSIX TZ), default Germany/Central Europe\n"
                     "timezone = %s\n"
                     "# report placed figures to teddyCloud like the original box; off: teddyCloud forwards them to the manufacturer cloud\n"
                     "# if its cloud access is on (\"Forward claim\"), and Home Assistant shows the figure anyway\n"
                     "claim = %u\n"
                     "# Opus decoder: celt (default, libopus CELT only, like the original firmware) or adf (only in a build with ESP-ADF's pipeline, otherwise celt)\n"
                     "decoder = %s\n"
                     "# CPU clock in MHz: 160 (default, about 34 %% of one core for decoding) or 240\n"
                     "cpu_mhz = %u\n"
                     "# download speed while a figure plays in KiB/s (playback needs about 12), 0 = unlimited (default, about 300);\n"
                     "# without playback (nightly update, idle box) always unlimited\n"
                     "download_playing = %u\n"
                     "# read the next 32 KB of a figure ahead (against SD card hangs), 0 only for diagnosis\n"
                     "readahead = %u\n"
                     "# take over box settings changed in teddyCloud (max volume speaker/headphones, LED, slap): 1 on, 0 off\n"
                     "tc_box_settings = %u\n"
                     "# send box events (figure, playback, volume, ears, slap, tilt, charger) to teddyCloud like the original\n"
                     "# firmware (RTNL; only to teddyCloud, never to the manufacturer): 1 on, 0 off\n"
                     "rtnl = %u\n",
                     s->cloud_host, s->cloud_port, s->cloud_host_away, s->cloud_port_away, s->tc_web_port, s->ca_path,
                     (s->cloud_host[0] && !s->cloud_enabled) ? "cloud_enabled = 0\n" : "",
                     s->boxine_fallback ? 1 : 0,
                     s->boxine_host[0] ? s->boxine_host : "prod.de.tbs.toys",
                     s->boxine_ca[0] ? s->boxine_ca : "/spiflash/cert/ca.der",
                     s->user_agent_original ? 1 : 0,
                     s->mqtt_host, s->mqtt_port, quote(s->mqtt_user), s->mqtt_user, quote(s->mqtt_user),
                     quote(s->mqtt_pass), s->mqtt_pass, quote(s->mqtt_pass),
                     s->mqtt_topic[0] ? "mqtt_topic = " : "", s->mqtt_topic, s->mqtt_topic[0] ? "\n" : "",
                     s->ha_discovery_prefix,
                     s->lang_id, s->volume_max, s->volume_max_hdp, s->volume_default, s->volume_min_db, (unsigned)s->idle_timeout_s,
                     speaker_eq_name(s->speaker_eq), s->led_brightness, s->ears_poweroff ? 1 : 0, s->charge_led ? 1 : 0, s->battery_test ? 1 : 0,
                     s->slap_level, s->slap_reverse ? 1 : 0, s->tilt_level, s->mem_log ? 1 : 0, s->update_hour, s->update_battery, s->timezone, s->claim ? 1 : 0, s->decoder_celt ? "celt" : "adf", s->cpu_mhz, s->dl_playing_kib_s, s->readahead ? 1 : 0, s->tc_box_settings ? 1 : 0, s->rtnl ? 1 : 0) > 0;
    ok = fprintf(f,
                 "# freshness check with teddyCloud (new figure versions, box settings): every n minutes while\n"
                 "# nothing plays and after a figure was removed (at most every 15 minutes), 15-720\n"
                 "freshness_interval = %u\n",
                 s->freshness_min) > 0 &&
         ok;
    ok = fprintf(f,
                 "# language of texts from the box (Home Assistant entities, nightly update result, error messages\n"
                 "# on the setup page): en (default) or de\n"
                 "text_language = %s\n",
                 s->text_de ? "de" : "en") > 0 &&
         ok;
    ok = fprintf(f,
                 "\n# remote control through teddyCloud's web interface (TeddyBox plugin), needs tc_web_port:\n"
                 "# status and commands, crash log: 1 on, 0 off\n"
                 "tc_remote = %u\n"
                 "# the whole log of the box to teddyCloud as well (for debugging): 1 on, 0 off\n"
                 "tc_log = %u\n"
                 "# firmware updates started from teddyCloud: 1 allowed, 0 not\n"
                 "tc_firmware = %u\n",
                 s->tc_remote ? 1 : 0, s->tc_log ? 1 : 0, s->tc_firmware ? 1 : 0) > 0 &&
         ok;
    ok = (fclose(f) == 0) && ok;

    if (!ok)
    {
        unlink(tmp);
        return -1;
    }
    if (!safe_file_replace(tmp, path))
    {
        return -1;
    }
    ESP_LOGI(TAG, "Saved %s", path);
    return 0;
}

/* u32 in the original firmware of today, u8 in an older one; a box can have
   both, then the u8 is the old value */
static bool get_lang(nvs_handle_t h, const char *key, uint8_t *lang)
{
    uint32_t v;
    if (nvs_get_u32(h, key, &v) == ESP_OK && v < 256)
    {
        *lang = v;
        return true;
    }
    return nvs_get_u8(h, key, lang) == ESP_OK;
}

void settings_init(void)
{
    esp_log_level_set(TAG, ESP_LOG_INFO);

    nvs_handle_t h;
    if (nvs_open("TB_SETTINGS", NVS_READONLY, &h) != ESP_OK)
    {
        ESP_LOGW(TAG, "No original TB_SETTINGS in NVS, using defaults");
        return;
    }

    uint8_t lang = 0, fac_lang = 0;
    bool have_lang = get_lang(h, "LANG_ID", &lang);
    bool have_fac = get_lang(h, "FAC_LANG_ID", &fac_lang);

    /* the original firmware keeps LANG_ID at 0 unless the user changed it,
       the factory language is the one the box was sold with */
    if (have_lang && lang != 0)
    {
        settings.lang_id = lang;
    }
    else if (have_fac)
    {
        settings.lang_id = fac_lang;
    }

    size_t len = sizeof(settings.region);
    nvs_get_str(h, "REGION", settings.region, &len);

    uint16_t v;
    if (nvs_get_u16(h, "BAT_CRITICAL", &v) == ESP_OK && v > 3000 && v < 4500)
    {
        settings.bat_critical_mv = v;
    }
    if (nvs_get_u16(h, "BAT_LOW_LEVEL_D", &v) == ESP_OK && v > 3000 && v < 4500)
    {
        settings.bat_low_down_mv = v;
    }
    if (nvs_get_u16(h, "BAT_LOW_LEVEL_U", &v) == ESP_OK && v > 3000 && v < 4500)
    {
        settings.bat_low_up_mv = v;
    }
    nvs_close(h);

    ESP_LOGI(TAG, "NVS: lang %d, region %s, battery critical/low/ok %d/%d/%d mV",
             settings.lang_id, settings.region,
             settings.bat_critical_mv, settings.bat_low_down_mv, settings.bat_low_up_mv);
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s))
    {
        s++;
    }
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1]))
    {
        *--end = 0;
    }
    return s;
}

static bool parse_bool(const char *v)
{
    return !strcmp(v, "1") || !strcasecmp(v, "true") || !strcasecmp(v, "yes") || !strcasecmp(v, "on");
}

static void copy_str(char *dst, size_t size, const char *src)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

bool settings_recover_ini(void)
{
    return safe_file_recover(SETTINGS_INI_PATH ".tmp", SETTINGS_INI_PATH);
}

void settings_load_ini(void)
{
    FILE *f = fopen(SETTINGS_INI_PATH, "r");
    if (!f)
    {
        ESP_LOGI(TAG, "No %s, keeping defaults", SETTINGS_INI_PATH);
        return;
    }

    char line[128];
    int cloud_enabled_explicit = -1;
    bool rest = false;
    while (fgets(line, sizeof(line), f))
    {
        /* the rest of a line longer than the buffer (a comment) is no setting */
        bool skip = rest;
        rest = !strchr(line, '\n');
        if (skip)
        {
            continue;
        }
        char *l = trim(line);
        if (!*l || *l == '#' || *l == ';' || *l == '[')
        {
            continue;
        }
        char *eq = strchr(l, '=');
        if (!eq)
        {
            continue;
        }
        *eq = 0;
        char *key = trim(l);
        char *val = trim(eq + 1);
        long num = strtol(val, NULL, 0);

        if (!strcmp(key, "cloud_enabled"))
        {
            cloud_enabled_explicit = parse_bool(val);
        }
        else if (!strcmp(key, "cloud_host"))
        {
            copy_str(settings.cloud_host, sizeof(settings.cloud_host), val);
        }
        else if (!strcmp(key, "tc_web_port") && num >= 0 && num < 65536)
        {
            settings.tc_web_port = num;
        }
        else if (!strcmp(key, "cloud_port") && num > 0 && num < 65536)
        {
            settings.cloud_port = num;
        }
        else if (!strcmp(key, "cloud_host_away"))
        {
            copy_str(settings.cloud_host_away, sizeof(settings.cloud_host_away), val);
        }
        else if (!strcmp(key, "cloud_port_away") && num > 0 && num < 65536)
        {
            settings.cloud_port_away = num;
        }
        else if (!strcmp(key, "ca_path"))
        {
            copy_str(settings.ca_path, sizeof(settings.ca_path), val);
        }
        else if (!strcmp(key, "lang_id") && num >= 0 && num < 256)
        {
            settings.lang_id = num;
        }
        else if (!strcmp(key, "volume_max") && num >= 10 && num <= 100)
        {
            settings.volume_max = num;
        }
        else if (!strcmp(key, "volume_max_hdp") && num >= 10 && num <= 100)
        {
            settings.volume_max_hdp = num;
        }
        else if (!strcmp(key, "tc_box_settings"))
        {
            if (!strcmp(val, "0") || !strcmp(val, "1"))
            {
                settings.tc_box_settings = val[0] == '1';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid tc_box_settings '%s' (0 or 1)", val);
            }
        }
        else if (!strcmp(key, "volume_min_db"))
        {
            if ((num == -64 || (num >= -40 && num <= -20)) && val[0] == '-')
            {
                settings.volume_min_db = num;
            }
            else if (num > -64 && num < -40 && val[0] == '-')
            {
                /* lower made the steps up to 25 % inaudible */
                settings.volume_min_db = -40;
                ESP_LOGW(TAG, "volume_min_db %d is below -40 dB, using -40", num);
            }
            else
            {
                ESP_LOGW(TAG, "Invalid volume_min_db '%s' (-20 to -40 dB, -64 silent lowest step)", val);
            }
        }
        else if (!strcmp(key, "volume_default") && num >= 0 && num <= 100)
        {
            settings.volume_default = num;
        }
        else if (!strcmp(key, "led_brightness") && num >= 0 && num <= 3 && val[0] >= '0' && val[0] <= '3' && !val[1])
        {
            settings.led_brightness = num;
        }
        else if (!strcmp(key, "decoder"))
        {
            if (!strcmp(val, "adf") || !strcmp(val, "celt"))
            {
                settings.decoder_celt = !strcmp(val, "celt");
#if CONFIG_TEDDYBOX_OWN_PIPELINE
                if (!settings.decoder_celt)
                {
                    /* only ESP-ADF's pipeline has it; the 240 MHz and the
                       download limit for it must not apply either */
                    ESP_LOGW(TAG, "decoder = adf is not part of this build, using celt");
                    settings.decoder_celt = true;
                }
#endif
            }
            else
            {
                ESP_LOGW(TAG, "Invalid decoder '%s' (adf or celt)", val);
            }
        }
        else if (!strcmp(key, "cpu_mhz"))
        {
            if (!strcmp(val, "160") || !strcmp(val, "240"))
            {
                settings.cpu_mhz = atoi(val);
            }
            else
            {
                ESP_LOGW(TAG, "Invalid cpu_mhz '%s' (160 or 240)", val);
            }
        }
        else if (!strcmp(key, "download_playing"))
        {
            char *end;
            long v = strtol(val, &end, 10);
            if (*val && !*end && (v == 0 || (v >= 32 && v <= 4096)))
            {
                settings.dl_playing_kib_s = v;
            }
            else
            {
                ESP_LOGW(TAG, "Invalid download_playing '%s' (0 or 32..4096 KiB/s)", val);
            }
        }
        else if (!strcmp(key, "tc_remote") || !strcmp(key, "tc_log") || !strcmp(key, "tc_firmware"))
        {
            bool *b = !strcmp(key, "tc_remote") ? &settings.tc_remote : !strcmp(key, "tc_log") ? &settings.tc_log : &settings.tc_firmware;
            if (!strcmp(val, "0") || !strcmp(val, "1"))
            {
                *b = val[0] == '1';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid %s '%s' (0 or 1)", key, val);
            }
        }
        else if (!strcmp(key, "rtnl"))
        {
            if (!strcmp(val, "0") || !strcmp(val, "1"))
            {
                settings.rtnl = val[0] == '1';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid rtnl '%s' (0 or 1)", val);
            }
        }
        else if (!strcmp(key, "readahead"))
        {
            if (!strcmp(val, "0") || !strcmp(val, "1"))
            {
                settings.readahead = val[0] == '1';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid readahead '%s' (0 or 1)", val);
            }
        }
        else if (!strcmp(key, "claim"))
        {
            if (!strcmp(val, "0") || !strcmp(val, "1"))
            {
                settings.claim = val[0] == '1';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid claim '%s' (0 or 1)", val);
            }
        }
        else if (!strcmp(key, "freshness_interval"))
        {
            if (num >= 15 && num <= 720)
            {
                settings.freshness_min = num;
            }
            else
            {
                ESP_LOGW(TAG, "Invalid freshness_interval '%s' (15 to 720 minutes)", val);
            }
        }
        else if (!strcmp(key, "update_hour"))
        {
            char *end;
            long h = strtol(val, &end, 10);
            if (*val && !*end && h >= -1 && h <= 23)
            {
                settings.update_hour = h;
            }
            else
            {
                ESP_LOGW(TAG, "Invalid update_hour '%s' (0 to 23, -1 off)", val);
            }
        }
        else if (!strcmp(key, "update_battery"))
        {
            char *end;
            long p = strtol(val, &end, 10);
            if (*val && !*end && (p == -1 || (p >= 10 && p <= 100)))
            {
                settings.update_battery = p;
            }
            else
            {
                ESP_LOGW(TAG, "Invalid update_battery '%s' (10 to 100 %%, -1 only on the charger)", val);
            }
        }
        else if (!strcmp(key, "timezone"))
        {
            if (strlen(val) > 0 && strlen(val) < sizeof(settings.timezone) && !strchr(val, '\n'))
            {
                snprintf(settings.timezone, sizeof(settings.timezone), "%s", val);
            }
            else
            {
                ESP_LOGW(TAG, "Invalid timezone '%s'", val);
            }
        }
        else if (!strcmp(key, "mem_log"))
        {
            if ((val[0] == '0' || val[0] == '1') && !val[1])
            {
                settings.mem_log = num;
            }
            else
            {
                ESP_LOGW(TAG, "Invalid mem_log '%s' (0 or 1)", val);
            }
        }
        else if (!strcmp(key, "text_language"))
        {
            if (!strcmp(val, "en") || !strcmp(val, "de"))
            {
                settings.text_de = val[0] == 'd';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid text_language '%s' (en or de)", val);
            }
        }
        else if (!strcmp(key, "battery_test"))
        {
            if (!strcmp(val, "0") || !strcmp(val, "1"))
            {
                settings.battery_test = BATTERY_TEST_BUILT && val[0] == '1';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid battery_test '%s' (0 or 1)", val);
            }
        }
        else if (!strcmp(key, "charge_led"))
        {
            if (!strcmp(val, "0") || !strcmp(val, "1"))
            {
                settings.charge_led = val[0] == '1';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid charge_led '%s' (0 or 1)", val);
            }
        }
        else if (!strcmp(key, "ears_poweroff"))
        {
            if (!strcmp(val, "0") || !strcmp(val, "1"))
            {
                settings.ears_poweroff = val[0] == '1';
            }
            else
            {
                ESP_LOGW(TAG, "Invalid ears_poweroff '%s' (0 or 1)", val);
            }
        }
        else if (!strcmp(key, "slap") || !strcmp(key, "tilt") || !strcmp(key, "slap_reverse"))
        {
            int max = strcmp(key, "slap_reverse") ? 5 : 1;
            if (val[0] >= '0' && val[0] <= '0' + max && !val[1])
            {
                if (!strcmp(key, "slap"))
                {
                    settings.slap_level = num;
                }
                else if (!strcmp(key, "tilt"))
                {
                    settings.tilt_level = num;
                }
                else
                {
                    settings.slap_reverse = num;
                }
            }
            else
            {
                ESP_LOGW(TAG, "Invalid %s '%s' (0 to %d)", key, val, max);
            }
        }
        else if (!strcmp(key, "speaker_eq"))
        {
            if (speaker_eq_parse(val) >= 0)
            {
                settings.speaker_eq = speaker_eq_parse(val);
            }
            else
            {
                ESP_LOGW(TAG, "Invalid speaker_eq '%s' (off, lowcut, full)", val);
            }
        }
        else if (!strcmp(key, "idle_timeout") && num >= 10)
        {
            settings.idle_timeout_s = num;
        }
        else if (!strcmp(key, "boxine_fallback"))
        {
            settings.boxine_fallback = parse_bool(val);
        }
        else if (!strcmp(key, "boxine_host"))
        {
            copy_str(settings.boxine_host, sizeof(settings.boxine_host), val);
        }
        else if (!strcmp(key, "boxine_ca"))
        {
            copy_str(settings.boxine_ca, sizeof(settings.boxine_ca), val);
        }
        else if (!strcmp(key, "user_agent_original"))
        {
            settings.user_agent_original = parse_bool(val);
        }
        else if (!strcmp(key, "mqtt_host"))
        {
            copy_str(settings.mqtt_host, sizeof(settings.mqtt_host), val);
        }
        else if (!strcmp(key, "mqtt_port") && num > 0 && num < 65536)
        {
            settings.mqtt_port = num;
        }
        else if (!strcmp(key, "mqtt_user"))
        {
            copy_str(settings.mqtt_user, sizeof(settings.mqtt_user), unquote(val));
        }
        else if (!strcmp(key, "mqtt_pass"))
        {
            copy_str(settings.mqtt_pass, sizeof(settings.mqtt_pass), unquote(val));
        }
        else if (!strcmp(key, "mqtt_topic"))
        {
            copy_str(settings.mqtt_topic, sizeof(settings.mqtt_topic), val);
        }
        else if (!strcmp(key, "ha_discovery_prefix"))
        {
            copy_str(settings.ha_discovery_prefix, sizeof(settings.ha_discovery_prefix), val);
        }
        else if (!strcmp(key, "ota_enabled") || !strcmp(key, "ota_allow_overwrite_pd"))
        {
            /* from older versions: updates now only go through the setup page */
        }
        else
        {
            ESP_LOGW(TAG, "Unknown key '%s'", key);
        }
    }
    fclose(f);

    /* a configured host enables the cloud unless cloud_enabled=0 is given */
    settings.cloud_enabled = settings.cloud_host[0] && cloud_enabled_explicit != 0;

    if (settings.volume_default > settings.volume_max)
    {
        settings.volume_default = settings.volume_max;
    }

    if (settings.mqtt_host[0])
    {
        ESP_LOGI(TAG, "INI: MQTT %s:%d%s", settings.mqtt_host, settings.mqtt_port, settings.mqtt_user[0] ? " with login" : "");
    }
    if (settings.boxine_fallback || settings.user_agent_original)
    {
        ESP_LOGW(TAG, "INI: manufacturer-cloud fallback %s (%s, CA %s), original user agent %s",
                 settings.boxine_fallback ? "ON" : "off", settings.boxine_host, settings.boxine_ca,
                 settings.user_agent_original ? "ON" : "off");
    }
    ESP_LOGI(TAG, "INI: cloud %s %s:%d (CA %s), lang %d, volume max %d, idle %ds",
             settings.cloud_enabled ? "on" : "off", settings.cloud_host, settings.cloud_port,
             settings.ca_path, settings.lang_id, settings.volume_max, settings.idle_timeout_s);
}
