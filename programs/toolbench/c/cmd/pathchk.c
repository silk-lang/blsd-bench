/* pathchk [-p] PATH... (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"

static int portable(int c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
         c == '-' || c == '/';
}

int toolb_cmd_pathchk(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int posix = 0, c;
  while ((c = tb_opts_next(&o, "p")) != -1) {
    if (c == '?') return 2;
    posix = 1;
  }
  if (argc - o.index < 1) return tb_usage_msg("missing operand");
  size_t name_max = posix ? 255 : 4095, comp_max = posix ? 14 : 255;
  int status = 0;
  for (int k = o.index; k < argc; k++) {
    const char *p = argv[k];
    size_t len = strlen(p);
    const char *msg = NULL;
    if (!len) {
      tb_diag("empty file name");
      status = 1;
      continue;
    }
    if (len > name_max) {
      msg = "name too long";
    } else {
      size_t run = 0;
      int toolong = 0, bad = 0;
      for (size_t i = 0; i < len; i++) {
        run = p[i] == '/' ? 0 : run + 1;
        if (run > comp_max) toolong = 1;
        if (!portable((unsigned char)p[i])) bad = 1;
      }
      if (toolong) msg = "component too long";
      else if (posix && bad) msg = "nonportable character";
    }
    if (msg) {
      tb_file_error(p, msg);
      status = 1;
    }
  }
  return status;
}
