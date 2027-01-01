#pragma once
/*
 * Tells teddyCloud that the box is being reset (POST /v1/cloud-reset), as the
 * original does after its own factory reset. Only on request of the setup
 * page, a tick in its factory reset; never by itself, never repeated by itself.
 *
 * Only to teddyCloud, never to the manufacturer cloud. Whether teddyCloud
 * passes it on is a setting there, off as delivered; it answers 200 by itself
 * then, so CR_OK says nothing about the manufacturer.
 */
#include <stdbool.h>

typedef enum
{
    CR_IDLE,
    CR_RUNNING,
    CR_OK,        /* teddyCloud has it */
    CR_NO_HOST,   /* no teddyCloud set */
    CR_NO_CA,     /* no CA, or not teddyCloud's: nothing was sent */
    CR_NO_CERT,   /* box certificate or key missing */
    CR_NO_CONN,   /* nothing was sent */
    CR_NO_ANSWER, /* sent, but no answer: it may have worked */
    CR_REFUSED,   /* answered with another HTTP status than 200, also the manufacturer's that teddyCloud passes on */
} cloud_reset_state_t;

/* setup mode, in the home network; false: out of memory. Does nothing while
   an earlier one still runs. */
bool cloud_reset_start(void);
/* http: the status of the answer, 0 without one */
cloud_reset_state_t cloud_reset_get(int *http);
const char *cloud_reset_state_name(cloud_reset_state_t st);
