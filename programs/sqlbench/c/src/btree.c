/* B+ tree over the pager (spec/format.md sections 3 to 6). Pages stay as
 * bytes in their frames; fields are decoded on access. */
#include "sqlb.h"

#include <stdlib.h>
#include <string.h>

#define LEAF_ROWS 32u     /* offset of the first row in a leaf */
#define INT_CHILD0 32u    /* child i at 32 + 16 i, key i at 40 + 16 i */

static int64_t get_i64(const unsigned char *p) { return (int64_t)sqlb_get_u64(p); }

static uint64_t child_at(const unsigned char *d, uint32_t i) { return sqlb_get_u64(d + INT_CHILD0 + 16u * i); }
static int64_t key_at(const unsigned char *d, uint32_t i) { return get_i64(d + 40u + 16u * i); }

/* Number of keys <= x (upper bound). */
static uint32_t upper_bound(const unsigned char *d, uint32_t k, int64_t x) {
  uint32_t lo = 0, hi = k;
  while (lo < hi) {
    uint32_t mid = (lo + hi) / 2u;
    if (key_at(d, mid) <= x) lo = mid + 1u; else hi = mid;
  }
  return lo;
}

/* First row index with id >= x. */
static uint32_t lower_bound(const unsigned char *d, uint32_t n, uint32_t rowb, int64_t x) {
  uint32_t lo = 0, hi = n;
  while (lo < hi) {
    uint32_t mid = (lo + hi) / 2u;
    if (get_i64(d + LEAF_ROWS + rowb * mid) < x) lo = mid + 1u; else hi = mid;
  }
  return lo;
}

typedef struct {
  sqlb_frame *f;
  uint32_t idx; /* child index taken */
} path_ent;

/* Descends from the root to the leaf for x (section 5). The table must be
 * non-empty. */
static sqlb_frame *descend(sqlb_pager *p, uint32_t table, int64_t x, path_ent *path, sqlb_err *e) {
  const sqlb_tabdesc *t = &p->tables[table];
  uint64_t page = t->root;
  uint32_t level;
  for (level = 1; level < t->depth; level++) {
    sqlb_frame *f = sqlb_fetch(p, page, table, SQLB_KIND_INTERNAL, e);
    uint32_t i;
    if (!f) return NULL;
    i = upper_bound(f->data, sqlb_get_u32(f->data + 8), x);
    if (path) {
      path[level - 1].f = f;
      path[level - 1].idx = i;
    }
    page = child_at(f->data, i);
  }
  return sqlb_fetch(p, page, table, SQLB_KIND_LEAF, e);
}

int sqlb_lookup(sqlb_pager *p, uint32_t table, int64_t key, int64_t *row, sqlb_err *e) {
  uint32_t rowb = 8u * SQLB_COLS[table], n, i;
  sqlb_frame *leaf;
  if (p->tables[table].root == 0) return 0;
  leaf = descend(p, table, key, NULL, e);
  if (!leaf) return -1;
  n = sqlb_get_u32(leaf->data + 8);
  i = lower_bound(leaf->data, n, rowb, key);
  if (i < n && get_i64(leaf->data + LEAF_ROWS + rowb * i) == key) {
    if (row) sqlb_decode_row(row, leaf->data + LEAF_ROWS + rowb * i, table);
    return 1;
  }
  return 0;
}

/* The row encoding (format.md section 4), shared by every reader and
 * writer: column c of the table is stored at byte 8 c. The id is always
 * stored first. */
void sqlb_encode_row(unsigned char *dst, const int64_t *row, uint32_t table) {
  uint32_t c;
  for (c = 0; c < SQLB_COLS[table]; c++) sqlb_put_u64(dst + 8u * c, (uint64_t)row[c]);
}

void sqlb_decode_row(int64_t *row, const unsigned char *src, uint32_t table) {
  uint32_t c;
  for (c = 0; c < SQLB_COLS[table]; c++) row[c] = get_i64(src + 8u * c);
}

