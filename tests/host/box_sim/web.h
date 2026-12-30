#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
/* teddyCloud next to its TLS API: the web interface with the library (remote
   control, names) and the server for the RTNL events, see web.c */
enum { WEB_OK, WEB_REFUSE, WEB_SILENT, WEB_DROP, WEB_LOGIN, WEB_404, WEB_500, WEB_CUT, WEB_RUBBISH, WEB_LOST, WEB_SLOW, WEB_MODES };
extern const char *const web_mode_name[];
#define WEB_CMDS 20
typedef struct
{
    /* the library, folder teddybox/<mac> */
    bool dir_top, dir;
    struct { int64_t id, ts; char json[96]; } cmd[WEB_CMDS];
    int cmds;
    int64_t last_id;
    bool cmd_file;
    char crash[9000];
    int crash_len;
    int statuses;     /* received */
    bool online;      /* in the last one */
    int volume;
    int64_t cmd_done; /* the box says */
    char name[96];    /* of the figure that plays, as sent */
    /* one kind of command: sent and carried out */
    int sent[24], ran[24];
    /* the box's NVS */
    int64_t nvs_done;
    bool nvs_set;
    int nvs_ms; /* so long to store it, 0 random */
    int refused;
} web_t;
extern web_t *web; /* outlives a start of the box */
extern atomic_int web_mode, web_mode_next; /* next: after the next status, -1 none */
/* like the plugin's page; ts_age: so many seconds old */
void web_command(const char *cmd, const char *key, const char *value, int ts_age);
void web_ran(int cmd);
/* what teddyCloud calls the figure, as the box has to show it */
void web_figure_name(int i, char *out, size_t n);
extern atomic_int web_names_asked;

/* RTNL */
extern atomic_int rtnl_frames, rtnl_connects, rtnl_volumes;
extern _Atomic uint32_t rtnl_last_audio;
extern _Atomic uint64_t rtnl_last_tag, rtnl_last_removed;
extern atomic_uint rtnl_types; /* bit: type of a log3 event came */
typedef struct { uint8_t buf[256]; size_t n; bool first; uint32_t sequence; } rtnl_conn_t;
void rtnl_server(rtnl_conn_t *c, const uint8_t *data, size_t len);
