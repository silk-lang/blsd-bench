#include "rb_common.h"

#include <math.h>
#include <stdlib.h>

#include "rb_hit.h"
#include "rb_vec.h"

static void geom_fill(GeomPrim *g, const Prim *p, uint32_t id)
{
    g->kind = p->kind;
    g->id = (int32_t)id;
    if (p->kind == RB_PRIM_SPHERE) {
        g->a[0] = p->p[0].x;
        g->a[1] = p->p[0].y;
        g->a[2] = p->p[0].z;
        g->a[3] = p->radius;
        g->a[4] = g->a[5] = g->a[6] = g->a[7] = g->a[8] = 0.0;
    } else {
        const Vec3 *v = p->p;
        g->a[0] = v[0].x;
        g->a[1] = v[0].y;
        g->a[2] = v[0].z;
        g->a[3] = v[1].x - v[0].x;
        g->a[4] = v[1].y - v[0].y;
        g->a[5] = v[1].z - v[0].z;
        g->a[6] = v[2].x - v[0].x;
        g->a[7] = v[2].y - v[0].y;
        g->a[8] = v[2].z - v[0].z;
    }
}

int tracer_init(Tracer *tr, const Scene *sc, const Bvh *bvh)
{
    size_t n = sc->nprims, k;
    tr->nodes = NULL;
    tr->nnodes = 0;
    tr->leaf_geom = NULL;
    tr->nprims = n;
    tr->stack_cap = 1;
    tr->id_geom = (GeomPrim *)malloc((n ? n : 1u) * sizeof *tr->id_geom);
    if (!tr->id_geom)
        return -1;
    for (k = 0; k < n; k++)
        geom_fill(&tr->id_geom[k], &sc->prims[k], (uint32_t)k);
    if (bvh) {
        tr->nodes = bvh->nodes;
        tr->nnodes = bvh->nnodes;
        /* The stack holds at most one pending sibling per level plus one. */
        tr->stack_cap = (size_t)bvh->depth + 2u;
        tr->leaf_geom = (GeomPrim *)malloc((n ? n : 1u) * sizeof *tr->leaf_geom);
        if (!tr->leaf_geom) {
            tracer_free(tr);
            return -1;
        }
        for (k = 0; k < n; k++)
            tr->leaf_geom[k] = tr->id_geom[bvh->order[k]];
    }
    return 0;
}

void tracer_free(Tracer *tr)
{
    free(tr->id_geom);
    free(tr->leaf_geom);
    tr->id_geom = NULL;
    tr->leaf_geom = NULL;
}

/* Sphere test, inclusive upper bound: tmin < t <= tlim. d is normalized. */
static inline int hit_sphere(const double *g, const double *o, const double *d, double tlim,
                             double *t_out)
{
    double ocx = o[0] - g[0], ocy = o[1] - g[1], ocz = o[2] - g[2];
    double b = (ocx * d[0] + ocy * d[1]) + ocz * d[2];
    double r = g[3];
    double cc = ((ocx * ocx + ocy * ocy) + ocz * ocz) - r * r;
    double disc = b * b - cc;
    double s, t;
    if (disc < 0.0)
        return 0;
    s = sqrt(disc);
    t = -b - s;
    if (t > RB_TMIN && t <= tlim) {
        *t_out = t;
        return 1;
    }
    t = -b + s;
    if (t > RB_TMIN && t <= tlim) {
        *t_out = t;
        return 1;
    }
    return 0;
}

/* Two-sided Moller-Trumbore, inclusive upper bound. */
static inline int hit_triangle(const double *g, const double *o, const double *d, double tlim,
                               double *t_out)
{
    const double *e1 = g + 3, *e2 = g + 6;
    double px = d[1] * e2[2] - d[2] * e2[1];
    double py = d[2] * e2[0] - d[0] * e2[2];
    double pz = d[0] * e2[1] - d[1] * e2[0];
    double det = (e1[0] * px + e1[1] * py) + e1[2] * pz;
    double inv, sx, sy, sz, u, v, qx, qy, qz, t;
    if (det == 0.0)
        return 0;
    inv = 1.0 / det;
    sx = o[0] - g[0];
    sy = o[1] - g[1];
    sz = o[2] - g[2];
    u = ((sx * px + sy * py) + sz * pz) * inv;
    if (u < 0.0 || u > 1.0)
        return 0;
    qx = sy * e1[2] - sz * e1[1];
    qy = sz * e1[0] - sx * e1[2];
    qz = sx * e1[1] - sy * e1[0];
    v = ((d[0] * qx + d[1] * qy) + d[2] * qz) * inv;
    if (v < 0.0 || u + v > 1.0)
        return 0;
    t = ((e2[0] * qx + e2[1] * qy) + e2[2] * qz) * inv;
    if (t > RB_TMIN && t <= tlim) {
        *t_out = t;
        return 1;
    }
    return 0;
}

static inline int hit_prim(const GeomPrim *g, const double *o, const double *d, double tlim,
                           double *t_out)
{
    if (g->kind == RB_PRIM_SPHERE)
        return hit_sphere(g->a, o, d, tlim, t_out);
    return hit_triangle(g->a, o, d, tlim, t_out);
}