static void init_page(unsigned char *d, uint32_t kind, uint32_t table, uint32_t count) {
  sqlb_put_u32(d, kind);
  sqlb_put_u32(d + 4, table);
  sqlb_put_u32(d + 8, count);
}

/* Inserts (sep, child) into the parents along the path, splitting as needed
 * (section 6 steps 5 to 7). left is the page that was split. */
static int insert_parent(sqlb_pager *p, uint32_t table, path_ent *path, uint32_t depth, int64_t sep,
                         uint64_t child, uint64_t left, sqlb_err *e) {
  sqlb_tabdesc *t = &p->tables[table];
  int64_t keys[SQLB_IC + 1];
  uint64_t kids[SQLB_IC + 2];
  for (;;) {
    sqlb_frame *f;
    unsigned char *d;
    uint32_t k, ci, i, m;
    if (depth == 0) { /* root split */
      sqlb_frame *r = sqlb_allocate(p, e);
      if (!r) return -1;
      init_page(r->data, SQLB_KIND_INTERNAL, table, 1);
      sqlb_put_u64(r->data + INT_CHILD0, left);
      sqlb_put_u64(r->data + 40, (uint64_t)sep);
      sqlb_put_u64(r->data + 48, child);
      t->root = r->page;
      t->depth++;
      p->st.root_splits++;
      return 0;
    }
    depth--;
    f = path[depth].f;
    ci = path[depth].idx;
    d = f->data;
    f->dirty = 1;
    k = sqlb_get_u32(d + 8);
    if (k < SQLB_IC) {
      /* (key i, child i+1) pairs are 16 bytes at 40 + 16 i: shift pairs ci.. right. */
      memmove(d + 40u + 16u * (ci + 1u), d + 40u + 16u * ci, 16u * (k - ci));
      sqlb_put_u64(d + 40u + 16u * ci, (uint64_t)sep);
      sqlb_put_u64(d + 48u + 16u * ci, child);
      sqlb_put_u32(d + 8, k + 1u);
      return 0;
    }
    /* Internal split (step 6). */
    kids[0] = child_at(d, 0);
    for (i = 0; i < ci; i++) {
      keys[i] = key_at(d, i);
      kids[i + 1] = child_at(d, i + 1);
    }
    keys[ci] = sep;
    kids[ci + 1] = child;
    for (i = ci; i < k; i++) {
      keys[i + 1] = key_at(d, i);
      kids[i + 2] = child_at(d, i + 1);
    }
    m = (SQLB_IC + 1u) / 2u;
    memset(d + INT_CHILD0, 0, SQLB_PAGE_SIZE - INT_CHILD0);
    sqlb_put_u32(d + 8, m);
    sqlb_put_u64(d + INT_CHILD0, kids[0]);
    for (i = 0; i < m; i++) {
      sqlb_put_u64(d + 40u + 16u * i, (uint64_t)keys[i]);
      sqlb_put_u64(d + 48u + 16u * i, kids[i + 1]);
    }
    {
      sqlb_frame *r = sqlb_allocate(p, e);
      unsigned char *rd;
      uint32_t rk = SQLB_IC - m;
      if (!r) return -1;
      rd = r->data;
      init_page(rd, SQLB_KIND_INTERNAL, table, rk);
      sqlb_put_u64(rd + INT_CHILD0, kids[m + 1]);
      for (i = 0; i < rk; i++) {
        sqlb_put_u64(rd + 40u + 16u * i, (uint64_t)keys[m + 1 + i]);
        sqlb_put_u64(rd + 48u + 16u * i, kids[m + 2 + i]);
      }
      sep = keys[m];
      child = r->page;
      left = f->page;
      p->st.internal_splits++;
    }
  }
}

