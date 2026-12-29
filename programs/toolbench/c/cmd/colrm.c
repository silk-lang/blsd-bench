/* colrm [START [END]] (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_colrm(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  int64_t start = 0, end = -1;
  if (n >= 1) {
    if (tb_parse_count(argv[o.index], &start) != 0) return tb_usage("invalid number: ", argv[o.index]);
    if (start == 0) return tb_usage("invalid argument: ", argv[o.index]);
  }
  if (n >= 2) {
    if (tb_parse_count(argv[o.index + 1], &end) != 0) return tb_usage("invalid number: ", argv[o.index + 1]);
    if (end == 0 || end < start) return tb_usage("invalid argument: ", argv[o.index + 1]);
  }
  tb_buf in = {0};
  if (tb_read_operand("-", &in) != 0) return 2;
  if (n == 0) {
    tb_out_write(in.data, in.len);
    tb_buf_free(&in);
    return 0;
  }
  size_t pos = 0, len;
  const char *p;
  while (tb_split_next(in.data, in.len, &pos, &p, &len)) {
    size_t body = tb_line_content(p, len);
    uint64_t keep = (uint64_t)start - 1 < body ? (uint64_t)start - 1 : body;
    tb_out_write(p, (size_t)keep);
    if (end >= 0 && (uint64_t)end < body) tb_out_write(p + end, body - (size_t)end);
    tb_out_write(p + body, len - body);
  }
  tb_buf_free(&in);
  return 0;
}
