/* du [-a] [-s] [PATH]... (spec/standard.md): apparent sizes in bytes. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int all, summary, status;

static void put(uint64_t size, const char *path) {
  tb_out_u64(size);
  tb_out_byte('\t');
  tb_out_str(path);
  tb_out_byte('\n');
}

static uint64_t walk(const char *path, const struct stat *st, int top) {
  if (!S_ISDIR(st->st_mode)) {
    uint64_t size = S_ISREG(st->st_mode) || S_ISLNK(st->st_mode) ? (uint64_t)st->st_size : 0;
    if (top || all) put(size, path);
    return size;
  }
  uint64_t total = 0;
  tb_fs_list l;
  if (tb_fs_list_dir_report(path, &l) != 0) {
    status = 2;
  } else {
    for (size_t k = 0; k < l.count; k++) {
      char *p = tb_fs_child(path, l.names[k]);
      struct stat cs;
      if (tb_fs_stat_report(p, &cs, 0) != 0) status = 2;
      else total += walk(p, &cs, 0);
      free(p);
    }
    tb_fs_list_free(&l);
  }
  if (top || !summary) put(total, path);
  return total;
}

int toolb_cmd_du(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int c;
  while ((c = tb_opts_next(&o, "as")) != -1) {
    if (c == '?') return 2;
    if (c == 'a') all = 1;
    if (c == 's') summary = 1;
  }
  if (all && summary) return tb_usage_msg("conflicting options");
  static char *dot[] = {"."};
  char **ops = argv + o.index;
  int n = argc - o.index;
  if (n == 0) {
    ops = dot;
    n = 1;
  }
  for (int i = 0; i < n; i++) {
    struct stat st;
    if (tb_fs_stat_report(ops[i], &st, 0) != 0) status = 2;
    else walk(ops[i], &st, 1);
  }
  return status;
}
