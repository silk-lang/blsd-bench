#include "rb_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rb_fileio.h"
#include "rb_obj.h"
#include "rb_scene.h"
#include "rb_texture.h"

static int is_name(Tok t)
{
    size_t i;
    if (t.n < 1 || t.n > RB_MAX_NAME)
        return 0;
    for (i = 0; i < t.n; i++) {
        unsigned char c = t.p[i];
        int alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
        int digit = c >= '0' && c <= '9';
        if (!alpha && !(i > 0 && digit))
            return 0;
    }
    return 1;
}

static uint32_t hash_tok(Tok t)
{
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < t.n; i++) {
        h ^= t.p[i];
        h *= 16777619u;
    }
    return h;
}

/* Returns the material index or -1. */
static int mat_find(const Scene *sc, Tok name)
{
    uint32_t mask = (uint32_t)sc->mat_table_cap - 1u;
    uint32_t h = hash_tok(name) & mask;
    for (;;) {
        int idx = sc->mat_table[h];
        if (idx < 0)
            return -1;
        if (tok_eq(name, sc->mats[idx].name))
            return idx;
        h = (h + 1u) & mask;
    }
}

static void mat_insert(Scene *sc, Tok name, int idx)
{
    uint32_t mask = (uint32_t)sc->mat_table_cap - 1u;
    uint32_t h = hash_tok(name) & mask;
    while (sc->mat_table[h] >= 0)
        h = (h + 1u) & mask;
    sc->mat_table[h] = idx;
}

int scene_set_err(ParseError *err, long line, const char *msg)
{
    err->line = line;
    snprintf(err->msg, sizeof err->msg, "%s", msg);
    return RB_SCENE_PARSE;
}

void parse_error_free(ParseError *err)
{
    free(err->path);
    err->path = NULL;
}

Prim *scene_add_prim(Scene *sc)
{
    if (sc->nprims == sc->cap_prims) {
        size_t cap = sc->cap_prims ? sc->cap_prims * 2u : 64u;
        Prim *np = (Prim *)realloc(sc->prims, cap * sizeof *np);
        if (!np)
            return NULL;
        sc->prims = np;
        sc->cap_prims = cap;
    }
    return &sc->prims[sc->nprims++];
}

int64_t scene_add_uvs(Scene *sc, const double *uv6)
{
    int64_t at;
    if (sc->cap_uvs - sc->nuvs < 6u) {
        size_t cap = sc->cap_uvs ? sc->cap_uvs * 2u : 384u;
        double *nu = (double *)realloc(sc->uvs, cap * sizeof *nu);
        if (!nu)
            return -1;
        sc->uvs = nu;
        sc->cap_uvs = cap;
    }
    at = (int64_t)sc->nuvs;
    memcpy(sc->uvs + sc->nuvs, uv6, 6 * sizeof *uv6);
    sc->nuvs += 6u;
    return at;
}

#define set_err scene_set_err

/* Parses `n` consecutive numbers starting at toks[0]. */
static int parse_numbers(const Tok *toks, int n, double *out)
{
    int k;
    for (k = 0; k < n; k++)
        if (!lex_number(toks[k], &out[k]))
            return 0;
    return 1;
}

static int parse_colors(const Tok *toks, unsigned char *rgb)
{
    long c[3];
    int k;
    for (k = 0; k < 3; k++)
        if (!lex_int(toks[k], 0, 255, &c[k]))
            return 0;
    for (k = 0; k < 3; k++)
        rgb[k] = (unsigned char)c[k];
    return 1;
}

/* Mesh and texture paths: plain string concatenation of the scene path up
 * to and including its last '/', then the token (absolute tokens as is).
 * Returns a malloc'd string or NULL. */
static char *resolve_path(const char *path, Tok t)
{
    size_t plen = 0, k;
    char *out;
    if (t.p[0] != '/') {
        for (k = 0; path[k] != '\0'; k++)
            if (path[k] == '/')
                plen = k + 1;
    }
    out = (char *)malloc(plen + t.n + 1u);
    if (!out)
        return NULL;
    memcpy(out, path, plen);
    memcpy(out + plen, t.p, t.n);
    out[plen + t.n] = '\0';
    return out;
}

