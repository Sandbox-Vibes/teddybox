#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#include "mqtt_ha_payload.h"
#include "discharge_model.h"


typedef struct
{
    const char *component; /* sensor, binary_sensor, number, button */
    const char *object;    /* unique part of the entity id */
    const char *name;      /* English */
    const char *name_de;
    const char *extra;     /* additional JSON members, "%s" is replaced by the base topic */
} ha_entity_t;

static const ha_entity_t entities[] = {
    {"sensor", "status", "Status", "Status",
     "\"value_template\":\"{{ value_json.status }}\",\"icon\":\"mdi:play-pause\""},
    {"sensor", "tonie", "Figure", "Figur",
     "\"value_template\":\"{{ value_json.tonie if value_json.tonie else 'keine Figur' }}\",\"icon\":\"mdi:nfc-variant\""},
    {"sensor", "tonie_name", "Figure name", "Figurenname",
     "\"value_template\":\"{{ value_json.tonie_name if value_json.tonie_name else (value_json.tonie if value_json.tonie else 'keine Figur') }}\","
     "\"icon\":\"mdi:account-music\""},
    {"sensor", "audio_id", "Audio ID", "Audio-ID",
     "\"value_template\":\"{{ value_json.audio_id if value_json.audio_id else 'keine Figur' }}\",\"icon\":\"mdi:identifier\","
     "\"entity_category\":\"diagnostic\""},
    {"sensor", "chapter", "Chapter", "Kapitel",
     "\"value_template\":\"{{ value_json.chapter if value_json.chapters else 0 }}\",\"icon\":\"mdi:book-open-page-variant\""},
    {"sensor", "chapters", "Chapters total", "Kapitel gesamt",
     "\"value_template\":\"{{ value_json.chapters }}\",\"icon\":\"mdi:book-multiple\",\"entity_category\":\"diagnostic\""},
    /* progress: null in the state JSON renders as "None", which HA shows as unknown */
    {"sensor", "progress", "Progress", "Fortschritt",
     "\"value_template\":\"{{ value_json.progress }}\",\"unit_of_measurement\":\"%%\",\"icon\":\"mdi:progress-clock\""},
    {"sensor", "chapter_progress", "Chapter progress", "Kapitel-Fortschritt",
     "\"value_template\":\"{{ value_json.chapter_progress }}\",\"unit_of_measurement\":\"%%\",\"icon\":\"mdi:progress-helper\""},
    {"sensor", "position", "Played", "Gespielt",
     "\"value_template\":\"{{ value_json.position }}\",\"device_class\":\"duration\",\"unit_of_measurement\":\"min\","
     "\"suggested_display_precision\":0"},
    {"sensor", "duration", "Total duration", "Gesamtdauer",
     "\"value_template\":\"{{ value_json.duration }}\",\"device_class\":\"duration\",\"unit_of_measurement\":\"min\","
     "\"suggested_display_precision\":0"},
    {"sensor", "download", "Download", "Download",
     "\"value_template\":\"{{ value_json.download }}\",\"unit_of_measurement\":\"%%\",\"icon\":\"mdi:download\""},
    {"number", "volume", "Volume", "Lautstärke",
     "\"value_template\":\"{{ value_json.volume }}\",\"command_topic\":\"%s/cmd/volume\",\"min\":0,\"max\":%d,\"step\":5,"
     "\"unit_of_measurement\":\"%%\",\"icon\":\"mdi:volume-high\""},
    {"sensor", "battery", "Battery (estimated)", "Akku (geschätzt)",
     "\"value_template\":\"{{ value_json.battery if value_json.battery >= 0 else None }}\",\"device_class\":\"battery\","
     "\"unit_of_measurement\":\"%%\",\"state_class\":\"measurement\""},
    {"sensor", "battery_voltage", "Battery voltage", "Akkuspannung",
     "\"value_template\":\"{{ (value_json.battery_mv / 1000) | round(2) if value_json.battery_mv else None }}\","
     "\"device_class\":\"voltage\",\"unit_of_measurement\":\"V\",\"suggested_display_precision\":2,\"state_class\":\"measurement\",\"entity_category\":\"diagnostic\""},
    {"binary_sensor", "charging", "Charging", "Lädt",
     "\"value_template\":\"{{ 'ON' if value_json.charging else 'OFF' }}\",\"device_class\":\"battery_charging\""},
    {"binary_sensor", "battery_low", "Battery low", "Akku schwach",
     "\"value_template\":\"{{ 'ON' if value_json.battery_state in ['low', 'critical'] else 'OFF' }}\",\"device_class\":\"battery\""},
    {"binary_sensor", "headphones", "Headphones", "Kopfhörer",
     "\"value_template\":\"{{ 'ON' if value_json.headphones else 'OFF' }}\",\"icon\":\"mdi:headphones\""},
    {"sensor", "rssi", "WiFi signal", "WLAN-Signal",
     "\"value_template\":\"{{ value_json.rssi if value_json.rssi else None }}\",\"device_class\":\"signal_strength\","
     "\"unit_of_measurement\":\"dBm\",\"state_class\":\"measurement\",\"entity_category\":\"diagnostic\""},
    {"number", "led", "LED brightness", "LED-Helligkeit",
     "\"value_template\":\"{{ value_json.led }}\",\"command_topic\":\"%s/cmd/led\",\"min\":0,\"max\":3,\"step\":1,"
     "\"mode\":\"slider\",\"icon\":\"mdi:led-on\",\"entity_category\":\"config\""},
    {"number", "slap", "Slap (sensitivity)", "Klapsen (Empfindlichkeit)",
     "\"value_template\":\"{{ value_json.slap }}\",\"command_topic\":\"%s/cmd/slap\",\"min\":0,\"max\":5,\"step\":1,"
     "\"mode\":\"slider\",\"icon\":\"mdi:hand-back-left\",\"entity_category\":\"config\""},
    {"switch", "slap_reverse", "Slap reversed", "Klapsen umgekehrt",
     "\"value_template\":\"{{ 'ON' if value_json.slap_reverse else 'OFF' }}\",\"command_topic\":\"%s/cmd/slap_reverse\","
     "\"icon\":\"mdi:swap-horizontal\",\"entity_category\":\"config\""},
    {"switch", "charge_led", "Charging light (switched off)", "Ladeanzeige (ausgeschaltet)",
     "\"value_template\":\"{{ 'ON' if value_json.charge_led else 'OFF' }}\",\"command_topic\":\"%s/cmd/charge_led\","
     "\"icon\":\"mdi:battery-charging-outline\",\"entity_category\":\"config\""},
    {"switch", "battery_test", "Battery test mode", "Akkutest-Modus",
     "\"value_template\":\"{{ 'ON' if value_json.battery_test else 'OFF' }}\",\"command_topic\":\"%s/cmd/battery_test\","
     "\"icon\":\"mdi:battery-clock\",\"entity_category\":\"config\""},
    {"number", "tilt", "Tilt (sensitivity)", "Kippen (Empfindlichkeit)",
     "\"value_template\":\"{{ value_json.tilt }}\",\"command_topic\":\"%s/cmd/tilt\",\"min\":0,\"max\":5,\"step\":1,"
     "\"mode\":\"slider\",\"icon\":\"mdi:phone-rotate-landscape\",\"entity_category\":\"config\""},
    /* diagnostics: own state topic <base>/diag, every minute */
    {"sensor", "diag_free_heap", "Free memory", "Freier Speicher",
     "\"value_template\":\"{{ value_json.free_kb }}\",\"unit_of_measurement\":\"kB\",\"state_class\":\"measurement\","
     "\"icon\":\"mdi:memory\",\"entity_category\":\"diagnostic\""},
    {"sensor", "diag_min_free_heap", "Free memory (minimum since start)", "Freier Speicher (Minimum seit Start)",
     "\"value_template\":\"{{ value_json.min_free_kb }}\",\"unit_of_measurement\":\"kB\",\"state_class\":\"measurement\","
     "\"icon\":\"mdi:memory\",\"entity_category\":\"diagnostic\""},
    {"sensor", "diag_boot", "Started", "Gestartet",
     "\"value_template\":\"{{ value_json.boot }}\",\"device_class\":\"timestamp\",\"entity_category\":\"diagnostic\""},
    {"sensor", "diag_reset", "Reason of the last start", "Grund des letzten Starts",
     "\"value_template\":\"{{ value_json.reset }}\",\"icon\":\"mdi:restart-alert\",\"entity_category\":\"diagnostic\""},
    {"sensor", "diag_update", "Last nightly update", "Letzte nächtliche Aktualisierung",
     "\"value_template\":\"{{ value_json['update'] if value_json['update'] else None }}\",\"icon\":\"mdi:cloud-download\",\"entity_category\":\"diagnostic\""},
    {"sensor", "diag_battery_curve", "Battery curve (discharges learned)", "Akkukurve (gelernte Entladungen)",
     "\"value_template\":\"{{ value_json.bat.learned if value_json.bat is defined else None }}\","
     "\"json_attributes_topic\":\"%s/diag\",\"json_attributes_template\":\"{{ value_json.bat | tojson if value_json.bat is defined else '{}' }}\","
     "\"icon\":\"mdi:chart-bell-curve-cumulative\",\"entity_category\":\"diagnostic\""},
    {"sensor", "diag_last_discharge", "Last discharge", "Letzte Entladung",
     "\"value_template\":\"{{ value_json.bat.last_h if value_json.bat is defined and value_json.bat.last_h is not none else None }}\","
     "\"unit_of_measurement\":\"h\",\"device_class\":\"duration\",\"icon\":\"mdi:battery-arrow-down\",\"entity_category\":\"diagnostic\""},
    {"sensor", "diag_slot", "Firmware slot", "Firmware-Slot",
     "\"value_template\":\"{{ value_json.slot }}\",\"icon\":\"mdi:chip\",\"entity_category\":\"diagnostic\""},
    {"select", "speaker_eq", "Speaker sound", "Lautsprecher-Klang",
     "\"value_template\":\"{{ value_json.speaker_eq }}\",\"command_topic\":\"%s/cmd/speaker_eq\","
     "\"options\":[\"Optimiert\",\"Nur Tiefenfilter\",\"Wie Original\"],\"icon\":\"mdi:tune-vertical\",\"entity_category\":\"config\""},
    {"button", "stop", "Stop", "Stopp",
     "\"command_topic\":\"%s/cmd/stop\",\"icon\":\"mdi:stop\""},
    {"button", "next", "Next chapter", "Nächstes Kapitel",
     "\"command_topic\":\"%s/cmd/next\",\"icon\":\"mdi:skip-next\""},
    {"button", "prev", "Previous chapter", "Vorheriges Kapitel",
     "\"command_topic\":\"%s/cmd/prev\",\"icon\":\"mdi:skip-previous\""},
    {"button", "poweroff", "Power off", "Ausschalten",
     "\"command_topic\":\"%s/cmd/poweroff\",\"icon\":\"mdi:power\""},
    {"button", "original", "Start original firmware", "Original-Firmware starten",
     "\"command_topic\":\"%s/cmd/original\",\"icon\":\"mdi:swap-horizontal-bold\",\"entity_category\":\"config\","
     "\"enabled_by_default\":false"},
    {"button", "setup", "Start setup", "Einrichtung starten",
     "\"command_topic\":\"%s/cmd/setup\",\"icon\":\"mdi:cog-refresh\",\"entity_category\":\"config\""},
    {"number", "sleep_timer", "Sleep timer", "Schlaf-Timer",
     "\"value_template\":\"{{ value_json.sleep_timer }}\",\"command_topic\":\"%s/cmd/sleep_timer\",\"min\":0,\"max\":240,"
     "\"step\":5,\"unit_of_measurement\":\"min\",\"icon\":\"mdi:sleep\""},
};

