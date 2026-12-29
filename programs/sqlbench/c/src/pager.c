/* Pager: database file, 16 MiB LRU page cache and diagnostic counters
 * (spec/format.md sections 2, 7, 8 and 9). One pread or pwrite per page. */
#include "sqlb.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

const uint32_t SQLB_LC[SQLB_TABLES] = {254u, 101u};
const uint32_t SQLB_COLS[SQLB_TABLES] = {2u, 5u};
const char *const SQLB_TABLE_NAMES[SQLB_TABLES] = {"customers", "orders"};

static const unsigned char MAGIC[8] = {'S', 'Q', 'L', 'B', 'E', 'N', 'C', 'H'};

#define NSLOTS (2u * SQLB_CACHE_FRAMES)

/* ------------------------------------------------------------ raw I/O */

static int read_page(int fd, uint64_t page, unsigned char *buf) {
  size_t got = 0;
  while (got < SQLB_PAGE_SIZE) {
    ssize_t r = pread(fd, buf + got, SQLB_PAGE_SIZE - got, (off_t)(page * SQLB_PAGE_SIZE + got));
    if (r < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (r == 0) break;
    got += (size_t)r;
  }
  return (int)(got == SQLB_PAGE_SIZE);
}

static int write_page(sqlb_pager *p, uint64_t page, const unsigned char *buf, sqlb_err *e) {
  size_t put = 0;
  while (put < SQLB_PAGE_SIZE) {
    ssize_t r = pwrite(p->fd, buf + put, SQLB_PAGE_SIZE - put, (off_t)(page * SQLB_PAGE_SIZE + put));
    if (r < 0) {
      if (errno == EINTR) continue;
      sqlb_fail(e, 2, "io: cannot write page %llu", (unsigned long long)page);
      return -1;
    }
    put += (size_t)r;
  }
  p->st.page_writes++;
  return 0;
}

/* ------------------------------------------------------------ setup */

static void init(sqlb_pager *p) {
  uint32_t i;
  memset(p, 0, sizeof *p);
  p->fd = -1;
  p->page_count = 1;
  p->lru = p->mru = p->spare = -1;
  p->frames = calloc(SQLB_CACHE_FRAMES, sizeof *p->frames);
  p->slots = malloc(NSLOTS * sizeof *p->slots);
  if (!p->frames || !p->slots) abort();
  for (i = 0; i < NSLOTS; i++) p->slots[i] = -1;
  p->slot_mask = NSLOTS - 1u;
}

int sqlb_pager_create(sqlb_pager *p, const char *path, sqlb_err *e) {
  init(p);
  p->fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);
  if (p->fd < 0) {
    sqlb_fail(e, 2, "io: cannot create %s", path);
    return -1;
  }
  return 0;
}

