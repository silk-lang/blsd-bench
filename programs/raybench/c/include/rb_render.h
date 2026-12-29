/* Image rendering into an RGB8 buffer (spec m3.1 "Sampling", "Parallel
 * rendering"): 16x16 tiles handed out by a shared atomic counter to a pool
 * of --workers threads. */
#ifndef RB_RENDER_H
#define RB_RENDER_H

#include "rb_common.h"
#include "rb_hit.h"
#include "rb_scene.h"

#define RB_TILE 16
#define RB_MAX_WORKERS 64

typedef struct {
    int spp, depth, workers;
    uint64_t seed;
} RenderOptions;

typedef struct {
    uint64_t primary, shadow, secondary;
    TraceCounters ctr;
    int workers;
    uint64_t tiles[RB_MAX_WORKERS]; /* tiles rendered by each worker */
} RenderStats;

/* Fills `rgb` (width*height*3 bytes, rows top to bottom) and the summed
 * counters. Returns 0, or -1 when out of memory. */
int render_image(const Scene *sc, const Tracer *tr, const RenderOptions *opt, unsigned char *rgb,
                 RenderStats *st);

#endif
