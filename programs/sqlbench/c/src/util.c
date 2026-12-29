#include "sqlb.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

void sqlb_fail(sqlb_err *e, int code, const char *fmt, ...) {
  va_list ap;
  e->code = code;
  va_start(ap, fmt);
  vsnprintf(e->msg, sizeof e->msg, fmt, ap);
  va_end(ap);
}

int sqlb_buf_flush(sqlb_buf *b) {
  int ok = 1;
  if (b->sink && b->len) ok = fwrite(b->data, 1, b->len, b->sink) == b->len;
  b->len = 0;
  return ok;
}

void sqlb_buf_push(sqlb_buf *b, const void *p, size_t n) {
  if (b->sink && b->len + n > SQLB_OUT_CHUNK) sqlb_buf_flush(b);
  if (b->len + n > b->cap) {
    size_t cap = b->cap ? b->cap * 2 : 4096;
    while (cap < b->len + n) cap *= 2;
    b->data = realloc(b->data, cap);
    if (!b->data) abort();
    b->cap = cap;
  }
  memcpy(b->data + b->len, p, n);
  b->len += n;
}

void sqlb_buf_push_i64(sqlb_buf *b, int64_t v) {
  char tmp[24];
  size_t i = sizeof tmp;
  uint64_t m = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
  do {
    tmp[--i] = (char)('0' + m % 10u);
    m /= 10u;
  } while (m);
  if (v < 0) tmp[--i] = '-';
  sqlb_buf_push(b, tmp + i, sizeof tmp - i);
}

void sqlb_buf_free(sqlb_buf *b) {
  free(b->data);
  b->data = NULL;
  b->len = b->cap = 0;
}

void sqlb_put_u32(unsigned char *p, uint32_t v) {
  int i;
  for (i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i));
}

void sqlb_put_u64(unsigned char *p, uint64_t v) {
  int i;
  for (i = 0; i < 8; i++) p[i] = (unsigned char)(v >> (8 * i));
}

uint32_t sqlb_get_u32(const unsigned char *p) {
  uint32_t v = 0;
  int i;
  for (i = 3; i >= 0; i--) v = (v << 8) | p[i];
  return v;
}

uint64_t sqlb_get_u64(const unsigned char *p) {
  uint64_t v = 0;
  int i;
  for (i = 7; i >= 0; i--) v = (v << 8) | p[i];
  return v;
}

int sqlb_add_i64(int64_t a, int64_t b, int64_t *out) {
  if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) return 0;
  *out = a + b;
  return 1;
}

/* splitmix64 finalizer, used by the open-addressing hash tables. */
uint64_t sqlb_mix64(uint64_t x) {
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9u;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebu;
  x ^= x >> 31;
  return x;
}

/* ------------------------------------------------------------ i64 -> i64 map
 * Open addressing with linear probing and the splitmix64 hash; the load
 * factor stays at or below 1/2. No deletion is needed. */

static void imap_alloc(sqlb_imap *m, size_t slots) {
  m->keys = malloc(slots * sizeof *m->keys);
  m->vals = malloc(slots * sizeof *m->vals);
  m->used = calloc(slots, 1);
  if (!m->keys || !m->vals || !m->used) abort();
  m->mask = slots - 1u;
}

void sqlb_imap_init(sqlb_imap *m) {
  m->n = 0;
  imap_alloc(m, 16);
}

int64_t *sqlb_imap_get(const sqlb_imap *m, int64_t key) {
  size_t h = (size_t)sqlb_mix64((uint64_t)key) & m->mask;
  while (m->used[h]) {
    if (m->keys[h] == key) return &m->vals[h];
    h = (h + 1u) & m->mask;
  }
  return NULL;
}

void sqlb_imap_put(sqlb_imap *m, int64_t key, int64_t val) {
  size_t h = (size_t)sqlb_mix64((uint64_t)key) & m->mask;
  while (m->used[h]) {
    if (m->keys[h] == key) {
      m->vals[h] = val;
      return;
    }
    h = (h + 1u) & m->mask;
  }
  m->used[h] = 1;
  m->keys[h] = key;
  m->vals[h] = val;
  m->n++;
  if (m->n * 2u > m->mask + 1u) { /* grow, keeping the load factor <= 1/2 */
    sqlb_imap old = *m;
    size_t i;
    imap_alloc(m, (old.mask + 1u) * 2u);
    for (i = 0; i <= old.mask; i++) {
      if (!old.used[i]) continue;
      h = (size_t)sqlb_mix64((uint64_t)old.keys[i]) & m->mask;
      while (m->used[h]) h = (h + 1u) & m->mask;
      m->used[h] = 1;
      m->keys[h] = old.keys[i];
      m->vals[h] = old.vals[i];
    }
    sqlb_imap_free(&old);
  }
}

void sqlb_imap_free(sqlb_imap *m) {
  free(m->keys);
  free(m->vals);
  free(m->used);
  m->keys = m->vals = NULL;
  m->used = NULL;
  m->n = 0;
}
