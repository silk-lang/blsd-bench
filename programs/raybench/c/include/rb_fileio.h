/* Whole-file reading for scene and OBJ files. */
#ifndef RB_FILEIO_H
#define RB_FILEIO_H

#include "rb_common.h"

/* Reads at most RB_MAX_FILE + 1 bytes (a longer file is a parse error at
 * line 0, so the rest need not be read). Returns a malloc'd buffer (never
 * NULL on success, even for an empty file) or NULL when the file cannot be
 * read. */
unsigned char *rb_read_file(const char *path, size_t *len_out);

/* Writes len bytes; returns 0 on success, -1 on failure (the partial file is
 * removed). */
int rb_write_file(const char *path, const unsigned char *data, size_t len);

#endif
