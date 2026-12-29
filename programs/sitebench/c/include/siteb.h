/* Public API of the siteb library. */
#ifndef SITEB_H
#define SITEB_H

#include "sb_diag.h"
#include "sb_stats.h"

typedef enum { SB_MODE_FULL, SB_MODE_INCREMENTAL } sb_mode;

typedef struct {
    const char *src;
    const char *out;
    const char *cache;
    const char *stats_path; /* NULL when not requested */
    sb_mode mode;
} sb_options;

/* Run one build. 0 on success; -1 with `diag` set on an input or OS error.
 * Every input check runs before the first write to OUT. */
int sb_build(const sb_options *opts, sb_stats *stats, sb_diag *diag);

#endif