int sqlb_pager_open(sqlb_pager *p, const char *path, int writable, sqlb_err *e) {
  unsigned char h[SQLB_PAGE_SIZE];
  struct stat sb;
  uint64_t pc, size;
  int rc, t;
  init(p);
  p->st.page_reads = 1;
  p->fd = open(path, writable ? O_RDWR : O_RDONLY);
  if (p->fd < 0) {
    sqlb_fail(e, 2, "io: cannot open %s", path);
    return -1;
  }
  rc = read_page(p->fd, 0, h);
  if (rc < 0) {
    sqlb_fail(e, 2, "io: cannot read %s", path);
    return -1;
  }
  if (rc == 0) {
    sqlb_fail(e, 2, "format: truncated header page");
    return -1;
  }
  if (memcmp(h, MAGIC, 8) != 0) {
    sqlb_fail(e, 2, "format: bad magic");
    return -1;
  }
  if (sqlb_get_u32(h + 8) != SQLB_VERSION) {
    sqlb_fail(e, 2, "format: unsupported version");
    return -1;
  }
  if (sqlb_get_u32(h + 12) != SQLB_PAGE_SIZE || sqlb_get_u32(h + 24) != SQLB_TABLES) {
    sqlb_fail(e, 2, "format: bad page size or table count");
    return -1;
  }
  if (fstat(p->fd, &sb) != 0) {
    sqlb_fail(e, 2, "io: cannot stat %s", path);
    return -1;
  }
  size = (uint64_t)sb.st_size;
  pc = sqlb_get_u64(h + 16);
  if (pc == 0 || size % SQLB_PAGE_SIZE != 0 || size / SQLB_PAGE_SIZE != pc) {
    sqlb_fail(e, 2, "format: file size does not match page count");
    return -1;
  }
  p->page_count = pc;
  for (t = 0; t < SQLB_TABLES; t++) {
    const unsigned char *d = h + 32 + 32 * t;
    sqlb_tabdesc *td = &p->tables[t];
    td->root = sqlb_get_u64(d);
    td->rows = sqlb_get_u64(d + 8);
    td->depth = sqlb_get_u32(d + 20);
    td->first = sqlb_get_u64(d + 24);
    if (sqlb_get_u32(d + 16) != SQLB_COLS[t]) {
      sqlb_fail(e, 2, "format: bad column count");
      return -1;
    }
    if (td->root == 0) {
      if (td->rows || td->depth || td->first) {
        sqlb_fail(e, 2, "format: bad empty table descriptor");
        return -1;
      }
    } else if (!(td->root < pc && td->first >= 1 && td->first < pc && td->depth >= 1 &&
                 td->depth <= SQLB_MAX_DEPTH)) {
      sqlb_fail(e, 2, "format: bad table descriptor");
      return -1;
    }
  }
  return 0;
}

static void header_bytes(const sqlb_pager *p, unsigned char *h) {
  int t;
  memset(h, 0, SQLB_PAGE_SIZE);
  memcpy(h, MAGIC, 8);
  sqlb_put_u32(h + 8, SQLB_VERSION);
  sqlb_put_u32(h + 12, SQLB_PAGE_SIZE);
  sqlb_put_u64(h + 16, p->page_count);
  sqlb_put_u32(h + 24, SQLB_TABLES);
  for (t = 0; t < SQLB_TABLES; t++) {
    unsigned char *d = h + 32 + 32 * t;
    sqlb_put_u64(d, p->tables[t].root);
    sqlb_put_u64(d + 8, p->tables[t].rows);
    sqlb_put_u32(d + 16, SQLB_COLS[t]);
    sqlb_put_u32(d + 20, p->tables[t].depth);
    sqlb_put_u64(d + 24, p->tables[t].first);
  }
}

static int cmp_page(const void *a, const void *b) {
  uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return x < y ? -1 : (x > y ? 1 : 0);
}

int sqlb_pager_flush(sqlb_pager *p, sqlb_err *e) {
  /* (page << 12 | frame) sorts by page; frame < 4096. */
  uint64_t *order = malloc((p->nframes ? p->nframes : 1) * sizeof *order);
  uint32_t n = 0, i;
  unsigned char h[SQLB_PAGE_SIZE];
  int rc = 0;
  if (!order) abort();
  for (i = 0; i < p->nframes; i++)
    if (p->frames[i].dirty && (int32_t)i != p->spare) order[n++] = (p->frames[i].page << 12) | i;
  if (n > 1) qsort(order, n, sizeof *order, cmp_page);
  for (i = 0; i < n && rc == 0; i++) {
    sqlb_frame *f = &p->frames[order[i] & 0xfffu];
    rc = write_page(p, f->page, f->data, e);
    f->dirty = 0;
  }
  free(order);
  if (rc == 0) {
    header_bytes(p, h);
    rc = write_page(p, 0, h, e);
  }
  return rc;
}

int sqlb_pager_close(sqlb_pager *p, int flush, sqlb_err *e) {
  int rc = 0;
  uint32_t i;
  if (flush && p->fd >= 0) rc = sqlb_pager_flush(p, e);
  if (p->fd >= 0 && close(p->fd) != 0 && rc == 0 && flush) {
    sqlb_fail(e, 2, "io: cannot close database");
    rc = -1;
  }
  p->fd = -1;
  if (p->frames)
    for (i = 0; i < p->nframes; i++) free(p->frames[i].data);
  free(p->frames);
  free(p->slots);
  p->frames = NULL;
  p->slots = NULL;
  return rc;
}

