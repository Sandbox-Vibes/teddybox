#pragma once
/*
 * What playback.c needs from the audio pipeline. Two implementations:
 *   pb_pipe_adf.c  ESP-ADF (to compare, sdkconfig.adf-pipeline)
 *   pb_pipe_own.c  our own (default, CONFIG_TEDDYBOX_OWN_PIPELINE, #115)
 * All calls except pb_pipe_ready/level come from the playback task.
 */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_peripherals.h"

/* results of the read callback besides a number of bytes > 0 */
#define PB_PIPE_READ_DONE (-2)
#define PB_PIPE_READ_AGAIN (-4)
typedef int (*pb_pipe_read_t)(void *ctx, char *buffer, int len);

typedef enum
{
    PB_PIPE_EV_FORMAT, /* the decoder knows the format, its buffers are allocated */
    PB_PIPE_EV_PAUSED,
    PB_PIPE_EV_RUNNING,
    PB_PIPE_EV_STOPPED,
    PB_PIPE_EV_FINISHED,
    PB_PIPE_EV_ERROR, /* could not open or process */
    PB_PIPE_EV_OTHER
} pb_pipe_event_type_t;

typedef struct
{
    pb_pipe_event_type_t type;
    bool output; /* from the output, else from the decoder */
    int code;    /* ESP-ADF status, for the log */
} pb_pipe_event_t;

typedef struct
{
    int fill;         /* PCM bytes waiting for the output */
    int64_t byte_pos; /* PCM bytes given to the output */
    int sample_rate, channels, bits;
} pb_pipe_level_t;

esp_err_t pb_pipe_init(esp_periph_set_handle_t set, pb_pipe_read_t read, void *ctx);
/* the reader must be ready; an error means that a task could not be created */
esp_err_t pb_pipe_run(void);
/* waits until the reader is no longer used, drops all pending events */
void pb_pipe_stop(void);
/* the reader is in use although no event told so yet (second start in quick
   succession): stop before opening another file */
bool pb_pipe_busy(void);
/* after a failed pb_pipe_run() */
void pb_pipe_reset_failed(void);
/* after the output has finished */
void pb_pipe_reset_finished(void);
void pb_pipe_discard_events(void);
bool pb_pipe_get_event(pb_pipe_event_t *ev);
/* on PB_PIPE_EV_FORMAT: sets the output to the format of the decoder */
void pb_pipe_apply_format(void);
/* bytes to keep free while idle for the task of the next start, 0: none */
int pb_pipe_task_reserve(void);

/* from any task, also from an esp_timer callback */
bool pb_pipe_ready(void);
bool pb_pipe_level(pb_pipe_level_t *level);
