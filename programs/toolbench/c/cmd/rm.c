/* rm [-r] [-f] PATH... (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"

int toolb_cmd_rm(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int rec = 0, force = 0, c;
  while ((c = tb_opts_next(&o, "rf")) != -1) {
    if (c == '?') return 2;
    if (c == 'r') rec = 1;
    if (c == 'f') force = 1;
  }
  if (argc - o.index < 1 && !force) return tb_usage_msg("missing operand");
  int status = 0;
  for (int k = o.index; k < argc; k++) {
    const char *p = argv[k];
    if (p[0]) {
      char *last = tb_fs_last_component(p);
      int refuse = p[strspn(p, "/")] == 0 || strcmp(last, ".") == 0 || strcmp(last, "..") == 0;
      free(last);
      if (refuse) {
        tb_file_error(p, "refusing to remove");
        status = 2;
        continue;
      }
    }
    struct stat st;
    if (lstat(p, &st) != 0) {
      if (!(force && errno == ENOENT)) {
        tb_file_error(p, tb_reason(errno));
        status = 2;
      }
      continue;
    }
    if (S_ISDIR(st.st_mode)) {
      if (!rec) {
        tb_file_error(p, tb_reason(EISDIR));
        status = 2;
        continue;
      }
      if (tb_fs_remove_tree(p, force) != 0) status = 2;
      continue;
    }
    if (unlink(p) != 0) {
      tb_file_error(p, tb_reason(errno));
      status = 2;
    }
  }
  return status;
}
