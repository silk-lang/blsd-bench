#include "rb_common.h"

#include <stdlib.h>
#include <string.h>

#include "rb_bvh.h"

/* Largest primitive count of a leaf (spec m2.1 "BVH"). */
static const size_t LEAF_MAX = 4;

static double fmin2(double a, double b)
{
    return a < b ? a : b;
}

static double fmax2(double a, double b)
{
    return a > b ? a : b;
}

/* Triangle bounds use the spec's min/max (spec m2.2): the second argument
 * wins on equal values, which decides the sign of a zero bound. */

void prim_bounds(const Prim *p, double lo[3], double hi[3])
{
    if (p->kind == RB_PRIM_SPHERE) {
        double r = p->radius;
        lo[0] = p->p[0].x - r;
        lo[1] = p->p[0].y - r;
        lo[2] = p->p[0].z - r;
        hi[0] = p->p[0].x + r;
        hi[1] = p->p[0].y + r;
        hi[2] = p->p[0].z + r;
    } else {
        const Vec3 *v = p->p;
        lo[0] = fmin2(fmin2(v[0].x, v[1].x), v[2].x);
        lo[1] = fmin2(fmin2(v[0].y, v[1].y), v[2].y);
        lo[2] = fmin2(fmin2(v[0].z, v[1].z), v[2].z);
        hi[0] = fmax2(fmax2(v[0].x, v[1].x), v[2].x);
        hi[1] = fmax2(fmax2(v[0].y, v[1].y), v[2].y);
        hi[2] = fmax2(fmax2(v[0].z, v[1].z), v[2].z);
    }
}

/* Sort key: (center[axis], primitive ID); IDs are unique, so the order is
 * total and any correct sort gives the stable-sort result. */
typedef struct {
    double key;
    uint32_t id;
} Key;

static int key_less(const Key *a, const Key *b)
{
    if (a->key < b->key)
        return 1;
    if (a->key > b->key)
        return 0;
    return a->id < b->id;
}

/* Merge sort of k[0..n) using tmp[0..n). */
static void sort_keys(Key *k, Key *tmp, size_t n)
{
    size_t mid, i, j, o;
    if (n <= 16) {
        for (i = 1; i < n; i++) {
            Key x = k[i];
            j = i;
            while (j > 0 && key_less(&x, &k[j - 1])) {
                k[j] = k[j - 1];
                j--;
            }
            k[j] = x;
        }
        return;
    }
    mid = n / 2u;
    sort_keys(k, tmp, mid);
    sort_keys(k + mid, tmp, n - mid);
    if (!key_less(&k[mid], &k[mid - 1]))
        return; /* already in order */
    memcpy(tmp, k, mid * sizeof *k);
    i = 0;
    j = mid;
    o = 0;
    while (i < mid && j < n) {
        if (key_less(&k[j], &tmp[i]))
            k[o++] = k[j++];
        else
            k[o++] = tmp[i++];
    }
    while (i < mid)
        k[o++] = tmp[i++];
}

typedef struct {
    size_t s, e;
    long parent; /* node whose right child this range is, or -1 */
    unsigned depth;
} BuildItem;

