#pragma once
/*
 * Releases the box at the manufacturer (POST /v1/cloud-reset), so that it can
 * be added to another account (#172, #221). Only on request of the setup
 * page, a tick in its factory reset; never by itself, never repeated by itself.
 *
 * The production firmware of the original sends this request after a factory
 * reset. It goes to the manufacturer cloud only: teddyCloud answers it
 * itself with 200 when it does not forward it, which would look like a
 * success. Not tried against the real cloud by us.
 */
#include <stdbool.h>

typedef enum
{
    CR_IDLE,
    CR_RUNNING,
    CR_OK,
    CR_NO_CA,     /* only teddyCloud's CA on the box: the manufacturer cloud cannot be checked */
    CR_NO_CERT,   /* box certificate or key missing */
    CR_NO_CONN,   /* nothing was sent */
    CR_NO_ANSWER, /* sent, but no answer: it may have worked */
    CR_REFUSED,   /* answered with another HTTP status than 200 */
} cloud_reset_state_t;

/* setup mode, in the home network; false: out of memory. Does nothing while
   an earlier one still runs. */
bool cloud_reset_start(void);
/* http: the status of the answer, 0 without one */
cloud_reset_state_t cloud_reset_get(int *http);
const char *cloud_reset_state_name(cloud_reset_state_t st);
