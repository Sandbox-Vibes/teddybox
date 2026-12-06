#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mqtt_ha_payload.h"

/*
 * State, diagnostics and commands of the box for the remote controls:
 * Home Assistant (mqtt_ha.c) and teddyCloud (tc_remote.c).
 */

/* the tonie name is read from the SD card only when the tonie or the names
   change; every caller keeps its own cache (they run in different tasks) */
typedef struct
{
    uint64_t uid;
    uint32_t version;
    char name[96];
} box_name_cache_t;

void box_state_collect(ha_state_t *st, box_name_cache_t *names);
/* true if something changed the user would notice; rssi, voltage and
   progress alone are not counted */
bool box_state_differs(const ha_state_t *a, const ha_state_t *b);

typedef struct
{
    ha_diag_t d; /* points into the buffers below */
    char boot[32];
    char update[96];
    char reset[112];
    char bat_mv[80];
} box_diag_t;
void box_diag_collect(box_diag_t *b);

/* runs a command; who is logged ("MQTT", "teddyCloud") */
void box_cmd_exec(ha_cmd_t cmd, int value, const char *who);