#define ENTITY_COUNT ((int)(sizeof(entities) / sizeof(entities[0])))

static const char *const speaker_eq_labels_de[HA_SPEAKER_EQ_COUNT] = {"Wie Original", "Nur Tiefenfilter", "Optimiert"};
static const char *const speaker_eq_labels_en[HA_SPEAKER_EQ_COUNT] = {"Like original", "Bass cut only", "Optimized"};
static bool text_de;

void ha_set_german(bool de)
{
    text_de = de;
}

#define speaker_eq_labels (text_de ? speaker_eq_labels_de : speaker_eq_labels_en)

const char *ha_speaker_eq_label(int mode)
{
    return (mode >= 0 && mode < HA_SPEAKER_EQ_COUNT) ? speaker_eq_labels[mode] : speaker_eq_labels[0];
}

int ha_discovery_count(void)
{
    return ENTITY_COUNT;
}

/* formats e->extra: replaces the first %s with the base topic and %d with volume_max */
static int format_extra(const ha_ctx_t *ctx, const ha_entity_t *e, char *buf, size_t size)
{
    int n;
    if (!strcmp(e->object, "volume"))
    {
        n = snprintf(buf, size, e->extra, ctx->base_topic, ctx->volume_max);
    }
    else if (strstr(e->extra, "%s"))
    {
        n = snprintf(buf, size, e->extra, ctx->base_topic);
    }
    else
    {
        n = snprintf(buf, size, e->extra, 0); /* only "%%" escapes */
    }
    return (n < 0 || (size_t)n >= size) ? -1 : n;
}

