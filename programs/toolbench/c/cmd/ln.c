/* ln [-s] [-f] TARGET... [DEST] (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"

int toolb_cmd_ln(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int sym = 0, force = 0, c;
  while ((c = tb_opts_next(&o, "sf")) != -1) {
    if (c == '?') return 2;
    if (c == 's') sym = 1;
    if (c == 'f') force = 1;
  }
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  char **dests;
  int pairs;
  if (n == 1) {
    dests = tb_xrealloc(NULL, sizeof *dests);
    dests[0] = tb_fs_last_component(argv[o.index]);
    pairs = 1;
  } else {
    dests = tb_fs_dest_pairs(n, argv + o.index);
    if (!dests) return 2;
    pairs = n - 1;
  }
  int status = 0;
  for (int i = 0; i < pairs; i++) {
    const char *t = argv[o.index + i], *d = dests[i];
    if (force) {
      struct stat st;
      if (lstat(d, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
          tb_file_error(d, tb_reason(EISDIR));
          status = 2;
          continue;
        }
        if (unlink(d) != 0) {
          tb_file_error(d, tb_reason(errno));
          status = 2;
          continue;
        }
      }
    }
    int rc = sym ? symlink(t, d) : linkat(AT_FDCWD, t, AT_FDCWD, d, 0);
    if (rc != 0) {
      int e = errno;
      tb_file_error(sym || e == EEXIST ? d : t, tb_reason(e));
      status = 2;
    }
  }
  tb_fs_dest_free(dests, pairs);
  return status;
}
