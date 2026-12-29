#define _POSIX_C_SOURCE 200809L
#include "toolb/lines.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/stream.h"

void tb_lines_init(tb_lines *r, int fd) {
  r->fd = fd;
  r->cap = 65536;
  r->buf = tb_xrealloc(NULL, r->cap);
  r->start = r->end = 0;
  r->eof = 0;
  r->err = 0;
}

int tb_lines_next(tb_lines *r, const char **p, size_t *n) {
  size_t scan = r->start;
  for (;;) {
    char *nl = scan < r->end ? memchr(r->buf + scan, '\n', r->end - scan) : NULL;
    if (nl) {
      size_t len = (size_t)(nl - (r->buf + r->start)) + 1;
      *p = r->buf + r->start;
      *n = len;
      r->start += len;
      return 1;
    }
    if (r->eof) {
      if (r->start < r->end) {
        *p = r->buf + r->start;
        *n = r->end - r->start;
        r->start = r->end;
        return 1;
      }
      return 0;
    }
    /* Make room: move the partial line to the front, grow if full. */
    size_t partial = r->end - r->start;
    if (r->start > 0) {
      memmove(r->buf, r->buf + r->start, partial);
      r->start = 0;
      r->end = partial;
    }
    if (r->end == r->cap) {
      r->cap *= 2;
      r->buf = tb_xrealloc(r->buf, r->cap);
    }
    scan = r->end;
    long got = tb_read(r->fd, r->buf + r->end, r->cap - r->end);
    if (got < 0) {
      r->err = errno;
      return -1;
    }
    if (got == 0) r->eof = 1;
    r->end += (size_t)got;
  }
}

void tb_lines_free(tb_lines *r) {
  free(r->buf);
  r->buf = NULL;
}

size_t tb_line_content(const char *p, size_t n) {
  return (n && p[n - 1] == '\n') ? n - 1 : n;
}

int tb_split_next(const char *data, size_t len, size_t *pos, const char **p, size_t *n) {
  size_t start = *pos;
  if (start >= len) return 0;
  const char *nl = memchr(data + start, '\n', len - start);
  size_t end = nl ? (size_t)(nl - data) + 1 : len;
  *p = data + start;
  *n = end - start;
  *pos = end;
  return 1;
}
