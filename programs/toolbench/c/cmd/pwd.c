/* pwd (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_pwd(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  if (argc > o.index) return tb_usage("extra operand: ", argv[o.index]);
  char *cwd = tb_fs_getcwd();
  if (!cwd) {
    tb_file_error(".", tb_reason(errno));
    return 2;
  }
  tb_out_str(cwd);
  tb_out_byte('\n');
  free(cwd);
  return 0;
}
