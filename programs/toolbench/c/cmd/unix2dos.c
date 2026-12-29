/* unix2dos [FILE] (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_unix2dos(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  tb_buf in = {0};
  if (tb_read_operand(n ? argv[o.index] : "-", &in) != 0) return 2;
  for (size_t i = 0; i < in.len; i++) {
    if (in.data[i] == '\n' && !(i > 0 && in.data[i - 1] == '\r')) tb_out_byte('\r');
    tb_out_byte((unsigned char)in.data[i]);
  }
  tb_buf_free(&in);
  return 0;
}
