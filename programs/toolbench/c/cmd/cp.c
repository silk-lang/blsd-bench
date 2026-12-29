/* cp [-r] [-p] SRC... DEST (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include "toolb/fsx.h"
#include "toolb/opts.h"

int toolb_cmd_cp(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int rec = 0, keep = 0, c;
  while ((c = tb_opts_next(&o, "rp")) != -1) {
    if (c == '?') return 2;
    if (c == 'r') rec = 1;
    if (c == 'p') keep = 1;
  }
  int n = argc - o.index;
  char **dests = tb_fs_dest_pairs(n, argv + o.index);
  if (!dests) return 2;
  int status = 0;
  for (int i = 0; i < n - 1; i++)
    if (tb_fs_copy(argv[o.index + i], dests[i], rec, keep) != 0) status = 2;
  tb_fs_dest_free(dests, n - 1);
  return status;
}
