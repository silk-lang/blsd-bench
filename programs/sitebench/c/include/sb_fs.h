/* Filesystem access: discovery, reading, directories, writing. */
#ifndef SB_FS_H
#define SB_FS_H

#include <stddef.h>
#include "sb_buf.h"

typedef struct {
    char **items; /* owned NUL-terminated strings */
    size_t count;
    size_t cap;
} sb_strlist;

void sb_strlist_push(sb_strlist *l, char *owned);
void sb_strlist_sort(sb_strlist *l); /* ascending unsigned bytes */
void sb_strlist_free(sb_strlist *l);

/* `a/b`, owned. */
char *sb_path_join(const char *a, const char *b);

int sb_is_dir(const char *path);         /* follows symlinks */
int sb_lstat_is_dir(const char *path);   /* a real directory, not a symlink */
int sb_lstat_is_file(const char *path);  /* a regular file, not a symlink */

/* Names of the regular files (not symlinks) directly in DIR whose name ends
 * in SUFFIX, unsorted. 0 or -1. */
int sb_list_files(const char *dir, const char *suffix, sb_strlist *out);

/* Read a whole file into `out` (replacing its content). 0 or -1. */
int sb_read_file(const char *path, sb_buf *out);

/* Collect regular `.md` files under SRC/REL recursively, without following
 * symbolic links. Pushes paths relative to SRC (`REL/...`), unsorted.
 * On failure returns -1 and sets *err_rel to an owned relative path. */
int sb_discover(const char *src, const char *rel, sb_strlist *out, char **err_rel);

/* mkdir -p. 0 or -1. */
int sb_mkdir_p(const char *path);
/* Create or replace a file with exactly these bytes. 0 or -1. */
int sb_write_file(const char *path, const char *data, size_t len);

#endif
