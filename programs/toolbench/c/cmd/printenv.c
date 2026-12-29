/* printenv [NAME]... (spec/full.md section 3) */
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include <string.h>

#include "toolb/opts.h"
#include "toolb/stream.h"

extern char **environ;

int toolb_cmd_printenv(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  if (o.index >= argc) {
    for (char **e = environ; *e; e++) {
      tb_out_str(*e);
      tb_out_byte('\n');
    }
    return 0;
  }
  int status = 0;
  for (int k = o.index; k < argc; k++) {
    const char *v = strchr(argv[k], '=') ? NULL : getenv(argv[k]);
    if (v) {
      tb_out_str(v);
      tb_out_byte('\n');
    } else {
      status = 1;
    }
  }
  return status;
}
