#pragma once

/*
 * Home Assistant MQTT discovery and state payloads. Plain C without ESP-IDF
 * dependencies so it can be unit tested on a PC.
 *
 * Topics (BASE = mqtt_topic, default "teddybox/<mac>"):
 *   BASE/availability       "online" / "offline" (retained, LWT)
 *   BASE/state              JSON with all values (retained)
 *   BASE/cmd/volume         0..volume_max
 *   BASE/cmd/speaker_eq     one of the HA_SPEAKER_EQ_OPTIONS labels
 *   BASE/cmd/led            0..3
 *   BASE/cmd/sleep_timer    minutes 0..240 (0 = off)
 *   BASE/cmd/stop|next|prev|poweroff|original   any payload
 *   <prefix>/<component>/<device id>/<object>/config   discovery (retained)
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct
{
    const char *device_id;   /* "teddybox_aabbccddeeff" */
    const char *base_topic;  /* "teddybox/aabbccddeeff" */
    const char *prefix;      /* "homeassistant" */
    const char *sw_version;
    int volume_max;
    const char *config_url;  /* setup page in the home network ("http://<ip>/"), NULL or "" = none */
    bool battery_test;       /* debug build: battery test switch; otherwise its config is removed */
} ha_ctx_t;

typedef struct
{
    bool playing;
    uint64_t uid;            /* 0 = no tonie */
    uint32_t audio_id;       /* of the content playing, 0 = none */
    char tonie_name[96];     /* own name or teddyCloud's, "" if none */
    int chapter;             /* 1-based for display, 0 = none */
    int chapters;
    unsigned volume;
    unsigned battery_mv;     /* 0 = unknown */
    int battery_percent;     /* -1 = unknown */
    const char *battery_state;
    bool charging;
    bool headphones;
    int rssi;                /* 0 = unknown */
    int speaker_eq;          /* 0 off, 1 lowcut, 2 full (speaker_eq_t) */
    int led;                 /* 0..3 */
    int slap;                /* 0 off, 1..5 */
    int tilt;                /* 0 off, 1..5 */
    bool slap_reverse;
    /* progress, -1 = unknown (sent as null) */
    int progress;            /* % of the tonie */
    int chapter_progress;    /* % of the chapter */
    int position_ds;         /* played, 1/10 s */
    int duration_ds;         /* total, 1/10 s */
    int download;            /* % of a running download */
    int sleep_timer;         /* minutes left, 0 = off */
    bool charge_led;         /* charging light while switched off */
    bool battery_test;       /* battery test mode (start when the station loses power) */
} ha_state_t;

typedef enum
{
    HA_CMD_NONE = 0,
    HA_CMD_VOLUME,
    HA_CMD_STOP,
    HA_CMD_NEXT,
    HA_CMD_PREV,
    HA_CMD_POWEROFF,
    HA_CMD_SPEAKER_EQ,
    HA_CMD_LED,
    HA_CMD_SLAP,
    HA_CMD_TILT,
    HA_CMD_SLAP_REVERSE,
    HA_CMD_CHARGE_LED,
    HA_CMD_BATTERY_TEST,
    HA_CMD_SLEEP_TIMER,
    HA_CMD_BOOT_ORIGINAL,
    HA_CMD_SETUP,
} ha_cmd_t;

/* select labels, index = speaker_eq_t */
#define HA_SPEAKER_EQ_COUNT 3
const char *ha_speaker_eq_label(int mode);
/* language of entity names, select options and template texts: false English (default), true German;
   commands are understood in both */
void ha_set_german(bool de);

/* number of discovery messages */
int ha_discovery_count(void);

/* builds discovery message idx; returns payload length or -1 on error/overflow */
int ha_discovery(const ha_ctx_t *ctx, int idx, char *topic, size_t topic_size, char *payload, size_t payload_size);

/* state JSON for BASE/state; returns length or -1 */
int ha_state_json(const ha_state_t *st, char *buf, size_t size);

/* diagnostics, published to <base>/diag about once a minute */
typedef struct
{
    int free_kb;          /* internal heap now */
    int min_free_kb;      /* lowest since start */
    const char *boot_iso; /* start time, ISO 8601 with offset; NULL/"" if the clock is not set yet */
    const char *reset;    /* reason of the last start, e.g. "power on", "task watchdog" */
    const char *slot;     /* running app partition, e.g. "ota_0" */
    const char *update;   /* last nightly update, "" = none yet */
    /* learned battery curve: discharges learned from, mV at 0..100 % ("3600,3642,..."),
       the last discharge (tenths of hours, last_critical -1 = none since power-on) */
    int bat_learned, bat_partial;
    const char *bat_mv;
    int last_h10, last_play_h10, last_idle_h10, last_sleep_h10, last_critical;
} ha_diag_t;
int ha_diag_json(const ha_diag_t *d, char *buf, size_t size);

/* maps a received topic (full) and payload to a command; *value gets the volume or EQ mode */
ha_cmd_t ha_parse_command(const ha_ctx_t *ctx, const char *topic, int topic_len, const char *data, int data_len, int *value);

/* rough charge estimate for the 3 cell NiMH pack, linear between critical and full */
int ha_battery_percent(unsigned mv, unsigned critical_mv);
/* use a learned discharge curve (discharge_model.h) once it learned something */
#include "discharge_model.h"
void ha_battery_set_curve(const dis_curve_t *c);
