/* link FILE1 FILE2 (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/opts.h"

int toolb_cmd_link(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n < 2) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  const char *a = argv[o.index], *b = argv[o.index + 1];
  if (linkat(AT_FDCWD, a, AT_FDCWD, b, 0) != 0) {
    int e = errno;
    tb_file_error(e == EEXIST ? b : a, tb_reason(e));
    return 2;
  }
  return 0;
}
