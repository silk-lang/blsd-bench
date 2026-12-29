/* Statement execution (spec/m3.md sections 5.2 and 6): pull iterators over
 * the access paths, merged with the transaction's write buffer; hash join,
 * hash aggregation, qsort, limit; INSERT, UPDATE and commit. */
#include "sqlb.h"

#include <stdlib.h>
#include <string.h>

static void *grow(void *ptr, size_t n, size_t *cap, size_t size) {
  if (n == *cap) {
    *cap = *cap ? *cap * 2 : 16;
    ptr = realloc(ptr, *cap * size);
    if (!ptr) abort();
  }
  return ptr;
}

static int cmp_i64(const void *a, const void *b) {
  int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
  return x < y ? -1 : (x > y ? 1 : 0);
}

/* ------------------------------------------------------------ write buffer
 * Per table: a hash map from key to the row's new full value (an index into
 * a row array), plus the keys not in the tree as a list that is re-sorted
 * only when it changed (spec/m3.md 6.1). */

typedef struct {
  uint32_t ncols;
  sqlb_imap map; /* key -> row index */
  int64_t *rows; /* n rows of ncols values */
  unsigned char *isnew;
  size_t n, cap;
  int64_t *newkeys;
  size_t nnew, newcap;
  int sorted;
} wbuf;

typedef struct {
  wbuf t[SQLB_TABLES];
} txn;

static void txn_init(txn *tx) {
  int i;
  memset(tx, 0, sizeof *tx);
  for (i = 0; i < SQLB_TABLES; i++) {
    tx->t[i].ncols = SQLB_COLS[i];
    tx->t[i].sorted = 1;
    sqlb_imap_init(&tx->t[i].map);
  }
}

static void txn_free(txn *tx) {
  int i;
  for (i = 0; i < SQLB_TABLES; i++) {
    sqlb_imap_free(&tx->t[i].map);
    free(tx->t[i].rows);
    free(tx->t[i].isnew);
    free(tx->t[i].newkeys);
  }
  memset(tx, 0, sizeof *tx);
}

static const int64_t *wbuf_row(const wbuf *w, int64_t key) {
  const int64_t *ix;
  if (w->n == 0) return NULL;
  ix = sqlb_imap_get(&w->map, key);
  return ix ? w->rows + (size_t)*ix * w->ncols : NULL;
}

/* Stores the new value of row[0]; a key already buffered keeps its flag. */
static void wbuf_put(wbuf *w, const int64_t *row, int isnew) {
  int64_t *ix = sqlb_imap_get(&w->map, row[0]);
  if (ix) {
    memcpy(w->rows + (size_t)*ix * w->ncols, row, w->ncols * sizeof *row);
    return;
  }
  if (w->n == w->cap) {
    w->cap = w->cap ? w->cap * 2 : 16;
    w->rows = realloc(w->rows, w->cap * w->ncols * sizeof *w->rows);
    w->isnew = realloc(w->isnew, w->cap);
    if (!w->rows || !w->isnew) abort();
  }
  memcpy(w->rows + w->n * w->ncols, row, w->ncols * sizeof *row);
  w->isnew[w->n] = (unsigned char)isnew;
  sqlb_imap_put(&w->map, row[0], (int64_t)w->n);
  w->n++;
  if (isnew) {
    w->newkeys = grow(w->newkeys, w->nnew, &w->newcap, sizeof *w->newkeys);
    w->newkeys[w->nnew++] = row[0];
    w->sorted = 0;
  }
}

static void wbuf_sort_new(wbuf *w) {
  if (!w->sorted) {
    if (w->nnew > 1) qsort(w->newkeys, w->nnew, sizeof *w->newkeys, cmp_i64);
    w->sorted = 1;
  }
}

/* ------------------------------------------------------------ reads */

/* One session over an open file (spec/m4.md section 2): an explicit
 * transaction stays open across scripts. */
struct sqlb_session {
  sqlb_pager *p;
  txn *open; /* explicit transaction, or NULL */
  const char *sql;
};
typedef struct sqlb_session engine;

/* lookup k through the buffer (spec/m3.md 6.1). Returns 1 with the row,
 * 0 if absent, -1 on error. count: whether a hit counts as visited. */
