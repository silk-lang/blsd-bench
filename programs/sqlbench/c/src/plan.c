/* Resolution, access paths, plans and EXPLAIN (spec/m3.md sections 4 and 5). */
#include "sqlb.h"

#include <stdlib.h>
#include <string.h>

static const char *const COLNAMES[SQLB_TABLES][SQLB_NCOLS] = {
    {"id", "region", NULL, NULL, NULL},
    {"id", "customer_id", "day", "amount_cents", "status"},
};

int sqlb_slot(int table, int col) { return table == SQLB_ORDERS ? col : 5 + col; }

/* Case-insensitive comparison of script text with a lower-case word. */
static int word_eq(const char *sql, sqlb_name n, const char *w) {
  size_t i;
  if (strlen(w) != n.len) return 0;
  for (i = 0; i < n.len; i++) {
    int c = (unsigned char)sql[n.off + i];
    if (c >= 'A' && c <= 'Z') c += 32;
    if (c != w[i]) return 0;
  }
  return 1;
}

int sqlb_table_id(const char *sql, sqlb_name n) {
  int t;
  for (t = 0; t < SQLB_TABLES; t++)
    if (word_eq(sql, n, SQLB_TABLE_NAMES[t])) return t;
  return -1;
}

int sqlb_column_id(const char *sql, int table, sqlb_name n) {
  uint32_t c;
  for (c = 0; c < SQLB_COLS[table]; c++)
    if (word_eq(sql, n, COLNAMES[table][c])) return (int)c;
  return -1;
}

static int resolve_col(const char *sql, sqlb_colref *c, const int *tables, int nt, sqlb_err *e) {
  int i, hits = 0;
  if (c->q.len) {
    int t = sqlb_table_id(sql, c->q), in = 0;
    for (i = 0; i < nt; i++)
      if (tables[i] == t) in = 1;
    if (t < 0 || !in) {
      sqlb_fail(e, 1, "unknown_table at %zu: table not in FROM", c->q.off);
      return -1;
    }
    c->col = sqlb_column_id(sql, t, c->name);
    if (c->col < 0) {
      sqlb_fail(e, 1, "unknown_column at %zu: no such column", c->name.off);
      return -1;
    }
    c->table = t;
    return 0;
  }
  for (i = 0; i < nt; i++) {
    int col = sqlb_column_id(sql, tables[i], c->name);
    if (col >= 0) {
      hits++;
      c->table = tables[i];
      c->col = col;
    }
  }
  if (hits == 0) {
    sqlb_fail(e, 1, "unknown_column at %zu: no such column", c->off);
    return -1;
  }
  if (hits > 1) {
    sqlb_fail(e, 1, "ambiguous_column at %zu: column in both tables", c->off);
    return -1;
  }
  return 0;
}

static int same_col(const sqlb_colref *a, const sqlb_colref *b) { return a->table == b->table && a->col == b->col; }

static int in_group(const sqlb_select *s, const sqlb_colref *c) {
  size_t i;
  for (i = 0; i < s->ngroup; i++)
    if (same_col(&s->group[i], c)) return 1;
  return 0;
}

static int is_ref(const char *sql, const sqlb_colref *c, const char *q, const char *n) {
  return c->q.len && word_eq(sql, c->q, q) && word_eq(sql, c->name, n);
}

static int semantic(sqlb_err *e, size_t off, const char *msg) {
  sqlb_fail(e, 1, "semantic at %zu: %s", off, msg);
  return -1;
}