int bvh_build(const Scene *sc, Bvh *b)
{
    size_t n = sc->nprims, k;
    double *bnd = NULL, *cent = NULL;
    Key *keys = NULL, *tmp = NULL;
    BuildItem stack[128];
    int sp = 0;

    memset(b, 0, sizeof *b);
    b->nprims = n;
    if (n == 0)
        return 0;
    bnd = (double *)malloc(n * 6u * sizeof *bnd);
    cent = (double *)malloc(n * 3u * sizeof *cent);
    keys = (Key *)malloc(n * sizeof *keys);
    tmp = (Key *)malloc((n / 2u + 1u) * sizeof *tmp);
    b->order = (uint32_t *)malloc(n * sizeof *b->order);
    b->nodes = (BvhNode *)malloc((2u * n) * sizeof *b->nodes);
    if (!bnd || !cent || !keys || !tmp || !b->order || !b->nodes) {
        free(bnd);
        free(cent);
        free(keys);
        free(tmp);
        bvh_free(b);
        return -1;
    }
    for (k = 0; k < n; k++) {
        double *lo = bnd + 6u * k, *hi = lo + 3;
        int a;
        prim_bounds(&sc->prims[k], lo, hi);
        for (a = 0; a < 3; a++)
            cent[3u * k + (size_t)a] = (lo[a] + hi[a]) * 0.5;
        b->order[k] = (uint32_t)k;
    }

    stack[sp].s = 0;
    stack[sp].e = n;
    stack[sp].parent = -1;
    stack[sp].depth = 0;
    sp++;
    while (sp > 0) {
        BuildItem it = stack[--sp];
        size_t idx = b->nnodes++, cnt = it.e - it.s, mid;
        BvhNode *nd = &b->nodes[idx];
        uint32_t *ids = b->order;
        double clo[3], chi[3], ext[3];
        int a, axis;
        const double *pb;

        if (it.parent >= 0)
            b->nodes[it.parent].a = (uint32_t)idx;
        if (it.depth > b->depth)
            b->depth = it.depth;
        pb = bnd + 6u * ids[it.s];
        for (a = 0; a < 3; a++) {
            nd->lo[a] = pb[a];
            nd->hi[a] = pb[3 + a];
        }
        for (k = it.s + 1u; k < it.e; k++) {
            pb = bnd + 6u * ids[k];
            for (a = 0; a < 3; a++) {
                nd->lo[a] = fmin2(nd->lo[a], pb[a]);
                nd->hi[a] = fmax2(nd->hi[a], pb[3 + a]);
            }
        }
        if (cnt <= LEAF_MAX) {
            nd->a = (uint32_t)it.s;
            nd->count = (uint32_t)cnt;
            b->leaves++;
            continue;
        }
        pb = cent + 3u * ids[it.s];
        for (a = 0; a < 3; a++)
            clo[a] = chi[a] = pb[a];
        for (k = it.s + 1u; k < it.e; k++) {
            pb = cent + 3u * ids[k];
            for (a = 0; a < 3; a++) {
                clo[a] = fmin2(clo[a], pb[a]);
                chi[a] = fmax2(chi[a], pb[a]);
            }
        }
        for (a = 0; a < 3; a++)
            ext[a] = chi[a] - clo[a];
        axis = 0;
        if (ext[1] > ext[axis])
            axis = 1;
        if (ext[2] > ext[axis])
            axis = 2;
        for (k = 0; k < cnt; k++) {
            uint32_t id = ids[it.s + k];
            keys[k].key = cent[3u * id + (size_t)axis];
            keys[k].id = id;
        }
        sort_keys(keys, tmp, cnt);
        for (k = 0; k < cnt; k++)
            ids[it.s + k] = keys[k].id;
        mid = it.s + cnt / 2u;
        nd->a = 0;
        nd->count = 0;
        /* Push the right range first so the left one is numbered next. */
        stack[sp].s = mid;
        stack[sp].e = it.e;
        stack[sp].parent = (long)idx;
        stack[sp].depth = it.depth + 1u;
        sp++;
        stack[sp].s = it.s;
        stack[sp].e = mid;
        stack[sp].parent = -1;
        stack[sp].depth = it.depth + 1u;
        sp++;
    }
    free(bnd);
    free(cent);
    free(keys);
    free(tmp);
    return 0;
}

void bvh_free(Bvh *b)
{
    free(b->nodes);
    free(b->order);
    b->nodes = NULL;
    b->order = NULL;
    b->nnodes = 0;
}

#define FNV_OFFSET 0xcbf29ce484222325ull
#define FNV_PRIME 0x100000001b3ull

static uint64_t fnv_byte(uint64_t h, unsigned char c)
{
    h ^= (uint64_t)c;
    return h * FNV_PRIME;
}

static uint64_t fnv_u32(uint64_t h, uint32_t v)
{
    int i;
    for (i = 0; i < 4; i++)
        h = fnv_byte(h, (unsigned char)((v >> (8 * i)) & 0xffu));
    return h;
}

static uint64_t fnv_f64(uint64_t h, double d)
{
    uint64_t v;
    int i;
    memcpy(&v, &d, sizeof v);
    for (i = 0; i < 8; i++)
        h = fnv_byte(h, (unsigned char)((v >> (8 * i)) & 0xffu));
    return h;
}

uint64_t bvh_digest(const Bvh *b)
{
    uint64_t h = FNV_OFFSET;
    size_t i;
    uint32_t k;
    int a;
    for (i = 0; i < b->nnodes; i++) {
        const BvhNode *nd = &b->nodes[i];
        if (nd->count == 0) {
            h = fnv_byte(h, 0);
            h = fnv_u32(h, nd->a);
        } else {
            h = fnv_byte(h, 1);
            h = fnv_u32(h, nd->count);
            for (k = 0; k < nd->count; k++)
                h = fnv_u32(h, b->order[nd->a + k]);
        }
        for (a = 0; a < 3; a++)
            h = fnv_f64(h, nd->lo[a]);
        for (a = 0; a < 3; a++)
            h = fnv_f64(h, nd->hi[a]);
    }
    return h;
}
