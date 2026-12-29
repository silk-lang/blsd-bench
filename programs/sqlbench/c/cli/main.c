/* Thin CLI over the library (spec/m2.md section 1, spec/m3.md section 1). */
#include "sqlb.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char USAGE[] =
    "usage: sqlb [--stats] load DB CUSTOMERS_CSV ORDERS_CSV | append DB TABLE CSV | query DB SQL | "
    "get DB TABLE KEY | range DB TABLE LO HI | check DB | trace DB TRACE [LATFILE]";

static int finish(const sqlb_err *e) {
  fflush(stdout);
  fprintf(stderr, "error: %s\n", e->msg);
  return e->code;
}

static int parse_table(const char *s, uint32_t *t) {
  uint32_t i;
  for (i = 0; i < SQLB_TABLES; i++) {
    if (strcmp(s, SQLB_TABLE_NAMES[i]) == 0) {
      *t = i;
      return 1;
    }
  }
  return 0;
}

/* -?[0-9]+ fitting in i64. */
static int parse_key(const char *s, int64_t *out) {
  int neg = 0;
  uint64_t mag = 0, limit;
  if (*s == '-') {
    neg = 1;
    s++;
  }
  if (!*s) return 0;
  limit = neg ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
  for (; *s; s++) {
    uint64_t dig;
    if (*s < '0' || *s > '9') return 0;
    dig = (uint64_t)(*s - '0');
    if (mag > (limit - dig) / 10u) return 0;
    mag = mag * 10u + dig;
  }
  *out = neg ? (int64_t)(0u - mag) : (int64_t)mag;
  return 1;
}

/* Closes the pager; on success prints the counters if asked. */
static int done(sqlb_pager *p, int ok, int flush, int stats, sqlb_err *e) {
  if (sqlb_pager_close(p, ok && flush, e) != 0) ok = 0;
  if (!ok) return finish(e);
  if (fflush(stdout) != 0) {
    sqlb_fail(e, 2, "io: cannot write stdout");
    return finish(e);
  }
  if (stats) sqlb_print_stats(&p->st, stderr);
  return 0;
}

/* ------------------------------------------------------------ trace
 * spec/m4.md section 2. */

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

static unsigned char *read_all(const char *path, size_t *len, sqlb_err *e) {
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
  sqlb_buf_push(&b, "", 1); /* keep data non-null and NUL-terminated */
  *len = b.len - 1;
  return b.data;
}

static int bad_op(sqlb_err *e, uint64_t line) {
  sqlb_fail(e, 2, "trace at line %llu: bad op", (unsigned long long)line);
  return -1;
}

/* Runs one operation: line is NUL-terminated (its LF replaced). */
static int trace_op(sqlb_session *s, char *line, size_t len, uint64_t n, sqlb_buf *out, sqlb_err *e) {
  char *f[4];
  size_t nf = 0, i;
  uint32_t t;
  int64_t k[2];
  if (len >= 2 && line[0] == 'Q' && line[1] == ' ') {
    sqlb_script sc;
    int rc;
    if (sqlb_parse_script(line + 2, &sc, e) != 0) {
      rc = -1;
    } else {
      rc = sqlb_session_run(s, &sc, out, e);
      sqlb_script_free(&sc);
    }
    if (rc != 0 && e->code == 1) {
      char msg[sizeof e->msg];
      memcpy(msg, e->msg, sizeof msg);
      sqlb_fail(e, 1, "trace at line %llu: %s", (unsigned long long)n, msg);
    }
    return rc;
  }
  if (memchr(line, '\0', len)) return bad_op(e, n);
  f[nf++] = line;
  for (i = 0; i < len; i++) {
    if (line[i] != ' ') continue;
    if (nf == 4) return bad_op(e, n);
    line[i] = '\0';
    f[nf++] = line + i + 1;
  }
  if (!((nf == 3 && strcmp(f[0], "L") == 0) || (nf == 4 && strcmp(f[0], "R") == 0))) return bad_op(e, n);
  if (!parse_table(f[1], &t)) return bad_op(e, n);
  for (i = 2; i < nf; i++)
    if (!parse_key(f[i], &k[i - 2])) return bad_op(e, n);
  return nf == 3 ? sqlb_session_lookup(s, t, k[0], out, e) : sqlb_session_range(s, t, k[0], k[1], out, e);
}

