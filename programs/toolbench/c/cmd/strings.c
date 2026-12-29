/* strings [-n MIN] [FILE] (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_strings(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *narg = NULL;
  int c;
  while ((c = tb_opts_next(&o, "n:")) != -1) {
    if (c == '?') return 2;
    narg = o.arg;
  }
  int64_t least = 4;
  if (narg && (tb_parse_count(narg, &least) != 0 || least == 0)) return tb_usage("invalid number: ", narg);
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  tb_buf in = {0};
  if (tb_read_operand(n ? argv[o.index] : "-", &in) != 0) return 2;
  size_t run = 0;
  for (size_t i = 0; i <= in.len; i++) {
    unsigned char b = i < in.len ? (unsigned char)in.data[i] : 0;
    if ((b >= 0x20 && b <= 0x7E) || b == '\t') {
      run++;
      continue;
    }
    if (run >= (uint64_t)least) {
      tb_out_write(in.data + i - run, run);
      tb_out_byte('\n');
    }
    run = 0;
  }
  tb_buf_free(&in);
  return 0;
}