int sqlb_resolve_select(const char *sql, sqlb_select *s, sqlb_err *e) {
  int tables[2], nt = 1, has_agg = 0, agg_only;
  size_t i, j;
  tables[0] = sqlb_table_id(sql, s->from);
  if (tables[0] < 0) {
    sqlb_fail(e, 1, "unknown_table at %zu: no such table", s->from.off);
    return -1;
  }
  s->ftable = tables[0];
  if (s->join) {
    int jt = sqlb_table_id(sql, s->jtable);
    if (jt < 0) {
      sqlb_fail(e, 1, "unknown_table at %zu: no such table", s->jtable.off);
      return -1;
    }
    if (!(tables[0] == SQLB_ORDERS && jt == SQLB_CUSTOMERS))
      return semantic(e, s->jtable.off, "only orders JOIN customers is supported");
    tables[nt++] = jt;
    if (!((is_ref(sql, &s->ja, "orders", "customer_id") && is_ref(sql, &s->jb, "customers", "id")) ||
          (is_ref(sql, &s->jb, "orders", "customer_id") && is_ref(sql, &s->ja, "customers", "id"))))
      return semantic(e, s->ja.off, "join condition must be orders.customer_id = customers.id");
  }
  /* Column references in source order. */
  for (i = 0; i < s->nitems; i++)
    if (s->items[i].kind != ITEM_COUNT && resolve_col(sql, &s->items[i].col, tables, nt, e) != 0) return -1;
  if (s->join && (resolve_col(sql, &s->ja, tables, nt, e) != 0 || resolve_col(sql, &s->jb, tables, nt, e) != 0))
    return -1;
  for (i = 0; i < s->nwhere; i++)
    if (resolve_col(sql, &s->where[i].col, tables, nt, e) != 0) return -1;
  for (i = 0; i < s->ngroup; i++)
    if (resolve_col(sql, &s->group[i], tables, nt, e) != 0) return -1;
  for (i = 0; i < s->norder; i++)
    if (s->order[i].kind != ITEM_COUNT && resolve_col(sql, &s->order[i].col, tables, nt, e) != 0) return -1;
  /* Grouping. */
  for (i = 0; i < s->nitems; i++)
    if (s->items[i].kind != ITEM_COL) has_agg = 1;
  if (s->ngroup) {
    for (i = 0; i < s->nitems; i++)
      if (s->items[i].kind == ITEM_COL && !in_group(s, &s->items[i].col))
        return semantic(e, s->items[i].off, "column is not grouped");
  } else if (has_agg) {
    for (i = 0; i < s->nitems; i++)
      if (s->items[i].kind == ITEM_COL) return semantic(e, s->items[i].off, "column with aggregates");
  }
  /* Ordering. */
  agg_only = has_agg && !s->ngroup;
  for (i = 0; i < s->norder; i++) {
    const sqlb_item *k = &s->order[i];
    if (agg_only) return semantic(e, k->off, "ORDER BY on a single aggregate row");
    if (k->kind != ITEM_COL) {
      int found = 0;
      for (j = 0; j < s->nitems; j++) {
        const sqlb_item *it = &s->items[j];
        if (it->kind == k->kind && (k->kind == ITEM_COUNT || same_col(&it->col, &k->col))) found = 1;
      }
      if (!found) return semantic(e, k->off, "aggregate key not in the select list");
    } else if (s->ngroup && !in_group(s, &k->col)) {
      return semantic(e, k->off, "ORDER BY column is not grouped");
    }
  }
  if (s->has_limit && !s->norder) return semantic(e, s->limit_off, "LIMIT without ORDER BY");
  return 0;
}

int sqlb_resolve_preds(const char *sql, sqlb_pred *preds, size_t n, int table, sqlb_err *e) {
  size_t i;
  for (i = 0; i < n; i++)
    if (resolve_col(sql, &preds[i].col, &table, 1, e) != 0) return -1;
  return 0;
}

/* ------------------------------------------------------------ planning */

