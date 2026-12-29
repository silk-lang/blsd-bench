/* base64 [-d] [-w COLS] [FILE] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>

#include "toolb/codec.h"
#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_base64(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *warg = NULL;
  int decode = 0, c;
  while ((c = tb_opts_next(&o, "dw:")) != -1) {
    if (c == '?') return 2;
    if (c == 'd') decode = 1;
    if (c == 'w') warg = o.arg;
  }
  int64_t cols = 76;
  if (warg && tb_parse_count(warg, &cols) != 0) return tb_usage("invalid number: ", warg);
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  int status = 0;
  if (decode) {
    /* Drop LF and CR, then decode in place. */
    size_t k = 0;
    for (size_t i = 0; i < in.len; i++)
      if (in.data[i] != '\n' && in.data[i] != '\r') in.data[k++] = in.data[i];
    size_t outn;
    if (tb_base64_decode(in.data, k, (unsigned char *)in.data, &outn) != 0) {
      tb_file_error(op, "invalid input");
      status = 2;
    } else {
      tb_out_write(in.data, outn);
    }
  } else if (in.len) {
    size_t tn = tb_base64_encoded_len(in.len);
    char *text = tb_xrealloc(NULL, tn);
    tb_base64_encode((const unsigned char *)in.data, in.len, text);
    size_t step = cols == 0 || (uint64_t)cols > tn ? tn : (size_t)cols;
    for (size_t i = 0; i < tn; i += step) {
      tb_out_write(text + i, tn - i < step ? tn - i : step);
      tb_out_byte('\n');
    }
    free(text);
  }
  tb_buf_free(&in);
  return status;
}
