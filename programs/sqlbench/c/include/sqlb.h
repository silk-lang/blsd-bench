/* Shared declarations for the C implementation of sqlbench (spec/m3.md).
 * Portable C11: fixed-width integers, explicit little-endian encoding. */
#ifndef SQLB_H
#define SQLB_H

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define SQLB_PAGE_SIZE 4096u
#define SQLB_VERSION 2u
#define SQLB_NCOLS 5 /* columns of the widest table (orders) */

/* An error carries the exit code (1 query, 2 other) and the text after
 * "error: ". code == 0 means success. */
typedef struct {
  int code;
  char msg[256];
} sqlb_err;

void sqlb_fail(sqlb_err *e, int code, const char *fmt, ...);

/* Growable byte buffer. With a sink it becomes a 64 KiB buffered writer:
 * contents are written to the sink before the buffer would exceed 64 KiB. */
#define SQLB_OUT_CHUNK 65536u
typedef struct {
  unsigned char *data;
  size_t len, cap;
  FILE *sink;
} sqlb_buf;
int sqlb_buf_flush(sqlb_buf *b);
void sqlb_buf_push(sqlb_buf *b, const void *p, size_t n);
void sqlb_buf_push_i64(sqlb_buf *b, int64_t v);
void sqlb_buf_free(sqlb_buf *b);

/* Little-endian helpers. */
void sqlb_put_u32(unsigned char *p, uint32_t v);
void sqlb_put_u64(unsigned char *p, uint64_t v);
uint32_t sqlb_get_u32(const unsigned char *p);
uint64_t sqlb_get_u64(const unsigned char *p);

/* Checked i64 addition: returns 0 on overflow. */
int sqlb_add_i64(int64_t a, int64_t b, int64_t *out);

/* ---------------------------------------------------------------- format v2
 * spec/format.md. Two tables, each a B+ tree keyed by id. */
#define SQLB_TABLES 2
#define SQLB_IC 253u
#define SQLB_CACHE_FRAMES 4096u
#define SQLB_MAX_DEPTH 16u
enum { SQLB_CUSTOMERS = 0, SQLB_ORDERS = 1 };
enum { SQLB_KIND_LEAF = 1, SQLB_KIND_INTERNAL = 2 };
extern const uint32_t SQLB_LC[SQLB_TABLES];
extern const uint32_t SQLB_COLS[SQLB_TABLES];
extern const char *const SQLB_TABLE_NAMES[SQLB_TABLES];

uint64_t sqlb_mix64(uint64_t x);

/* pager.c: file + LRU page cache + counters (format.md sections 7 and 8). */
typedef struct {
  uint64_t root, rows, first;
  uint32_t depth;
} sqlb_tabdesc;

typedef struct {
  uint64_t page_reads, cache_hits, page_writes, page_allocs;
  uint64_t leaf_splits, internal_splits, root_splits, rows_visited;
} sqlb_stats;

typedef struct {
  uint64_t page;
  unsigned char *data; /* SQLB_PAGE_SIZE bytes, allocated on first use */
  int32_t prev, next;  /* recency list: prev is less recently used */
  int dirty;
} sqlb_frame;

typedef struct {
  int fd;
  uint64_t page_count;
  sqlb_tabdesc tables[SQLB_TABLES];
  sqlb_stats st;
  sqlb_frame *frames; /* SQLB_CACHE_FRAMES entries */
  uint32_t nframes;   /* frames handed out so far (lazy allocation) */
  int32_t lru, mru;   /* list ends, -1 when empty */
  int32_t spare;      /* a detached frame to reuse first, or -1 */
  int32_t *slots;     /* page -> frame, open addressing, -1 = empty */
  uint32_t slot_mask;
} sqlb_pager;

/* Creates or truncates (load). No header read. */
int sqlb_pager_create(sqlb_pager *p, const char *path, sqlb_err *e);
/* Opens and validates the header (format.md section 9). */
int sqlb_pager_open(sqlb_pager *p, const char *path, int writable, sqlb_err *e);
/* Flushes dirty frames in ascending page order, then the header (if flush),
 * then closes. Always releases resources. */
int sqlb_pager_close(sqlb_pager *p, int flush, sqlb_err *e);
/* Writes dirty frames in ascending page order, then the header (format.md
 * section 7.4). Frames stay cached and become clean. */
int sqlb_pager_flush(sqlb_pager *p, sqlb_err *e);
/* Returns the frame holding page `page`, checked to be of `kind` for `table`. */
sqlb_frame *sqlb_fetch(sqlb_pager *p, uint64_t page, uint32_t table, uint32_t kind, sqlb_err *e);
/* Allocates a zeroed, dirty page at the end of the file. */
sqlb_frame *sqlb_allocate(sqlb_pager *p, sqlb_err *e);
/* Validates the bytes of a page as read from disk (format.md section 9). */
int sqlb_validate_page(const unsigned char *d, uint64_t page_count, sqlb_err *e);
void sqlb_print_stats(const sqlb_stats *s, FILE *f);

