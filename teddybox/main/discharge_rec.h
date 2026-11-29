#pragma once
/* records discharges and learns the battery curve (discharge_model.h) */
#include <stdbool.h>
#include <stdint.h>

/* at start, after NVS: loads the learned curve and hands it to ha_battery_percent() */
void discharge_init(void);
/* from the main loop */
void discharge_tick(void);
/* the box shuts down because the battery is critical: a discharge from full ends here */
void discharge_critical(void);
/* for the setup page: complete and partial discharges learned from */
void discharge_learned(int *complete, int *partial);
/* the curve in use (learned, or the base one) and the base curve */
#include "discharge_model.h"
const dis_curve_t *discharge_curve(void);
/* new battery: forget the learned curve and a running discharge */
void discharge_reset(void);
