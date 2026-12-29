/* rev [FILE] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_rev(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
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
    for (size_t i = body; i > 0; i--) tb_out_byte((unsigned char)p[i - 1]);
    tb_out_write(p + body, len - body);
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
