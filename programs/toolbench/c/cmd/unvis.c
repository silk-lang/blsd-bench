/* unvis [FILE] (spec/full.md section 5) */
#define _POSIX_C_SOURCE 200809L
#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int is_oct(int c) { return c >= '0' && c <= '7'; }

int toolb_cmd_unvis(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  const unsigned char *d = (const unsigned char *)in.data;
  size_t len = in.len, k = 0, i = 0;
  unsigned char *out = (unsigned char *)in.data; /* decoded in place */
  int bad = 0;
  while (i < len) {
    if (d[i] != '\\') {
      out[k++] = d[i++];
      continue;
    }
    if (i + 1 >= len) {
      bad = 1;
      break;
    }
    int c = d[i + 1], v = -1;
    switch (c) {
    case 'a': v = 0x07; break;
    case 'b': v = 0x08; break;
    case 'f': v = 0x0c; break;
    case 'v': v = 0x0b; break;
    case 'r': v = 0x0d; break;
    case '\\': v = 0x5c; break;
    default: break;
    }
    if (v >= 0) {
      out[k++] = (unsigned char)v;
      i += 2;
      continue;
    }
    if (i + 3 < len && is_oct(d[i + 1]) && is_oct(d[i + 2]) && is_oct(d[i + 3]) && d[i + 1] <= '3') {
      out[k++] = (unsigned char)((d[i + 1] - '0') * 64 + (d[i + 2] - '0') * 8 + (d[i + 3] - '0'));
      i += 4;
      continue;
    }
    bad = 1;
    break;
  }
  int status = 0;
  if (bad) {
    tb_file_error(op, "invalid input");
    status = 2;
  } else {
    tb_out_write(out, k);
  }
  tb_buf_free(&in);
  return status;
}