/* Slab test with the ROBUST slack. Returns 1 and tnear on a hit. */
static inline int hit_box(const BvhNode *nd, const double *o, const double *d, const double *inv,
                          double tlim, double *tn_out)
{
    double tnear = RB_TMIN, tfar = tlim * RB_ROBUST;
    int a;
    for (a = 0; a < 3; a++) {
        double t1, t2;
        if (d[a] == 0.0) {
            if (o[a] < nd->lo[a] || o[a] > nd->hi[a])
                return 0;
            continue;
        }
        t1 = (nd->lo[a] - o[a]) * inv[a];
        t2 = (nd->hi[a] - o[a]) * inv[a];
        if (t1 > t2) {
            double x = t1;
            t1 = t2;
            t2 = x;
        }
        t2 = t2 * RB_ROBUST;
        if (t1 > tnear)
            tnear = t1;
        if (t2 < tfar)
            tfar = t2;
        if (tnear > tfar)
            return 0;
    }
    *tn_out = tnear;
    return 1;
}

int64_t trace_bvh(const Tracer *tr, TraceStackEnt *stack, const double *o, const double *d,
                  double tmax, TraceCounters *ctr, double *t_out)
{
    const BvhNode *nodes = tr->nodes;
    const GeomPrim *geom = tr->leaf_geom;
    double best_t = tmax, tn, inv[3];
    int64_t best_id = -1;
    uint64_t c_nodes = 0, c_boxes = 0, c_prims = 0;
    size_t sp = 0;
    int a;

    if (tr->nnodes == 0) {
        *t_out = best_t;
        return best_id;
    }
    for (a = 0; a < 3; a++)
        inv[a] = d[a] != 0.0 ? 1.0 / d[a] : 0.0;
    c_boxes++;
    if (hit_box(&nodes[0], o, d, inv, best_t, &tn)) {
        stack[0].node = 0;
        stack[0].tn = tn;
        sp = 1;
    }
    while (sp > 0) {
        const BvhNode *nd;
        uint32_t i;
        sp--;
        i = stack[sp].node;
        tn = stack[sp].tn;
        if (tn > best_t * RB_ROBUST)
            continue;
        c_nodes++;
        nd = &nodes[i];
        if (nd->count > 0) {
            const GeomPrim *g = geom + nd->a;
            uint32_t k;
            for (k = 0; k < nd->count; k++) {
                double t;
                c_prims++;
                if (hit_prim(&g[k], o, d, best_t, &t) && (t < best_t || g[k].id < best_id)) {
                    best_t = t;
                    best_id = g[k].id;
                }
            }
        } else {
            uint32_t li = i + 1u, ri = nd->a;
            double tl, trr;
            int hl, hr;
            c_boxes += 2;
            hl = hit_box(&nodes[li], o, d, inv, best_t, &tl);
            hr = hit_box(&nodes[ri], o, d, inv, best_t, &trr);
            if (hl && hr) {
                if (trr < tl) {
                    stack[sp].node = li;
                    stack[sp].tn = tl;
                    stack[sp + 1].node = ri;
                    stack[sp + 1].tn = trr;
                } else {
                    stack[sp].node = ri;
                    stack[sp].tn = trr;
                    stack[sp + 1].node = li;
                    stack[sp + 1].tn = tl;
                }
                sp += 2;
            } else if (hl) {
                stack[sp].node = li;
                stack[sp].tn = tl;
                sp++;
            } else if (hr) {
                stack[sp].node = ri;
                stack[sp].tn = trr;
                sp++;
            }
        }
    }
    ctr->nodes += c_nodes;
    ctr->boxes += c_boxes;
    ctr->prims += c_prims;
    *t_out = best_t;
    return best_id;
}

int64_t trace_brute(const Tracer *tr, const double *o, const double *d, TraceCounters *ctr,
                    double *t_out)
{
    const GeomPrim *g = tr->id_geom;
    double best_t = RB_TMAX;
    int64_t best_id = -1;
    size_t k, n = tr->nprims;
    for (k = 0; k < n; k++) {
        double t;
        if (hit_prim(&g[k], o, d, best_t, &t) && (t < best_t || (int64_t)k < best_id)) {
            best_t = t;
            best_id = (int64_t)k;
        }
    }
    ctr->prims += (uint64_t)n;
    *t_out = best_t;
    return best_id;
}

void tri_uv(const Tracer *tr, int64_t pid, const double *o, const double *d, double *u_out,
            double *v_out)
{
    const double *g = tr->id_geom[pid].a;
    const double *e1 = g + 3, *e2 = g + 6;
    double px = d[1] * e2[2] - d[2] * e2[1];
    double py = d[2] * e2[0] - d[0] * e2[2];
    double pz = d[0] * e2[1] - d[1] * e2[0];
    double det = (e1[0] * px + e1[1] * py) + e1[2] * pz;
    double inv = 1.0 / det;
    double sx = o[0] - g[0], sy = o[1] - g[1], sz = o[2] - g[2];
    double qx = sy * e1[2] - sz * e1[1];
    double qy = sz * e1[0] - sx * e1[2];
    double qz = sx * e1[1] - sy * e1[0];
    *u_out = ((sx * px + sy * py) + sz * pz) * inv;
    *v_out = ((d[0] * qx + d[1] * qy) + d[2] * qz) * inv;
}
