/* Bounding volume hierarchy build and summary (spec m2.1 "BVH"). */
#ifndef RB_BVH_H
#define RB_BVH_H

#include "rb_common.h"
#include "rb_scene.h"

#define RB_ROBUST 1.000000001

/* Flat preorder node: the left child of an interior node is the next node. */
typedef struct {
    double lo[3], hi[3];
    uint32_t a;     /* interior: index of the right child; leaf: offset into order */
    uint32_t count; /* 0 for interior nodes, 1..LEAF_MAX for leaves */
} BvhNode;

typedef struct {
    BvhNode *nodes;
    size_t nnodes;
    uint32_t *order; /* final permutation of primitive IDs */
    size_t nprims;
    size_t leaves;
    unsigned depth; /* max node depth, root = 0 */
} Bvh;

/* Returns 0, or -1 when out of memory. */
int bvh_build(const Scene *sc, Bvh *b);
void bvh_free(Bvh *b);
uint64_t bvh_digest(const Bvh *b);
void prim_bounds(const Prim *p, double lo[3], double hi[3]);

#endif
