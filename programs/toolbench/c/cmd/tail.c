/* tail [-n COUNT] [FILE] (spec/m1.md): a ring of the last COUNT lines. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

typedef struct {
  char *p;
  size_t len, cap;
} slot;

int toolb_cmd_tail(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int64_t count = 10;
  int c;
  while ((c = tb_opts_next(&o, "n:")) != -1) {
    if (c == '?') return 2;
    if (tb_parse_count(o.arg, &count) != 0) return tb_usage("invalid number: ", o.arg);
  }
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  int fd = tb_open_input(op);
  if (fd < 0) {
    tb_file_error(op, tb_reason(errno));
    return 2;
  }
  if (count == 0) {
    tb_close_input(fd);
    return 0;
  }
  /* The ring grows up to COUNT slots, so memory follows the input, not COUNT. */
  slot *ring = NULL;
  size_t ring_cap = 0, used = 0, next = 0;
  tb_lines r;
  tb_lines_init(&r, fd);
  const char *p;
  size_t len;
  int got;
  while ((got = tb_lines_next(&r, &p, &len)) == 1) {
    if ((int64_t)used < count) {
      if (used == ring_cap) {
        size_t cap = ring_cap ? ring_cap * 2 : 16;
        if ((int64_t)cap > count) cap = (size_t)count;
        ring = tb_xrealloc(ring, cap * sizeof *ring);
        memset(ring + ring_cap, 0, (cap - ring_cap) * sizeof *ring);
        ring_cap = cap;
      }
      next = used++;
    } else {
      next = (next + 1) % used;
    }
    slot *s = &ring[next];
    if (s->cap < len) {
      s->p = tb_xrealloc(s->p, len);
      s->cap = len;
    }
    memcpy(s->p, p, len);
    s->len = len;
  }
  int status = 0;
  if (got < 0) {
    tb_file_error(op, tb_reason(r.err));
    status = 2;
  } else {
    /* Oldest retained line follows `next` once the ring is full. */
    size_t start = ((int64_t)used == count) ? (next + 1) % used : 0;
    for (size_t i = 0; i < used; i++) {
      slot *s = &ring[(start + i) % used];
      tb_out_write(s->p, s->len);
    }
  }
  for (size_t i = 0; i < ring_cap; i++) free(ring[i].p);
  free(ring);
  tb_lines_free(&r);
  tb_close_input(fd);
  return status;
}
