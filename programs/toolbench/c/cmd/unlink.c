/* unlink FILE (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/opts.h"

int toolb_cmd_unlink(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  if (unlink(argv[o.index]) != 0) {
    tb_file_error(argv[o.index], tb_reason(errno));
    return 2;
  }
  return 0;
}