/* replaces every "from" in buf by "to"; false if it does not fit */
static bool replace_all(char *buf, size_t size, const char *from, const char *to)
{
    size_t fl = strlen(from), tl = strlen(to);
    char *p = buf;
    while ((p = strstr(p, from)))
    {
        size_t rest = strlen(p + fl);
        if ((size_t)(p - buf) + tl + rest + 1 > size)
        {
            return false;
        }
        memmove(p + tl, p + fl, rest + 1);
        memcpy(p, to, tl);
        p += tl;
    }
    return true;
}

int ha_discovery(const ha_ctx_t *ctx, int idx, char *topic, size_t topic_size, char *payload, size_t payload_size)
{
    if (idx < 0 || idx >= ENTITY_COUNT)
    {
        return -1;
    }
    const ha_entity_t *e = &entities[idx];

    int n = snprintf(topic, topic_size, "%s/%s/%s/%s/config", ctx->prefix, e->component, ctx->device_id, e->object);
    if (n < 0 || (size_t)n >= topic_size)
    {
        return -1;
    }
    if (!ctx->battery_test && !strcmp(e->object, "battery_test"))
    {
        /* not built in: an empty retained config removes the switch (left by a debug build) */
        if (payload_size < 1)
        {
            return -1;
        }
        payload[0] = '\0';
        return 0;
    }

    char extra[400];
    if (format_extra(ctx, e, extra, sizeof(extra)) < 0)
    {
        return -1;
    }
    /* the table holds the German texts of templates and options */
    if (!text_de)
    {
        bool ok = replace_all(extra, sizeof(extra), "'keine Figur'", "'no figure'");
        for (int i = 0; i < HA_SPEAKER_EQ_COUNT; i++)
        {
            char from[40], to[40];
            snprintf(from, sizeof(from), "\"%s\"", speaker_eq_labels_de[i]);
            snprintf(to, sizeof(to), "\"%s\"", speaker_eq_labels_en[i]);
            ok = ok && replace_all(extra, sizeof(extra), from, to);
        }
        if (!ok)
        {
            return -1;
        }
    }

    /* buttons have no state; diagnostics have their own topic */
    char state_topic[96] = "";
    if (strcmp(e->component, "button"))
    {
        snprintf(state_topic, sizeof(state_topic), "\"state_topic\":\"%s/%s\",", ctx->base_topic,
                 strncmp(e->object, "diag_", 5) ? "state" : "diag");
    }

    bool has_url = ctx->config_url && ctx->config_url[0];
    /* default_entity_id replaces object_id, which Home Assistant dropped in 2026.4 */
    n = snprintf(payload, payload_size,
                 "{\"name\":\"%s\",\"unique_id\":\"%s_%s\",\"default_entity_id\":\"%s.%s_%s\",%s"
                 "\"availability_topic\":\"%s/availability\",%s,"
                 "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"TeddyBox\",\"manufacturer\":\"toniebox-reverse-engineering\","
                 "\"model\":\"TeddyBox (ESP32-S3)\",\"sw_version\":\"%s\"%s%s%s},"
                 "\"origin\":{\"name\":\"TeddyBox\",\"sw_version\":\"%s\",\"url\":\"https://github.com/toniebox-reverse-engineering/teddybox\"}}",
                 text_de ? e->name_de : e->name, ctx->device_id, e->object, e->component, ctx->device_id, e->object, state_topic,
                 ctx->base_topic, extra,
                 ctx->device_id, ctx->sw_version,
                 has_url ? ",\"configuration_url\":\"" : "", has_url ? ctx->config_url : "", has_url ? "\"" : "",
                 ctx->sw_version);
    return (n < 0 || (size_t)n >= payload_size) ? -1 : n;
}

