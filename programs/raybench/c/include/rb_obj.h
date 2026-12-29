/* OBJ subset reader (spec m2.1 "OBJ subset"). */
#ifndef RB_OBJ_H
#define RB_OBJ_H

#include "rb_common.h"
#include "rb_scene.h"

/* Appends the faces of the OBJ data as triangles with material `mat`.
 * Returns RB_SCENE_OK, RB_SCENE_PARSE (err->line/msg filled; the caller sets
 * the path) or RB_SCENE_NOMEM. */
int obj_parse(const unsigned char *data, size_t len, int mat, Scene *sc, ParseError *err);

#endif
