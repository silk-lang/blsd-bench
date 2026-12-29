/* sort [-rnu] [-k FIELD] [-t SEP] [FILE]... (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* One input line. Offsets point into the shared input buffer. With -n the
 * key's value is kept as sign, integer digits without leading zeros and
 * fraction digits without trailing zeros, so comparison is exact. */
typedef struct {
  size_t off, len;
  size_t koff, klen;
  size_t idx;
  int sign; /* -1, 0, 1 */
  size_t ioff, ilen, foff, flen;
} item;

static const char *g_data;
static int g_numeric, g_reverse;

static int is_blank(char c) { return c == ' ' || c == '\t'; }
static int is_digit(char c) { return c >= '0' && c <= '9'; }

static int bytes_cmp(const char *a, size_t an, const char *b, size_t bn) {
  int c = memcmp(a, b, an < bn ? an : bn);
  if (c) return c < 0 ? -1 : 1;
  return an < bn ? -1 : an > bn ? 1 : 0;
}

static void find_key(item *it, const char *s, int64_t field, int sep) {
  size_t n = it->len;
  it->koff = it->off;
  it->klen = n;
  if (field <= 0) return;
  size_t i = 0;
  if (sep < 0) {
    int64_t k = 0;
    for (;;) {
      while (i < n && is_blank(s[i])) i++;
      if (i >= n) break;
      if (++k == field) {
        it->koff = it->off + i;
        it->klen = n - i;
        return;
      }
      while (i < n && !is_blank(s[i])) i++;
    }
  } else {
    int64_t seps = 0;
    if (field == 1) {
      it->klen = n;
      return;
    }
    for (; i < n; i++) {
      if ((unsigned char)s[i] == (unsigned)sep && ++seps == field - 1) {
        it->koff = it->off + i + 1;
        it->klen = n - i - 1;
        return;
      }
    }
  }
  it->klen = 0;
}

static void parse_number(item *it) {
  const char *s = g_data + it->koff;
  size_t n = it->klen, i = 0;
  while (i < n && is_blank(s[i])) i++;
  int neg = 0;
  if (i < n && s[i] == '-') {
    neg = 1;
    i++;
  }
  size_t is = i;
  while (i < n && is_digit(s[i])) i++;
  size_t ie = i;
  size_t fs = i, fe = i;
  if (i < n && s[i] == '.') {
    fs = fe = i + 1;
    while (fe < n && is_digit(s[fe])) fe++;
  }
  while (is < ie && s[is] == '0') is++;
  while (fe > fs && s[fe - 1] == '0') fe--;
  it->ioff = it->koff + is;
  it->ilen = ie - is;
  it->foff = it->koff + fs;
  it->flen = fe - fs;
  it->sign = (it->ilen || it->flen) ? (neg ? -1 : 1) : 0;
}

static int num_cmp(const item *a, const item *b) {
  if (a->sign != b->sign) return a->sign < b->sign ? -1 : 1;
  if (a->sign == 0) return 0;
  int c;
  if (a->ilen != b->ilen) {
    c = a->ilen < b->ilen ? -1 : 1;
  } else {
    c = memcmp(g_data + a->ioff, g_data + b->ioff, a->ilen);
    if (c == 0) c = bytes_cmp(g_data + a->foff, a->flen, g_data + b->foff, b->flen);
    else c = c < 0 ? -1 : 1;
  }
  return a->sign < 0 ? -c : c;
}

static int key_cmp(const item *a, const item *b) {
  if (g_numeric) return num_cmp(a, b);
  return bytes_cmp(g_data + a->koff, a->klen, g_data + b->koff, b->klen);
}

static int item_cmp(const void *pa, const void *pb) {
  const item *a = pa, *b = pb;
  int c = key_cmp(a, b);
  if (c == 0) c = bytes_cmp(g_data + a->off, a->len, g_data + b->off, b->len);
  if (g_reverse) c = -c;
  if (c == 0) c = a->idx < b->idx ? -1 : a->idx > b->idx ? 1 : 0;
  return c;
}

int toolb_cmd_sort(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int reverse = 0, numeric = 0, unique = 0, c;
  const char *karg = NULL, *targ = NULL;
  while ((c = tb_opts_next(&o, "rnuk:t:")) != -1) {
    if (c == '?') return 2;
    if (c == 'r') reverse = 1;
    if (c == 'n') numeric = 1;
    if (c == 'u') unique = 1;
    if (c == 'k') karg = o.arg;
    if (c == 't') targ = o.arg;
  }
  int64_t field = 0;
  if (karg && (tb_parse_count(karg, &field) != 0 || field == 0))
    return tb_usage("invalid number: ", karg);
  int sep = -1;
  if (targ) {
    if (targ[0] == 0 || targ[1] != 0) return tb_usage("invalid argument: ", targ);
    sep = (unsigned char)targ[0];
  }
  static char *dash[] = {"-"};
  char **ops = argv + o.index;
  int nops = argc - o.index;
  if (nops == 0) {
    ops = dash;
    nops = 1;
  }
  tb_buf data = {0};
  item *items = NULL;
  size_t count = 0, cap = 0;
  int status = 0;
  for (int i = 0; i < nops; i++) {
    size_t start = data.len;
    if (tb_read_operand(ops[i], &data) != 0) {
      status = 2;
      continue;
    }
    size_t pos = start;
    const char *p;
    size_t n;
    while (tb_split_next(data.data, data.len, &pos, &p, &n)) {
      if (count == cap) {
        cap = cap ? cap * 2 : 1024;
        items = tb_xrealloc(items, cap * sizeof *items);
      }
      item *it = &items[count];
      it->off = (size_t)(p - data.data);
      it->len = tb_line_content(p, n);
      it->idx = count++;
    }
  }
  if (status == 0) {
    g_data = data.data;
    g_numeric = numeric;
    g_reverse = reverse;
    for (size_t i = 0; i < count; i++) {
      find_key(&items[i], g_data + items[i].off, field, sep);
      if (numeric) parse_number(&items[i]);
    }
    if (count > 1) qsort(items, count, sizeof *items, item_cmp);
    for (size_t i = 0; i < count; i++) {
      if (unique && i > 0 && key_cmp(&items[i - 1], &items[i]) == 0) continue;
      tb_out_write(g_data + items[i].off, items[i].len);
      tb_out_byte('\n');
    }
  }
  free(items);
  tb_buf_free(&data);
  return status;
}
