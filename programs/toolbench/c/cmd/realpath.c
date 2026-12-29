/* realpath PATH... (spec/standard.md); resolution is tb_fs_realpath in strict
 * mode (POSIX base, no XSI realpath(3)). */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_realpath(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  int status = 0;
  for (int i = o.index; i < argc; i++) {
    const char *op = argv[i];
    size_t len = strlen(op);
    char *res = NULL;
    int err = 0;
    if (len == 0) {
      err = ENOENT;
    } else {
      res = tb_fs_realpath(op, 1, &err);
      if (res && op[len - 1] == '/') {
        struct stat st;
        if (stat(res, &st) != 0 || !S_ISDIR(st.st_mode)) err = ENOTDIR;
      }
    }
    if (err) {
      tb_file_error(op, tb_reason(err));
      status = 2;
    } else {
      tb_out_str(res);
      tb_out_byte('\n');
    }
    free(res);
  }
  return status;
}
