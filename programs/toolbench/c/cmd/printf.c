/* printf FORMAT [ARG]... (spec/standard.md): no option parsing. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/stream.h"

static char **args;
static int nargs, next, status;

static const char *next_arg(void) { return next < nargs ? args[next++] : NULL; }

static int64_t int_arg(void) {
  const char *a = next_arg();
  int64_t v;
  if (!a || a[0] == 0) return 0;
  if (tb_parse_int(a, &v) != 0) {
    tb_usage("invalid number: ", a);
    status = 2;
    return 0;
  }
  return v;
}

static int is_digit(char c) { return c >= '0' && c <= '9'; }

static uint64_t parse_digits(const char *s, size_t n) {
  uint64_t v = 0;
  for (size_t i = 0; i < n; i++) v = v * 10 + (uint64_t)(s[i] - '0');
  return v;
}

/* One pass over the format; -1 after an invalid directive. */
static int one_pass(const char *f) {
  size_t n = strlen(f), k = 0;
  while (k < n) {
    char c = f[k];
    if (c == '\\') {
      if (k + 1 >= n) {
        tb_out_byte('\\');
        k++;
        continue;
      }
      char d = f[k + 1];
      const char *from = "\\abfnrtv\"", *to = "\\\a\b\f\n\r\t\v\"";
      const char *hit = strchr(from, d);
      if (hit && d) {
        tb_out_byte(to[hit - from]);
        k += 2;
        continue;
      }
      if (d >= '0' && d <= '7') {
        size_t e = k + 1;
        unsigned v = 0;
        while (e < n && e < k + 4 && f[e] >= '0' && f[e] <= '7') v = v * 8 + (unsigned)(f[e++] - '0');
        tb_out_byte((int)(v & 0xFF));
        k = e;
        continue;
      }
      tb_out_byte('\\');
      k++;
      continue;
    }
    if (c != '%') {
      tb_out_byte((unsigned char)c);
      k++;
      continue;
    }
    size_t start = k++;
    int left = 0, zero = 0, plus = 0, space = 0;
    while (k < n && strchr("-0 +", f[k]) && f[k]) {
      if (f[k] == '-') left = 1;
      if (f[k] == '0') zero = 1;
      if (f[k] == '+') plus = 1;
      if (f[k] == ' ') space = 1;
      k++;
    }
    size_t w0 = k;
    while (k < n && is_digit(f[k])) k++;
    size_t wlen = k - w0;
    int has_prec = 0;
    uint64_t prec = 0;
    if (k < n && f[k] == '.') {
      has_prec = 1;
      size_t p0 = ++k;
      while (k < n && is_digit(f[k])) k++;
      if (k - p0 > 18) k = n;
      else prec = parse_digits(f + p0, k - p0);
    }
    if (k >= n || !strchr("sdiuxXoc%", f[k]) || wlen > 18) {
      size_t end = k + 1 < n ? k + 1 : n;
      size_t len = end - start;
      /* Directive text from '%' through the conversion (or the end). */
      tb_buf t = {0};
      tb_buf_push(&t, f + start, len);
      tb_buf_push(&t, "", 1);
      tb_usage("invalid argument: ", t.data);
      tb_buf_free(&t);
      status = 2;
      return -1;
    }
    char conv = f[k++];
    uint64_t width = parse_digits(f + w0, wlen);
    if (conv == '%') {
      tb_out_byte('%');
      continue;
    }
    if (conv == 's' || conv == 'c') {
      const char *a = next_arg();
      if (!a) a = "";
      size_t blen = strlen(a);
      if (conv == 'c') blen = blen ? 1 : 0;
      else if (has_prec && prec < blen) blen = (size_t)prec;
      uint64_t pad = width > blen ? width - blen : 0;
      if (!left) tb_out_repeat(' ', pad);
      tb_out_write(a, blen);
      if (left) tb_out_repeat(' ', pad);
      continue;
    }
    int64_t v = int_arg();
    const char *sign = "";
    uint64_t u;
    if (conv == 'd' || conv == 'i') {
      if (v < 0) {
        sign = "-";
        u = 0 - (uint64_t)v;
      } else {
        u = (uint64_t)v;
        if (plus) sign = "+";
        else if (space) sign = " ";
      }
    } else {
      u = (uint64_t)v; /* 64-bit two's complement */
    }
    char digits[72];
    unsigned base = conv == 'x' || conv == 'X' ? 16 : conv == 'o' ? 8 : 10;
    size_t dl = tb_format_base(u, base, conv == 'X', digits);
    uint64_t zeros = has_prec && prec > dl ? prec - dl : 0;
    uint64_t body = strlen(sign) + zeros + dl;
    uint64_t pad = width > body ? width - body : 0;
    if (left) {
      tb_out_str(sign);
      tb_out_repeat('0', zeros);
      tb_out_write(digits, dl);
      tb_out_repeat(' ', pad);
    } else if (zero && !has_prec) {
      tb_out_str(sign);
      tb_out_repeat('0', pad);
      tb_out_write(digits, dl);
    } else {
      tb_out_repeat(' ', pad);
      tb_out_str(sign);
      tb_out_repeat('0', zeros);
      tb_out_write(digits, dl);
    }
  }
  return 0;
}

int toolb_cmd_printf(int argc, char **argv) {
  if (argc < 2) return tb_usage_msg("missing operand");
  args = argv + 2;
  nargs = argc - 2;
  for (;;) {
    int before = next;
    if (one_pass(argv[1]) != 0) return 2;
    if (next >= nargs || next == before) break;
  }
  return status;
}