static int write_latencies(const char *path, const uint64_t *lat, size_t n, sqlb_err *e) {
  sqlb_buf b = {0};
  FILE *f = fopen(path, "wb");
  size_t i;
  int ok;
  if (!f) {
    sqlb_fail(e, 2, "io: cannot open %s", path);
    return -1;
  }
  b.sink = f;
  for (i = 0; i < n; i++) {
    sqlb_buf_push_i64(&b, (int64_t)lat[i]);
    sqlb_buf_push(&b, "\n", 1);
  }
  ok = sqlb_buf_flush(&b);
  sqlb_buf_free(&b);
  if (fclose(f) != 0) ok = 0;
  if (!ok) {
    sqlb_fail(e, 2, "io: cannot write %s", path);
    return -1;
  }
  return 0;
}

static int cmd_trace(const char *db, const char *path, const char *latpath, int stats) {
  sqlb_err e = {0, {0}};
  sqlb_pager p;
  sqlb_session *s;
  sqlb_buf out = {0};
  uint64_t h = 0xcbf29ce484222325u, rows = 0, ops = 0, *lat = NULL, t0, t1, prev;
  size_t len, pos = 0, i;
  int rc = 0;
  char *data = (char *)read_all(path, &len, &e);
  if (!data) return finish(&e);
  if (len > 0 && data[len - 1] != '\n') {
    free(data);
    bad_op(&e, 1);
    return finish(&e);
  }
  for (i = 0; i < len; i++) ops += data[i] == '\n';
  if (sqlb_pager_open(&p, db, 1, &e) != 0) {
    free(data);
    return done(&p, 0, 0, 0, &e);
  }
  if (latpath) {
    lat = malloc((size_t)(ops ? ops : 1) * sizeof *lat);
    if (!lat) abort();
  }
  s = sqlb_session_new(&p);
  t0 = now_ns();
  prev = t0;
  for (i = 0; i < ops && rc == 0; i++) {
    char *line = data + pos, *end = memchr(line, '\n', len - pos);
    size_t n = (size_t)(end - line), j;
    *end = '\0';
    pos += n + 1u;
    rc = trace_op(s, line, n, (uint64_t)i + 1u, &out, &e);
    for (j = 0; j < out.len; j++) {
      h = (h ^ out.data[j]) * 0x100000001b3u;
      rows += out.data[j] == '\n';
    }
    out.len = 0;
    if (lat) {
      uint64_t t = now_ns();
      lat[i] = t - prev;
      prev = t;
    }
  }
  t1 = now_ns();
  sqlb_session_free(s); /* discards an open transaction */
  sqlb_buf_free(&out);
  free(data);
  if (rc == 0 && lat) rc = write_latencies(latpath, lat, (size_t)ops, &e);
  free(lat);
  if (rc != 0) return done(&p, 0, 0, 0, &e);
  printf("digest %016llx rows %llu ops %llu\n", (unsigned long long)h, (unsigned long long)rows,
         (unsigned long long)ops);
  fprintf(stderr, "batch_ns %llu\n", (unsigned long long)(t1 - t0));
  return done(&p, 1, 0, stats, &e);
}

static int write_out(sqlb_buf *out, sqlb_err *e) {
  int ok = sqlb_buf_flush(out);
  sqlb_buf_free(out);
  if (!ok) sqlb_fail(e, 2, "io: cannot write stdout");
  return ok;
}