int sqlb_insert(sqlb_pager *p, uint32_t table, const int64_t *row, sqlb_err *e) {
  sqlb_tabdesc *t = &p->tables[table];
  uint32_t ncols = SQLB_COLS[table], rowb = 8u * ncols, lc = SQLB_LC[table], n, i, half;
  int64_t x = row[0];
  path_ent path[SQLB_MAX_DEPTH];
  unsigned char tmp[(254u + 1u) * 16u]; /* (LC + 1) rows, largest for either table */
  sqlb_frame *leaf, *right;
  unsigned char *d;
  if (t->root == 0) {
    sqlb_frame *f = sqlb_allocate(p, e);
    if (!f) return -1;
    init_page(f->data, SQLB_KIND_LEAF, table, 1);
    sqlb_encode_row(f->data + LEAF_ROWS, row, table);
    t->root = t->first = f->page;
    t->depth = 1;
    t->rows = 1;
    return 0;
  }
  leaf = descend(p, table, x, path, e);
  if (!leaf) return -1;
  d = leaf->data;
  n = sqlb_get_u32(d + 8);
  i = lower_bound(d, n, rowb, x);
  if (i < n && get_i64(d + LEAF_ROWS + rowb * i) == x) return 1;
  leaf->dirty = 1;
  if (n < lc) {
    unsigned char *at = d + LEAF_ROWS + rowb * i;
    memmove(at + rowb, at, (size_t)rowb * (n - i));
    sqlb_encode_row(at, row, table);
    sqlb_put_u32(d + 8, n + 1u);
    t->rows++;
    return 0;
  }
  /* Leaf split (step 4): form LC + 1 rows, left keeps the first half. */
  memcpy(tmp, d + LEAF_ROWS, (size_t)rowb * i);
  sqlb_encode_row(tmp + rowb * i, row, table);
  memcpy(tmp + rowb * (i + 1u), d + LEAF_ROWS + rowb * i, (size_t)rowb * (n - i));
  half = (lc + 1u) / 2u;
  memcpy(d + LEAF_ROWS, tmp, (size_t)rowb * half);
  memset(d + LEAF_ROWS + rowb * half, 0, SQLB_PAGE_SIZE - LEAF_ROWS - rowb * half);
  sqlb_put_u32(d + 8, half);
  right = sqlb_allocate(p, e);
  if (!right) return -1;
  init_page(right->data, SQLB_KIND_LEAF, table, lc + 1u - half);
  memcpy(right->data + LEAF_ROWS, tmp + rowb * half, (size_t)rowb * (lc + 1u - half));
  memcpy(right->data + 16, d + 16, 8); /* right.next = left.next */
  sqlb_put_u64(d + 16, right->page);
  p->st.leaf_splits++;
  if (insert_parent(p, table, path, t->depth - 1u, get_i64(tmp + rowb * half), right->page, leaf->page, e) != 0)
    return -1;
  t->rows++;
  return 0;
}

void sqlb_format_row(sqlb_buf *out, const int64_t *row, uint32_t ncols) {
  uint32_t c;
  for (c = 0; c < ncols; c++) {
    if (c) sqlb_buf_push(out, ",", 1);
    sqlb_buf_push_i64(out, row[c]);
  }
  sqlb_buf_push(out, "\n", 1);
}

int sqlb_update_in_place(sqlb_pager *p, uint32_t table, const int64_t *row, sqlb_err *e) {
  uint32_t ncols = SQLB_COLS[table], rowb = 8u * ncols, n, i;
  sqlb_frame *leaf = descend(p, table, row[0], NULL, e);
  if (!leaf) return -1;
  n = sqlb_get_u32(leaf->data + 8);
  i = lower_bound(leaf->data, n, rowb, row[0]);
  if (i >= n || get_i64(leaf->data + LEAF_ROWS + rowb * i) != row[0]) {
    sqlb_fail(e, 2, "format: updated key %lld not found", (long long)row[0]);
    return -1;
  }
  sqlb_encode_row(leaf->data + LEAF_ROWS + rowb * i, row, table);
  leaf->dirty = 1;
  return 0;
}

