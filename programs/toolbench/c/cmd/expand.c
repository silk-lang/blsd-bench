/* expand [-t N] [FILE] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_expand(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *targ = NULL;
  int c;
  while ((c = tb_opts_next(&o, "t:")) != -1) {
    if (c == '?') return 2;
    targ = o.arg;
  }
  int64_t tab = 8;
  if (targ && (tb_parse_count(targ, &tab) != 0 || tab == 0)) return tb_usage("invalid number: ", targ);
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  int fd = tb_open_input(op);
  if (fd < 0) {
    tb_file_error(op, tb_reason(errno));
    return 2;
  }
  uint64_t t = (uint64_t)tab, col = 0;
  static unsigned char buf[65536];
  int status = 0;
  for (;;) {
    long r = tb_read(fd, buf, sizeof buf);
    if (r < 0) {
      tb_file_error(op, tb_reason(errno));
      status = 2;
      break;
    }
    if (r == 0) break;
    long run = 0; /* start of bytes copied unchanged */
    for (long i = 0; i < r; i++) {
      unsigned char b = buf[i];
      if (b == '\t') {
        tb_out_write(buf + run, (size_t)(i - run));
        run = i + 1;
        uint64_t k = t - col % t;
        tb_out_repeat(' ', k);
        col += k;
      } else {
        col = b == '\n' ? 0 : col + 1;
      }
    }
    tb_out_write(buf + run, (size_t)(r - run));
  }
  tb_close_input(fd);
  return status;
}