void sqlb_access_for(int table, const sqlb_pred *preds, size_t n, sqlb_access *acc) {
  int64_t lo = INT64_MIN, hi = INT64_MAX;
  int narrowed = 0;
  size_t i, nf = 0;
  for (i = 0; i < n; i++) {
    const sqlb_pred *p = &preds[i];
    int64_t k = p->val;
    if (p->col.table != table || p->col.col != 0) continue;
    switch (p->op) {
      case OP_EQ:
        if (k > lo) lo = k;
        if (k < hi) hi = k;
        narrowed = 1;
        break;
      case OP_GE:
        if (k > lo) lo = k;
        narrowed = 1;
        break;
      case OP_GT:
        narrowed = 1;
        if (k == INT64_MAX) {
          lo = INT64_MAX;
          hi = INT64_MIN;
        } else if (k + 1 > lo) {
          lo = k + 1;
        }
        break;
      case OP_LE:
        if (k < hi) hi = k;
        narrowed = 1;
        break;
      case OP_LT:
        narrowed = 1;
        if (k == INT64_MIN) {
          lo = INT64_MAX;
          hi = INT64_MIN;
        } else if (k - 1 < hi) {
          hi = k - 1;
        }
        break;
      default: break;
    }
  }
  for (i = 0; i < n; i++)
    if (preds[i].col.table == table) nf++;
  acc->filt = malloc((nf ? nf : 1) * sizeof *acc->filt);
  if (!acc->filt) abort();
  acc->nfilt = 0;
  for (i = 0; i < n; i++) {
    if (preds[i].col.table != table) continue;
    acc->filt[acc->nfilt].col = preds[i].col.col;
    acc->filt[acc->nfilt].op = preds[i].op;
    acc->filt[acc->nfilt].val = preds[i].val;
    acc->nfilt++;
  }
  acc->lo = lo;
  acc->hi = hi;
  acc->kind = !narrowed ? ACC_SCAN : lo == hi ? ACC_LOOKUP : ACC_RANGE;
}

static int group_index(const sqlb_select *s, const sqlb_colref *c) {
  size_t i;
  for (i = 0; i < s->ngroup; i++)
    if (same_col(&s->group[i], c)) return (int)i;
  return -1;
}

static int agg_index(const sqlb_select *s, const sqlb_item *k) {
  size_t i;
  for (i = 0; i < s->nitems; i++) {
    const sqlb_item *it = &s->items[i];
    if (it->kind == k->kind && (k->kind == ITEM_COUNT || same_col(&it->col, &k->col))) return (int)i;
  }
  return -1;
}

void sqlb_plan_select(const sqlb_select *s, sqlb_qplan *pl) {
  size_t i, j;
  int driving_id_slot;
  memset(pl, 0, sizeof *pl);
  pl->driving = s->ftable;
  pl->join = s->join;
  driving_id_slot = sqlb_slot(pl->driving, 0);
  sqlb_access_for(pl->driving, s->where, s->nwhere, &pl->drive);
  if (s->join) sqlb_access_for(SQLB_CUSTOMERS, s->where, s->nwhere, &pl->build);
  pl->aggregating = s->ngroup > 0;
  for (i = 0; i < s->nitems; i++)
    if (s->items[i].kind != ITEM_COL) pl->aggregating = 1;
  pl->gslots = malloc((s->ngroup ? s->ngroup : 1) * sizeof *pl->gslots);
  pl->outsrc = malloc((s->nitems ? s->nitems : 1) * sizeof *pl->outsrc);
  pl->keys = malloc((s->norder + s->ngroup + 1) * sizeof *pl->keys);
  if (!pl->gslots || !pl->outsrc || !pl->keys) abort();
  for (i = 0; i < s->ngroup; i++) pl->gslots[i] = sqlb_slot(s->group[i].table, s->group[i].col);
  for (i = 0; i < s->nitems; i++) {
    const sqlb_item *it = &s->items[i];
    if (it->kind == ITEM_COL)
      pl->outsrc[i] = pl->aggregating ? group_index(s, &it->col) : sqlb_slot(it->col.table, it->col.col);
    else
      pl->outsrc[i] = it->kind == ITEM_SUM ? sqlb_slot(it->col.table, it->col.col) : -1;
  }
  pl->sort = s->norder > 0;
  if (pl->sort && !pl->aggregating) {
    const sqlb_item *k0 = &s->order[0];
    if (k0->kind == ITEM_COL && k0->col.table == pl->driving && k0->col.col == 0 && !k0->desc) pl->sort = 0;
  }
  pl->nkeys = 0;
  for (i = 0; i < s->norder; i++) {
    const sqlb_item *k = &s->order[i];
    sqlb_sortkey *sk = &pl->keys[pl->nkeys++];
    sk->desc = k->desc;
    if (pl->aggregating) {
      sk->agg = k->kind != ITEM_COL;
      sk->src = sk->agg ? agg_index(s, k) : group_index(s, &k->col);
    } else {
      sk->agg = 0;
      sk->src = sqlb_slot(k->col.table, k->col.col);
    }
  }
  if (pl->aggregating) {
    for (i = 0; i < s->ngroup; i++) {
      int explicit_key = 0;
      for (j = 0; j < s->norder; j++)
        if (s->order[j].kind == ITEM_COL && same_col(&s->order[j].col, &s->group[i])) explicit_key = 1;
      if (!explicit_key) {
        sqlb_sortkey *sk = &pl->keys[pl->nkeys++];
        sk->agg = 0;
        sk->src = (int)i;
        sk->desc = 0;
      }
    }
  } else {
    int explicit_key = 0;
    for (j = 0; j < s->norder; j++)
      if (s->order[j].kind == ITEM_COL && s->order[j].col.table == pl->driving && s->order[j].col.col == 0)
        explicit_key = 1;
    if (!explicit_key) {
      sqlb_sortkey *sk = &pl->keys[pl->nkeys++];
      sk->agg = 0;
      sk->src = driving_id_slot;
      sk->desc = 0;
    }
  }
}