static int lookup(engine *g, txn *tx, uint32_t table, int64_t key, int64_t *row, int count, sqlb_err *e) {
  int rc;
  if (tx) {
    const int64_t *r = wbuf_row(&tx->t[table], key);
    if (r) {
      memcpy(row, r, SQLB_COLS[table] * sizeof *row);
      if (count) g->p->st.rows_visited++;
      return 1;
    }
  }
  rc = sqlb_lookup(g->p, table, key, row, e);
  if (rc == 1 && count) g->p->st.rows_visited++;
  return rc;
}

/* An access path (scan, lookup or range) merged with the buffered rows. */
typedef struct {
  engine *g;
  uint32_t table, ncols;
  const sqlb_access *acc;
  txn *tx;
  int done;
  sqlb_scan scan;
  sqlb_rangeit range;
  const wbuf *w; /* merge with this buffer, or NULL */
  const int64_t *nk;
  size_t ni, nn;
  int have_pending, tree_done;
  int64_t pending[SQLB_NCOLS];
} access_it;

static size_t lower_bound_i64(const int64_t *a, size_t n, int64_t x) {
  size_t lo = 0, hi = n;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2u;
    if (a[mid] < x) lo = mid + 1u; else hi = mid;
  }
  return lo;
}

static void acc_open(access_it *a, engine *g, txn *tx, uint32_t table, const sqlb_access *acc) {
  memset(a, 0, sizeof *a);
  a->g = g;
  a->tx = tx;
  a->table = table;
  a->ncols = SQLB_COLS[table];
  a->acc = acc;
  if (acc->kind == ACC_LOOKUP) return;
  if (acc->kind == ACC_SCAN)
    sqlb_scan_init(&a->scan, g->p, table);
  else
    sqlb_range_init(&a->range, g->p, table, acc->lo, acc->hi);
  if (tx && tx->t[table].n > 0) {
    wbuf *w = &tx->t[table];
    int64_t lo = acc->kind == ACC_SCAN ? INT64_MIN : acc->lo, hi = acc->kind == ACC_SCAN ? INT64_MAX : acc->hi;
    wbuf_sort_new(w);
    a->w = w;
    a->nk = w->newkeys;
    if (lo <= hi) {
      a->ni = lower_bound_i64(w->newkeys, w->nnew, lo);
      a->nn = hi == INT64_MAX ? w->nnew : lower_bound_i64(w->newkeys, w->nnew, hi + 1);
    }
  }
}

static void acc_close(access_it *a) {
  if (a->acc->kind == ACC_SCAN) sqlb_scan_free(&a->scan);
}

static int tree_next(access_it *a, int64_t *row, sqlb_err *e) {
  return a->acc->kind == ACC_SCAN ? sqlb_scan_next(&a->scan, row, e) : sqlb_range_next(&a->range, row, e);
}

static int acc_next(access_it *a, int64_t *row, sqlb_err *e) {
  int rc;
  if (a->acc->kind == ACC_LOOKUP) {
    if (a->done) return 0;
    a->done = 1;
    return lookup(a->g, a->tx, a->table, a->acc->lo, row, 1, e);
  }
  if (!a->w) return tree_next(a, row, e);
  /* Merge: hold at most one pulled tree row (spec/m3.md 6.1). */
  if (!a->have_pending && !a->tree_done) {
    rc = tree_next(a, a->pending, e);
    if (rc < 0) return -1;
    if (rc == 0)
      a->tree_done = 1;
    else
      a->have_pending = 1;
  }
  if (!a->have_pending && a->ni == a->nn) return 0;
  if (!a->have_pending || (a->ni < a->nn && a->nk[a->ni] < a->pending[0])) {
    memcpy(row, wbuf_row(a->w, a->nk[a->ni]), a->ncols * sizeof *row);
    a->ni++;
    a->g->p->st.rows_visited++;
    return 1;
  }
  {
    const int64_t *r = wbuf_row(a->w, a->pending[0]);
    memcpy(row, r ? r : a->pending, a->ncols * sizeof *row);
  }
  a->have_pending = 0;
  return 1;
}

static int passes(const int64_t *r, const sqlb_access *acc) {
  size_t i;
  for (i = 0; i < acc->nfilt; i++) {
    int64_t v = r[acc->filt[i].col], k = acc->filt[i].val;
    int ok;
    switch (acc->filt[i].op) {
      case OP_EQ: ok = v == k; break;
      case OP_NE: ok = v != k; break;
      case OP_LT: ok = v < k; break;
      case OP_LE: ok = v <= k; break;
      case OP_GT: ok = v > k; break;
      default: ok = v >= k; break;
    }
    if (!ok) return 0;
  }
  return 1;
}