/* btree.c (format.md sections 5 and 6). */
/* The shared row encoding: the table's columns as stored in a leaf. */
void sqlb_encode_row(unsigned char *dst, const int64_t *row, uint32_t table);
void sqlb_decode_row(int64_t *row, const unsigned char *src, uint32_t table);
/* Returns 1 and the row's columns in row (if not NULL) if found, 0 if
 * absent, -1 on error. */
int sqlb_lookup(sqlb_pager *p, uint32_t table, int64_t key, int64_t *row, sqlb_err *e);
/* Returns 0 on success, 1 for a duplicate key, -1 on error. */
int sqlb_insert(sqlb_pager *p, uint32_t table, const int64_t *row, sqlb_err *e);
/* Overwrites the row with key row[0], which must exist (spec/m3.md 6.4). */
int sqlb_update_in_place(sqlb_pager *p, uint32_t table, const int64_t *row, sqlb_err *e);

/* Lazy range (format.md section 5): the descent happens on the first pull,
 * each further leaf is fetched only when the next row is pulled. */
typedef struct {
  sqlb_pager *p;
  uint32_t table, ncols, rowb;
  int64_t lo, hi;
  int state; /* 0 not started, 1 running, 2 done */
  const unsigned char *leaf;
  uint32_t n, i;
  uint64_t hops;
} sqlb_rangeit;
void sqlb_range_init(sqlb_rangeit *r, sqlb_pager *p, uint32_t table, int64_t lo, int64_t hi);
/* Returns 1 with the row's columns in row, 0 at the end, -1 on error. */
int sqlb_range_next(sqlb_rangeit *r, int64_t *row, sqlb_err *e);
/* Formats a row as query prints it: decimal columns, commas, LF. */
void sqlb_format_row(sqlb_buf *out, const int64_t *row, uint32_t ncols);

/* Full scan of a table's leaf chain. */
typedef struct {
  sqlb_pager *p;
  uint32_t table, ncols, rowb;
  const unsigned char *leaf;
  uint32_t n, pos;
  uint64_t next, rows_seen;
  unsigned char *visited; /* bitmap over page numbers */
  int have_prev;
  int64_t prev_id;
} sqlb_scan;
void sqlb_scan_init(sqlb_scan *s, sqlb_pager *p, uint32_t table);
/* Returns 1 with a row, 0 at the end, -1 on error. */
int sqlb_scan_next(sqlb_scan *s, int64_t *row, sqlb_err *e);
void sqlb_scan_free(sqlb_scan *s);

/* check.c (format.md section 9): validates the whole file, reading pages
 * directly. Prints the ok line on stdout. */
int sqlb_check(sqlb_pager *p, sqlb_err *e);

/* csv.c (spec/m2.md section 2): inserts the rows of a CSV file. */
int sqlb_insert_csv(sqlb_pager *p, uint32_t table, const char *path, sqlb_err *e);

/* lexer.c (spec/m3.md section 2) */
enum {
  TOK_EOF, TOK_IDENT, TOK_INT, TOK_COMMA, TOK_LPAREN, TOK_RPAREN, TOK_STAR,
  TOK_SEMI, TOK_EQ, TOK_NE, TOK_LT, TOK_LE, TOK_GT, TOK_GE, TOK_MINUS, TOK_DOT,
  TOK_SELECT, TOK_FROM, TOK_WHERE, TOK_AND, TOK_GROUP, TOK_BY, TOK_ORDER,
  TOK_ASC, TOK_DESC, TOK_SUM, TOK_COUNT, TOK_JOIN, TOK_ON, TOK_LIMIT, TOK_INSERT,
  TOK_INTO, TOK_VALUES, TOK_UPDATE, TOK_SET, TOK_BEGIN, TOK_COMMIT, TOK_ROLLBACK,
  TOK_EXPLAIN
};
typedef struct {
  int kind;
  size_t off, len;
  uint64_t mag; /* integer magnitude, up to 2^63 */
} sqlb_token;
int sqlb_lex(const char *sql, sqlb_token **toks, size_t *n, sqlb_err *e);

/* parser.c (spec/m3.md section 3): the script as written. Names are
 * offsets into the script text; resolution fills table and col. */