void sqlb_range_init(sqlb_rangeit *r, sqlb_pager *p, uint32_t table, int64_t lo, int64_t hi) {
  memset(r, 0, sizeof *r);
  r->p = p;
  r->table = table;
  r->ncols = SQLB_COLS[table];
  r->rowb = 8u * r->ncols;
  r->lo = lo;
  r->hi = hi;
}

int sqlb_range_next(sqlb_rangeit *r, int64_t *row, sqlb_err *e) {
  const unsigned char *src;
  if (r->state == 2) return 0;
  if (r->state == 0) {
    sqlb_frame *leaf;
    r->state = 2;
    if (r->lo > r->hi || r->p->tables[r->table].root == 0) return 0;
    leaf = descend(r->p, r->table, r->lo, NULL, e);
    if (!leaf) return -1;
    r->leaf = leaf->data;
    r->n = sqlb_get_u32(leaf->data + 8);
    r->i = lower_bound(leaf->data, r->n, r->rowb, r->lo);
    r->state = 1;
  }
  while (r->i == r->n) {
    uint64_t next = sqlb_get_u64(r->leaf + 16);
    sqlb_frame *leaf;
    r->state = 2;
    if (next == 0) return 0;
    if (++r->hops >= r->p->page_count) {
      sqlb_fail(e, 2, "format: leaf chain cycle");
      return -1;
    }
    leaf = sqlb_fetch(r->p, next, r->table, SQLB_KIND_LEAF, e);
    if (!leaf) return -1;
    r->leaf = leaf->data;
    r->n = sqlb_get_u32(leaf->data + 8);
    r->i = 0;
    r->state = 1;
  }
  src = r->leaf + LEAF_ROWS + r->rowb * r->i;
  if (get_i64(src) > r->hi) {
    r->state = 2;
    return 0;
  }
  sqlb_decode_row(row, src, r->table);
  r->i++;
  r->p->st.rows_visited++;
  return 1;
}

/* ------------------------------------------------------------ full scan */

void sqlb_scan_init(sqlb_scan *s, sqlb_pager *p, uint32_t table) {
  memset(s, 0, sizeof *s);
  s->p = p;
  s->table = table;
  s->ncols = SQLB_COLS[table];
  s->rowb = 8u * s->ncols;
  s->next = p->tables[table].first;
  s->visited = calloc((size_t)(p->page_count / 8u + 1u), 1);
  if (!s->visited) abort();
}

int sqlb_scan_next(sqlb_scan *s, int64_t *row, sqlb_err *e) {
  const unsigned char *src;
  int64_t id;
  while (s->pos == s->n) {
    uint64_t pg = s->next;
    sqlb_frame *f;
    if (pg == 0) {
      if (s->rows_seen != s->p->tables[s->table].rows) {
        sqlb_fail(e, 2, "format: row count mismatch");
        return -1;
      }
      return 0;
    }
    if (s->visited[pg >> 3] & (1u << (pg & 7u))) {
      sqlb_fail(e, 2, "format: leaf chain cycle");
      return -1;
    }
    s->visited[pg >> 3] |= (unsigned char)(1u << (pg & 7u));
    f = sqlb_fetch(s->p, pg, s->table, SQLB_KIND_LEAF, e);
    if (!f) return -1;
    s->leaf = f->data;
    s->n = sqlb_get_u32(f->data + 8);
    s->pos = 0;
    s->next = sqlb_get_u64(f->data + 16);
  }
  src = s->leaf + LEAF_ROWS + s->rowb * s->pos;
  id = get_i64(src);
  if (s->have_prev && id <= s->prev_id) {
    sqlb_fail(e, 2, "format: ids not increasing");
    return -1;
  }
  s->have_prev = 1;
  s->prev_id = id;
  sqlb_decode_row(row, src, s->table);
  s->pos++;
  s->rows_seen++;
  s->p->st.rows_visited++;
  return 1;
}

void sqlb_scan_free(sqlb_scan *s) {
  free(s->visited);
  s->visited = NULL;
}