/* ------------------------------------------------------------ SELECT */

/* Rows of the driving table after its filters, probed against the join's
 * build table: tuples with SQLB_SLOTS slots. */
typedef struct {
  access_it drive;
  const sqlb_qplan *pl;
  const sqlb_imap *build; /* customers id -> region, or NULL */
} source;

static int src_next(source *s, int64_t *tup, sqlb_err *e) {
  int64_t row[SQLB_NCOLS];
  for (;;) {
    int rc = acc_next(&s->drive, row, e);
    if (rc <= 0) return rc;
    if (!passes(row, &s->pl->drive)) continue;
    if (s->build) {
      const int64_t *region = sqlb_imap_get(s->build, row[1]);
      if (!region) continue;
      memcpy(tup, row, 5 * sizeof *row);
      tup[5] = row[1];
      tup[6] = *region;
    } else {
      memcpy(tup + sqlb_slot(s->pl->driving, 0), row, s->drive.ncols * sizeof *row);
    }
    return 1;
  }
}

/* Hash aggregation state: groups in arrival order. */
typedef struct {
  size_t nk, ni, n, cap;
  int64_t *keys, *cnt, *acc;
  size_t *slots; /* group index + 1, 0 = empty */
  size_t mask;
} groups;

static uint64_t hash_keys(const int64_t *k, size_t nk) {
  uint64_t h = 0;
  size_t i;
  for (i = 0; i < nk; i++) h = sqlb_mix64(h ^ (uint64_t)k[i]);
  return h;
}

static size_t group_add(groups *g, const int64_t *k) {
  size_t i = g->n;
  if (g->n == g->cap) {
    g->cap = g->cap ? g->cap * 2 : 16;
    g->keys = realloc(g->keys, g->cap * (g->nk ? g->nk : 1) * sizeof *g->keys);
    g->cnt = realloc(g->cnt, g->cap * sizeof *g->cnt);
    g->acc = realloc(g->acc, g->cap * (g->ni ? g->ni : 1) * sizeof *g->acc);
    if (!g->keys || !g->cnt || !g->acc) abort();
  }
  memcpy(g->keys + i * g->nk, k, g->nk * sizeof *k);
  g->cnt[i] = 0;
  memset(g->acc + i * g->ni, 0, g->ni * sizeof *g->acc);
  g->n++;
  return i;
}

static size_t group_find(groups *g, const int64_t *k) {
  size_t h = (size_t)hash_keys(k, g->nk) & g->mask, gi;
  while (g->slots[h]) {
    gi = g->slots[h] - 1u;
    if (memcmp(g->keys + gi * g->nk, k, g->nk * sizeof *k) == 0) return gi;
    h = (h + 1u) & g->mask;
  }
  gi = group_add(g, k);
  g->slots[h] = gi + 1u;
  if (g->n * 2u > g->mask + 1u) { /* grow, keeping the load factor <= 1/2 */
    size_t j;
    g->mask = g->mask * 2u + 1u;
    free(g->slots);
    g->slots = calloc(g->mask + 1u, sizeof *g->slots);
    if (!g->slots) abort();
    for (j = 0; j < g->n; j++) {
      h = (size_t)hash_keys(g->keys + j * g->nk, g->nk) & g->mask;
      while (g->slots[h]) h = (h + 1u) & g->mask;
      g->slots[h] = j + 1u;
    }
  }
  return gi;
}

/* qsort has no context argument: the comparators read these. */
static const sqlb_qplan *sort_plan;
static const groups *sort_groups;

static int cmp_tuples(const void *a, const void *b) {
  const int64_t *x = a, *y = b;
  size_t i;
  for (i = 0; i < sort_plan->nkeys; i++) {
    const sqlb_sortkey *k = &sort_plan->keys[i];
    int64_t u = x[k->src], v = y[k->src];
    if (u != v) return (u < v) != (k->desc != 0) ? -1 : 1;
  }
  return 0;
}

