/* find [PATH]... [EXPRESSION] (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/numconv.h"
#include "toolb/stream.h"

enum { T_NAME, T_TYPE, T_EMPTY };

typedef struct {
  int kind;
  const char *arg;
} test_t;

static test_t *tests;
static int ntests;
static int64_t mindepth, maxdepth = -1; /* -1: unbounded */
static int status;

/* Glob match of pat[pi..] against name[ni..] (spec/standard.md section 1). */
static int match(const char *pat, size_t pl, size_t pi, const char *name, size_t nl, size_t ni) {
  while (pi < pl) {
    unsigned char c = (unsigned char)pat[pi];
    if (c == '*') {
      while (pi < pl && pat[pi] == '*') pi++;
      if (pi == pl) return 1;
      for (size_t k = ni; k <= nl; k++)
        if (match(pat, pl, pi, name, nl, k)) return 1;
      return 0;
    }
    if (ni >= nl) return 0;
    unsigned char b = (unsigned char)name[ni];
    if (c == '?') {
      pi++;
      ni++;
      continue;
    }
    if (c == '[') {
      size_t end = pi + 1;
      if (end < pl && (pat[end] == '!' || pat[end] == '^')) end++;
      if (end < pl && pat[end] == ']') end++;
      while (end < pl && pat[end] != ']') end++;
      if (end < pl) {
        const unsigned char *body = (const unsigned char *)pat + pi + 1;
        size_t blen = end - pi - 1;
        int neg = blen > 0 && (body[0] == '!' || body[0] == '^');
        if (neg) {
          body++;
          blen--;
        }
        int hit = 0;
        for (size_t k = 0; k < blen;) {
          if (k + 2 < blen && body[k + 1] == '-') {
            if (body[k] <= b && b <= body[k + 2]) hit = 1;
            k += 3;
          } else {
            if (body[k] == b) hit = 1;
            k++;
          }
        }
        if (hit == neg) return 0;
        pi = end + 1;
        ni++;
        continue;
      }
    }
    if (c == '\\' && pi + 1 < pl) c = (unsigned char)pat[++pi];
    if (c != b) return 0;
    pi++;
    ni++;
  }
  return ni == nl;
}

static int glob_match(const char *pat, const char *name) {
  return match(pat, strlen(pat), 0, name, strlen(name), 0);
}

static int ok(const char *path, const char *name, const struct stat *st) {
  for (int k = 0; k < ntests; k++) {
    const test_t *t = &tests[k];
    if (t->kind == T_NAME && !glob_match(t->arg, name)) return 0;
    if (t->kind == T_TYPE) {
      char w = t->arg[0];
      if (w == 'f' && !S_ISREG(st->st_mode)) return 0;
      if (w == 'd' && !S_ISDIR(st->st_mode)) return 0;
      if (w == 'l' && !S_ISLNK(st->st_mode)) return 0;
    }
    if (t->kind == T_EMPTY) {
      if (S_ISREG(st->st_mode)) {
        if (st->st_size) return 0;
      } else if (S_ISDIR(st->st_mode)) {
        tb_fs_list l;
        if (tb_fs_list_dir(path, &l) != 0) return 0;
        size_t cnt = l.count;
        tb_fs_list_free(&l);
        if (cnt) return 0;
      } else {
        return 0;
      }
    }
  }
  return 1;
}

static void visit(const char *path, const char *name, const struct stat *st, int64_t depth) {
  if (depth >= mindepth && ok(path, name, st)) {
    tb_out_str(path);
    tb_out_byte('\n');
  }
  if (!S_ISDIR(st->st_mode) || (maxdepth >= 0 && depth >= maxdepth)) return;
  tb_fs_list l;
  if (tb_fs_list_dir_report(path, &l) != 0) {
    status = 2;
    return;
  }
  for (size_t k = 0; k < l.count; k++) {
    char *p = tb_fs_child(path, l.names[k]);
    struct stat cs;
    if (tb_fs_stat_report(p, &cs, 0) != 0) status = 2;
    else visit(p, l.names[k], &cs, depth + 1);
    free(p);
  }
  tb_fs_list_free(&l);
}

int toolb_cmd_find(int argc, char **argv) {
  int k = 1;
  while (k < argc && argv[k][0] != '-') k++;
  char **paths = argv + 1;
  int npaths = k - 1;
  static char *dot[] = {"."};
  if (npaths == 0) {
    paths = dot;
    npaths = 1;
  }
  tests = tb_xrealloc(NULL, (size_t)argc * sizeof *tests);
  while (k < argc) {
    const char *a = argv[k];
    if (strcmp(a, "-print") == 0 || strcmp(a, "-empty") == 0) {
      if (a[1] == 'e') tests[ntests++] = (test_t){T_EMPTY, NULL};
      k++;
      continue;
    }
    int is_name = strcmp(a, "-name") == 0, is_type = strcmp(a, "-type") == 0;
    int is_max = strcmp(a, "-maxdepth") == 0, is_min = strcmp(a, "-mindepth") == 0;
    if (!is_name && !is_type && !is_max && !is_min) {
      free(tests);
      return tb_usage("invalid argument: ", a);
    }
    if (k + 1 >= argc) {
      free(tests);
      return tb_usage("missing argument: ", a);
    }
    const char *v = argv[k + 1];
    if (is_name) {
      tests[ntests++] = (test_t){T_NAME, v};
    } else if (is_type) {
      if (strcmp(v, "f") != 0 && strcmp(v, "d") != 0 && strcmp(v, "l") != 0) {
        free(tests);
        return tb_usage("invalid argument: ", v);
      }
      tests[ntests++] = (test_t){T_TYPE, v};
    } else {
      int64_t d;
      if (tb_parse_count(v, &d) != 0) {
        free(tests);
        return tb_usage("invalid number: ", v);
      }
      if (is_max) maxdepth = d;
      else mindepth = d;
    }
    k += 2;
  }
  for (int i = 0; i < npaths; i++) {
    const char *p = paths[i];
    struct stat st;
    if (tb_fs_stat_report(p, &st, 0) != 0) {
      status = 2;
      continue;
    }
    /* -name sees the operand without trailing slashes ("/" if only slashes). */
    size_t end = strlen(p);
    while (end > 0 && p[end - 1] == '/') end--;
    char *name;
    if (end == 0) {
      name = tb_xrealloc(NULL, 2);
      name[0] = p[0] ? '/' : 0;
      name[1] = 0;
    } else {
      size_t start = end;
      while (start > 0 && p[start - 1] != '/') start--;
      name = tb_xrealloc(NULL, end - start + 1);
      memcpy(name, p + start, end - start);
      name[end - start] = 0;
    }
    visit(p, name, &st, 0);
    free(name);
  }
  free(tests);
  return status;
}
