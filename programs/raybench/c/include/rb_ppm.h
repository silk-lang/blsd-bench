/* Binary PPM (P6) output. */
#ifndef RB_PPM_H
#define RB_PPM_H

#include "rb_common.h"

/* Writes the image; returns 0 on success, -1 on any I/O failure. */
int ppm_write(const char *path, int width, int height, const unsigned char *rgb);

#endif