static int cmp_groups(const void *a, const void *b) {
  size_t x = *(const size_t *)a, y = *(const size_t *)b, i;
  const groups *g = sort_groups;
  for (i = 0; i < sort_plan->nkeys; i++) {
    const sqlb_sortkey *k = &sort_plan->keys[i];
    int64_t u = k->agg ? g->acc[x * g->ni + (size_t)k->src] : g->keys[x * g->nk + (size_t)k->src];
    int64_t v = k->agg ? g->acc[y * g->ni + (size_t)k->src] : g->keys[y * g->nk + (size_t)k->src];
    if (u != v) return (u < v) != (k->desc != 0) ? -1 : 1;
  }
  return 0;
}

static void emit_tuple(const sqlb_select *s, const sqlb_qplan *pl, const int64_t *tup, sqlb_buf *out) {
  size_t i;
  for (i = 0; i < s->nitems; i++) {
    if (i) sqlb_buf_push(out, ",", 1);
    sqlb_buf_push_i64(out, tup[pl->outsrc[i]]);
  }
  sqlb_buf_push(out, "\n", 1);
}

static void emit_group(const sqlb_select *s, const sqlb_qplan *pl, const groups *g, size_t gi, sqlb_buf *out) {
  size_t i;
  for (i = 0; i < s->nitems; i++) {
    const sqlb_item *it = &s->items[i];
    if (i) sqlb_buf_push(out, ",", 1);
    if (it->kind == ITEM_COL)
      sqlb_buf_push_i64(out, g->keys[gi * g->nk + (size_t)pl->outsrc[i]]);
    else if (it->kind == ITEM_SUM && g->cnt[gi] == 0)
      sqlb_buf_push(out, "NULL", 4);
    else
      sqlb_buf_push_i64(out, g->acc[gi * g->ni + i]);
  }
  sqlb_buf_push(out, "\n", 1);
}

static int aggregate(const sqlb_select *s, const sqlb_qplan *pl, source *src, sqlb_buf *out, sqlb_err *e) {
  groups g;
  int64_t tup[SQLB_SLOTS], key[64], *kbuf = key;
  size_t *order = NULL, i, n;
  int rc;
  memset(&g, 0, sizeof g);
  g.nk = s->ngroup;
  g.ni = s->nitems;
  g.mask = 15;
  g.slots = calloc(g.mask + 1u, sizeof *g.slots);
  if (!g.slots) abort();
  if (g.nk > 64) {
    kbuf = malloc(g.nk * sizeof *kbuf);
    if (!kbuf) abort();
  }
  if (g.nk == 0) group_add(&g, kbuf);
  while ((rc = src_next(src, tup, e)) == 1) {
    size_t gi = 0;
    int64_t *acc;
    if (g.nk) {
      for (i = 0; i < g.nk; i++) kbuf[i] = tup[pl->gslots[i]];
      gi = group_find(&g, kbuf);
    }
    g.cnt[gi]++;
    acc = g.acc + gi * g.ni;
    for (i = 0; i < g.ni; i++) {
      const sqlb_item *it = &s->items[i];
      if (it->kind == ITEM_SUM) {
        if (!sqlb_add_i64(acc[i], tup[pl->outsrc[i]], &acc[i])) {
          sqlb_fail(e, 1, "overflow at %zu: integer overflow in SUM", it->off);
          rc = -1;
          break;
        }
      } else if (it->kind == ITEM_COUNT) {
        acc[i]++;
      }
    }
    if (rc < 0) break;
  }
  if (rc == 0) {
    n = g.n;
    order = malloc((n ? n : 1) * sizeof *order);
    if (!order) abort();
    for (i = 0; i < n; i++) order[i] = i;
    if (pl->sort && n > 1) {
      sort_plan = pl;
      sort_groups = &g;
      qsort(order, n, sizeof *order, cmp_groups);
    }
    if (s->has_limit && (uint64_t)s->limit < (uint64_t)n) n = (size_t)s->limit;
    for (i = 0; i < n; i++) emit_group(s, pl, &g, order[i], out);
  }
  free(order);
  if (kbuf != key) free(kbuf);
  free(g.keys);
  free(g.cnt);
  free(g.acc);
  free(g.slots);
  return rc;
}

