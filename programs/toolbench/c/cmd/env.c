/* env [-i] [-u NAME]... [NAME=VALUE]... (spec/standard.md): prints only. */
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

extern char **environ;

typedef struct {
  const char *name;
  size_t nlen;
  const char *value;
} var;

static var *vars;
static size_t nvars;

static var *find(const char *name, size_t nlen) {
  for (size_t k = 0; k < nvars; k++)
    if (vars[k].nlen == nlen && memcmp(vars[k].name, name, nlen) == 0) return &vars[k];
  return NULL;
}

static int var_cmp(const void *pa, const void *pb) {
  const var *a = pa, *b = pb;
  size_t m = a->nlen < b->nlen ? a->nlen : b->nlen;
  int c = memcmp(a->name, b->name, m);
  if (c) return c;
  return a->nlen < b->nlen ? -1 : a->nlen > b->nlen ? 1 : 0;
}

int toolb_cmd_env(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int clear = 0, c;
  /* -u names, applied after the scan; at most argc of them. */
  const char **unset = tb_xrealloc(NULL, (size_t)argc * sizeof *unset);
  size_t nunset = 0;
  while ((c = tb_opts_next(&o, "iu:")) != -1) {
    if (c == '?') {
      free(unset);
      return 2;
    }
    if (c == 'i') clear = 1;
    if (c == 'u') unset[nunset++] = o.arg;
  }
  size_t cap = (size_t)argc;
  if (!clear)
    for (char **e = environ; *e; e++) cap++;
  vars = tb_xrealloc(NULL, cap * sizeof *vars);
  if (!clear) {
    for (char **e = environ; *e; e++) {
      const char *eq = strchr(*e, '=');
      if (!eq) continue;
      size_t nlen = (size_t)(eq - *e);
      if (find(*e, nlen)) continue; /* the first definition wins */
      vars[nvars++] = (var){*e, nlen, eq + 1};
    }
  }
  for (size_t k = 0; k < nunset; k++) {
    var *v = find(unset[k], strlen(unset[k]));
    if (v) *v = vars[--nvars];
  }
  free(unset);
  for (int i = o.index; i < argc; i++) {
    const char *a = argv[i];
    const char *eq = strchr(a, '=');
    if (!eq || eq == a) {
      free(vars);
      return tb_usage("invalid argument: ", a);
    }
    size_t nlen = (size_t)(eq - a);
    var *v = find(a, nlen);
    if (v) v->value = eq + 1;
    else vars[nvars++] = (var){a, nlen, eq + 1};
  }
  qsort(vars, nvars, sizeof *vars, var_cmp);
  for (size_t k = 0; k < nvars; k++) {
    tb_out_write(vars[k].name, vars[k].nlen);
    tb_out_byte('=');
    tb_out_str(vars[k].value);
    tb_out_byte('\n');
  }
  free(vars);
  return 0;
}
