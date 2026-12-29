/* dirname NAME (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_dirname(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *name = argv[o.index];
  size_t end = strlen(name);
  while (end > 0 && name[end - 1] == '/') end--;
  if (name[0] && end == 0) {
    tb_out_byte('/');
  } else {
    size_t k = end;
    while (k > 0 && name[k - 1] != '/') k--;
    if (k == 0) {
      tb_out_byte('.');
    } else {
      while (k > 0 && name[k - 1] == '/') k--;
      if (k == 0) tb_out_byte('/');
      else tb_out_write(name, k);
    }
  }
  tb_out_byte('\n');
  return 0;
}
