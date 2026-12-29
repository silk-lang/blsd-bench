/* numfmt [-f UNIT] [-t UNIT] [NUMBER]... (spec/full.md section 6)
 *
 * Values are exact: an unsigned numerator (at most about 2^154, kept in
 * 32-bit limbs) over the denominator 10^f. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

#define LIMBS 8

typedef struct {
  uint32_t d[LIMBS]; /* little-endian limbs */
} big;

static void big_set(big *a, uint64_t v) {
  memset(a, 0, sizeof *a);
  a->d[0] = (uint32_t)v;
  a->d[1] = (uint32_t)(v >> 32);
}

static void big_mul_add(big *a, uint32_t m, uint32_t add) {
  uint64_t carry = add;
  for (int i = 0; i < LIMBS; i++) {
    uint64_t t = (uint64_t)a->d[i] * m + carry;
    a->d[i] = (uint32_t)t;
    carry = t >> 32;
  }
}

static int big_cmp(const big *a, const big *b) {
  for (int i = LIMBS - 1; i >= 0; i--)
    if (a->d[i] != b->d[i]) return a->d[i] < b->d[i] ? -1 : 1;
  return 0;
}

static int big_zero(const big *a) {
  for (int i = 0; i < LIMBS; i++)
    if (a->d[i]) return 0;
  return 1;
}

/* a = a / m; returns the remainder. */
static uint32_t big_div(big *a, uint32_t m) {
  uint64_t rem = 0;
  for (int i = LIMBS - 1; i >= 0; i--) {
    uint64_t cur = rem << 32 | a->d[i];
    a->d[i] = (uint32_t)(cur / m);
    rem = cur % m;
  }
  return (uint32_t)rem;
}

/* a = ceil(a / m). */
static void big_div_ceil(big *a, uint32_t m) {
  if (big_div(a, m)) big_mul_add(a, 1, 1);
}

static void big_out(const big *a) {
  big t = *a;
  char digits[80];
  size_t n = 0;
  do digits[n++] = (char)('0' + big_div(&t, 10));
  while (!big_zero(&t));
  while (n) tb_out_byte(digits[--n]);
}

typedef struct {
  uint32_t base;
  const char *suffix[6];
} unit;

static const unit SI = {1000, {"K", "M", "G", "T", "P", "E"}};
static const unit IEC = {1024, {"K", "M", "G", "T", "P", "E"}};
static const unit IECI = {1024, {"Ki", "Mi", "Gi", "Ti", "Pi", "Ei"}};

/* -1 invalid, 0 none, else 1 with *u. */
static int parse_unit(const char *s, const unit **u) {
  if (strcmp(s, "none") == 0) return 0;
  if (strcmp(s, "si") == 0) *u = &SI;
  else if (strcmp(s, "iec") == 0) *u = &IEC;
  else if (strcmp(s, "iec-i") == 0) *u = &IECI;
  else return -1;
  return 1;
}

/* Parses w into num / 10^frac and the sign; 0 or -1. */
static int parse_value(const char *w, size_t n, const unit *from, big *num, unsigned *frac, int *neg) {
  size_t i = 0;
  *neg = 0;
  if (i < n && w[i] == '-') {
    *neg = 1;
    i++;
  }
  size_t s = i;
  while (i < n && w[i] >= '0' && w[i] <= '9') i++;
  if (i - s < 1 || i - s > 18) return -1;
  big_set(num, 0);
  for (size_t k = s; k < i; k++) big_mul_add(num, 10, (uint32_t)(w[k] - '0'));
  *frac = 0;
  if (i < n && w[i] == '.') {
    size_t f = ++i;
    while (i < n && w[i] >= '0' && w[i] <= '9') i++;
    if (i - f < 1 || i - f > 9) return -1;
    for (size_t k = f; k < i; k++) big_mul_add(num, 10, (uint32_t)(w[k] - '0'));
    *frac = (unsigned)(i - f);
  }
  size_t l = i;
  while (i < n && ((w[i] >= 'A' && w[i] <= 'Z') || (w[i] >= 'a' && w[i] <= 'z'))) i++;
  if (i != n) return -1;
  if (l < n) {
    if (!from) return -1;
    int k = 0;
    for (; k < 6; k++)
      if (strlen(from->suffix[k]) == n - l && memcmp(from->suffix[k], w + l, n - l) == 0) break;
    if (k == 6) return -1;
    for (int j = 0; j <= k; j++) big_mul_add(num, from->base, 0);
  }
  return 0;
}