/* -1 = unknown -> null */
static const char *ha_int_or_null(char *buf, size_t size, int v)
{
    if (v < 0)
    {
        return "null";
    }
    snprintf(buf, size, "%d", v);
    return buf;
}

/* tenths of a second -> minutes with one decimal, -1 -> null */
static const char *ha_minutes_or_null(char *buf, size_t size, int ds)
{
    if (ds < 0)
    {
        return "null";
    }
    snprintf(buf, size, "%d.%d", ds / 600, (ds % 600) / 60);
    return buf;
}

/* JSON string content: quotes and backslashes escaped, control characters dropped */
static void ha_json_escape(char *out, size_t len, const char *s)
{
    size_t o = 0;
    for (; s && *s && o + 3 < len; s++)
    {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20)
        {
            continue;
        }
        if (c == '"' || c == '\\')
        {
            out[o++] = '\\';
        }
        out[o++] = c;
    }
    out[o] = 0;
}

int ha_state_json(const ha_state_t *st, char *buf, size_t size)
{
    char prog[12], chprog[12], pos[16], dur[16], dl[12];
    char name[200];
    ha_json_escape(name, sizeof(name), st->tonie_name);
    char tonie[20] = "";
    if (st->uid)
    {
        snprintf(tonie, sizeof(tonie), "%016" PRIX64, st->uid);
    }
    char audio[12] = "";
    if (st->uid && st->audio_id)
    {
        snprintf(audio, sizeof(audio), "%08" PRIX32, st->audio_id);
    }

    int n = snprintf(buf, size,
                     "{\"status\":\"%s\",\"tonie\":\"%s\",\"audio_id\":\"%s\",\"tonie_name\":\"%s\",\"chapter\":%d,\"chapters\":%d,\"volume\":%u,"
                     "\"battery_mv\":%u,\"battery\":%d,\"battery_state\":\"%s\",\"charging\":%s,"
                     "\"headphones\":%s,\"rssi\":%d,\"speaker_eq\":\"%s\",\"led\":%d,\"slap\":%d,\"tilt\":%d,\"slap_reverse\":%s,"
                     "\"progress\":%s,\"chapter_progress\":%s,\"position\":%s,\"duration\":%s,\"download\":%s,"
                     "\"sleep_timer\":%d,\"charge_led\":%s,\"battery_test\":%s}",
                     st->playing ? "playing" : "idle", tonie, audio, name, st->chapter, st->chapters, st->volume,
                     st->battery_mv, st->battery_percent, st->battery_state ? st->battery_state : "unknown",
                     st->charging ? "true" : "false", st->headphones ? "true" : "false", st->rssi,
                     ha_speaker_eq_label(st->speaker_eq), st->led, st->slap, st->tilt, st->slap_reverse ? "true" : "false",
                     ha_int_or_null(prog, sizeof(prog), st->progress), ha_int_or_null(chprog, sizeof(chprog), st->chapter_progress),
                     ha_minutes_or_null(pos, sizeof(pos), st->position_ds), ha_minutes_or_null(dur, sizeof(dur), st->duration_ds),
                     ha_int_or_null(dl, sizeof(dl), st->download), st->sleep_timer, st->charge_led ? "true" : "false",
                     st->battery_test ? "true" : "false");
    return (n < 0 || (size_t)n >= size) ? -1 : n;
}

