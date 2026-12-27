#pragma once
#include <stdatomic.h>
#include <stdbool.h>
/* the local MQTT server of Home Assistant, see broker.c */
enum { B_OK, B_REFUSE, B_GONE, B_SILENT, B_DROP, B_GARBAGE, B_STUCK, B_DENY, B_MODES };
extern const char *const broker_name[];
extern atomic_int broker_mode;
extern atomic_bool broker_online;      /* the box says that it is on */
extern atomic_int broker_volume;       /* in its last state message, -1 none */
extern atomic_int broker_discoveries, broker_states, broker_connects;
extern atomic_bool broker_retained;    /* a stored command is still there */
void broker_command(const char *cmd, const char *payload);
void broker_retain(const char *cmd);
/* only with a real mosquitto (broker_real.c) */
void broker_setup(void);   /* before the first start of the box */
void broker_start(void);   /* in every one */
void broker_restart(void);
void broker_send(const char *cmd, const char *payload, bool retain);
void broker_end(void);
