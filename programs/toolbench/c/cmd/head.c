/* head [-n COUNT] [FILE] (spec/m1.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_head(int argc, char **argv) {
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
  int status = 0;
  if (count > 0) {
    tb_lines r;
    tb_lines_init(&r, fd);
    const char *p;
    size_t len;
    int64_t k = 0;
    int got;
    while (k < count && (got = tb_lines_next(&r, &p, &len)) == 1) {
      tb_out_write(p, len);
      k++;
    }
    if (k < count && got < 0) {
      tb_file_error(op, tb_reason(r.err));
      status = 2;
    }
    tb_lines_free(&r);
  }
  tb_close_input(fd);
  return status;
}
