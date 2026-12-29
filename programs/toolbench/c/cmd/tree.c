/* tree [-a] [-d] [PATH] (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* UTF-8 box drawing: U+251C/U+2514 + two U+2500 + space; U+2502 + 3 spaces. */
#define TEE "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80 "
#define ELBOW "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80 "
#define BAR "\xe2\x94\x82   "

static int all, dirs_only;
static uint64_t ndirs, nfiles;

static void summary(void) {
  tb_out_byte('\n');
  tb_out_u64(ndirs);
  tb_out_str(ndirs == 1 ? " directory" : " directories");
  if (!dirs_only) {
    tb_out_str(", ");
    tb_out_u64(nfiles);
    tb_out_str(nfiles == 1 ? " file" : " files");
  }
  tb_out_byte('\n');
}

typedef struct {
  const char *name;
  char *path;
  struct stat st;
} shown_t;

static void walk(const char *path, tb_buf *prefix) {
  tb_fs_list l;
  if (tb_fs_list_dir(path, &l) != 0) return;
  shown_t *shown = tb_xrealloc(NULL, (l.count ? l.count : 1) * sizeof *shown);
  size_t ns = 0;
  for (size_t k = 0; k < l.count; k++) {
    const char *n = l.names[k];
    if (n[0] == '.' && !all) continue;
    char *p = tb_fs_child(path, n);
    struct stat st;
    if (lstat(p, &st) != 0 || (dirs_only && !S_ISDIR(st.st_mode))) {
      free(p);
      continue;
    }
    shown[ns].name = n;
    shown[ns].path = p;
    shown[ns].st = st;
    ns++;
  }
  size_t mark = prefix->len;
  for (size_t k = 0; k < ns; k++) {
    int last = k + 1 == ns;
    if (prefix->len) tb_out_write(prefix->data, prefix->len);
    tb_out_str(last ? ELBOW : TEE);
    tb_out_str(shown[k].name);
    if (S_ISLNK(shown[k].st.st_mode)) {
      char *t = tb_fs_readlink(shown[k].path);
      if (t) {
        tb_out_str(" -> ");
        tb_out_str(t);
        free(t);
      }
    }
    tb_out_byte('\n');
    if (S_ISDIR(shown[k].st.st_mode)) {
      ndirs++;
      const char *add = last ? "    " : BAR;
      tb_buf_push(prefix, add, strlen(add));
      walk(shown[k].path, prefix);
      prefix->len = mark;
    } else {
      nfiles++;
    }
  }
  for (size_t k = 0; k < ns; k++) free(shown[k].path);
  free(shown);
  tb_fs_list_free(&l);
}

int toolb_cmd_tree(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int c;
  while ((c = tb_opts_next(&o, "ad")) != -1) {
    if (c == '?') return 2;
    if (c == 'a') all = 1;
    if (c == 'd') dirs_only = 1;
  }
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *root = n ? argv[o.index] : ".";
  struct stat st;
  if (lstat(root, &st) != 0 || !S_ISDIR(st.st_mode)) {
    tb_out_str(root);
    tb_out_str("  [error opening dir]\n");
    summary();
    return 2;
  }
  tb_out_str(root);
  tb_out_byte('\n');
  tb_buf prefix = {0};
  walk(root, &prefix);
  tb_buf_free(&prefix);
  summary();
  return 0;
}
