/* look [-f] STRING FILE (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int toolb_cmd_look(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int fold = 0, c;
  while ((c = tb_opts_next(&o, "f")) != -1) {
    if (c == '?') return 2;
    fold = 1;
  }
  int n = argc - o.index;
  if (n < 2) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  const char *prefix = argv[o.index];
  size_t plen = strlen(prefix);
  tb_buf in = {0};
  if (tb_read_operand(argv[o.index + 1], &in) != 0) return 2;
  size_t pos = 0, len;
  const char *p;
  int found = 0;
  while (tb_split_next(in.data, in.len, &pos, &p, &len)) {
    size_t body = tb_line_content(p, len);
    if (body < plen) continue;
    size_t k = 0;
    if (fold) {
      while (k < plen && lower((unsigned char)p[k]) == lower((unsigned char)prefix[k])) k++;
    } else {
      while (k < plen && p[k] == prefix[k]) k++;
    }
    if (k < plen) continue;
    tb_out_write(p, body);
    tb_out_byte('\n');
    found = 1;
  }
  tb_buf_free(&in);
  return found ? 0 : 1;
}
