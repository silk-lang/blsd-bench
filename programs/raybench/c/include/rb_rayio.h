/* RBRAYS1 ray streams and RBHITS1 hit records (spec m2.1 "Ray streams and
 * hit records"). Explicit little-endian encoding. */
#ifndef RB_RAYIO_H
#define RB_RAYIO_H

#include "rb_common.h"

#define RB_MAX_RAYS 100000000u

enum { RB_RAYS_OK = 0, RB_RAYS_IO = -1, RB_RAYS_PARSE = -2, RB_RAYS_NOMEM = -3 };

/* Reads and validates a ray stream. On success *rays_out holds 6 doubles per
 * ray (ox oy oz dx dy dz; free it) and *n_out the count. */
int rays_read(const char *path, double **rays_out, size_t *n_out);

/* Writes a hit file; t is ignored for misses (id < 0). Returns 0 or -1. */
int hits_write(const char *path, const int64_t *ids, const double *ts, size_t n);

#endif
