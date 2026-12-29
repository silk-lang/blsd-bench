/* factor [NUMBER]... (spec/full.md section 6) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* Operands stay below 10^18 < 2^60, so sums of two residues fit. */
static uint64_t mulmod(uint64_t a, uint64_t b, uint64_t m) {
  uint64_t r = 0;
  a %= m;
  while (b) {
    if (b & 1) r = (r + a) % m;
    a = (a + a) % m;
    b >>= 1;
  }
  return r;
}

static uint64_t powmod(uint64_t a, uint64_t e, uint64_t m) {
  uint64_t r = 1 % m;
  a %= m;
  while (e) {
    if (e & 1) r = mulmod(r, a, m);
    a = mulmod(a, a, m);
    e >>= 1;
  }
  return r;
}

static const uint64_t BASES[] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};

static int is_prime(uint64_t n) {
  if (n < 2) return 0;
  for (size_t i = 0; i < 12; i++)
    if (n % BASES[i] == 0) return n == BASES[i];
  uint64_t d = n - 1;
  int r = 0;
  while (d % 2 == 0) {
    d /= 2;
    r++;
  }
  for (size_t i = 0; i < 12; i++) {
    uint64_t x = powmod(BASES[i], d, n);
    if (x == 1 || x == n - 1) continue;
    int ok = 0;
    for (int k = 0; k < r - 1; k++) {
      x = mulmod(x, x, n);
      if (x == n - 1) {
        ok = 1;
        break;
      }
    }
    if (!ok) return 0;
  }
  return 1;
}

static uint64_t gcd(uint64_t a, uint64_t b) {
  while (b) {
    uint64_t t = a % b;
    a = b;
    b = t;
  }
  return a;
}

static uint64_t rho(uint64_t n) {
  if (n % 2 == 0) return 2;
  for (uint64_t c = 1;; c++) {
    uint64_t x = 2, y = 2, d = 1;
    while (d == 1) {
      x = (mulmod(x, x, n) + c) % n;
      y = (mulmod(y, y, n) + c) % n;
      y = (mulmod(y, y, n) + c) % n;
      d = gcd(x > y ? x - y : y - x, n);
    }
    if (d != n) return d;
  }
}

static int cmp_u64(const void *a, const void *b) {
  uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return x < y ? -1 : x > y;
}

static void factor_one(uint64_t n) {
  uint64_t out[64];
  size_t k = 0;
  tb_out_u64(n);
  tb_out_byte(':');
  if (n >= 2) {
    for (uint64_t p = 2; p < 1000; p++)
      while (n % p == 0 && n >= p) {
        out[k++] = p;
        n /= p;
      }
    uint64_t stack[64];
    size_t sp = 0;
    if (n > 1) stack[sp++] = n;
    while (sp) {
      uint64_t m = stack[--sp];
      if (is_prime(m)) {
        out[k++] = m;
        continue;
      }
      uint64_t d = rho(m);
      stack[sp++] = d;
      stack[sp++] = m / d;
    }
    qsort(out, k, sizeof out[0], cmp_u64);
  }
  for (size_t i = 0; i < k; i++) {
    tb_out_byte(' ');
    tb_out_u64(out[i]);
  }
  tb_out_byte('\n');
}

static int status;

static void word(const char *w, size_t n) {
  char buf[19];
  int64_t v;
  if (n >= 1 && n <= 18) {
    memcpy(buf, w, n);
    buf[n] = 0;
    if (strlen(buf) == n && tb_parse_count(buf, &v) == 0) {
      factor_one((uint64_t)v);
      return;
    }
  }
  char *msg = tb_xrealloc(NULL, n + 1);
  memcpy(msg, w, n);
  msg[n] = 0;
  tb_usage("invalid number: ", msg);
  free(msg);
  status = 2;
}

static int is_space(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

int toolb_cmd_factor(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  status = 0;
  if (o.index < argc) {
    for (int k = o.index; k < argc; k++) word(argv[k], strlen(argv[k]));
    return status;
  }
  tb_buf in = {0};
  if (tb_read_operand("-", &in) != 0) return 2;
  size_t i = 0;
  while (i < in.len) {
    while (i < in.len && is_space((unsigned char)in.data[i])) i++;
    size_t s = i;
    while (i < in.len && !is_space((unsigned char)in.data[i])) i++;
    if (i > s) word(in.data + s, i - s);
  }
  tb_buf_free(&in);
  return status;
}
