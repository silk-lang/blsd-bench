/* cut -b LIST | -f LIST [-d SEP] [-s] [FILE] (spec/small.md) */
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

/* A range of 1-based positions; hi is INT64_MAX for an open end. */
typedef struct {
  int64_t lo, hi;
} range;

static int range_cmp(const void *pa, const void *pb) {
  const range *a = pa, *b = pb;
  return a->lo < b->lo ? -1 : a->lo > b->lo ? 1 : 0;
}

/* One list number: a count >= 1. */
static int list_number(const char *s, size_t n, int64_t *out) {
  char tmp[20];
  if (n == 0 || n > 18) return -1;
  memcpy(tmp, s, n);
  tmp[n] = 0;
  if (tb_parse_count(tmp, out) != 0 || *out == 0) return -1;
  return 0;
}

/* Parses LIST into sorted, merged ranges; returns the count or -1. */
static long parse_list(const char *s, range **out) {
  size_t len = strlen(s);
  if (len == 0) return -1;
  range *rs = NULL;
  size_t n = 0;
  size_t i = 0;
  for (;;) {
    const char *comma = memchr(s + i, ',', len - i);
    size_t end = comma ? (size_t)(comma - s) : len;
    const char *part = s + i;
    size_t plen = end - i;
    const char *dash = memchr(part, '-', plen);
    range r;
    if (dash) {
      size_t alen = (size_t)(dash - part), blen = plen - alen - 1;
      if (alen == 0 && blen == 0) goto bad;
      r.lo = 1;
      r.hi = INT64_MAX;
      if (alen && list_number(part, alen, &r.lo) != 0) goto bad;
      if (blen && list_number(dash + 1, blen, &r.hi) != 0) goto bad;
      if (r.lo > r.hi) goto bad;
    } else {
      if (list_number(part, plen, &r.lo) != 0) goto bad;
      r.hi = r.lo;
    }
    rs = tb_xrealloc(rs, (n + 1) * sizeof *rs);
    rs[n++] = r;
    if (!comma) break;
    i = end + 1;
  }
  qsort(rs, n, sizeof *rs, range_cmp);
  size_t m = 0;
  for (size_t k = 0; k < n; k++) {
    if (m && rs[k].lo <= rs[m - 1].hi + (rs[m - 1].hi < INT64_MAX ? 1 : 0)) {
      if (rs[k].hi > rs[m - 1].hi) rs[m - 1].hi = rs[k].hi;
    } else {
      rs[m++] = rs[k];
    }
  }
  *out = rs;
  return (long)m;
bad:
  free(rs);
  return -1;
}

int toolb_cmd_cut(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *barg = NULL, *farg = NULL, *darg = NULL;
  int suppress = 0, c;
  while ((c = tb_opts_next(&o, "sb:f:d:")) != -1) {
    if (c == '?') return 2;
    if (c == 's') suppress = 1;
    if (c == 'b') barg = o.arg;
    if (c == 'f') farg = o.arg;
    if (c == 'd') darg = o.arg;
  }
  if (barg && farg) return tb_usage_msg("conflicting options");
  if (!barg && !farg) return tb_usage_msg("missing option");
  const char *list = barg ? barg : farg;
  range *rs;
  long nr = parse_list(list, &rs);
  if (nr < 0) return tb_usage("invalid argument: ", list);
  char sep = '\t';
  if (darg) {
    if (darg[0] == 0 || darg[1] != 0) {
      free(rs);
      return tb_usage("invalid argument: ", darg);
    }
    sep = darg[0];
  }
  int n = argc - o.index;
  if (n > 1) {
    free(rs);
    return tb_usage("extra operand: ", argv[o.index + 1]);
  }
  const char *op = n ? argv[o.index] : "-";
  int fd = tb_open_input(op);
  if (fd < 0) {
    free(rs);
    tb_file_error(op, tb_reason(errno));
    return 2;
  }
  tb_lines r;
  tb_lines_init(&r, fd);
  const char *p;
  size_t len;
  int got;
  while ((got = tb_lines_next(&r, &p, &len)) == 1) {
    size_t body = tb_line_content(p, len);
    if (barg) {
      for (long k = 0; k < nr; k++) {
        if ((uint64_t)rs[k].lo > body) break;
        size_t lo = (size_t)rs[k].lo - 1;
        size_t hi = (uint64_t)rs[k].hi > body ? body : (size_t)rs[k].hi;
        tb_out_write(p + lo, hi - lo);
      }
      tb_out_byte('\n');
      continue;
    }
    if (!memchr(p, sep, body)) {
      if (!suppress) {
        tb_out_write(p, body);
        tb_out_byte('\n');
      }
      continue;
    }
    int64_t field = 1;
    long k = 0;
    int first = 1;
    size_t i = 0;
    for (;;) {
      const char *s = memchr(p + i, sep, body - i);
      size_t end = s ? (size_t)(s - p) : body;
      while (k < nr && rs[k].hi < field) k++;
      if (k >= nr) break;
      if (rs[k].lo <= field) {
        if (!first) tb_out_byte(sep);
        tb_out_write(p + i, end - i);
        first = 0;
      }
      if (!s) break;
      i = end + 1;
      field++;
    }
    tb_out_byte('\n');
  }
  int status = 0;
  if (got < 0) {
    tb_file_error(op, tb_reason(r.err));
    status = 2;
  }
  free(rs);
  tb_lines_free(&r);
  tb_close_input(fd);
  return status;
}
