/* readlink PATH... (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_readlink(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  if (argc - o.index < 1) return tb_usage_msg("missing operand");
  int status = 0;
  for (int i = o.index; i < argc; i++) {
    char *t = tb_fs_readlink(argv[i]);
    if (!t) {
      status = 1;
      continue;
    }
    tb_out_str(t);
    tb_out_byte('\n');
    free(t);
  }
  return status;
}