static int sort_rows(const sqlb_select *s, const sqlb_qplan *pl, source *src, sqlb_buf *out, sqlb_err *e) {
  int64_t *rows = NULL;
  size_t n = 0, cap = 0, i;
  int rc;
  for (;;) {
    if (n == cap) {
      cap = cap ? cap * 2 : 256;
      rows = realloc(rows, cap * SQLB_SLOTS * sizeof *rows);
      if (!rows) abort();
    }
    rc = src_next(src, rows + n * SQLB_SLOTS, e);
    if (rc <= 0) break;
    n++;
  }
  if (rc == 0) {
    if (n > 1) {
      sort_plan = pl;
      qsort(rows, n, SQLB_SLOTS * sizeof *rows, cmp_tuples);
    }
    if (s->has_limit && (uint64_t)s->limit < (uint64_t)n) n = (size_t)s->limit;
    for (i = 0; i < n; i++) emit_tuple(s, pl, rows + i * SQLB_SLOTS, out);
  }
  free(rows);
  return rc;
}

static int stream_rows(const sqlb_select *s, const sqlb_qplan *pl, source *src, sqlb_buf *out, sqlb_err *e) {
  int64_t tup[SQLB_SLOTS];
  uint64_t n = 0;
  int rc;
  while ((rc = src_next(src, tup, e)) == 1) {
    emit_tuple(s, pl, tup, out);
    n++;
    if (s->has_limit && n >= (uint64_t)s->limit) return 0;
  }
  return rc;
}

static int run_select(engine *g, sqlb_select *s, sqlb_buf *out, sqlb_err *e) {
  sqlb_qplan pl;
  sqlb_imap build;
  source src;
  int rc = 0;
  if (sqlb_resolve_select(g->sql, s, e) != 0) return -1;
  sqlb_plan_select(s, &pl);
  if (s->explain) {
    sqlb_explain(s, &pl, out);
    sqlb_qplan_free(&pl);
    return 0;
  }
  if (s->has_limit && s->limit == 0) {
    sqlb_qplan_free(&pl);
    return 0;
  }
  memset(&src, 0, sizeof src);
  src.pl = &pl;
  if (pl.join) {
    access_it b;
    int64_t row[SQLB_NCOLS];
    sqlb_imap_init(&build);
    acc_open(&b, g, g->open, SQLB_CUSTOMERS, &pl.build);
    while ((rc = acc_next(&b, row, e)) == 1)
      if (passes(row, &pl.build)) sqlb_imap_put(&build, row[0], row[1]);
    acc_close(&b);
    src.build = &build;
  }
  if (rc == 0) {
    acc_open(&src.drive, g, g->open, (uint32_t)pl.driving, &pl.drive);
    if (pl.aggregating)
      rc = aggregate(s, &pl, &src, out, e);
    else if (pl.sort)
      rc = sort_rows(s, &pl, &src, out, e);
    else
      rc = stream_rows(s, &pl, &src, out, e);
    acc_close(&src.drive);
  }
  if (pl.join) sqlb_imap_free(&build);
  sqlb_qplan_free(&pl);
  return rc < 0 ? -1 : 0;
}

/* ------------------------------------------------------------ writes */

static int constraint(sqlb_err *e, size_t off, const char *msg) {
  sqlb_fail(e, 1, "constraint at %zu: %s", off, msg);
  return -1;
}

static int run_insert(engine *g, txn *tx, const sqlb_stmt *st, sqlb_err *e) {
  int table = sqlb_table_id(g->sql, st->table);
  int64_t tmp[SQLB_NCOLS];
  size_t i;
  if (table < 0) {
    sqlb_fail(e, 1, "unknown_table at %zu: no such table", st->table.off);
    return -1;
  }
  for (i = 0; i < st->ntuples; i++) {
    if (st->tuples[i].nvals != SQLB_COLS[table]) {
      sqlb_fail(e, 1, "semantic at %zu: wrong number of values", st->tuples[i].off);
      return -1;
    }
  }
  for (i = 0; i < st->ntuples; i++) {
    const sqlb_tuple *tp = &st->tuples[i];
    const int64_t *row = tp->vals;
    int rc;
    if (row[0] < 1) return constraint(e, tp->off, "id must be positive");
    if (table == SQLB_ORDERS) {
      rc = lookup(g, tx, SQLB_CUSTOMERS, row[1], tmp, 0, e);
      if (rc < 0) return -1;
      if (rc == 0) return constraint(e, tp->off, "unknown customer");
    }
    rc = lookup(g, tx, (uint32_t)table, row[0], tmp, 0, e);
    if (rc < 0) return -1;
    if (rc == 1) return constraint(e, tp->off, "duplicate id");
    wbuf_put(&tx->t[table], row, 1);
  }
  return 0;
}

