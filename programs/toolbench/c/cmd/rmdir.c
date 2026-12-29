/* rmdir [-p] DIR... (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/opts.h"

int toolb_cmd_rmdir(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int parents = 0, c;
  while ((c = tb_opts_next(&o, "p")) != -1) {
    if (c == '?') return 2;
    parents = 1;
  }
  if (argc - o.index < 1) return tb_usage_msg("missing operand");
  int status = 0;
  for (int k = o.index; k < argc; k++) {
    const char *d = argv[k];
    if (!parents) {
      if (rmdir(d) != 0) {
        tb_file_error(d, tb_reason(errno));
        status = 2;
      }
      continue;
    }
    size_t len = strlen(d), n = len;
    while (n > 0 && d[n - 1] == '/') n--;
    if (n == 0) n = len;
    char *path = tb_xrealloc(NULL, n + 1);
    memcpy(path, d, n);
    path[n] = 0;
    for (;;) {
      if (rmdir(path) != 0) {
        tb_file_error(path, tb_reason(errno));
        status = 2;
        break;
      }
      char *slash = strrchr(path, '/');
      if (!slash) break;
      while (slash > path && slash[-1] == '/') slash--;
      *slash = 0;
      if (!path[0]) break;
    }
    free(path);
  }
  return status;
}
