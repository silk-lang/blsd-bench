/* ls [-a] [-l] [-d] [PATH]... (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int all, longfmt;

typedef struct {
  const char *op;
  struct stat st;
} entry;

static int entry_cmp(const void *a, const void *b) {
  return strcmp(((const entry *)a)->op, ((const entry *)b)->op);
}

static void put_line(const char *path, const char *name, const struct stat *st) {
  if (longfmt) {
    char mode[11];
    tb_fs_mode_string(st->st_mode, mode);
    tb_out_str(mode);
    tb_out_byte(' ');
    if (S_ISDIR(st->st_mode)) tb_out_byte('-');
    else tb_out_i64((int64_t)st->st_size);
    tb_out_byte(' ');
  }
  tb_out_str(name);
  if (longfmt && S_ISLNK(st->st_mode)) {
    char *t = tb_fs_readlink(path);
    if (t) {
      tb_out_str(" -> ");
      tb_out_str(t);
      free(t);
    }
  }
  tb_out_byte('\n');
}

int toolb_cmd_ls(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int dirs_as_files = 0, c;
  while ((c = tb_opts_next(&o, "ald")) != -1) {
    if (c == '?') return 2;
    if (c == 'a') all = 1;
    if (c == 'l') longfmt = 1;
    if (c == 'd') dirs_as_files = 1;
  }
  static char *dot[] = {"."};
  char **ops = argv + o.index;
  int n = argc - o.index;
  if (n == 0) {
    ops = dot;
    n = 1;
  }
  entry *files = tb_xrealloc(NULL, (size_t)n * sizeof *files);
  entry *dirs = tb_xrealloc(NULL, (size_t)n * sizeof *dirs);
  size_t nf = 0, nd = 0;
  int status = 0;
  for (int i = 0; i < n; i++) {
    struct stat st;
    if (tb_fs_stat_report(ops[i], &st, 0) != 0) {
      status = 2;
      continue;
    }
    entry *e = S_ISDIR(st.st_mode) && !dirs_as_files ? &dirs[nd++] : &files[nf++];
    e->op = ops[i];
    e->st = st;
  }
  qsort(files, nf, sizeof *files, entry_cmp);
  qsort(dirs, nd, sizeof *dirs, entry_cmp);
  int printed = 0;
  for (size_t i = 0; i < nf; i++) {
    put_line(files[i].op, files[i].op, &files[i].st);
    printed = 1;
  }
  for (size_t i = 0; i < nd; i++) {
    const char *d = dirs[i].op;
    if (printed) tb_out_byte('\n');
    printed = 1;
    if (n > 1) {
      tb_out_str(d);
      tb_out_str(":\n");
    }
    tb_fs_list l;
    if (tb_fs_list_dir_report(d, &l) != 0) {
      status = 2;
      continue;
    }
    for (size_t k = 0; k < l.count; k++) {
      const char *name = l.names[k];
      if (name[0] == '.' && !all) continue;
      char *p = tb_fs_child(d, name);
      struct stat st;
      if (tb_fs_stat_report(p, &st, 0) != 0) status = 2;
      else put_line(p, name, &st);
      free(p);
    }
    tb_fs_list_free(&l);
  }
  free(files);
  free(dirs);
  return status;
}
