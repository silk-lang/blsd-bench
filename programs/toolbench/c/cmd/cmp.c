/* cmp [-s] FILE1 [FILE2] (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static uint64_t count_lf(const char *p, size_t n) {
  uint64_t k = 0;
  for (size_t i = 0; i < n; i++)
    if (p[i] == '\n') k++;
  return k;
}

int toolb_cmd_cmp(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int silent = 0, c;
  while ((c = tb_opts_next(&o, "s")) != -1) {
    if (c == '?') return 2;
    silent = 1;
  }
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  const char *aop = argv[o.index], *bop = n > 1 ? argv[o.index + 1] : "-";
  tb_buf a = {0}, b = {0};
  int status = 2;
  if (tb_read_operand(aop, &a) != 0 || tb_read_operand(bop, &b) != 0) goto done;
  size_t m = a.len < b.len ? a.len : b.len;
  size_t i = 0;
  while (i < m && a.data[i] == b.data[i]) i++;
  if (i < m) {
    if (!silent) {
      tb_out_str(aop);
      tb_out_byte(' ');
      tb_out_str(bop);
      tb_out_str(" differ: char ");
      tb_out_u64((uint64_t)i + 1);
      tb_out_str(", line ");
      tb_out_u64(1 + count_lf(a.data, i));
      tb_out_byte('\n');
    }
    status = 1;
    goto done;
  }
  if (a.len == b.len) {
    status = 0;
    goto done;
  }
  status = 1;
  if (!silent) {
    const char *sop = a.len < b.len ? aop : bop;
    const tb_buf *s = a.len < b.len ? &a : &b;
    char msg[96];
    snprintf(msg, sizeof msg, " after byte %llu, line %llu", (unsigned long long)s->len,
             (unsigned long long)(1 + count_lf(s->data, s->len)));
    size_t k = strlen(sop), ml = strlen(msg);
    tb_buf text = {0};
    tb_buf_push(&text, sop, k);
    tb_buf_push(&text, msg, ml + 1);
    tb_usage("EOF on ", text.data);
    tb_buf_free(&text);
  }
done:
  tb_buf_free(&a);
  tb_buf_free(&b);
  return status;
}
