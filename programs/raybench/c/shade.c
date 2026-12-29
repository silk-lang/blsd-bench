#include "rb_common.h"

#include <math.h>

#include "rb_shade.h"
#include "rb_texture.h"

#define RB_OFFSET 1e-6

/* Scale of the ambient term (spec m4.1 edit "ambient"). x * 1.0 == x, so
 * the baseline images are unchanged. */
static const double AMBIENT_GAIN = 1.0;

static inline double dot3(const double *a, const double *b)
{
    return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2];
}

static inline void normalize3(double *a)
{
    double l = sqrt(dot3(a, a));
    a[0] = a[0] / l;
    a[1] = a[1] / l;
    a[2] = a[2] / l;
}

/* p + n*s */
static inline void offset3(const double *p, const double *n, double s, double *out)
{
    out[0] = p[0] + n[0] * s;
    out[1] = p[1] + n[1] * s;
    out[2] = p[2] + n[2] * s;
}

static inline void reflect3(const double *d, const double *n, double *out)
{
    double dn2 = 2.0 * dot3(d, n);
    out[0] = d[0] - n[0] * dn2;
    out[1] = d[1] - n[1] * dn2;
    out[2] = d[2] - n[2] * dn2;
    normalize3(out);
}

static void shade(ShadeCtx *c, const double *p, const double *n, const double *alb, double *out)
{
    const Scene *sc = c->sc;
    double acc[3], so[3];
    int li;
    acc[0] = (alb[0] * sc->ambient[0]) * AMBIENT_GAIN;
    acc[1] = (alb[1] * sc->ambient[1]) * AMBIENT_GAIN;
    acc[2] = (alb[2] * sc->ambient[2]) * AMBIENT_GAIN;
    offset3(p, n, RB_OFFSET, so);
    for (li = 0; li < sc->nlights; li++) {
        const Light *lt = &sc->lights[li];
        double L[3], l[3], dist2, dist, ndl, f, t;
        L[0] = lt->pos.x - p[0];
        L[1] = lt->pos.y - p[1];
        L[2] = lt->pos.z - p[2];
        dist2 = dot3(L, L);
        dist = sqrt(dist2);
        if (dist == 0.0)
            continue;
        l[0] = L[0] / dist;
        l[1] = L[1] / dist;
        l[2] = L[2] / dist;
        ndl = dot3(n, l);
        if (ndl <= 0.0)
            continue;
        c->shadow++;
        if (trace_bvh(c->tr, c->stack, so, l, dist, &c->ctr, &t) >= 0)
            continue;
        f = ndl / dist2;
        acc[0] = acc[0] + alb[0] * (lt->li[0] * f);
        acc[1] = acc[1] + alb[1] * (lt->li[1] * f);
        acc[2] = acc[2] + alb[2] * (lt->li[2] * f);
    }
    out[0] = acc[0];
    out[1] = acc[1];
    out[2] = acc[2];
}

void rb_trace(ShadeCtx *c, const double *o, const double *d, int k, double *out)
{
    const Scene *sc = c->sc;
    const Material *m;
    const Prim *pr;
    double t, p[3], ng[3], n[3], o2[3], d2[3];
    int64_t pid;
    int front;

    pid = trace_bvh(c->tr, c->stack, o, d, RB_TMAX, &c->ctr, &t);
    if (pid < 0) {
        out[0] = sc->background[0] / 255.0;
        out[1] = sc->background[1] / 255.0;
        out[2] = sc->background[2] / 255.0;
        return;
    }
    pr = &sc->prims[pid];
    m = &sc->mats[pr->mat];
    if (m->kind == RB_MAT_FLAT) {
        out[0] = m->col[0];
        out[1] = m->col[1];
        out[2] = m->col[2];
        return;
    }
    p[0] = o[0] + d[0] * t;
    p[1] = o[1] + d[1] * t;
    p[2] = o[2] + d[2] * t;
    if (pr->kind == RB_PRIM_SPHERE) {
        ng[0] = p[0] - pr->p[0].x;
        ng[1] = p[1] - pr->p[0].y;
        ng[2] = p[2] - pr->p[0].z;
    } else {
        const double *g = c->tr->id_geom[pid].a;
        const double *e1 = g + 3, *e2 = g + 6;
        ng[0] = e1[1] * e2[2] - e1[2] * e2[1];
        ng[1] = e1[2] * e2[0] - e1[0] * e2[2];
        ng[2] = e1[0] * e2[1] - e1[1] * e2[0];
    }
    normalize3(ng);
    if (dot3(d, ng) < 0.0) {
        n[0] = ng[0];
        n[1] = ng[1];
        n[2] = ng[2];
        front = 1;
    } else {
        n[0] = -ng[0];
        n[1] = -ng[1];
        n[2] = -ng[2];
        front = 0;
    }
    if (m->kind == RB_MAT_DIFFUSE || m->kind == RB_MAT_TEXTURED) {
        double alb[3];
        if (m->kind == RB_MAT_DIFFUSE) {
            alb[0] = m->col[0];
            alb[1] = m->col[1];
            alb[2] = m->col[2];
        } else {
            double s, tt;
            if (pr->kind == RB_PRIM_SPHERE) {
                s = 0.5 + ng[0] * 0.5;
                tt = 0.5 + ng[1] * 0.5;
            } else {
                double u, v;
                tri_uv(c->tr, pid, o, d, &u, &v);
                if (pr->uv < 0) {
                    s = u;
                    tt = v;
                } else {
                    const double *uv = sc->uvs + pr->uv;
                    double w = (1.0 - u) - v;
                    s = (uv[0] * w + uv[2] * u) + uv[4] * v;
                    tt = (uv[1] * w + uv[3] * u) + uv[5] * v;
                }
            }
            texture_lookup(&sc->texs[m->tex], s, tt, alb);
        }
        shade(c, p, n, alb, out);
        return;
    }
    if (k == 0) {
        out[0] = out[1] = out[2] = 0.0;
        return;
    }
    if (m->kind == RB_MAT_MIRROR) {
        double cc[3];
        reflect3(d, n, d2);
        c->secondary++;
        offset3(p, n, RB_OFFSET, o2);
        rb_trace(c, o2, d2, k - 1, cc);
        out[0] = m->col[0] * cc[0];
        out[1] = m->col[1] * cc[1];
        out[2] = m->col[2] * cc[2];
        return;
    }
    /* glass */
    {
        double ior = m->ior;
        double eta = front ? 1.0 / ior : ior;
        double cosi = -dot3(d, n);
        double kk = 1.0 - (eta * eta) * (1.0 - cosi * cosi);
        double f;
        c->secondary++;
        if (kk < 0.0) {
            offset3(p, n, RB_OFFSET, o2);
            reflect3(d, n, d2);
            rb_trace(c, o2, d2, k - 1, out);
            return;
        }
        f = eta * cosi - sqrt(kk);
        d2[0] = d[0] * eta + n[0] * f;
        d2[1] = d[1] * eta + n[1] * f;
        d2[2] = d[2] * eta + n[2] * f;
        normalize3(d2);
        offset3(p, n, -RB_OFFSET, o2);
        rb_trace(c, o2, d2, k - 1, out);
    }
}