/* Parses one directive line (already split). Returns 0, -1 (parse error) or
 * -2 (out of memory). */
static int parse_directive(Scene *sc, const Tok *toks, int nt, long no, const char *path,
                           ParseError *err)
{
    Tok kw = toks[0];
    const Tok *args = toks + 1;
    int na = nt - 1, k;

    if (tok_eq(kw, "raybench"))
        return set_err(err, no, "duplicate header");

    if (tok_eq(kw, "size")) {
        long w, h;
        int okw, okh;
        if (sc->width != 0)
            return set_err(err, no, "duplicate size");
        if (na != 2)
            return set_err(err, no, "wrong number of fields");
        okw = lex_int(args[0], 1, 4096, &w);
        okh = lex_int(args[1], 1, 4096, &h);
        if (!okw || !okh)
            return set_err(err, no, "bad size");
        sc->width = (int)w;
        sc->height = (int)h;
        return 0;
    }

    if (tok_eq(kw, "camera")) {
        double v[10];
        Vec3 eye, look, up, w;
        if (sc->has_camera)
            return set_err(err, no, "duplicate camera");
        if (na != 10)
            return set_err(err, no, "wrong number of fields");
        if (!parse_numbers(args, 10, v))
            return set_err(err, no, "bad number");
        eye = v3(v[0], v[1], v[2]);
        look = v3(v[3], v[4], v[5]);
        up = v3(v[6], v[7], v[8]);
        if (!(0.0 < v[9] && v[9] < 180.0))
            return set_err(err, no, "bad field of view");
        if (v3_length(v3_sub(eye, look)) == 0.0)
            return set_err(err, no, "degenerate camera");
        w = v3_normalize(v3_sub(eye, look));
        if (v3_length(v3_cross(up, w)) == 0.0)
            return set_err(err, no, "degenerate camera");
        sc->camera.eye = eye;
        sc->camera.look = look;
        sc->camera.up = up;
        sc->camera.fov = v[9];
        sc->has_camera = 1;
        return 0;
    }

    if (tok_eq(kw, "background")) {
        unsigned char rgb[3];
        if (na != 3)
            return set_err(err, no, "wrong number of fields");
        if (!parse_colors(args, rgb))
            return set_err(err, no, "bad color");
        memcpy(sc->background, rgb, 3);
        return 0;
    }

    if (tok_eq(kw, "material")) {
        Material *m;
        unsigned char rgb[3] = {0, 0, 0};
        double ior = 1.0;
        int kind, tex = -1;
        if (na < 2)
            return set_err(err, no, "wrong number of fields");
        if (!is_name(args[0]))
            return set_err(err, no, "bad name");
        if (mat_find(sc, args[0]) >= 0)
            return set_err(err, no, "duplicate material");
        if (tok_eq(args[1], "flat"))
            kind = RB_MAT_FLAT;
        else if (tok_eq(args[1], "diffuse"))
            kind = RB_MAT_DIFFUSE;
        else if (tok_eq(args[1], "mirror"))
            kind = RB_MAT_MIRROR;
        else if (tok_eq(args[1], "glass"))
            kind = RB_MAT_GLASS;
        else if (tok_eq(args[1], "textured"))
            kind = RB_MAT_TEXTURED;
        else
            return set_err(err, no, "unknown material kind");
        if (kind == RB_MAT_GLASS) {
            if (na != 3)
                return set_err(err, no, "wrong number of fields");
            if (!lex_number(args[2], &ior))
                return set_err(err, no, "bad number");
            if (!(1.0 <= ior && ior <= 10.0))
                return set_err(err, no, "bad index of refraction");
        } else if (kind == RB_MAT_TEXTURED) {
            char *tpath;
            unsigned char *buf;
            size_t blen = 0;
            const char *msg;
            if (na != 3)
                return set_err(err, no, "wrong number of fields");
            if (sc->nmats >= RB_MAX_MATERIALS)
                return set_err(err, no, "too many materials");
            tpath = resolve_path(path, args[2]);
            if (!tpath)
                return RB_SCENE_NOMEM;
            err->path = tpath;
            buf = rb_read_file(tpath, &blen);
            if (!buf)
                return RB_SCENE_IO;
            tex = sc->ntexs;
            msg = texture_parse(buf, blen, &sc->texs[tex]);
            if (msg) {
                free(buf);
                return set_err(err, 0, msg);
            }
            sc->ntexs++;
            parse_error_free(err);
        } else {
            if (na != 5)
                return set_err(err, no, "wrong number of fields");
            if (!parse_colors(args + 2, rgb))
                return set_err(err, no, "bad color");
        }
        if (sc->nmats >= RB_MAX_MATERIALS)
            return set_err(err, no, "too many materials");
        m = &sc->mats[sc->nmats];
        memcpy(m->rgb, rgb, 3);
        for (k = 0; k < 3; k++)
            m->col[k] = rgb[k] / 255.0;
        m->ior = ior;
        m->tex = tex;
        memcpy(m->name, args[0].p, args[0].n);
        m->name[args[0].n] = '\0';
        m->kind = kind;
        mat_insert(sc, args[0], sc->nmats);
        sc->nmats++;
        return 0;
    }

    if (tok_eq(kw, "light")) {
        double v[6];
        Light *l;
        if (na != 6)
            return set_err(err, no, "wrong number of fields");
        if (!parse_numbers(args, 6, v))
            return set_err(err, no, "bad number");
        /* Oracle order: the limit before the intensities. */
        if (sc->nlights >= RB_MAX_LIGHTS)
            return set_err(err, no, "too many lights");
        if (v[3] < 0.0 || v[4] < 0.0 || v[5] < 0.0)
            return set_err(err, no, "bad intensity");
        l = &sc->lights[sc->nlights++];
        l->pos = v3(v[0], v[1], v[2]);
        l->li[0] = v[3];
        l->li[1] = v[4];
        l->li[2] = v[5];
        return 0;
    }

    if (tok_eq(kw, "ambient")) {
        double v[3];
        if (na != 3)
            return set_err(err, no, "wrong number of fields");
        if (!parse_numbers(args, 3, v))
            return set_err(err, no, "bad number");
        if (v[0] < 0.0 || v[1] < 0.0 || v[2] < 0.0)
            return set_err(err, no, "bad intensity");
        sc->ambient[0] = v[0];
        sc->ambient[1] = v[1];
        sc->ambient[2] = v[2];
        return 0;
    }

    if (tok_eq(kw, "sphere")) {
        double v[4];
        int mi;
        Prim *p;
        if (na != 5)
            return set_err(err, no, "wrong number of fields");
        mi = mat_find(sc, args[0]);
        if (mi < 0)
            return set_err(err, no, "unknown material");
        if (!parse_numbers(args + 1, 4, v))
            return set_err(err, no, "bad number");
        if (v[3] <= 0.0)
            return set_err(err, no, "bad radius");
        if (sc->nprims >= RB_MAX_PRIMS)
            return set_err(err, no, "too many primitives");
        p = scene_add_prim(sc);
        if (!p)
            return RB_SCENE_NOMEM;
        p->kind = RB_PRIM_SPHERE;
        p->mat = mi;
        p->p[0] = v3(v[0], v[1], v[2]);
        p->p[1] = p->p[0];
        p->p[2] = p->p[0];
        p->radius = v[3];
        p->uv = -1;
        return 0;
    }

    if (tok_eq(kw, "triangle")) {
        double v[9];
        int mi;
        Prim *p;
        if (na != 10)
            return set_err(err, no, "wrong number of fields");
        mi = mat_find(sc, args[0]);
        if (mi < 0)
            return set_err(err, no, "unknown material");
        if (!parse_numbers(args + 1, 9, v))
            return set_err(err, no, "bad number");
        if (sc->nprims >= RB_MAX_PRIMS)
            return set_err(err, no, "too many primitives");
        p = scene_add_prim(sc);
        if (!p)
            return RB_SCENE_NOMEM;
        p->kind = RB_PRIM_TRI;
        p->mat = mi;
        p->p[0] = v3(v[0], v[1], v[2]);
        p->p[1] = v3(v[3], v[4], v[5]);
        p->p[2] = v3(v[6], v[7], v[8]);
        p->radius = 0.0;
        p->uv = -1;
        return 0;
    }

    if (tok_eq(kw, "mesh")) {
        int mi, rc;
        char *objpath;
        unsigned char *obj;
        size_t olen = 0;
        if (na != 2)
            return set_err(err, no, "wrong number of fields");
        mi = mat_find(sc, args[0]);
        if (mi < 0)
            return set_err(err, no, "unknown material");
        objpath = resolve_path(path, args[1]);
        if (!objpath)
            return RB_SCENE_NOMEM;
        err->path = objpath;
        obj = rb_read_file(objpath, &olen);
        if (!obj)
            return RB_SCENE_IO;
        rc = obj_parse(obj, olen, mi, sc, err);
        free(obj);
        if (rc != RB_SCENE_OK)
            return rc;
        parse_error_free(err);
        return 0;
    }

    return set_err(err, no, "unknown directive");
}

