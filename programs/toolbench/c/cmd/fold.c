/* fold [-s] [-w WIDTH] [FILE] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_fold(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *warg = NULL;
  int spaces = 0, c;
  while ((c = tb_opts_next(&o, "sw:")) != -1) {
    if (c == '?') return 2;
    if (c == 's') spaces = 1;
    if (c == 'w') warg = o.arg;
  }
  int64_t w = 80;
  if (warg && (tb_parse_count(warg, &w) != 0 || w == 0)) return tb_usage("invalid number: ", warg);
  size_t width = (size_t)w;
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
    size_t body = tb_line_content(p, len);
    const char *end = p + len;
    while (body > width) {
      size_t cut = width;
      if (spaces) {
        for (size_t i = width; i > 0; i--) {
          if (p[i - 1] == ' ') {
            cut = i;
            break;
          }
        }
      }
      tb_out_write(p, cut);
      tb_out_byte('\n');
      p += cut;
      body -= cut;
    }
    tb_out_write(p, (size_t)(end - p));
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
