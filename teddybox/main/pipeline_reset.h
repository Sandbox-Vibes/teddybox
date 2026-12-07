#pragma once
#include "audio_pipeline.h"

/* After a failed audio_pipeline_run() (a task could not be created, e.g. no
   free block large enough) ESP-ADF leaves the pipeline in the error state:
   stop and wait_for_stop refuse that state, and a second run only logs
   "already started" and returns ESP_OK without creating the tasks. Nothing
   played until a restart. This terminates what was created and sets the
   pipeline and its elements back to init, so the next run creates the tasks
   again. Test: tests/qemu/qemu_startfail_test.c */
void pipeline_reset_after_fail(audio_pipeline_handle_t pipeline);
