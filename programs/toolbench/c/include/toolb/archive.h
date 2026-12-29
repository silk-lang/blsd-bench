#ifndef TOOLB_ARCHIVE_H
#define TOOLB_ARCHIVE_H

#include <stddef.h>
#include <stdint.h>

/* Archive member names, numeric header fields and member extraction
 * (spec/full.md sections 1 and 8). Includers define _POSIX_C_SOURCE. */

/* 1 if name is absolute or has a ".." component. */
int tb_ar_unsafe_name(const char *name);

/* A tar numeric field of n bytes: leading spaces, then octal digits up to a
 * NUL, a space or the end. 0 and the value, or -1 when malformed. */
int tb_ar_parse_octal(const unsigned char *f, size_t n, uint64_t *out);

/* v as width-1 zero-padded octal digits and a NUL. */
void tb_ar_put_octal(unsigned char *dst, size_t width, uint64_t v);

/* A ustar header for one member (typ '0', '5' or '2'); -1 when the name
 * cannot be split into prefix and name or the link is too long. */
int tb_ar_tar_header(unsigned char h[512], const char *name, uint64_t mode, uint64_t size,
                     uint64_t mtime, char typ, const char *link);

typedef struct {
  char *name; /* malloc'd */
  char *link; /* malloc'd */
  char typ;
  uint64_t mode, size, mtime;
  const unsigned char *body; /* size bytes inside the archive data */
} tb_ar_tar_member;

/* Next member of a tar archive at *pos: 1 (and *pos advances; free the
 * member with tb_ar_tar_member_free), 0 at the end, -1 for a bad checksum
 * or field or a truncated archive. */
int tb_ar_tar_next(const unsigned char *data, size_t n, size_t *pos, tb_ar_tar_member *m);
void tb_ar_tar_member_free(tb_ar_tar_member *m);

/* Directories created by extraction, whose times are set at the end. */
typedef struct {
  char **paths;
  int64_t *mtimes;
  size_t count, cap;
} tb_ar_dirs;

/* Creates member name: kind 'f' (data), 'd' or 'l' (symbolic link to
 * link); permission bits mode & 07777 and modification time mtime (files
 * now, directories recorded in dirs). make_parents creates missing parent
 * directories. Returns 0 or an errno value. */
int tb_ar_extract(const char *name, int kind, uint64_t mode, int64_t mtime, const void *data,
                  size_t n, const char *link, int make_parents, tb_ar_dirs *dirs);

/* Sets the recorded directory times, last first, ignoring errors; frees. */
void tb_ar_finish_dirs(tb_ar_dirs *dirs);

#endif
