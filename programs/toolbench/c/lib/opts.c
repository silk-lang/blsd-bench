#include "toolb/opts.h"

#include <string.h>

#include "toolb/diag.h"

void tb_opts_init(tb_opts *o, int argc, char **argv) {
  o->argc = argc;
  o->argv = argv;
  o->index = 1;
  o->pos = 0;
  o->arg = NULL;
}

int tb_opts_next(tb_opts *o, const char *spec) {
  o->arg = NULL;
  if (o->pos == 0) {
    if (o->index >= o->argc) return -1;
    const char *a = o->argv[o->index];
    if (a[0] != '-' || a[1] == 0) return -1;
    if (a[1] == '-' && a[2] == 0) {
      o->index++;
      return -1;
    }
    o->pos = 1;
  }
  const char *a = o->argv[o->index];
  char c = a[o->pos];
  const char *hit = c ? strchr(spec, c) : NULL;
  char letter[3] = {'-', c, 0};
  if (!hit || c == ':') {
    tb_usage("invalid option: ", letter);
    return '?';
  }
  if (hit[1] == ':') {
    if (a[o->pos + 1]) {
      o->arg = a + o->pos + 1;
    } else if (o->index + 1 < o->argc) {
      o->index++;
      o->arg = o->argv[o->index];
    } else {
      tb_usage("missing argument: ", letter);
      return '?';
    }
    o->index++;
    o->pos = 0;
    return c;
  }
  o->pos++;
  if (a[o->pos] == 0) {
    o->index++;
    o->pos = 0;
  }
  return c;
}
