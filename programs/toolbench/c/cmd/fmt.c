/* fmt [-w WIDTH] [FILE] (spec/standard.md): greedy paragraph filling. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int is_blank(char c) { return c == ' ' || c == '\t'; }

static int blank_only(const char *p, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (!is_blank(p[i])) return 0;
  return 1;
}

int toolb_cmd_fmt(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *warg = NULL;
  int c;
  while ((c = tb_opts_next(&o, "w:")) != -1) {
    if (c == '?') return 2;
    warg = o.arg;
  }
  int64_t w = 75;
  if (warg && (tb_parse_count(warg, &w) != 0 || w == 0)) return tb_usage("invalid number: ", warg);
  uint64_t width = (uint64_t)w;
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  tb_buf in = {0};
  if (tb_read_operand(n ? argv[o.index] : "-", &in) != 0) return 2;
  size_t pos = 0;
  const char *p;
  size_t len;
  int have = tb_split_next(in.data, in.len, &pos, &p, &len);
  while (have) {
    size_t body = tb_line_content(p, len);
    if (blank_only(p, body)) {
      tb_out_byte('\n');
      have = tb_split_next(in.data, in.len, &pos, &p, &len);
      continue;
    }
    size_t indent = 0;
    while (is_blank(p[indent])) indent++;
    const char *ind = p;
    uint64_t cur = 0; /* length of the output line so far; 0 = nothing yet */
    while (have && !blank_only(p, body = tb_line_content(p, len))) {
      size_t i = 0;
      for (;;) {
        while (i < body && is_blank(p[i])) i++;
        if (i >= body) break;
        size_t s = i;
        while (i < body && !is_blank(p[i])) i++;
        size_t wl = i - s;
        if (cur && cur + 1 + wl <= width) {
          tb_out_byte(' ');
          cur += 1 + wl;
        } else {
          if (cur) tb_out_byte('\n');
          tb_out_write(ind, indent);
          cur = indent + wl;
        }
        tb_out_write(p + s, wl);
      }
      have = tb_split_next(in.data, in.len, &pos, &p, &len);
    }
    tb_out_byte('\n');
  }
  tb_buf_free(&in);
  return 0;
}
