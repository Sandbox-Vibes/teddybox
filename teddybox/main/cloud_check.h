#pragma once
/* connection check for the setup page, see cloud_check.c */
#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    CC_CERTS,
    CC_CA,
    CC_NET,
    CC_DNS,
    CC_TLS,
    CC_TIME,
    CC_COUNT
} cloud_check_step_t;

typedef enum
{
    CC_PENDING,
    CC_RUNNING,
    CC_OK,
    CC_WARN,
    CC_FAIL,
    CC_SKIP
} cloud_check_state_t;

typedef struct
{
    cloud_check_state_t state;
    char code[16];   /* message code, the setup page has a text for each */
    char arg[2][72]; /* its values */
    char msg[240];   /* English text, for the log and as a fallback */
} cloud_check_item_t;

/* starts the check with this teddyCloud address (in its own task); true if it runs.
   away: the address for outside, the server name is sent as cloud.c does */
bool cloud_check_start(const char *host, uint16_t port, bool away);
/* copies the current results; returns true while the check still runs */
bool cloud_check_get(cloud_check_item_t out[CC_COUNT], const char **key_out[]);
