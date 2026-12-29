#ifndef TOOLB_LINES_H
#define TOOLB_LINES_H
#include <stddef.h>

/* Line reader over an fd; a line keeps its LF, the last may lack one. */
typedef struct {
  int fd;
  char *buf;
  size_t cap, start, end;
  int eof;
  int err;
} tb_lines;

void tb_lines_init(tb_lines *r, int fd);
/* 1: (*p, *n) is the next line (valid until the next call); 0: end of input;
 * -1: read error (errno value in r->err). */
int tb_lines_next(tb_lines *r, const char **p, size_t *n);
void tb_lines_free(tb_lines *r);

/* Length of a line's content: n without a final LF. */
size_t tb_line_content(const char *p, size_t n);
/* Lines of an in-memory buffer: 1 and the next line (with its LF) starting
 * at *pos, which advances; 0 at the end. */
int tb_split_next(const char *data, size_t len, size_t *pos, const char **p, size_t *n);

#endif
