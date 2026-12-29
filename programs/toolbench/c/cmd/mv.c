/* mv SRC... DEST (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"

int toolb_cmd_mv(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  char **dests = tb_fs_dest_pairs(n, argv + o.index);
  if (!dests) return 2;
  int status = 0;
  for (int i = 0; i < n - 1; i++) {
    const char *src = argv[o.index + i];
    if (rename(src, dests[i]) == 0) continue;
    if (errno != EXDEV) {
      tb_file_error(src, tb_reason(errno));
      status = 2;
      continue;
    }
    /* Across file systems: copy as cp -r -p, then remove the source. */
    if (tb_fs_copy(src, dests[i], 1, 1) != 0) {
      status = 2;
      continue;
    }
    struct stat st;
    if (lstat(src, &st) == 0 && S_ISDIR(st.st_mode)) {
      if (tb_fs_remove_tree(src, 0) != 0) status = 2;
    } else if (unlink(src) != 0) {
      tb_file_error(src, tb_reason(errno));
      status = 2;
    }
  }
  tb_fs_dest_free(dests, n - 1);
  return status;
}
