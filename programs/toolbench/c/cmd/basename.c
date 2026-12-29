/* basename NAME [SUFFIX] (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_basename(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  const char *name = argv[o.index];
  size_t end = strlen(name);
  while (end > 0 && name[end - 1] == '/') end--;
  if (name[0] == 0) {
    /* empty line */
  } else if (end == 0) {
    tb_out_byte('/');
  } else {
    size_t start = end;
    while (start > 0 && name[start - 1] != '/') start--;
    if (n == 2) {
      const char *suf = argv[o.index + 1];
      size_t sl = strlen(suf), len = end - start;
      if (sl > 0 && sl < len && memcmp(name + end - sl, suf, sl) == 0) end -= sl;
    }
    tb_out_write(name + start, end - start);
  }
  tb_out_byte('\n');
  return 0;
}
