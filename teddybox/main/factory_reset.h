#pragma once
/*
 * Factory reset from the setup page (tab System, #191), for passing a box
 * on. TeddyBox stays installed; what is reset and what is never touched is
 * listed in factory_reset.c and in the README.
 *
 * The setup page only notes the request in NVS and restarts. The work is
 * done early in the next start, before anything else opens a file on the SD
 * card. So a reset interrupted by a power failure simply starts again: every
 * step can be repeated.
 */
#include <stdbool.h>
#include "esp_err.h"

/* asks for the reset at the next start; sd: also empty the SD card */
esp_err_t factory_reset_request(bool sd);
/* a reset was asked for and is not done yet */
bool factory_reset_pending(void);
/* does it, with the SD card and the assets partition mounted. true: done or
   given up as far as it went, clear the RTC memory and restart; false: this
   was tried too often, start normally (the setup mode shows it) */
bool factory_reset_run(void);
/* the last reset could not be completed; sd: it was to empty the card */
bool factory_reset_incomplete(bool *sd);
/* the box was set up again, no longer worth a message */
void factory_reset_dismiss(void);
