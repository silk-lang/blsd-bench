/* join [-t SEP] [-1 FIELD] [-2 FIELD] [-a N] [-v N] FILE1 FILE2 (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

typedef struct {
  size_t off, len;
} span;

/* A line split into fields; key is the join field (empty if missing). */
typedef struct {
  span key;
  span *rest;
  size_t nrest;
} row;

typedef struct {
  row *rows;
  size_t n;
} table;

static int sep = -1;
static char osep = ' ';
static const char *g_data[2];

static int is_blank(char c) { return c == ' ' || c == '\t'; }

static void build(const tb_buf *b, int64_t field, table *t) {
  size_t pos = 0, cap = 0;
  const char *p;
  size_t len;
  span *fs = NULL;
  size_t fcap = 0;
  t->rows = NULL;
  t->n = 0;
  while (tb_split_next(b->data, b->len, &pos, &p, &len)) {
    size_t body = tb_line_content(p, len), base = (size_t)(p - b->data), nf = 0, i = 0;
    for (;;) {
      size_t start, end;
      if (sep < 0) {
        while (i < body && is_blank(p[i])) i++;
        if (i >= body) break;
        start = i;
        while (i < body && !is_blank(p[i])) i++;
        end = i;
      } else {
        start = i;
        const char *s = memchr(p + i, sep, body - i);
        end = s ? (size_t)(s - p) : body;
        i = end + 1;
      }
      if (nf == fcap) {
        fcap = fcap ? fcap * 2 : 16;
        fs = tb_xrealloc(fs, fcap * sizeof *fs);
      }
      fs[nf].off = base + start;
      fs[nf].len = end - start;
      nf++;
      if (sep >= 0 && end == body) break;
    }
    if (t->n == cap) {
      cap = cap ? cap * 2 : 64;
      t->rows = tb_xrealloc(t->rows, cap * sizeof *t->rows);
    }
    row *r = &t->rows[t->n++];
    r->key.off = 0;
    r->key.len = 0;
    r->rest = tb_xrealloc(NULL, (nf ? nf : 1) * sizeof *r->rest);
    r->nrest = 0;
    for (size_t k = 0; k < nf; k++) {
      if ((int64_t)k == field - 1) r->key = fs[k];
      else r->rest[r->nrest++] = fs[k];
    }
  }
  free(fs);
}

static int key_cmp(const char *da, const span *a, const char *db, const span *b) {
  size_t m = a->len < b->len ? a->len : b->len;
  int c = memcmp(da + a->off, db + b->off, m);
  if (c) return c;
  return a->len < b->len ? -1 : a->len > b->len ? 1 : 0;
}

static void put_rest(int f, const row *r) {
  for (size_t k = 0; k < r->nrest; k++) {
    tb_out_byte(osep);
    tb_out_write(g_data[f] + r->rest[k].off, r->rest[k].len);
  }
}

static void put_one(int f, const row *r) {
  tb_out_write(g_data[f] + r->key.off, r->key.len);
  put_rest(f, r);
  tb_out_byte('\n');
}

static size_t group_end(int f, const table *t, size_t i) {
  size_t j = i;
  while (j < t->n && key_cmp(g_data[f], &t->rows[j].key, g_data[f], &t->rows[i].key) == 0) j++;
  return j;
}

int toolb_cmd_join(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int c;
  /* Every option takes an argument, so there are at most argc of them;
   * they are validated in order of appearance once all are scanned. */
  int *L = tb_xrealloc(NULL, (size_t)argc * sizeof *L);
  const char **V = tb_xrealloc(NULL, (size_t)argc * sizeof *V);
  int nopt = 0;
  while ((c = tb_opts_next(&o, "t:1:2:a:v:")) != -1) {
    if (c == '?') {
      free(L);
      free(V);
      return 2;
    }
    L[nopt] = c;
    V[nopt++] = o.arg;
  }
  int64_t fields[2] = {1, 1};
  int unpaired[2] = {0, 0}, only[2] = {0, 0};
  int status = 0;
  for (int k = 0; k < nopt && !status; k++) {
    const char *v = V[k];
    if (L[k] == 't') {
      if (v[0] == 0 || v[1] != 0) status = tb_usage("invalid argument: ", v);
      else sep = (unsigned char)v[0];
    } else if (L[k] == '1' || L[k] == '2') {
      int64_t f;
      if (tb_parse_count(v, &f) != 0 || f == 0) status = tb_usage("invalid number: ", v);
      else fields[L[k] - '1'] = f;
    } else {
      if (strcmp(v, "1") != 0 && strcmp(v, "2") != 0) status = tb_usage("invalid argument: ", v);
      else if (L[k] == 'a') unpaired[v[0] - '1'] = 1;
      else only[v[0] - '1'] = 1;
    }
  }
  free(L);
  free(V);
  if (status) return status;
  int n = argc - o.index;
  if (n < 2) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  tb_buf in[2] = {{0}, {0}};
  for (int i = 0; i < 2 && !status; i++)
    if (tb_read_operand(argv[o.index + i], &in[i]) != 0) status = 2;
  if (status) {
    tb_buf_free(&in[0]);
    tb_buf_free(&in[1]);
    return status;
  }
  if (sep >= 0) osep = (char)sep;
  int any_only = only[0] || only[1];
  for (int i = 0; i < 2; i++) unpaired[i] |= only[i];
  table t[2];
  for (int i = 0; i < 2; i++) {
    build(&in[i], fields[i], &t[i]);
    g_data[i] = in[i].data;
  }
  size_t i = 0, j = 0;
  while (i < t[0].n && j < t[1].n) {
    int d = key_cmp(g_data[0], &t[0].rows[i].key, g_data[1], &t[1].rows[j].key);
    if (d < 0) {
      size_t e = group_end(0, &t[0], i);
      if (unpaired[0])
        for (size_t k = i; k < e; k++) put_one(0, &t[0].rows[k]);
      i = e;
    } else if (d > 0) {
      size_t e = group_end(1, &t[1], j);
      if (unpaired[1])
        for (size_t k = j; k < e; k++) put_one(1, &t[1].rows[k]);
      j = e;
    } else {
      size_t ea = group_end(0, &t[0], i), eb = group_end(1, &t[1], j);
      if (!any_only) {
        for (size_t x = i; x < ea; x++) {
          for (size_t y = j; y < eb; y++) {
            const row *ra = &t[0].rows[x];
            tb_out_write(g_data[0] + ra->key.off, ra->key.len);
            put_rest(0, ra);
            put_rest(1, &t[1].rows[y]);
            tb_out_byte('\n');
          }
        }
      }
      i = ea;
      j = eb;
    }
  }
  if (unpaired[0])
    for (; i < t[0].n; i++) put_one(0, &t[0].rows[i]);
  if (unpaired[1])
    for (; j < t[1].n; j++) put_one(1, &t[1].rows[j]);
  for (int f = 0; f < 2; f++) {
    for (size_t k = 0; k < t[f].n; k++) free(t[f].rows[k].rest);
    free(t[f].rows);
    tb_buf_free(&in[f]);
  }
  return 0;
}