/* ------------------------------------------------------------ hash table */

static uint32_t slot_of(const sqlb_pager *p, uint64_t page) {
  return (uint32_t)sqlb_mix64(page) & p->slot_mask;
}

static int32_t lookup_frame(const sqlb_pager *p, uint64_t page) {
  uint32_t h = slot_of(p, page);
  int32_t f;
  while ((f = p->slots[h]) >= 0) {
    if (p->frames[f].page == page) return f;
    h = (h + 1) & p->slot_mask;
  }
  return -1;
}

static void insert_slot(sqlb_pager *p, uint64_t page, int32_t f) {
  uint32_t h = slot_of(p, page);
  while (p->slots[h] >= 0) h = (h + 1) & p->slot_mask;
  p->slots[h] = f;
}

/* Linear-probing deletion with backward shift (no tombstones). */
static void remove_slot(sqlb_pager *p, uint64_t page) {
  uint32_t h = slot_of(p, page), j;
  while (p->frames[p->slots[h]].page != page) h = (h + 1) & p->slot_mask;
  j = h;
  for (;;) {
    uint32_t home;
    j = (j + 1) & p->slot_mask;
    if (p->slots[j] < 0) break;
    home = slot_of(p, p->frames[p->slots[j]].page);
    /* Move slot j back to h unless its home lies cyclically in (h, j]. */
    if ((j > h) ? (home <= h || home > j) : (home <= h && home > j)) {
      p->slots[h] = p->slots[j];
      h = j;
    }
  }
  p->slots[h] = -1;
}

/* ------------------------------------------------------------ recency list */

static void unlink_frame(sqlb_pager *p, int32_t f) {
  sqlb_frame *fr = &p->frames[f];
  if (fr->prev >= 0) p->frames[fr->prev].next = fr->next; else p->lru = fr->next;
  if (fr->next >= 0) p->frames[fr->next].prev = fr->prev; else p->mru = fr->prev;
  fr->prev = fr->next = -1;
}

static void push_mru(sqlb_pager *p, int32_t f) {
  sqlb_frame *fr = &p->frames[f];
  fr->prev = p->mru;
  fr->next = -1;
  if (p->mru >= 0) p->frames[p->mru].next = f; else p->lru = f;
  p->mru = f;
}

/* Returns a detached frame for a new page: a spare, a never-used frame, or
 * the evicted least recently used one (format.md section 7.5). */
static int32_t take_frame(sqlb_pager *p, sqlb_err *e) {
  int32_t f;
  sqlb_frame *fr;
  if (p->spare >= 0) {
    f = p->spare;
    p->spare = -1;
    return f;
  }
  if (p->nframes < SQLB_CACHE_FRAMES) {
    f = (int32_t)p->nframes++;
    p->frames[f].data = malloc(SQLB_PAGE_SIZE);
    if (!p->frames[f].data) abort();
    p->frames[f].prev = p->frames[f].next = -1;
    return f;
  }
  f = p->lru;
  fr = &p->frames[f];
  unlink_frame(p, f);
  remove_slot(p, fr->page);
  if (fr->dirty) {
    fr->dirty = 0;
    if (write_page(p, fr->page, fr->data, e) != 0) {
      p->spare = f;
      return -1;
    }
  }
  return f;
}

/* ------------------------------------------------------------ fetch / allocate */

