/* Shading: trace() with Lambert + ambient + hard shadows, mirror and glass
 * (spec m3.1 "trace(o, d, k)"). */
#ifndef RB_SHADE_H
#define RB_SHADE_H

#include "rb_common.h"
#include "rb_hit.h"
#include "rb_scene.h"

/* Per-worker state: the traversal stack and every counter of the stats
 * line. Nothing here is shared between workers. */
typedef struct {
    const Scene *sc;
    const Tracer *tr;
    TraceStackEnt *stack; /* tr->stack_cap entries */
    TraceCounters ctr;
    uint64_t primary, shadow, secondary;
} ShadeCtx;

/* Radiance along (o, d) with k bounces left; writes 3 doubles to out. */
void rb_trace(ShadeCtx *c, const double *o, const double *d, int k, double *out);

#endif
