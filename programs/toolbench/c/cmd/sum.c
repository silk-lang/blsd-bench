/* sum [-r | -s] [FILE]... (spec/full.md section 4) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/digest.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* v in decimal, zero-padded (zero) or space-padded to width. */
static void put_padded(uint64_t v, size_t width, int zero) {
  char d[21];
  size_t n = tb_format_u64(v, d);
  for (size_t k = n; k < width; k++) tb_out_byte(zero ? '0' : ' ');
  tb_out_write(d, n);
}

int toolb_cmd_sum(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int bsd = 0, sysv = 0, c;
  while ((c = tb_opts_next(&o, "rs")) != -1) {
    if (c == '?') return 2;
    if (c == 'r') bsd = 1;
    if (c == 's') sysv = 1;
  }
  if (bsd && sysv) return tb_usage_msg("conflicting options");
  int given = o.index < argc;
  char *dash[] = {"-"};
  char **ops = given ? argv + o.index : dash;
  int nops = given ? argc - o.index : 1;
  int status = 0;
  static unsigned char buf[65536];
  for (int k = 0; k < nops; k++) {
    const char *op = ops[k];
    int fd = tb_open_input(op);
    uint32_t sum = 0;
    uint64_t total = 0;
    long r = fd < 0 ? -1 : 0;
    while (fd >= 0 && (r = tb_read(fd, buf, sizeof buf)) > 0) {
      sum = sysv ? tb_sysv_sum_update(sum, buf, (size_t)r) : tb_bsd_sum_update(sum, buf, (size_t)r);
      total += (uint64_t)r;
    }
    int e = errno;
    if (fd >= 0) tb_close_input(fd);
    if (r < 0) {
      tb_file_error(op, tb_reason(e));
      status = 2;
      continue;
    }
    if (sysv) {
      put_padded(tb_sysv_final(sum), 0, 0);
      tb_out_byte(' ');
      put_padded((total + 511) / 512, 0, 0);
    } else {
      put_padded(sum, 5, 1);
      tb_out_byte(' ');
      put_padded((total + 1023) / 1024, 5, 0);
    }
    if (given) {
      tb_out_byte(' ');
      tb_out_str(op);
    }
    tb_out_byte('\n');
  }
  return status;
}
