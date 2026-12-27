#pragma once
/* glibc's has no loops in which entries may be removed */
#include_next <sys/queue.h>
#define STAILQ_FOREACH_SAFE(v, head, field, next) \
    for ((v) = STAILQ_FIRST(head); (v) && ((next) = STAILQ_NEXT(v, field), 1); (v) = (next))
