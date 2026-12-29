/* Whole-file validation (spec/format.md section 9). Reads pages directly,
 * outside the page cache: every tree from its root with inherited key
 * bounds, uniform leaf depth, the leaf chain, row counts, and that every
 * page belongs to exactly one tree. */
#include "sqlb.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
  sqlb_pager *p;
  uint32_t table;
  unsigned char *owned;          /* one byte per page */
  unsigned char *bufs;           /* one page buffer per level */
  uint64_t *leaves, *nexts;      /* leaves in tree order and their next pointers */
  uint64_t nleaves, cap, rows, pages_owned;
  sqlb_err *e;
} checker;

static int read_raw(checker *c, uint64_t page, unsigned char *buf) {
  size_t got = 0;
  while (got < SQLB_PAGE_SIZE) {
    ssize_t r = pread(c->p->fd, buf + got, SQLB_PAGE_SIZE - got, (off_t)(page * SQLB_PAGE_SIZE + got));
    if (r < 0) {
      if (errno == EINTR) continue;
      sqlb_fail(c->e, 2, "io: cannot read page %llu", (unsigned long long)page);
      return -1;
    }
    if (r == 0) {
      sqlb_fail(c->e, 2, "format: truncated page %llu", (unsigned long long)page);
      return -1;
    }
    got += (size_t)r;
  }
  return 0;
}

/* Keys in the subtree must lie in [lo, hi); has_lo/has_hi say whether the
 * bound exists. */
static int visit(checker *c, uint64_t page, uint32_t level, int has_lo, int64_t lo, int has_hi, int64_t hi) {
  sqlb_pager *p = c->p;
  uint32_t depth = p->tables[c->table].depth, want = level == depth ? SQLB_KIND_LEAF : SQLB_KIND_INTERNAL;
  unsigned char *d = c->bufs + (size_t)(level - 1) * SQLB_PAGE_SIZE;
  uint32_t n, i;
  if (page < 1 || page >= p->page_count) {
    sqlb_fail(c->e, 2, "format: page pointer %llu out of range", (unsigned long long)page);
    return -1;
  }
  if (c->owned[page]) {
    sqlb_fail(c->e, 2, "format: page %llu reached twice", (unsigned long long)page);
    return -1;
  }
  c->owned[page] = 1;
  c->pages_owned++;
  if (read_raw(c, page, d) != 0) return -1;
  if (sqlb_validate_page(d, p->page_count, c->e) != 0) return -1;
  if (sqlb_get_u32(d) != want || sqlb_get_u32(d + 4) != c->table) {
    sqlb_fail(c->e, 2, "format: unexpected page kind or table at page %llu", (unsigned long long)page);
    return -1;
  }
  n = sqlb_get_u32(d + 8);
  if (want == SQLB_KIND_LEAF) {
    uint32_t rowb = 8u * SQLB_COLS[c->table];
    int64_t first = (int64_t)sqlb_get_u64(d + 32), last = (int64_t)sqlb_get_u64(d + 32 + rowb * (n - 1));
    if ((has_lo && first < lo) || (has_hi && last >= hi)) {
      sqlb_fail(c->e, 2, "format: key outside parent bounds at page %llu", (unsigned long long)page);
      return -1;
    }
    if (c->nleaves == c->cap) {
      c->cap = c->cap ? c->cap * 2 : 256;
      c->leaves = realloc(c->leaves, c->cap * sizeof *c->leaves);
      c->nexts = realloc(c->nexts, c->cap * sizeof *c->nexts);
      if (!c->leaves || !c->nexts) abort();
    }
    c->leaves[c->nleaves] = page;
    c->nexts[c->nleaves] = sqlb_get_u64(d + 16);
    c->nleaves++;
    c->rows += n;
    return 0;
  }
  {
    int64_t k0 = (int64_t)sqlb_get_u64(d + 40), kl = (int64_t)sqlb_get_u64(d + 40 + 16 * (n - 1));
    if ((has_lo && k0 < lo) || (has_hi && kl >= hi)) {
      sqlb_fail(c->e, 2, "format: key outside parent bounds at page %llu", (unsigned long long)page);
      return -1;
    }
  }
  for (i = 0; i <= n; i++) {
    /* The buffer d is not reused by deeper levels, so reading it here is safe. */
    uint64_t child = sqlb_get_u64(d + 32 + 16 * i);
    int clo = i > 0 ? 1 : has_lo, chi = i < n ? 1 : has_hi;
    int64_t vlo = i > 0 ? (int64_t)sqlb_get_u64(d + 40 + 16 * (i - 1)) : lo;
    int64_t vhi = i < n ? (int64_t)sqlb_get_u64(d + 40 + 16 * i) : hi;
    if (visit(c, child, level + 1, clo, vlo, chi, vhi) != 0) return -1;
  }
  return 0;
}

int sqlb_check(sqlb_pager *p, sqlb_err *e) {
  checker c;
  uint32_t t;
  int rc = 0;
  uint64_t total[SQLB_TABLES] = {0, 0};
  memset(&c, 0, sizeof c);
  c.p = p;
  c.e = e;
  c.owned = calloc((size_t)p->page_count, 1);
  c.bufs = malloc((size_t)SQLB_MAX_DEPTH * SQLB_PAGE_SIZE);
  if (!c.owned || !c.bufs) abort();
  for (t = 0; t < SQLB_TABLES && rc == 0; t++) {
    const sqlb_tabdesc *td = &p->tables[t];
    uint64_t i;
    c.table = t;
    c.nleaves = 0;
    c.rows = 0;
    if (td->root == 0) continue;
    rc = visit(&c, td->root, 1, 0, 0, 0, 0);
    if (rc != 0) break;
    /* The leaf chain from the first leaf visits exactly the tree's leaves,
     * left to right. */
    if (td->first != c.leaves[0]) {
      sqlb_fail(e, 2, "format: first leaf of %s is not the leftmost leaf", SQLB_TABLE_NAMES[t]);
      rc = -1;
      break;
    }
    for (i = 0; i < c.nleaves; i++) {
      uint64_t want = i + 1 < c.nleaves ? c.leaves[i + 1] : 0;
      if (c.nexts[i] != want) {
        sqlb_fail(e, 2, "format: leaf chain of %s broken at page %llu", SQLB_TABLE_NAMES[t],
                  (unsigned long long)c.leaves[i]);
        rc = -1;
        break;
      }
    }
    if (rc != 0) break;
    if (c.rows != td->rows) {
      sqlb_fail(e, 2, "format: row count mismatch for %s", SQLB_TABLE_NAMES[t]);
      rc = -1;
      break;
    }
    total[t] = c.rows;
  }
  if (rc == 0 && c.pages_owned != p->page_count - 1) {
    sqlb_fail(e, 2, "format: %llu pages belong to no tree",
              (unsigned long long)(p->page_count - 1 - c.pages_owned));
    rc = -1;
  }
  if (rc == 0)
    printf("ok customers=%llu orders=%llu pages=%llu\n", (unsigned long long)total[0],
           (unsigned long long)total[1], (unsigned long long)p->page_count);
  free(c.owned);
  free(c.bufs);
  free(c.leaves);
  free(c.nexts);
  return rc;
}
