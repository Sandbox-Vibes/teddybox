#pragma once
#include "board.h"


#define ACCEL_SEEK_BLOCKS 10 /* blocks to seek when tilted, 40 KB as the original */
#define ACCEL_SEEK_REPEAT 20 /* number of ACCEL_LOOP_MS until to seek again, 1 s as the original */
#define ACCEL_WIND_TOLERANCE 4 /* winding survives this many ACCEL_LOOP_MS out of the tilt */
#define ACCEL_WIND_MIN_HEIGHT 0.25f /* cosine: up to about 75 degrees from upright */
#define ACCEL_WIND_STILL 0.4f /* degrees: a box that stays within them for */
#define ACCEL_WIND_STILL_STEPS 20 /* so many steps (20 s) was put down */

#define ACCEL_DATA_RATE 20 /* 20 samples/s -> 50 ms */
#define ACCEL_LOOP_MS 50 /* loop cycle time in ms */

#define ACCEL_STABLE_DELAY 5 /* number of ACCEL_LOOP_MS until angle is considered stable */
#define ACCEL_GESTURE_SAMPLES 30 /* a tilt gesture: tilted within this many ACCEL_LOOP_MS after upright (1.5 s) */

/* angle definitions for stable, tilted and flipped */
#define ACCEL_ANGLE_STABLE 0
/* sensitivity levels for slap and tilt: 0 off, 1..5 */
#define ACCEL_LEVELS 6
/* after a slap, ignore further ones (the box swings back) */
#define ACCEL_SLAP_PAUSE_MS 700
#define ACCEL_ANGLE_FLIP 180

void accel_init(audio_board_handle_t board);
/* I/O task: wait up to ms for a slap (and act on it), then take a tilt sample */
void accel_wait(int ms);
void accel_sample(void);
/* box upside down (ears down): roll within 45 degrees of 180, pitch within 45 */
#define ACCEL_UPSIDE_DOWN_LIMIT 45
bool accel_upside_down(void);
/* the sensor delivered a sample within the last second */
bool accel_working(void);
