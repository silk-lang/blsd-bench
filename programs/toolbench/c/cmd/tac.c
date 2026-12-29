/* tac [FILE] (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_tac(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  tb_buf in = {0};
  if (tb_read_operand(n ? argv[o.index] : "-", &in) != 0) return 2;
  size_t *starts = NULL, count = 0, cap = 0, pos = 0;
  const char *p;
  size_t len;
  while (tb_split_next(in.data, in.len, &pos, &p, &len)) {
    if (count == cap) {
      cap = cap ? cap * 2 : 64;
      starts = tb_xrealloc(starts, cap * sizeof *starts);
    }
    starts[count++] = (size_t)(p - in.data);
  }
  size_t end = in.len;
  for (size_t k = count; k > 0; k--) {
    tb_out_write(in.data + starts[k - 1], end - starts[k - 1]);
    end = starts[k - 1];
  }
  free(starts);
  tb_buf_free(&in);
  return 0;
}
