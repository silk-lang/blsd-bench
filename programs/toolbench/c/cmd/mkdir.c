/* mkdir [-p] [-m MODE] DIR... (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"

int toolb_cmd_mkdir(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int parents = 0, c;
  const char *marg = NULL;
  while ((c = tb_opts_next(&o, "pm:")) != -1) {
    if (c == '?') return 2;
    if (c == 'p') parents = 1;
    if (c == 'm') marg = o.arg;
  }
  tb_fs_mode mode;
  if (marg && tb_fs_parse_mode(marg, &mode) != 0) return tb_usage("invalid argument: ", marg);
  if (argc - o.index < 1) {
    if (marg) tb_fs_mode_free(&mode);
    return tb_usage_msg("missing operand");
  }
  int status = 0;
  for (int k = o.index; k < argc; k++) {
    char *d = argv[k];
    size_t len = strlen(d);
    if (parents) {
      int bad = 0;
      for (size_t i = 1; i < len; i++) {
        if (d[i] != '/' || d[i - 1] == '/' || d[i + strspn(d + i, "/")] == 0) continue;
        d[i] = 0;
        int rc = mkdir(d, 0777), e = errno;
        d[i] = '/';
        if (rc != 0 && e != EEXIST) {
          tb_file_error(d, tb_reason(e));
          bad = 1;
          break;
        }
      }
      if (bad) {
        status = 2;
        continue;
      }
    }
    if (mkdir(d, 0777) != 0) {
      int e = errno;
      if (parents && e == EEXIST && tb_fs_is_dir(d)) continue;
      tb_file_error(d, tb_reason(e));
      status = 2;
      continue;
    }
    if (marg && chmod(d, tb_fs_apply_mode(&mode, 0777, 1)) != 0) {
      tb_file_error(d, tb_reason(errno));
      status = 2;
    }
  }
  if (marg) tb_fs_mode_free(&mode);
  return status;
}
