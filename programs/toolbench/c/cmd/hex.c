/* hex [-d] [FILE] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>

#include "toolb/codec.h"
#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int is_ws(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

int toolb_cmd_hex(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int decode = 0, c;
  while ((c = tb_opts_next(&o, "d")) != -1) {
    if (c == '?') return 2;
    decode = 1;
  }
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  int status = 0;
  if (decode) {
    size_t k = 0;
    for (size_t i = 0; i < in.len; i++)
      if (!is_ws(in.data[i])) in.data[k++] = in.data[i];
    size_t outn;
    if (tb_hex_decode(in.data, k, (unsigned char *)in.data, &outn) != 0) {
      tb_file_error(op, "invalid input");
      status = 2;
    } else {
      tb_out_write(in.data, outn);
    }
  } else {
    char line[64];
    for (size_t i = 0; i < in.len; i += 32) {
      size_t k = in.len - i < 32 ? in.len - i : 32;
      tb_hex_encode((const unsigned char *)in.data + i, k, line);
      tb_out_write(line, tb_hex_encoded_len(k));
      tb_out_byte('\n');
    }
  }
  tb_buf_free(&in);
  return status;
}
