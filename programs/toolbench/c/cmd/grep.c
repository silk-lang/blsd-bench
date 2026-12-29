/* grep [-Fvcn] PATTERN [FILE] (spec/m1.md): literal substring search. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int contains(const char *h, size_t hn, const char *needle, size_t nn) {
  if (nn == 0) return 1;
  if (nn > hn) return 0;
  const char *end = h + hn - nn + 1;
  for (const char *p = h; p < end;) {
    const char *q = memchr(p, needle[0], (size_t)(end - p));
    if (!q) return 0;
    if (memcmp(q, needle, nn) == 0) return 1;
    p = q + 1;
  }
  return 0;
}

int toolb_cmd_grep(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int invert = 0, count = 0, number = 0, c;
  while ((c = tb_opts_next(&o, "Fvcn")) != -1) {
    if (c == '?') return 2;
    if (c == 'v') invert = 1;
    if (c == 'c') count = 1;
    if (c == 'n') number = 1;
  }
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  const char *pat = argv[o.index];
  size_t patlen = strlen(pat);
  const char *op = n > 1 ? argv[o.index + 1] : "-";
  int fd = tb_open_input(op);
  if (fd < 0) {
    tb_file_error(op, tb_reason(errno));
    return 2;
  }
  tb_lines r;
  tb_lines_init(&r, fd);
  const char *p;
  size_t len;
  uint64_t lineno = 0, selected = 0;
  int got;
  while ((got = tb_lines_next(&r, &p, &len)) == 1) {
    lineno++;
    size_t body = (len && p[len - 1] == '\n') ? len - 1 : len;
    if (contains(p, body, pat, patlen) == invert) continue;
    selected++;
    if (count) continue;
    if (number) {
      tb_out_u64(lineno);
      tb_out_byte(':');
    }
    tb_out_write(p, body);
    tb_out_byte('\n');
  }
  tb_lines_free(&r);
  tb_close_input(fd);
  if (got < 0) {
    tb_file_error(op, tb_reason(r.err));
    return 2;
  }
  if (count) {
    tb_out_u64(selected);
    tb_out_byte('\n');
  }
  return selected ? 0 : 1;
}