int sqlb_validate_page(const unsigned char *d, uint64_t page_count, sqlb_err *e) {
  uint32_t kind = sqlb_get_u32(d), table = sqlb_get_u32(d + 4), n = sqlb_get_u32(d + 8), i;
  if (table >= SQLB_TABLES) {
    sqlb_fail(e, 2, "format: bad table id");
    return -1;
  }
  if (kind == SQLB_KIND_LEAF) {
    uint32_t rowb = 8u * SQLB_COLS[table];
    const unsigned char *r = d + 32;
    if (n < 1 || n > SQLB_LC[table]) {
      sqlb_fail(e, 2, "format: bad leaf row count");
      return -1;
    }
    if (sqlb_get_u64(d + 16) >= page_count) {
      sqlb_fail(e, 2, "format: bad next pointer");
      return -1;
    }
    for (i = 1; i < n; i++, r += rowb) {
      if ((int64_t)sqlb_get_u64(r + rowb) <= (int64_t)sqlb_get_u64(r)) {
        sqlb_fail(e, 2, "format: keys out of order");
        return -1;
      }
    }
    return 0;
  }
  if (kind == SQLB_KIND_INTERNAL) {
    if (n < 1 || n > SQLB_IC) {
      sqlb_fail(e, 2, "format: bad key count");
      return -1;
    }
    for (i = 0; i <= n; i++) {
      uint64_t c = sqlb_get_u64(d + 32 + 16 * i);
      if (c < 1 || c >= page_count) {
        sqlb_fail(e, 2, "format: bad child pointer");
        return -1;
      }
    }
    for (i = 1; i < n; i++) {
      if ((int64_t)sqlb_get_u64(d + 40 + 16 * i) <= (int64_t)sqlb_get_u64(d + 40 + 16 * (i - 1))) {
        sqlb_fail(e, 2, "format: keys out of order");
        return -1;
      }
    }
    return 0;
  }
  sqlb_fail(e, 2, "format: bad page kind");
  return -1;
}

sqlb_frame *sqlb_fetch(sqlb_pager *p, uint64_t page, uint32_t table, uint32_t kind, sqlb_err *e) {
  int32_t f = lookup_frame(p, page);
  sqlb_frame *fr;
  if (f >= 0) {
    p->st.cache_hits++;
    if (f != p->mru) {
      unlink_frame(p, f);
      push_mru(p, f);
    }
    fr = &p->frames[f];
  } else {
    int rc;
    f = take_frame(p, e);
    if (f < 0) return NULL;
    fr = &p->frames[f];
    rc = read_page(p->fd, page, fr->data);
    if (rc <= 0) {
      p->spare = f;
      if (rc < 0)
        sqlb_fail(e, 2, "io: cannot read page %llu", (unsigned long long)page);
      else
        sqlb_fail(e, 2, "format: truncated page");
      return NULL;
    }
    p->st.page_reads++;
    if (sqlb_validate_page(fr->data, p->page_count, e) != 0) {
      p->spare = f;
      return NULL;
    }
    fr->page = page;
    fr->dirty = 0;
    insert_slot(p, page, f);
    push_mru(p, f);
  }
  if (sqlb_get_u32(fr->data) != kind || sqlb_get_u32(fr->data + 4) != table) {
    sqlb_fail(e, 2, "format: unexpected page kind or table at page %llu", (unsigned long long)page);
    return NULL;
  }
  return fr;
}

sqlb_frame *sqlb_allocate(sqlb_pager *p, sqlb_err *e) {
  int32_t f = take_frame(p, e);
  sqlb_frame *fr;
  if (f < 0) return NULL;
  fr = &p->frames[f];
  fr->page = p->page_count++;
  fr->dirty = 1;
  memset(fr->data, 0, SQLB_PAGE_SIZE);
  insert_slot(p, fr->page, f);
  push_mru(p, f);
  p->st.page_allocs++;
  return fr;
}

void sqlb_print_stats(const sqlb_stats *s, FILE *f) {
  fprintf(f,
          "stats page_reads=%llu cache_hits=%llu page_writes=%llu page_allocs=%llu "
          "leaf_splits=%llu internal_splits=%llu root_splits=%llu rows_visited=%llu\n",
          (unsigned long long)s->page_reads, (unsigned long long)s->cache_hits,
          (unsigned long long)s->page_writes, (unsigned long long)s->page_allocs,
          (unsigned long long)s->leaf_splits, (unsigned long long)s->internal_splits,
          (unsigned long long)s->root_splits, (unsigned long long)s->rows_visited);
}
