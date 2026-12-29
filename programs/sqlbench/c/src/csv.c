/* CSV loader (spec/m2.md section 2). Reads the whole file, then checks and
 * inserts each row in file order. */
#include "sqlb.h"

#include <stdlib.h>
#include <string.h>

static const char *const HEADERS[SQLB_TABLES] = {"id,region\n",
                                                 "id,customer_id,day,amount_cents,status\n"};

static unsigned char *read_file(const char *path, size_t *len, sqlb_err *e) {
  sqlb_buf b = {0};
  unsigned char chunk[65536];
  size_t got;
  FILE *f = fopen(path, "rb");
  if (!f) {
    sqlb_fail(e, 2, "io: cannot open %s", path);
    return NULL;
  }
  while ((got = fread(chunk, 1, sizeof chunk, f)) > 0) sqlb_buf_push(&b, chunk, got);
  if (ferror(f)) {
    fclose(f);
    sqlb_buf_free(&b);
    sqlb_fail(e, 2, "io: cannot read %s", path);
    return NULL;
  }
  fclose(f);
  sqlb_buf_push(&b, "", 1); /* keep data non-null */
  *len = b.len - 1;
  return b.data;
}

/* Parses one decimal field ending at ',' (or LF for the last field). */
static int parse_field(const unsigned char *d, size_t len, size_t *pos, unsigned char end,
                       int64_t *out) {
  size_t i = *pos;
  int neg = 0;
  uint64_t mag = 0, limit;
  size_t digits = 0;
  if (i < len && d[i] == '-') {
    neg = 1;
    i++;
  }
  limit = neg ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
  while (i < len && d[i] >= '0' && d[i] <= '9') {
    uint64_t dig = (uint64_t)(d[i] - '0');
    if (mag > (limit - dig) / 10u) return 0;
    mag = mag * 10u + dig;
    digits++;
    i++;
  }
  if (digits == 0 || i >= len || d[i] != end) return 0;
  *out = neg ? (int64_t)(0u - mag) : (int64_t)mag;
  *pos = i + 1;
  return 1;
}

int sqlb_insert_csv(sqlb_pager *p, uint32_t table, const char *path, sqlb_err *e) {
  const char *header = HEADERS[table], *name = SQLB_TABLE_NAMES[table];
  size_t len, pos, hlen = strlen(header);
  uint32_t ncols = SQLB_COLS[table], c;
  uint64_t line = 1;
  int rc = 0;
  unsigned char *d = read_file(path, &len, e);
  if (!d) return -1;
  if (len < hlen || memcmp(d, header, hlen) != 0) {
    free(d);
    sqlb_fail(e, 2, "csv %s at line 1: bad header", name);
    return -1;
  }
  pos = hlen;
  while (pos < len) {
    int64_t row[SQLB_NCOLS];
    line++;
    for (c = 0; c < ncols; c++) {
      if (!parse_field(d, len, &pos, c == ncols - 1 ? '\n' : ',', &row[c])) {
        sqlb_fail(e, 2, "csv %s at line %llu: bad field", name, (unsigned long long)line);
        rc = -1;
        goto done;
      }
    }
    if (row[0] < 1) {
      sqlb_fail(e, 2, "csv %s at line %llu: id must be positive", name, (unsigned long long)line);
      rc = -1;
      goto done;
    }
    if (table == SQLB_ORDERS) {
      int r = sqlb_lookup(p, SQLB_CUSTOMERS, row[1], NULL, e);
      if (r < 0) {
        rc = -1;
        goto done;
      }
      if (r == 0) {
        sqlb_fail(e, 2, "csv %s at line %llu: unknown customer %lld", name, (unsigned long long)line,
                  (long long)row[1]);
        rc = -1;
        goto done;
      }
    }
    rc = sqlb_insert(p, table, row, e);
    if (rc == 1) {
      sqlb_fail(e, 2, "csv %s at line %llu: duplicate id %lld", name, (unsigned long long)line,
                (long long)row[0]);
      rc = -1;
    }
    if (rc != 0) goto done;
  }
done:
  free(d);
  return rc;
}