void sqlb_qplan_free(sqlb_qplan *pl) {
  free(pl->drive.filt);
  free(pl->build.filt);
  free(pl->gslots);
  free(pl->outsrc);
  free(pl->keys);
  memset(pl, 0, sizeof *pl);
}

/* ------------------------------------------------------------ EXPLAIN */

static void push_str(sqlb_buf *out, const char *s) { sqlb_buf_push(out, s, strlen(s)); }

static void push_access(sqlb_buf *out, const sqlb_access *a) {
  if (a->kind == ACC_SCAN) {
    push_str(out, "scan");
  } else if (a->kind == ACC_LOOKUP) {
    push_str(out, "lookup ");
    sqlb_buf_push_i64(out, a->lo);
  } else {
    push_str(out, "range ");
    sqlb_buf_push_i64(out, a->lo);
    push_str(out, " ");
    sqlb_buf_push_i64(out, a->hi);
  }
  if (a->nfilt) {
    push_str(out, " filter ");
    sqlb_buf_push_i64(out, (int64_t)a->nfilt);
  }
  push_str(out, "\n");
}

void sqlb_explain(const sqlb_select *s, const sqlb_qplan *pl, sqlb_buf *out) {
  size_t i, naggs = 0;
  if (pl->join) {
    push_str(out, "build customers ");
    push_access(out, &pl->build);
    push_str(out, "probe orders ");
    push_access(out, &pl->drive);
  } else {
    push_str(out, "from ");
    push_str(out, SQLB_TABLE_NAMES[pl->driving]);
    push_str(out, " ");
    push_access(out, &pl->drive);
  }
  if (pl->aggregating) {
    for (i = 0; i < s->nitems; i++)
      if (s->items[i].kind != ITEM_COL) naggs++;
    push_str(out, "aggregate keys=");
    sqlb_buf_push_i64(out, (int64_t)s->ngroup);
    push_str(out, " aggs=");
    sqlb_buf_push_i64(out, (int64_t)naggs);
    push_str(out, "\n");
  }
  if (pl->sort) {
    push_str(out, "sort keys=");
    sqlb_buf_push_i64(out, (int64_t)pl->nkeys);
    push_str(out, "\n");
  }
  if (s->has_limit) {
    push_str(out, "limit ");
    sqlb_buf_push_i64(out, s->limit);
    push_str(out, "\n");
  }
  push_str(out, "output columns=");
  sqlb_buf_push_i64(out, (int64_t)s->nitems);
  push_str(out, "\n");
}
