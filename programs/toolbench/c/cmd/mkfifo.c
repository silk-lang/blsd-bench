/* mkfifo [-m MODE] NAME... (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"

int toolb_cmd_mkfifo(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *marg = NULL;
  int c;
  while ((c = tb_opts_next(&o, "m:")) != -1) {
    if (c == '?') return 2;
    marg = o.arg;
  }
  tb_fs_mode mode;
  if (marg && tb_fs_parse_mode(marg, &mode) != 0) return tb_usage("invalid argument: ", marg);
  if (argc - o.index < 1) {
    if (marg) tb_fs_mode_free(&mode);
    return tb_usage_msg("missing operand");
  }
  int status = 0;
  for (int k = o.index; k < argc; k++) {
    if (mkfifo(argv[k], 0666) != 0) {
      tb_file_error(argv[k], tb_reason(errno));
      status = 2;
      continue;
    }
    if (marg && chmod(argv[k], tb_fs_apply_mode(&mode, 0666, 0)) != 0) {
      tb_file_error(argv[k], tb_reason(errno));
      status = 2;
    }
  }
  if (marg) tb_fs_mode_free(&mode);
  return status;
}
