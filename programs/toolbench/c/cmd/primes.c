/* primes START STOP (spec/full.md section 6) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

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

static uint64_t isqrt_u64(uint64_t n) {
  uint64_t lo = 0, hi = 1000000000u; /* n < 10^18 */
  while (lo < hi) {
    uint64_t mid = lo + (hi - lo + 1) / 2;
    if (mid * mid <= n) lo = mid;
    else hi = mid - 1;
  }
  return lo;
}

#define SEGMENT (1u << 20)

/* Segmented sieve over [lo, hi] with base primes up to root. */
static void sieve(uint64_t lo, uint64_t hi, uint64_t root) {
  unsigned char *base = malloc(root + 1);
  unsigned char *seg = malloc(SEGMENT);
  if (!base || !seg) {
    free(base);
    free(seg);
    for (uint64_t n = lo; n <= hi; n++)
      if (is_prime(n)) {
        tb_out_u64(n);
        tb_out_byte('\n');
      }
    return;
  }
  memset(base, 1, root + 1);
  base[0] = 0;
  if (root >= 1) base[1] = 0;
  for (uint64_t i = 2; i * i <= root; i++)
    if (base[i])
      for (uint64_t j = i * i; j <= root; j += i) base[j] = 0;
  for (uint64_t s = lo; s <= hi; s += SEGMENT) {
    uint64_t e = hi - s < SEGMENT - 1 ? hi : s + SEGMENT - 1;
    memset(seg, 1, (size_t)(e - s + 1));
    for (uint64_t p = 2; p <= root; p++) {
      if (!base[p]) continue;
      uint64_t start = (s + p - 1) / p * p;
      if (start < p * p) start = p * p;
      for (uint64_t j = start; j <= e; j += p) seg[j - s] = 0;
    }
    for (uint64_t n = s; n <= e; n++)
      if (seg[n - s]) {
        tb_out_u64(n);
        tb_out_byte('\n');
      }
    if (e == hi) break;
  }
  free(base);
  free(seg);
}

int toolb_cmd_primes(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n < 2) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  int64_t lo, hi;
  if (tb_parse_count(argv[o.index], &lo) != 0) return tb_usage("invalid number: ", argv[o.index]);
  if (tb_parse_count(argv[o.index + 1], &hi) != 0) return tb_usage("invalid number: ", argv[o.index + 1]);
  if (lo < 2) lo = 2;
  if (hi < lo) return 0;
  uint64_t root = isqrt_u64((uint64_t)hi);
  if (root <= 2000000u) {
    sieve((uint64_t)lo, (uint64_t)hi, root);
  } else {
    for (uint64_t v = (uint64_t)lo; v <= (uint64_t)hi; v++)
      if (is_prime(v)) {
        tb_out_u64(v);
        tb_out_byte('\n');
      }
  }
  return 0;
}