ha_cmd_t ha_parse_command(const ha_ctx_t *ctx, const char *topic, int topic_len, const char *data, int data_len, int *value)
{
    size_t base_len = strlen(ctx->base_topic);
    static const char cmd[] = "/cmd/";

    if (topic_len <= (int)(base_len + sizeof(cmd) - 1) || strncmp(topic, ctx->base_topic, base_len) ||
        strncmp(topic + base_len, cmd, sizeof(cmd) - 1))
    {
        return HA_CMD_NONE;
    }
    const char *name = topic + base_len + sizeof(cmd) - 1;
    int name_len = topic_len - (int)(name - topic);

#define IS(s) (name_len == (int)strlen(s) && !strncmp(name, s, name_len))
    if (IS("volume") || IS("led") || IS("slap") || IS("tilt") || IS("sleep_timer"))
    {
        char num[12];
        if (data_len <= 0 || data_len >= (int)sizeof(num))
        {
            return HA_CMD_NONE;
        }
        memcpy(num, data, data_len);
        num[data_len] = 0;
        char *end;
        /* Home Assistant may send "50.0" */
        double v = strtod(num, &end);
        /* also "nan", "inf", "1e99": converting those to int is undefined (found by fuzzing) */
        if (end == num || !(v >= -1000000.0 && v <= 1000000.0))
        {
            return HA_CMD_NONE;
        }
        /* round half away from zero, (int)(v + 0.5) would turn -1 into 0 */
        *value = (int)(v + (v >= 0 ? 0.5 : -0.5));
        if (IS("led"))
        {
            return (*value >= 0 && *value <= 3) ? HA_CMD_LED : HA_CMD_NONE;
        }
        if (IS("sleep_timer"))
        {
            return (*value >= 0 && *value <= 240) ? HA_CMD_SLEEP_TIMER : HA_CMD_NONE;
        }
        if (IS("slap") || IS("tilt"))
        {
            return (*value >= 0 && *value <= 5) ? (IS("slap") ? HA_CMD_SLAP : HA_CMD_TILT) : HA_CMD_NONE;
        }
        return HA_CMD_VOLUME;
    }
    if (IS("stop"))
    {
        return HA_CMD_STOP;
    }
    if (IS("next"))
    {
        return HA_CMD_NEXT;
    }
    if (IS("prev"))
    {
        return HA_CMD_PREV;
    }
    if (IS("poweroff"))
    {
        return HA_CMD_POWEROFF;
    }
    if (IS("original"))
    {
        return HA_CMD_BOOT_ORIGINAL;
    }
    if (IS("setup"))
    {
        return HA_CMD_SETUP;
    }
    if (IS("charge_led") || IS("battery_test"))
    {
        ha_cmd_t c = IS("charge_led") ? HA_CMD_CHARGE_LED : HA_CMD_BATTERY_TEST;
        if (data_len == 2 && !strncmp(data, "ON", 2))
        {
            *value = 1;
            return c;
        }
        if (data_len == 3 && !strncmp(data, "OFF", 3))
        {
            *value = 0;
            return c;
        }
        return HA_CMD_NONE;
    }
    if (IS("slap_reverse"))
    {
        if (data_len == 2 && !strncmp(data, "ON", 2))
        {
            *value = 1;
            return HA_CMD_SLAP_REVERSE;
        }
        if (data_len == 3 && !strncmp(data, "OFF", 3))
        {
            *value = 0;
            return HA_CMD_SLAP_REVERSE;
        }
        return HA_CMD_NONE;
    }
    if (IS("speaker_eq"))
    {
        /* both languages, a select may still show the other one after a switch */
        for (int i = 0; i < 2 * HA_SPEAKER_EQ_COUNT; i++)
        {
            const char *l = i < HA_SPEAKER_EQ_COUNT ? speaker_eq_labels_en[i] : speaker_eq_labels_de[i - HA_SPEAKER_EQ_COUNT];
            if (data_len == (int)strlen(l) && !strncmp(data, l, data_len))
            {
                *value = i % HA_SPEAKER_EQ_COUNT;
                return HA_CMD_SPEAKER_EQ;
            }
        }
        return HA_CMD_NONE;
    }
#undef IS
    return HA_CMD_NONE;
}

