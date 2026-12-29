/* Strict binary PPM textures (spec m3.1 "Textures"). */
#ifndef RB_TEXTURE_H
#define RB_TEXTURE_H

#include "rb_common.h"
#include "rb_scene.h"

/* Validates `len` bytes of `buf` (taking ownership of buf on success).
 * Returns NULL on success, or the error message ("bad texture header" /
 * "bad texture size") on failure (buf is then not taken). */
const char *texture_parse(unsigned char *buf, size_t len, Texture *tex);

/* Albedo of the nearest texel at (s, t), wrapping (spec m3.1 "Texture
 * lookup"). */
void texture_lookup(const Texture *tex, double s, double t, double out[3]);

#endif