typedef struct { size_t off, len; } sqlb_name;
typedef struct {
  size_t off;     /* first byte of the reference (the qualifier if any) */
  sqlb_name q;    /* qualifier, len 0 if none */
  sqlb_name name; /* column */
  int table, col; /* resolved, -1 before */
} sqlb_colref;
enum { ITEM_COL, ITEM_SUM, ITEM_COUNT };
typedef struct {
  int kind;
  size_t off;
  sqlb_colref col; /* ITEM_COL and ITEM_SUM */
  int desc;        /* ORDER BY keys */
} sqlb_item;
enum { OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE };
typedef struct {
  sqlb_colref col;
  int op;
  int64_t val;
} sqlb_pred;
typedef struct {
  int explain;
  sqlb_item *items;
  size_t nitems;
  sqlb_name from;
  int ftable; /* resolved FROM table */
  int join;
  sqlb_name jtable;
  sqlb_colref ja, jb;
  sqlb_pred *where;
  size_t nwhere;
  sqlb_colref *group;
  size_t ngroup;
  sqlb_item *order;
  size_t norder;
  int has_limit;
  int64_t limit;
  size_t limit_off;
} sqlb_select;
typedef struct {
  size_t off; /* the '(' */
  int64_t *vals;
  size_t nvals;
} sqlb_tuple;
typedef struct {
  sqlb_name name;
  int64_t val;
} sqlb_set;
enum { STMT_SELECT, STMT_INSERT, STMT_UPDATE, STMT_BEGIN, STMT_COMMIT, STMT_ROLLBACK };
typedef struct {
  int kind;
  size_t off; /* statement keyword (SELECT for EXPLAIN SELECT) */
  sqlb_select sel;
  sqlb_name table; /* INSERT, UPDATE */
  sqlb_tuple *tuples;
  size_t ntuples;
  sqlb_set *sets;
  size_t nsets;
  sqlb_pred *where; /* UPDATE */
  size_t nwhere;
} sqlb_stmt;
typedef struct {
  const char *sql;
  sqlb_stmt *stmts;
  size_t n;
} sqlb_script;
int sqlb_parse_script(const char *sql, sqlb_script *sc, sqlb_err *e);
void sqlb_script_free(sqlb_script *sc);

/* plan.c (spec/m3.md sections 4 and 5): resolution, access paths, plans,
 * EXPLAIN. A tuple of a query has 7 slots: orders columns at 0..4 and
 * customers columns at 5..6. */
#define SQLB_SLOTS 7
int sqlb_slot(int table, int col);
int sqlb_table_id(const char *sql, sqlb_name n);
int sqlb_column_id(const char *sql, int table, sqlb_name n);
enum { ACC_SCAN, ACC_LOOKUP, ACC_RANGE };
typedef struct { int col, op; int64_t val; } sqlb_filter; /* col within its table */
typedef struct {
  int kind;
  int64_t lo, hi;
  sqlb_filter *filt;
  size_t nfilt;
} sqlb_access;
/* A sort key: for an aggregating query src is a group key index (agg = 0)
 * or an item index (agg = 1); otherwise src is a tuple slot. */
typedef struct { int agg, src, desc; } sqlb_sortkey;
typedef struct {
  int driving, join, aggregating;
  sqlb_access drive, build;
  int *gslots;  /* tuple slot of each GROUP BY column (ngroup) */
  int *outsrc;  /* per item: slot, or group index for a plain item when aggregating */
  int sort;     /* sort needed */
  sqlb_sortkey *keys;
  size_t nkeys;
} sqlb_qplan;
int sqlb_resolve_select(const char *sql, sqlb_select *s, sqlb_err *e);
/* Resolves the WHERE of an UPDATE against its table. */
int sqlb_resolve_preds(const char *sql, sqlb_pred *preds, size_t n, int table, sqlb_err *e);
void sqlb_access_for(int table, const sqlb_pred *preds, size_t n, sqlb_access *acc);
void sqlb_plan_select(const sqlb_select *s, sqlb_qplan *pl);
void sqlb_explain(const sqlb_select *s, const sqlb_qplan *pl, sqlb_buf *out);
void sqlb_qplan_free(sqlb_qplan *pl);

/* util.c: open-addressing i64 -> i64 hash map, splitmix64, linear probing. */
typedef struct {
  int64_t *keys, *vals;
  unsigned char *used;
  size_t mask, n;
} sqlb_imap;
void sqlb_imap_init(sqlb_imap *m);
int64_t *sqlb_imap_get(const sqlb_imap *m, int64_t key);
/* Inserts or overwrites. */
void sqlb_imap_put(sqlb_imap *m, int64_t key, int64_t val);
void sqlb_imap_free(sqlb_imap *m);

/* exec.c (spec/m3.md sections 5.2 and 6): runs the statements in order. */
int sqlb_run_script(const sqlb_script *sc, sqlb_pager *p, sqlb_buf *out, sqlb_err *e);

/* A session (spec/m4.md section 2): one engine over an open pager. An
 * explicit transaction stays open across scripts until COMMIT or ROLLBACK;
 * freeing the session discards it. */
typedef struct sqlb_session sqlb_session;
sqlb_session *sqlb_session_new(sqlb_pager *p);
void sqlb_session_free(sqlb_session *s);
/* Runs a script's statements in order; output as query prints it. */
int sqlb_session_run(sqlb_session *s, const sqlb_script *sc, sqlb_buf *out, sqlb_err *e);
/* The lookup and range access paths (spec/m3.md 6.1) through the open
 * transaction's write buffer, each row formatted to out. */
int sqlb_session_lookup(sqlb_session *s, uint32_t table, int64_t key, sqlb_buf *out, sqlb_err *e);
int sqlb_session_range(sqlb_session *s, uint32_t table, int64_t lo, int64_t hi, sqlb_buf *out, sqlb_err *e);

#endif
