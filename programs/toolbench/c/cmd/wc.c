/* wc [-lwc] [FILE] (spec/m1.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int is_ws(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

int toolb_cmd_wc(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int want_l = 0, want_w = 0, want_c = 0, c;
  while ((c = tb_opts_next(&o, "lwc")) != -1) {
    if (c == '?') return 2;
    if (c == 'l') want_l = 1;
    if (c == 'w') want_w = 1;
    if (c == 'c') want_c = 1;
  }
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  if (!want_l && !want_w && !want_c) want_l = want_w = want_c = 1;
  const char *op = n ? argv[o.index] : "-";
  int fd = tb_open_input(op);
  if (fd < 0) {
    tb_file_error(op, tb_reason(errno));
    return 2;
  }
  uint64_t lines = 0, words = 0, bytes = 0;
  int inword = 0;
  static unsigned char buf[65536];
  for (;;) {
    long r = tb_read(fd, buf, sizeof buf);
    if (r < 0) {
      tb_file_error(op, tb_reason(errno));
      tb_close_input(fd);
      return 2;
    }
    if (r == 0) break;
    bytes += (uint64_t)r;
    for (long i = 0; i < r; i++) {
      unsigned char b = buf[i];
      if (b == '\n') lines++;
      if (is_ws(b)) {
        inword = 0;
      } else if (!inword) {
        inword = 1;
        words++;
      }
    }
  }
  tb_close_input(fd);
  int first = 1;
  uint64_t vals[3] = {lines, words, bytes};
  int want[3] = {want_l, want_w, want_c};
  for (int i = 0; i < 3; i++) {
    if (!want[i]) continue;
    if (!first) tb_out_byte(' ');
    tb_out_u64(vals[i]);
    first = 0;
  }
  if (n) {
    tb_out_byte(' ');
    tb_out_str(op);
  }
  tb_out_byte('\n');
  return 0;
}
