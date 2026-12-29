#include "toolb/numconv.h"

int tb_parse_count(const char *s, int64_t *out) {
  int64_t v = 0;
  size_t n = 0;
  for (; s[n]; n++) {
    if (s[n] < '0' || s[n] > '9' || n >= 18) return -1;
    v = v * 10 + (s[n] - '0');
  }
  if (n == 0) return -1;
  *out = v;
  return 0;
}

size_t tb_format_u64(uint64_t v, char *buf) {
  char tmp[24];
  size_t n = 0;
  do {
    tmp[n++] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  for (size_t i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
  buf[n] = 0;
  return n;
}

int tb_parse_int(const char *s, int64_t *out) {
  int neg = s[0] == '-';
  int64_t v;
  if (tb_parse_count(s + neg, &v) != 0) return -1;
  *out = neg ? -v : v;
  return 0;
}

size_t tb_format_base(uint64_t v, unsigned base, int upper, char *buf) {
  const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
  char tmp[72];
  size_t n = 0;
  do {
    tmp[n++] = digits[v % base];
    v /= base;
  } while (v);
  for (size_t i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
  buf[n] = 0;
  return n;
}

size_t tb_format_i64(int64_t v, char *buf) {
  if (v >= 0) return tb_format_u64((uint64_t)v, buf);
  buf[0] = '-';
  return 1 + tb_format_u64(0 - (uint64_t)v, buf + 1);
}

int tb_parse_size(const char *s, int64_t *out) {
  size_t n = 0;
  while (s[n]) n++;
  uint64_t mult = 1;
  if (n > 0 && (s[n - 1] == 'K' || s[n - 1] == 'M' || s[n - 1] == 'G')) {
    mult = s[n - 1] == 'K' ? 1024u : s[n - 1] == 'M' ? 1024u * 1024u : 1024u * 1024u * 1024u;
    n--;
  }
  if (n < 1 || n > 18) return -1;
  uint64_t v = 0;
  for (size_t i = 0; i < n; i++) {
    if (s[i] < '0' || s[i] > '9') return -1;
    v = v * 10 + (uint64_t)(s[i] - '0');
  }
  /* v < 10^18 and mult <= 2^30: compare without overflow. */
  if (v > (UINT64_C(1) << 63) / mult || v * mult >= (UINT64_C(1) << 63)) return -1;
  *out = (int64_t)(v * mult);
  return 0;
}
