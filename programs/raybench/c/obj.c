#include "rb_common.h"

#include <stdlib.h>
#include <string.h>

#include "rb_obj.h"

#define RB_MAX_VERTS 10000000

typedef struct {
    double *a; /* stride doubles per element */
    size_t n, cap;
} DArr;

static int darr_push(DArr *d, const double *v, size_t stride)
{
    if (d->n == d->cap) {
        size_t cap = d->cap ? d->cap * 2u : 1024u;
        double *na = (double *)realloc(d->a, cap * stride * sizeof *na);
        if (!na)
            return 0;
        d->a = na;
        d->cap = cap;
    }
    memcpy(d->a + d->n * stride, v, stride * sizeof *v);
    d->n++;
    return 1;
}

/* [0-9]{1,10} at t.p[*i]; stores the value and advances. */
static int parse_index(Tok t, size_t *i, int64_t *out)
{
    size_t nd = 0;
    int64_t v = 0;
    while (*i < t.n && t.p[*i] >= '0' && t.p[*i] <= '9') {
        if (++nd > 10)
            return 0;
        v = v * 10 + (int64_t)(t.p[*i] - '0');
        (*i)++;
    }
    if (nd == 0)
        return 0;
    *out = v;
    return 1;
}

/* a or a/ta. *ti = -1 without the texture part. */
static int parse_ref(Tok t, int64_t *vi, int64_t *ti)
{
    size_t i = 0;
    if (!parse_index(t, &i, vi))
        return 0;
    *ti = -1;
    if (i == t.n)
        return 1;
    if (t.p[i] != '/')
        return 0;
    i++;
    if (!parse_index(t, &i, ti))
        return 0;
    return i == t.n;
}

static int obj_lines(LineIter *it, int mat, Scene *sc, ParseError *err, DArr *verts, DArr *uvs)
{
    static Tok toks[RB_MAX_TOKENS];
    for (;;) {
        const char *msg = NULL;
        int nt = 0, rc, k;
        Tok kw;
        const Tok *args;
        int na;
        long no;
        rc = lex_next(it, toks, &nt, &msg);
        if (rc == 0)
            return RB_SCENE_OK;
        no = it->no;
        if (rc < 0)
            return scene_set_err(err, no, msg);
        kw = toks[0];
        args = toks + 1;
        na = nt - 1;
        if (tok_eq(kw, "v")) {
            double v[3];
            if (na != 3)
                return scene_set_err(err, no, "wrong number of fields");
            for (k = 0; k < 3; k++)
                if (!lex_number(args[k], &v[k]))
                    return scene_set_err(err, no, "bad number");
            if (verts->n >= RB_MAX_VERTS)
                return scene_set_err(err, no, "too many vertices");
            if (!darr_push(verts, v, 3))
                return RB_SCENE_NOMEM;
        } else if (tok_eq(kw, "vt")) {
            double v[2];
            if (na != 2)
                return scene_set_err(err, no, "wrong number of fields");
            for (k = 0; k < 2; k++)
                if (!lex_number(args[k], &v[k]))
                    return scene_set_err(err, no, "bad number");
            if (uvs->n >= RB_MAX_VERTS)
                return scene_set_err(err, no, "too many texture coordinates");
            if (!darr_push(uvs, v, 2))
                return RB_SCENE_NOMEM;
        } else if (tok_eq(kw, "f")) {
            int64_t vi[3], ti[3];
            int with_uv;
            Prim *p;
            if (na != 3)
                return scene_set_err(err, no, "wrong number of fields");
            for (k = 0; k < 3; k++)
                if (!parse_ref(args[k], &vi[k], &ti[k]))
                    return scene_set_err(err, no, "bad face reference");
            with_uv = ti[0] >= 0;
            for (k = 0; k < 3; k++)
                if ((ti[k] >= 0) != with_uv)
                    return scene_set_err(err, no, "mixed face reference forms");
            for (k = 0; k < 3; k++) {
                if (vi[k] < 1 || vi[k] > (int64_t)verts->n)
                    return scene_set_err(err, no, "vertex index out of range");
                if (with_uv && (ti[k] < 1 || ti[k] > (int64_t)uvs->n))
                    return scene_set_err(err, no, "texture index out of range");
            }
            if (sc->nprims >= RB_MAX_PRIMS)
                return scene_set_err(err, no, "too many primitives");
            p = scene_add_prim(sc);
            if (!p)
                return RB_SCENE_NOMEM;
            p->kind = RB_PRIM_TRI;
            p->mat = mat;
            p->radius = 0.0;
            p->uv = -1;
            for (k = 0; k < 3; k++) {
                const double *v = verts->a + (size_t)(vi[k] - 1) * 3u;
                p->p[k] = v3(v[0], v[1], v[2]);
            }
            if (with_uv) {
                double uv6[6];
                int64_t at;
                for (k = 0; k < 3; k++) {
                    const double *t = uvs->a + (size_t)(ti[k] - 1) * 2u;
                    uv6[2 * k] = t[0];
                    uv6[2 * k + 1] = t[1];
                }
                at = scene_add_uvs(sc, uv6);
                if (at < 0)
                    return RB_SCENE_NOMEM;
                sc->prims[sc->nprims - 1].uv = at;
            }
        } else {
            return scene_set_err(err, no, "unknown statement");
        }
    }
}

int obj_parse(const unsigned char *data, size_t len, int mat, Scene *sc, ParseError *err)
{
    LineIter it;
    DArr verts = {NULL, 0, 0}, uvs = {NULL, 0, 0};
    int rc;
    if (len > (size_t)RB_MAX_FILE)
        return scene_set_err(err, 0, "file too large");
    lex_init(&it, data, len);
    rc = obj_lines(&it, mat, sc, err, &verts, &uvs);
    free(verts.a);
    free(uvs.a);
    return rc;
}
