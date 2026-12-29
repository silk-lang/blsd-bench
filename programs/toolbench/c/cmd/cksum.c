/* cksum [FILE]... (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>

#include "toolb/diag.h"
#include "toolb/digest.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_cksum(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  static char *dash[] = {"-"};
  char **ops = argv + o.index;
  int n = argc - o.index, named = n > 0;
  if (n == 0) {
    ops = dash;
    n = 1;
  }
  int status = 0;
  static unsigned char buf[65536];
  for (int i = 0; i < n; i++) {
    int fd = tb_open_input(ops[i]);
    if (fd < 0) {
      tb_file_error(ops[i], tb_reason(errno));
      status = 2;
      continue;
    }
    tb_cksum_ctx ctx;
    tb_cksum_init(&ctx);
    int ok = 1;
    for (;;) {
      long r = tb_read(fd, buf, sizeof buf);
      if (r < 0) {
        tb_file_error(ops[i], tb_reason(errno));
        status = 2;
        ok = 0;
        break;
      }
      if (r == 0) break;
      tb_cksum_update(&ctx, buf, (size_t)r);
    }
    tb_close_input(fd);
    if (!ok) continue;
    tb_out_u64(tb_cksum_final(&ctx));
    tb_out_byte(' ');
    tb_out_u64(ctx.len);
    if (named) {
      tb_out_byte(' ');
      tb_out_str(ops[i]);
    }
    tb_out_byte('\n');
  }
  return status;
}
