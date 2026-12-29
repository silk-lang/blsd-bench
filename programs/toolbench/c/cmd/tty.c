/* tty [-s] (spec/full.md section 3) */
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_tty(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int silent = 0, c;
  while ((c = tb_opts_next(&o, "s")) != -1) {
    if (c == '?') return 2;
    silent = 1;
  }
  if (argc > o.index) return tb_usage("extra operand: ", argv[o.index]);
  if (isatty(0)) {
    if (!silent) {
      const char *name = ttyname(0);
      tb_out_str(name ? name : "");
      tb_out_byte('\n');
    }
    return 0;
  }
  if (!silent) tb_out_str("not a tty\n");
  return 1;
}
