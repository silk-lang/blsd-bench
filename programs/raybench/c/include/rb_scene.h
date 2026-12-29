/* Scene description and the .ray parser (spec m1.2 "Scene file", spec m2.1
 * "New scene directives"). */
#ifndef RB_SCENE_H
#define RB_SCENE_H

#include "rb_common.h"
#include "rb_lex.h"
#include "rb_vec.h"

#define RB_MAX_PRIMS 1000000
#define RB_MAX_MATERIALS 1000
#define RB_MAX_NAME 64

#define RB_MAX_LIGHTS 64

enum { RB_MAT_FLAT = 0, RB_MAT_DIFFUSE, RB_MAT_MIRROR, RB_MAT_GLASS, RB_MAT_TEXTURED };
enum { RB_PRIM_SPHERE = 0, RB_PRIM_TRI = 1 };

/* Strict P6 texture (spec m3.1 "Textures"): data points at w*h*3 bytes,
 * rows top to bottom, inside the owned file buffer `buf`. */
typedef struct {
    int w, h;
    const unsigned char *data;
    unsigned char *buf;
} Texture;

/* Material, shared by the parser (scene.c) and the shader (shade.c). */
typedef struct {
    char name[RB_MAX_NAME + 1];
    int kind;
    unsigned char rgb[3]; /* flat, diffuse, mirror */
    double col[3];        /* rgb / 255.0 */
    double ior;           /* glass */
    int tex;              /* textured: index into Scene.texs */
} Material;

typedef struct {
    Vec3 pos;
    double li[3];
} Light;

/* Spheres and triangles share one ID space (index into Scene.prims).
 * Sphere: p[0] = center, radius. Triangle: p[0..2] = v0, v1, v2 as written;
 * uv = index of its first of 6 doubles (u0 v0 u1 v1 u2 v2) in Scene.uvs, or
 * -1 without UVs. */
typedef struct {
    Vec3 p[3];
    double radius;
    int32_t kind;
    int32_t mat;
    int64_t uv;
} Prim;

typedef struct {
    Vec3 eye, look, up;
    double fov;
} CameraDesc;

typedef struct {
    int width, height; /* 0 until `size` is seen */
    int has_camera;
    CameraDesc camera;
    unsigned char background[3];
    Material *mats;
    int nmats;
    Prim *prims;
    size_t nprims, cap_prims;
    double *uvs;
    size_t nuvs, cap_uvs; /* in doubles */
    Light lights[RB_MAX_LIGHTS];
    int nlights;
    double ambient[3];
    Texture *texs; /* one per textured material, at most RB_MAX_MATERIALS */
    int ntexs;
    /* material name hash table (open addressing, indices into mats) */
    int *mat_table;
    int mat_table_cap;
} Scene;

typedef struct {
    long line;
    char msg[96];
    char *path; /* malloc'd file path of the error when it is not the scene
                   (an OBJ); NULL means the scene path */
} ParseError;

enum { RB_SCENE_OK = 0, RB_SCENE_PARSE = -1, RB_SCENE_NOMEM = -2, RB_SCENE_IO = -3 };

/* Parses `len` bytes of `data`, read from `path` (mesh paths are resolved
 * against it). Returns RB_SCENE_OK, RB_SCENE_PARSE (err filled),
 * RB_SCENE_NOMEM or RB_SCENE_IO (an unreadable OBJ or texture, err->path
 * set). On any
 * return the scene must be released with scene_free and err with
 * parse_error_free. */
int scene_parse(const unsigned char *data, size_t len, const char *path, Scene *sc,
                ParseError *err);
void scene_free(Scene *sc);
void parse_error_free(ParseError *err);

/* Internal to the parsers: appends a primitive (NULL when out of memory). */
Prim *scene_add_prim(Scene *sc);
/* Appends 6 doubles to sc->uvs; returns the start index or -1. */
int64_t scene_add_uvs(Scene *sc, const double *uv6);
int scene_set_err(ParseError *err, long line, const char *msg);

#endif
