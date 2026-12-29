/* vis [-o] [FILE] (spec/full.md section 5) */
#define _POSIX_C_SOURCE 200809L
#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_vis(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int octal = 0, c;
  while ((c = tb_opts_next(&o, "o")) != -1) {
    if (c == '?') return 2;
    octal = 1;
  }
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  for (size_t i = 0; i < in.len; i++) {
    unsigned b = (unsigned char)in.data[i];
    const char *esc = NULL;
    if (b == '\\') {
      tb_out_str("\\\\");
      continue;
    }
    if ((b >= 0x20 && b <= 0x7e) || b == '\t' || b == '\n') {
      tb_out_byte((int)b);
      continue;
    }
    if (!octal) {
      switch (b) {
      case 0x07: esc = "\\a"; break;
      case 0x08: esc = "\\b"; break;
      case 0x0c: esc = "\\f"; break;
      case 0x0b: esc = "\\v"; break;
      case 0x0d: esc = "\\r"; break;
      default: break;
      }
    }
    if (esc) {
      tb_out_str(esc);
    } else {
      tb_out_byte('\\');
      tb_out_byte('0' + (int)(b >> 6));
      tb_out_byte('0' + (int)((b >> 3) & 7));
      tb_out_byte('0' + (int)(b & 7));
    }
  }
  tb_buf_free(&in);
  return 0;
}
