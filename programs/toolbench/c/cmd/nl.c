/* nl [-b a|t] [-w WIDTH] [-s SEP] [FILE] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_nl(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *style = "t", *warg = NULL, *sep = "\t";
  int c;
  while ((c = tb_opts_next(&o, "b:w:s:")) != -1) {
    if (c == '?') return 2;
    if (c == 'b') style = o.arg;
    if (c == 'w') warg = o.arg;
    if (c == 's') sep = o.arg;
  }
  if (strcmp(style, "t") != 0 && strcmp(style, "a") != 0) return tb_usage("invalid argument: ", style);
  int all = style[0] == 'a';
  int64_t width = 6;
  if (warg && (tb_parse_count(warg, &width) != 0 || width == 0)) return tb_usage("invalid number: ", warg);
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  int fd = tb_open_input(op);
  if (fd < 0) {
    tb_file_error(op, tb_reason(errno));
    return 2;
  }
  size_t seplen = strlen(sep);
  tb_lines r;
  tb_lines_init(&r, fd);
  const char *p;
  size_t len;
  uint64_t num = 0;
  int got;
  while ((got = tb_lines_next(&r, &p, &len)) == 1) {
    if (all || tb_line_content(p, len) > 0) {
      tb_out_u64_pad(++num, (uint64_t)width);
      tb_out_write(sep, seplen);
    } else {
      tb_out_repeat(' ', (uint64_t)width + seplen);
    }
    tb_out_write(p, len);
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
