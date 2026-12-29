/* uniq [-cdu] [FILE] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int show_c, show_d, show_u;

static void emit(const tb_buf *line, uint64_t n) {
  if (show_d && n < 2) return;
  if (show_u && n > 1) return;
  if (show_c) {
    tb_out_u64_pad(n, 7);
    tb_out_byte(' ');
  }
  tb_out_write(line->data, line->len);
  tb_out_byte('\n');
}

int toolb_cmd_uniq(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int c;
  while ((c = tb_opts_next(&o, "cdu")) != -1) {
    if (c == '?') return 2;
    if (c == 'c') show_c = 1;
    if (c == 'd') show_d = 1;
    if (c == 'u') show_u = 1;
  }
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  int fd = tb_open_input(op);
  if (fd < 0) {
    tb_file_error(op, tb_reason(errno));
    return 2;
  }
  tb_lines r;
  tb_lines_init(&r, fd);
  tb_buf prev = {0};
  uint64_t count = 0;
  const char *p;
  size_t len;
  int got;
  while ((got = tb_lines_next(&r, &p, &len)) == 1) {
    size_t body = tb_line_content(p, len);
    if (count && prev.len == body && memcmp(prev.data, p, body) == 0) {
      count++;
      continue;
    }
    if (count) emit(&prev, count);
    prev.len = 0;
    tb_buf_push(&prev, p, body);
    count = 1;
  }
  int status = 0;
  if (got < 0) {
    tb_file_error(op, tb_reason(r.err));
    status = 2;
  } else if (count) {
    emit(&prev, count);
  }
  tb_buf_free(&prev);
  tb_lines_free(&r);
  tb_close_input(fd);
  return status;
}
