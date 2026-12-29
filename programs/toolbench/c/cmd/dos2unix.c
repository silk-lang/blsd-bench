/* dos2unix [FILE] (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_dos2unix(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  tb_buf in = {0};
  if (tb_read_operand(n ? argv[o.index] : "-", &in) != 0) return 2;
  size_t i = 0;
  while (i < in.len) {
    if (in.data[i] == '\r' && i + 1 < in.len && in.data[i + 1] == '\n') {
      tb_out_byte('\n');
      i += 2;
    } else {
      tb_out_byte((unsigned char)in.data[i++]);
    }
  }
  tb_buf_free(&in);
  return 0;
}