static int run_update(engine *g, txn *tx, sqlb_stmt *st, sqlb_err *e) {
  int table = sqlb_table_id(g->sql, st->table), seen[SQLB_NCOLS] = {0}, *cols = NULL;
  uint32_t ncols;
  sqlb_access acc;
  access_it it;
  int64_t *rows = NULL, row[SQLB_NCOLS], tmp[SQLB_NCOLS];
  size_t i, j, n = 0, cap = 0;
  int rc;
  if (table < 0) {
    sqlb_fail(e, 1, "unknown_table at %zu: no such table", st->table.off);
    return -1;
  }
  ncols = SQLB_COLS[table];
  cols = malloc((st->nsets ? st->nsets : 1) * sizeof *cols);
  if (!cols) abort();
  for (i = 0; i < st->nsets; i++) {
    int c = sqlb_column_id(g->sql, table, st->sets[i].name);
    if (c < 0) {
      free(cols);
      sqlb_fail(e, 1, "unknown_column at %zu: no such column", st->sets[i].name.off);
      return -1;
    }
    if (c == 0 || seen[c]) {
      free(cols);
      sqlb_fail(e, 1, "semantic at %zu: %s", st->sets[i].name.off, c == 0 ? "cannot set id" : "column set twice");
      return -1;
    }
    seen[c] = 1;
    cols[i] = c;
  }
  if (sqlb_resolve_preds(g->sql, st->where, st->nwhere, table, e) != 0) {
    free(cols);
    return -1;
  }
  /* Collect the matching rows first, then compute and buffer the new ones. */
  sqlb_access_for(table, st->where, st->nwhere, &acc);
  acc_open(&it, g, tx, (uint32_t)table, &acc);
  for (;;) {
    rc = acc_next(&it, row, e);
    if (rc <= 0) break;
    if (!passes(row, &acc)) continue;
    if (n == cap) {
      cap = cap ? cap * 2 : 64;
      rows = realloc(rows, cap * ncols * sizeof *rows);
      if (!rows) abort();
    }
    memcpy(rows + n * ncols, row, ncols * sizeof *row);
    n++;
  }
  acc_close(&it);
  for (i = 0; i < n && rc == 0; i++) {
    const int64_t *old = rows + i * ncols;
    memcpy(row, old, ncols * sizeof *row);
    for (j = 0; j < st->nsets; j++) row[cols[j]] = st->sets[j].val;
    if (table == SQLB_ORDERS && row[1] != old[1]) {
      int r = lookup(g, tx, SQLB_CUSTOMERS, row[1], tmp, 0, e);
      if (r < 0) {
        rc = -1;
        break;
      }
      if (r == 0) {
        rc = constraint(e, st->off, "unknown customer");
        break;
      }
    }
    wbuf_put(&tx->t[table], row, 0);
  }
  free(rows);
  free(cols);
  free(acc.filt);
  return rc < 0 ? -1 : 0;
}

typedef struct {
  int64_t key;
  size_t idx;
} keyidx;

static int cmp_keyidx(const void *a, const void *b) {
  int64_t x = ((const keyidx *)a)->key, y = ((const keyidx *)b)->key;
  return x < y ? -1 : (x > y ? 1 : 0);
}

/* Applies the buffer: customers then orders, ascending keys; then flushes
 * (spec/m3.md 6.4). An empty buffer flushes nothing. */
static int commit(engine *g, txn *tx, sqlb_err *e) {
  int t;
  if (tx->t[0].n == 0 && tx->t[1].n == 0) return 0;
  for (t = 0; t < SQLB_TABLES; t++) {
    const wbuf *w = &tx->t[t];
    keyidx *ks;
    size_t i;
    if (w->n == 0) continue;
    ks = malloc(w->n * sizeof *ks);
    if (!ks) abort();
    for (i = 0; i < w->n; i++) {
      ks[i].key = w->rows[i * w->ncols];
      ks[i].idx = i;
    }
    if (w->n > 1) qsort(ks, w->n, sizeof *ks, cmp_keyidx);
    for (i = 0; i < w->n; i++) {
      const int64_t *row = w->rows + ks[i].idx * w->ncols;
      int rc;
      if (w->isnew[ks[i].idx]) {
        rc = sqlb_insert(g->p, (uint32_t)t, row, e);
        if (rc == 1) {
          sqlb_fail(e, 2, "format: duplicate key %lld at commit", (long long)row[0]);
          rc = -1;
        }
      } else {
        rc = sqlb_update_in_place(g->p, (uint32_t)t, row, e);
      }
      if (rc != 0) {
        free(ks);
        return -1;
      }
    }
    free(ks);
  }
  return sqlb_pager_flush(g->p, e);
}

