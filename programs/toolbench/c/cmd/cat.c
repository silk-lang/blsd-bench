/* cat [FILE]... (spec/m1.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_cat(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  static char *dash[] = {"-"};
  char **ops = argv + o.index;
  int n = argc - o.index;
  if (n == 0) {
    ops = dash;
    n = 1;
  }
  int status = 0;
  static char buf[65536];
  for (int i = 0; i < n; i++) {
    int fd = tb_open_input(ops[i]);
    if (fd < 0) {
      tb_file_error(ops[i], tb_reason(errno));
      status = 2;
      continue;
    }
    for (;;) {
      long r = tb_read(fd, buf, sizeof buf);
      if (r < 0) {
        tb_file_error(ops[i], tb_reason(errno));
        status = 2;
        break;
      }
      if (r == 0) break;
      tb_out_write(buf, (size_t)r);
    }
    tb_close_input(fd);
  }
  return status;
}
