/* hexdump [-C] [FILE] (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static void putf(const char *fmt, unsigned long long v) {
  char tmp[32];
  int k = snprintf(tmp, sizeof tmp, fmt, v);
  tb_out_write(tmp, (size_t)k);
}

int toolb_cmd_hexdump(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int canon = 0, c;
  while ((c = tb_opts_next(&o, "C")) != -1) {
    if (c == '?') return 2;
    canon = 1;
  }
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  tb_buf in = {0};
  if (tb_read_operand(n ? argv[o.index] : "-", &in) != 0) return 2;
  const unsigned char *d = (const unsigned char *)in.data;
  int starred = 0;
  for (size_t off = 0; off < in.len; off += 16) {
    size_t k = in.len - off < 16 ? in.len - off : 16;
    if (k == 16 && off >= 16 && memcmp(d + off, d + off - 16, 16) == 0) {
      if (!starred) tb_out_str("*\n");
      starred = 1;
      continue;
    }
    starred = 0;
    if (!canon) {
      putf("%07llx", off);
      for (size_t i = 0; i < k; i += 2)
        putf(" %04llx", d[off + i] | (i + 1 < k ? (unsigned)d[off + i + 1] << 8 : 0u));
    } else {
      putf("%08llx", off);
      tb_out_str("  ");
      size_t col = 0;
      for (size_t i = 0; i < k; i++) {
        putf("%02llx ", d[off + i]);
        col += 3;
        if (i == 7) {
          tb_out_byte(' ');
          col++;
        }
      }
      tb_out_repeat(' ', 49 - col);
      tb_out_str(" |");
      for (size_t i = 0; i < k; i++) tb_out_byte(d[off + i] >= 0x20 && d[off + i] <= 0x7E ? d[off + i] : '.');
      tb_out_byte('|');
    }
    tb_out_byte('\n');
  }
  putf(canon ? "%08llx" : "%07llx", in.len);
  tb_out_byte('\n');
  tb_buf_free(&in);
  return 0;
}
