/* xxd [-p] [-r] [-c COLS] [FILE] (spec/full.md section 5) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/codec.h"
#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int is_ws(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r'; }

static const char HEX[] = "0123456789abcdef";

/* Reverses a dump in d (whole input); NULL output means invalid. */
static int reverse(tb_buf *d, int plain, tb_buf *out) {
  if (plain) {
    size_t k = 0;
    for (size_t i = 0; i < d->len; i++)
      if (!is_ws((unsigned char)d->data[i])) d->data[k++] = d->data[i];
    size_t n;
    out->data = tb_xrealloc(NULL, k / 2 + 1);
    if (tb_hex_decode(d->data, k, (unsigned char *)out->data, &n) != 0) return -1;
    out->len = n;
    out->cap = k / 2 + 1;
    return 0;
  }
  size_t pos = 0;
  const char *p;
  size_t n;
  char *area = NULL;
  while (tb_split_next(d->data, d->len, &pos, &p, &n)) {
    n = tb_line_content(p, n);
    size_t k = 0;
    while (k + 1 < n && !(p[k] == ':' && p[k + 1] == ' ')) k++;
    if (k + 1 >= n) continue;
    const char *rest = p + k + 2;
    size_t rn = n - k - 2, e = 0;
    while (e < rn && !(e + 1 < rn && rest[e] == ' ' && rest[e + 1] == ' ')) e++;
    area = tb_xrealloc(area, e + 1);
    size_t an = 0;
    for (size_t i = 0; i < e; i++)
      if (rest[i] != ' ') area[an++] = rest[i];
    unsigned char *bytes = tb_xrealloc(NULL, an / 2 + 1);
    size_t bn;
    int rc = tb_hex_decode(area, an, bytes, &bn);
    if (rc == 0) tb_buf_push(out, bytes, bn);
    free(bytes);
    if (rc != 0) {
      free(area);
      return -1;
    }
  }
  free(area);
  return 0;
}

int toolb_cmd_xxd(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int plain = 0, rev = 0, c;
  const char *carg = NULL;
  while ((c = tb_opts_next(&o, "prc:")) != -1) {
    if (c == '?') return 2;
    if (c == 'p') plain = 1;
    if (c == 'r') rev = 1;
    if (c == 'c') carg = o.arg;
  }
  int64_t cols = plain ? 30 : 16;
  if (carg && (tb_parse_count(carg, &cols) != 0 || cols == 0)) return tb_usage("invalid number: ", carg);
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  tb_buf d = {0};
  if (tb_read_operand(op, &d) != 0) return 2;
  if (rev) {
    tb_buf out = {0};
    int rc = reverse(&d, plain, &out);
    tb_buf_free(&d);
    if (rc != 0) {
      tb_buf_free(&out);
      tb_file_error(op, "invalid input");
      return 2;
    }
    tb_out_write(out.data, out.len);
    tb_buf_free(&out);
    return 0;
  }
  const unsigned char *b = (const unsigned char *)d.data;
  size_t step = (uint64_t)cols > d.len ? (d.len ? d.len : 1) : (size_t)cols;
  if (plain) {
    for (size_t i = 0; i < d.len; i += step) {
      size_t m = d.len - i < step ? d.len - i : step;
      for (size_t k = 0; k < m; k++) {
        tb_out_byte(HEX[b[i + k] >> 4]);
        tb_out_byte(HEX[b[i + k] & 15]);
      }
      tb_out_byte('\n');
    }
    tb_buf_free(&d);
    return 0;
  }
  uint64_t width = 2 * (uint64_t)cols + ((uint64_t)cols + 1) / 2;
  for (size_t i = 0; i < d.len; i += step) {
    size_t m = d.len - i < step ? d.len - i : step;
    char off[65];
    size_t on = tb_format_base(i, 16, 0, off);
    tb_out_repeat('0', on < 8 ? 8 - on : 0);
    tb_out_write(off, on);
    tb_out_str(": ");
    uint64_t used = 0;
    for (size_t k = 0; k < m; k++) {
      tb_out_byte(HEX[b[i + k] >> 4]);
      tb_out_byte(HEX[b[i + k] & 15]);
      used += 2;
      if (k % 2 == 1) {
        tb_out_byte(' ');
        used++;
      }
    }
    tb_out_repeat(' ', used < width ? width - used : 0);
    tb_out_byte(' ');
    for (size_t k = 0; k < m; k++) tb_out_byte(b[i + k] >= 0x20 && b[i + k] <= 0x7e ? b[i + k] : '.');
    tb_out_byte('\n');
  }
  tb_buf_free(&d);
  return 0;
}
