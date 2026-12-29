/* Ray-primitive intersection and closest-hit queries (spec m2.1
 * "Intersection", "Traversal"). */
#ifndef RB_HIT_H
#define RB_HIT_H

#include "rb_bvh.h"
#include "rb_common.h"
#include "rb_scene.h"

/* Intersection-ready primitive. Sphere: a[0..2] center, a[3] radius.
 * Triangle: a[0..2] v0, a[3..5] e1 = v1 - v0, a[6..8] e2 = v2 - v0. */
typedef struct {
    double a[9];
    int32_t kind;
    int32_t id;
} GeomPrim;

typedef struct {
    uint64_t nodes, boxes, prims;
} TraceCounters;

typedef struct {
    uint32_t node;
    double tn;
} TraceStackEnt;

/* Read-only acceleration data shared by all rays. */
typedef struct {
    const BvhNode *nodes;
    size_t nnodes;
    GeomPrim *leaf_geom; /* primitives in BVH leaf order (bvh->order) */
    GeomPrim *id_geom;   /* primitives in ID order, for the linear scan */
    size_t nprims;
    size_t stack_cap; /* traversal stack entries a ray can need */
} Tracer;

/* bvh may be NULL (brute mode only). Returns 0, or -1 when out of memory. */
int tracer_init(Tracer *tr, const Scene *sc, const Bvh *bvh);
void tracer_free(Tracer *tr);

/* Closest hit through the BVH with tlim = tmax (RB_TMAX, or the light
 * distance for shadow rays). o and d are 3 doubles; stack holds at least
 * tr->stack_cap entries (reused across rays). Returns the primitive ID or -1
 * and stores the distance (tmax on a miss). */
int64_t trace_bvh(const Tracer *tr, TraceStackEnt *stack, const double *o, const double *d,
                  double tmax, TraceCounters *ctr, double *t_out);

/* Barycentrics (u, v) of triangle pid, known to be hit by (o, d): the same
 * Moller-Trumbore arithmetic as the closest-hit test. */
void tri_uv(const Tracer *tr, int64_t pid, const double *o, const double *d, double *u_out,
            double *v_out);

/* Closest hit by testing every primitive in ID order. */
int64_t trace_brute(const Tracer *tr, const double *o, const double *d, TraceCounters *ctr,
                    double *t_out);

#endif
