/* column [-t] [-s SEPS] [-o OSEP] [-c WIDTH] [FILE] (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

typedef struct {
  const char *p;
  size_t n;
} span;

int toolb_cmd_column(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int table = 0, c;
  const char *seps = NULL, *osep = NULL, *carg = NULL;
  while ((c = tb_opts_next(&o, "ts:o:c:")) != -1) {
    if (c == '?') return 2;
    if (c == 't') table = 1;
    if (c == 's') seps = o.arg;
    if (c == 'o') osep = o.arg;
    if (c == 'c') carg = o.arg;
  }
  if (!table && (seps || osep)) return tb_usage_msg("missing option");
  int64_t width = 80;
  if (carg && (tb_parse_count(carg, &width) != 0 || width == 0)) return tb_usage("invalid number: ", carg);
  if (!seps) seps = " \t";
  if (!seps[0]) return tb_usage("invalid argument: ", "");
  if (!osep) osep = "  ";
  int nops = argc - o.index;
  if (nops > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  tb_buf in = {0};
  if (tb_read_operand(nops ? argv[o.index] : "-", &in) != 0) return 2;
  span *lines = NULL;
  size_t nl = 0, cap = 0, pos = 0, len;
  const char *p;
  while (tb_split_next(in.data, in.len, &pos, &p, &len)) {
    size_t body = tb_line_content(p, len);
    if (!body) continue;
    if (nl == cap) {
      cap = cap ? cap * 2 : 64;
      lines = tb_xrealloc(lines, cap * sizeof *lines);
    }
    lines[nl].p = p;
    lines[nl].n = body;
    nl++;
  }
  if (table) {
    unsigned char isep[256] = {0};
    for (const char *s = seps; *s; s++) isep[(unsigned char)*s] = 1;
    size_t *widths = NULL, nw = 0;
    /* Two passes: widths, then output. */
    for (int pass = 0; pass < 2; pass++) {
      for (size_t r = 0; r < nl; r++) {
        const char *l = lines[r].p;
        size_t n = lines[r].n, i = 0, col = 0;
        span f[2];
        int have = 0; /* fields pending output: hold one back to know the last */
        while (i < n) {
          while (i < n && isep[(unsigned char)l[i]]) i++;
          if (i >= n) break;
          size_t s = i;
          while (i < n && !isep[(unsigned char)l[i]]) i++;
          span cur = {l + s, i - s};
          if (pass == 0) {
            if (col == nw) {
              widths = tb_xrealloc(widths, (nw + 1) * sizeof *widths);
              widths[nw++] = 0;
            }
            if (cur.n > widths[col]) widths[col] = cur.n;
          } else {
            if (have) {
              tb_out_write(f[0].p, f[0].n);
              tb_out_repeat(' ', widths[col - 1] - f[0].n);
              tb_out_str(osep);
            }
            f[0] = cur;
            have = 1;
          }
          col++;
        }
        if (pass == 1 && have) {
          tb_out_write(f[0].p, f[0].n);
          tb_out_byte('\n');
        }
      }
    }
    free(widths);
  } else if (nl) {
    size_t maxlen = 0;
    for (size_t r = 0; r < nl; r++)
      if (lines[r].n > maxlen) maxlen = lines[r].n;
    size_t w = (maxlen + 7) / 8 * 8;
    size_t cols = (uint64_t)width / w;
    if (cols < 1) cols = 1;
    size_t nrows = (nl + cols - 1) / cols;
    for (size_t r = 0; r < nrows; r++) {
      size_t last = r;
      for (size_t cc = 0; cc < cols; cc++)
        if (cc * nrows + r < nl) last = cc * nrows + r;
      for (size_t cc = 0; cc < cols; cc++) {
        size_t k = cc * nrows + r;
        if (k >= nl) continue;
        tb_out_write(lines[k].p, lines[k].n);
        if (k != last) tb_out_repeat(' ', w - lines[k].n);
      }
      tb_out_byte('\n');
    }
  }
  free(lines);
  tb_buf_free(&in);
  return 0;
}