/* ------------------------------------------------------------ script */

static int txn_error(sqlb_err *e, size_t off, const char *msg) {
  sqlb_fail(e, 1, "txn at %zu: %s", off, msg);
  return -1;
}

static int run_stmt(engine *g, sqlb_stmt *st, sqlb_buf *out, sqlb_err *e) {
  switch (st->kind) {
    case STMT_BEGIN:
      if (g->open) return txn_error(e, st->off, "transaction already open");
      g->open = malloc(sizeof *g->open);
      if (!g->open) abort();
      txn_init(g->open);
      return 0;
    case STMT_COMMIT:
    case STMT_ROLLBACK: {
      txn *tx = g->open;
      int rc = 0;
      if (!tx) return txn_error(e, st->off, "no open transaction");
      g->open = NULL;
      if (st->kind == STMT_COMMIT) rc = commit(g, tx, e);
      txn_free(tx);
      free(tx);
      return rc;
    }
    case STMT_SELECT:
      return run_select(g, &st->sel, out, e);
    default: {
      txn local, *tx = g->open;
      int rc;
      if (!tx) {
        txn_init(&local);
        tx = &local;
      }
      rc = st->kind == STMT_INSERT ? run_insert(g, tx, st, e) : run_update(g, tx, st, e);
      if (tx == &local) {
        if (rc == 0) rc = commit(g, tx, e);
        txn_free(&local);
      }
      return rc;
    }
  }
}

sqlb_session *sqlb_session_new(sqlb_pager *p) {
  sqlb_session *g = malloc(sizeof *g);
  if (!g) abort();
  g->p = p;
  g->open = NULL;
  g->sql = NULL;
  return g;
}

void sqlb_session_free(sqlb_session *g) {
  if (g->open) { /* an open transaction is discarded */
    txn_free(g->open);
    free(g->open);
  }
  free(g);
}

int sqlb_session_run(sqlb_session *g, const sqlb_script *sc, sqlb_buf *out, sqlb_err *e) {
  size_t i;
  int rc = 0;
  g->sql = sc->sql;
  for (i = 0; i < sc->n && rc == 0; i++) rc = run_stmt(g, &sc->stmts[i], out, e);
  return rc;
}

/* The rows of one access path, through the open transaction's buffer. */
static int session_access(sqlb_session *g, uint32_t table, const sqlb_access *acc, sqlb_buf *out, sqlb_err *e) {
  access_it it;
  int64_t row[SQLB_NCOLS];
  int rc;
  acc_open(&it, g, g->open, table, acc);
  while ((rc = acc_next(&it, row, e)) == 1) sqlb_format_row(out, row, it.ncols);
  acc_close(&it);
  return rc < 0 ? -1 : 0;
}

int sqlb_session_lookup(sqlb_session *g, uint32_t table, int64_t key, sqlb_buf *out, sqlb_err *e) {
  sqlb_access acc;
  memset(&acc, 0, sizeof acc);
  acc.kind = ACC_LOOKUP;
  acc.lo = acc.hi = key;
  return session_access(g, table, &acc, out, e);
}

int sqlb_session_range(sqlb_session *g, uint32_t table, int64_t lo, int64_t hi, sqlb_buf *out, sqlb_err *e) {
  sqlb_access acc;
  memset(&acc, 0, sizeof acc);
  acc.kind = ACC_RANGE;
  acc.lo = lo;
  acc.hi = hi;
  return session_access(g, table, &acc, out, e);
}

int sqlb_run_script(const sqlb_script *sc, sqlb_pager *p, sqlb_buf *out, sqlb_err *e) {
  sqlb_session *g = sqlb_session_new(p);
  int rc = sqlb_session_run(g, sc, out, e);
  sqlb_session_free(g); /* an error or the end of the script discards the transaction */
  return rc;
}
