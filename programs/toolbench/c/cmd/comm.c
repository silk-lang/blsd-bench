/* comm [-123] FILE1 FILE2 (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int show[3] = {1, 1, 1};

static void emit(int col, const char *p, size_t n) {
  if (!show[col]) return;
  for (int k = 0; k < col; k++)
    if (show[k]) tb_out_byte('\t');
  tb_out_write(p, n);
  tb_out_byte('\n');
}

/* A cursor over the lines of one input. */
typedef struct {
  tb_buf buf;
  size_t pos;
  const char *p;
  size_t n;
  int have;
} cursor;

static void advance(cursor *c) {
  size_t len;
  c->have = tb_split_next(c->buf.data, c->buf.len, &c->pos, &c->p, &len);
  if (c->have) c->n = tb_line_content(c->p, len);
}

int toolb_cmd_comm(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int c;
  while ((c = tb_opts_next(&o, "123")) != -1) {
    if (c == '?') return 2;
    show[c - '1'] = 0;
  }
  int n = argc - o.index;
  if (n < 2) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  cursor in[2];
  memset(in, 0, sizeof in);
  int status = 0;
  for (int i = 0; i < 2 && !status; i++)
    if (tb_read_operand(argv[o.index + i], &in[i].buf) != 0) status = 2;
  if (!status) {
    advance(&in[0]);
    advance(&in[1]);
    while (in[0].have && in[1].have) {
      size_t m = in[0].n < in[1].n ? in[0].n : in[1].n;
      int d = memcmp(in[0].p, in[1].p, m);
      if (d == 0) d = in[0].n < in[1].n ? -1 : in[0].n > in[1].n ? 1 : 0;
      if (d < 0) {
        emit(0, in[0].p, in[0].n);
        advance(&in[0]);
      } else if (d > 0) {
        emit(1, in[1].p, in[1].n);
        advance(&in[1]);
      } else {
        emit(2, in[0].p, in[0].n);
        advance(&in[0]);
        advance(&in[1]);
      }
    }
    for (; in[0].have; advance(&in[0])) emit(0, in[0].p, in[0].n);
    for (; in[1].have; advance(&in[1])) emit(1, in[1].p, in[1].n);
  }
  tb_buf_free(&in[0].buf);
  tb_buf_free(&in[1].buf);
  return status;
}
