/* chmod [-R] MODE PATH... (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"

static int status;

static void chmod_one(const char *path, const struct stat *st, const tb_fs_mode *mode) {
  if (chmod(path, tb_fs_apply_mode(mode, st->st_mode & 07777, S_ISDIR(st->st_mode))) != 0) {
    tb_file_error(path, tb_reason(errno));
    status = 2;
  }
}

static void chmod_below(const char *path, const tb_fs_mode *mode) {
  tb_fs_list l;
  if (tb_fs_list_dir_report(path, &l) != 0) {
    status = 2;
    return;
  }
  for (size_t i = 0; i < l.count; i++) {
    char *c = tb_fs_child(path, l.names[i]);
    struct stat st;
    if (lstat(c, &st) != 0) {
      tb_file_error(c, tb_reason(errno));
      status = 2;
    } else if (!S_ISLNK(st.st_mode)) {
      chmod_one(c, &st, mode);
      if (S_ISDIR(st.st_mode)) chmod_below(c, mode);
    }
    free(c);
  }
  tb_fs_list_free(&l);
}

int toolb_cmd_chmod(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int rec = 0, c;
  while ((c = tb_opts_next(&o, "R")) != -1) {
    if (c == '?') return 2;
    rec = 1;
  }
  if (argc - o.index < 2) return tb_usage_msg("missing operand");
  tb_fs_mode mode;
  if (tb_fs_parse_mode(argv[o.index], &mode) != 0) return tb_usage("invalid argument: ", argv[o.index]);
  status = 0;
  for (int k = o.index + 1; k < argc; k++) {
    struct stat st;
    if (stat(argv[k], &st) != 0) {
      tb_file_error(argv[k], tb_reason(errno));
      status = 2;
      continue;
    }
    chmod_one(argv[k], &st, &mode);
    if (rec && S_ISDIR(st.st_mode)) chmod_below(argv[k], &mode);
  }
  tb_fs_mode_free(&mode);
  return status;
}