int scene_parse(const unsigned char *data, size_t len, const char *path, Scene *sc,
                ParseError *err)
{
    static Tok toks[RB_MAX_TOKENS];
    LineIter it;
    int seen_header = 0;
    int k;

    memset(sc, 0, sizeof *sc);
    err->path = NULL;
    err->line = 0;
    err->msg[0] = '\0';
    if (len > (size_t)RB_MAX_FILE)
        return set_err(err, 0, "file too large");

    sc->mats = (Material *)calloc(RB_MAX_MATERIALS, sizeof *sc->mats);
    sc->mat_table_cap = 2048; /* power of two, > 2 * RB_MAX_MATERIALS */
    sc->mat_table = (int *)malloc((size_t)sc->mat_table_cap * sizeof *sc->mat_table);
    sc->texs = (Texture *)calloc(RB_MAX_MATERIALS, sizeof *sc->texs);
    if (!sc->mats || !sc->mat_table || !sc->texs)
        return RB_SCENE_NOMEM;
    for (k = 0; k < sc->mat_table_cap; k++)
        sc->mat_table[k] = -1;

    lex_init(&it, data, len);
    for (;;) {
        const char *msg = NULL;
        int nt = 0, rc;
        rc = lex_next(&it, toks, &nt, &msg);
        if (rc == 0)
            break;
        if (rc < 0)
            return set_err(err, it.no, msg);
        if (!seen_header) {
            if (!(nt == 2 && tok_eq(toks[0], "raybench") && tok_eq(toks[1], "1")))
                return set_err(err, it.no, "expected 'raybench 1' header");
            seen_header = 1;
            continue;
        }
        rc = parse_directive(sc, toks, nt, it.no, path, err);
        if (rc != 0)
            return rc;
    }
    if (!seen_header)
        return set_err(err, 0, "missing header");
    if (sc->width == 0)
        return set_err(err, 0, "missing size");
    if (!sc->has_camera)
        return set_err(err, 0, "missing camera");
    return 0;
}

void scene_free(Scene *sc)
{
    int k;
    for (k = 0; k < sc->ntexs; k++)
        free(sc->texs[k].buf);
    free(sc->texs);
    sc->texs = NULL;
    sc->ntexs = 0;
    free(sc->mats);
    free(sc->prims);
    free(sc->uvs);
    free(sc->mat_table);
    sc->mats = NULL;
    sc->prims = NULL;
    sc->uvs = NULL;
    sc->mat_table = NULL;
}
