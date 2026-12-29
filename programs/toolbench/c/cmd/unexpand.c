/* unexpand [-a] [-t N] [FILE] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int is_blank(char c) { return c == ' ' || c == '\t'; }

int toolb_cmd_unexpand(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *targ = NULL;
  int allruns = 0, c;
  while ((c = tb_opts_next(&o, "at:")) != -1) {
    if (c == '?') return 2;
    if (c == 'a') allruns = 1;
    if (c == 't') targ = o.arg;
  }
  int64_t tab = 8;
  if (targ && (tb_parse_count(targ, &tab) != 0 || tab == 0)) return tb_usage("invalid number: ", targ);
  uint64_t t = (uint64_t)tab;
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  int fd = tb_open_input(op);
  if (fd < 0) {
    tb_file_error(op, tb_reason(errno));
    return 2;
  }
  tb_lines r;
  tb_lines_init(&r, fd);
  const char *p;
  size_t len;
  int got;
  while ((got = tb_lines_next(&r, &p, &len)) == 1) {
    uint64_t col = 0;
    int first = 1;
    size_t i = 0, copied = 0; /* p[copied..i) is pending unchanged output */
    while (i < len) {
      if (is_blank(p[i]) && (allruns || first)) {
        size_t j = i;
        uint64_t c0 = col, c1 = col;
        while (j < len && is_blank(p[j])) {
          c1 = p[j] == '\t' ? c1 + (t - c1 % t) : c1 + 1;
          j++;
        }
        uint64_t stops = c1 / t - c0 / t;
        if (!(j - i == 1 && p[i] == ' ') && stops > 0) {
          tb_out_write(p + copied, i - copied);
          tb_out_repeat('\t', stops);
          tb_out_repeat(' ', c1 - c1 / t * t);
          copied = j;
        }
        col = c1;
        i = j;
        first = 0;
        continue;
      }
      first = 0;
      col = p[i] == '\n' ? 0 : col + 1;
      i++;
    }
    tb_out_write(p + copied, len - copied);
  }
  int status = 0;
  if (got < 0) {
    tb_file_error(op, tb_reason(r.err));
    status = 2;
  }
  tb_lines_free(&r);
  tb_close_input(fd);
  return status;
}