int main(int argc, char **argv) {
  sqlb_err e = {0, {0}};
  sqlb_pager p;
  int stats = 0, n;
  const char *cmd;
  char **a;
  if (argc > 1 && strcmp(argv[1], "--stats") == 0) stats = 1;
  a = argv + 1 + stats;
  n = argc - 1 - stats;
  cmd = n > 0 ? a[0] : "";
  if (n == 4 && strcmp(cmd, "load") == 0) {
    int ok;
    if (sqlb_pager_create(&p, a[1], &e) != 0) return done(&p, 0, 0, 0, &e);
    ok = sqlb_insert_csv(&p, SQLB_CUSTOMERS, a[2], &e) == 0 && sqlb_insert_csv(&p, SQLB_ORDERS, a[3], &e) == 0;
    return done(&p, ok, 1, stats, &e);
  }
  if (n == 4 && strcmp(cmd, "append") == 0) {
    uint32_t t;
    int ok;
    if (!parse_table(a[2], &t)) goto usage;
    if (sqlb_pager_open(&p, a[1], 1, &e) != 0) return done(&p, 0, 0, 0, &e);
    ok = sqlb_insert_csv(&p, t, a[3], &e) == 0;
    return done(&p, ok, 1, stats, &e);
  }
  if (n == 3 && strcmp(cmd, "query") == 0) { /* spec/m3.md section 1 */
    sqlb_script sc;
    sqlb_buf out = {0};
    int ok;
    out.sink = stdout;
    if (sqlb_parse_script(a[2], &sc, &e) != 0) return finish(&e);
    if (sqlb_pager_open(&p, a[1], 1, &e) != 0) {
      sqlb_script_free(&sc);
      return done(&p, 0, 0, 0, &e);
    }
    ok = sqlb_run_script(&sc, &p, &out, &e) == 0;
    sqlb_script_free(&sc);
    if (ok) {
      ok = write_out(&out, &e);
    } else {
      sqlb_buf_flush(&out);
      sqlb_buf_free(&out);
    }
    return done(&p, ok, 0, stats, &e);
  }
  if (n == 4 && strcmp(cmd, "get") == 0) {
    uint32_t t;
    int64_t key, row[SQLB_NCOLS];
    sqlb_buf out = {0};
    int r;
    if (!parse_table(a[2], &t) || !parse_key(a[3], &key)) goto usage;
    out.sink = stdout;
    if (sqlb_pager_open(&p, a[1], 0, &e) != 0) return done(&p, 0, 0, 0, &e);
    r = sqlb_lookup(&p, t, key, row, &e);
    if (r == 1) {
      p.st.rows_visited++;
      sqlb_format_row(&out, row, SQLB_COLS[t]);
    }
    return done(&p, r >= 0 && write_out(&out, &e), 0, stats, &e);
  }
  if (n == 5 && strcmp(cmd, "range") == 0) {
    uint32_t t;
    int64_t lo, hi, row[SQLB_NCOLS];
    sqlb_rangeit r;
    sqlb_buf out = {0};
    int ok, rc;
    if (!parse_table(a[2], &t) || !parse_key(a[3], &lo) || !parse_key(a[4], &hi)) goto usage;
    out.sink = stdout;
    if (sqlb_pager_open(&p, a[1], 0, &e) != 0) return done(&p, 0, 0, 0, &e);
    sqlb_range_init(&r, &p, t, lo, hi);
    while ((rc = sqlb_range_next(&r, row, &e)) == 1) sqlb_format_row(&out, row, SQLB_COLS[t]);
    ok = rc == 0;
    if (ok) {
      ok = write_out(&out, &e);
    } else {
      sqlb_buf_flush(&out);
      sqlb_buf_free(&out);
    }
    return done(&p, ok, 0, stats, &e);
  }
  if ((n == 3 || n == 4) && strcmp(cmd, "trace") == 0) return cmd_trace(a[1], a[2], n == 4 ? a[3] : NULL, stats);
  if (n == 2 && strcmp(cmd, "check") == 0) {
    int ok;
    if (sqlb_pager_open(&p, a[1], 0, &e) != 0) return done(&p, 0, 0, 0, &e);
    ok = sqlb_check(&p, &e) == 0;
    return done(&p, ok, 0, stats, &e);
  }
usage:
  sqlb_fail(&e, 2, "%s", USAGE);
  return finish(&e);
}