/* a curve learned on this box (discharge_rec.c), NULL = the base curve */
static const dis_curve_t *learned_curve;

void ha_battery_set_curve(const dis_curve_t *c)
{
    learned_curve = c;
}

/* percent from the rest voltage: the learned curve once it learned
   something, otherwise the base curve built into the firmware
   (discharge_model.c, default_mv) */
int ha_battery_percent(unsigned mv, unsigned critical_mv)
{
    static dis_curve_t base;
    if (!base.mv[DIS_POINTS - 1])
    {
        dis_curve_default(&base);
    }
    if (mv == 0)
    {
        return -1;
    }
    if (mv <= critical_mv)
    {
        return 0;
    }
    const dis_curve_t *c = learned_curve && (learned_curve->learned || learned_curve->partial) ? learned_curve : &base;
    return dis_percent(c, mv - critical_mv);
}

int ha_diag_json(const ha_diag_t *d, char *buf, size_t size)
{
    char boot[40] = "null";
    if (d->boot_iso && d->boot_iso[0])
    {
        snprintf(boot, sizeof(boot), "\"%s\"", d->boot_iso);
    }
    char last[160] = "\"last_h\":null";
    if (d->last_critical >= 0)
    {
        snprintf(last, sizeof(last), "\"last_h\":%d.%d,\"last_playing_h\":%d.%d,\"last_idle_h\":%d.%d,\"last_asleep_h\":%d.%d,\"last_to\":\"%s\"",
                 d->last_h10 / 10, d->last_h10 % 10, d->last_play_h10 / 10, d->last_play_h10 % 10, d->last_idle_h10 / 10,
                 d->last_idle_h10 % 10, d->last_sleep_h10 / 10, d->last_sleep_h10 % 10, d->last_critical ? "critical" : "charger");
    }
    int n = snprintf(buf, size,
                     "{\"free_kb\":%d,\"min_free_kb\":%d,\"boot\":%s,\"reset\":\"%s\",\"slot\":\"%s\",\"update\":\"%s\","
                     "\"bat\":{\"learned\":%d,\"partial\":%d,\"mv\":[%s],%s}}",
                     d->free_kb, d->min_free_kb, boot, d->reset ? d->reset : "", d->slot ? d->slot : "",
                     d->update ? d->update : "", d->bat_learned, d->bat_partial, d->bat_mv ? d->bat_mv : "", last);
    return (n < 0 || (size_t)n >= size) ? -1 : n;
}