/* ceil(num / (10^frac * base^p)) into r (times 10 first if tenths). */
static void scaled_ceil(const big *num, unsigned frac, uint32_t base, int p, int tenths, big *r) {
  *r = *num;
  if (tenths) big_mul_add(r, 10, 0);
  for (unsigned k = 0; k < frac; k++) big_div_ceil(r, 10);
  for (int k = 0; k < p; k++) big_div_ceil(r, base);
}

static void format_value(const big *num, unsigned frac, int neg, const unit *to) {
  if (neg && !big_zero(num)) tb_out_byte('-');
  big r;
  /* x >= base^p  <=>  num >= 10^frac * base^p */
  int p = 0;
  if (to) {
    big lim;
    big_set(&lim, 1);
    for (unsigned k = 0; k < frac; k++) big_mul_add(&lim, 10, 0);
    for (int k = 1; k <= 6; k++) {
      big_mul_add(&lim, to->base, 0);
      if (big_cmp(num, &lim) < 0) break;
      p = k;
    }
  }
  if (p == 0) {
    scaled_ceil(num, frac, 1, 0, 0, &r);
    big_out(&r);
    tb_out_byte('\n');
    return;
  }
  /* q = x / base^p < 10  <=>  num < 10 * 10^frac * base^p */
  big lim;
  big_set(&lim, 10);
  for (unsigned k = 0; k < frac; k++) big_mul_add(&lim, 10, 0);
  for (int k = 0; k < p; k++) big_mul_add(&lim, to->base, 0);
  if (big_cmp(num, &lim) < 0) {
    scaled_ceil(num, frac, to->base, p, 1, &r);
    uint32_t tenth = big_div(&r, 10); /* r < 100 here unless it reached 100 */
    big ten;
    big_set(&ten, 10);
    if (big_cmp(&r, &ten) >= 0) {
      tb_out_str("10");
    } else {
      big_out(&r);
      tb_out_byte('.');
      tb_out_byte('0' + (int)tenth);
    }
  } else {
    scaled_ceil(num, frac, to->base, p, 0, &r);
    big b;
    big_set(&b, to->base);
    if (big_cmp(&r, &b) >= 0 && p < 6) {
      p++;
      tb_out_str("1.0");
    } else {
      big_out(&r);
    }
  }
  tb_out_str(to->suffix[p - 1]);
  tb_out_byte('\n');
}

static int handle(const char *w, size_t n, const unit *from, const unit *to) {
  big num;
  unsigned frac;
  int neg;
  if (parse_value(w, n, from, &num, &frac, &neg) != 0) {
    char *msg = tb_xrealloc(NULL, n + 1);
    memcpy(msg, w, n);
    msg[n] = 0;
    tb_usage("invalid number: ", msg);
    free(msg);
    return -1;
  }
  format_value(&num, frac, neg, to);
  return 0;
}

int toolb_cmd_numfmt(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *f = "none", *t = "none";
  int c;
  while ((c = tb_opts_next(&o, "f:t:")) != -1) {
    if (c == '?') return 2;
    if (c == 'f') f = o.arg;
    if (c == 't') t = o.arg;
  }
  const unit *from = NULL, *to = NULL;
  int rf = parse_unit(f, &from);
  if (rf < 0) return tb_usage("invalid argument: ", f);
  int rt = parse_unit(t, &to);
  if (rt < 0) return tb_usage("invalid argument: ", t);
  if (rf == 0) from = NULL;
  if (rt == 0) to = NULL;
  if (o.index < argc) {
    for (int k = o.index; k < argc; k++)
      if (handle(argv[k], strlen(argv[k]), from, to) != 0) return 2;
    return 0;
  }
  tb_buf in = {0};
  if (tb_read_operand("-", &in) != 0) return 2;
  size_t pos = 0, n;
  const char *p;
  int status = 0;
  while (tb_split_next(in.data, in.len, &pos, &p, &n)) {
    if (handle(p, tb_line_content(p, n), from, to) != 0) {
      status = 2;
      break;
    }
  }
  tb_buf_free(&in);
  return status;
}
