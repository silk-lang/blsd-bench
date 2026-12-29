/* SQL script parser (spec/m3.md section 3). Recursive descent over the
 * token array; the whole script is parsed before anything runs. */
#include "sqlb.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
  sqlb_token *t;
  size_t pos;
  sqlb_err *e;
} parser;

static void *grow(void *ptr, size_t n, size_t *cap, size_t size) {
  if (n == *cap) {
    *cap = *cap ? *cap * 2 : 4;
    ptr = realloc(ptr, *cap * size);
    if (!ptr) abort();
  }
  return ptr;
}

static int peek(const parser *p) { return p->t[p->pos].kind; }

static int bad(parser *p) {
  sqlb_fail(p->e, 1, "syntax at %zu: unexpected token", p->t[p->pos].off);
  return 0;
}

static int expect(parser *p, int kind) {
  if (p->t[p->pos].kind != kind) return bad(p);
  p->pos++;
  return 1;
}

static int eat(parser *p, int kind) {
  if (p->t[p->pos].kind != kind) return 0;
  p->pos++;
  return 1;
}

static int name(parser *p, sqlb_name *n) {
  sqlb_token *t = &p->t[p->pos];
  if (!expect(p, TOK_IDENT)) return 0;
  n->off = t->off;
  n->len = t->len;
  return 1;
}

static int colref(parser *p, sqlb_colref *c) {
  sqlb_name a;
  if (!name(p, &a)) return 0;
  c->off = a.off;
  c->table = c->col = -1;
  if (eat(p, TOK_DOT)) {
    c->q = a;
    return name(p, &c->name);
  }
  c->q.off = a.off;
  c->q.len = 0;
  c->name = a;
  return 1;
}

static int lit(parser *p, int64_t *v) {
  int neg = eat(p, TOK_MINUS);
  sqlb_token *t = &p->t[p->pos];
  if (!expect(p, TOK_INT)) return 0;
  if (!neg && t->mag > (uint64_t)INT64_MAX) {
    sqlb_fail(p->e, 1, "range at %zu: integer literal out of range", t->off);
    return 0;
  }
  *v = neg ? (int64_t)(0u - t->mag) : (int64_t)t->mag;
  return 1;
}

static int agg_or_col(parser *p, sqlb_item *it) {
  sqlb_token *t = &p->t[p->pos];
  memset(it, 0, sizeof *it);
  it->off = t->off;
  it->col.table = it->col.col = -1;
  if (t->kind == TOK_SUM) {
    p->pos++;
    it->kind = ITEM_SUM;
    return expect(p, TOK_LPAREN) && colref(p, &it->col) && expect(p, TOK_RPAREN);
  }
  if (t->kind == TOK_COUNT) {
    p->pos++;
    it->kind = ITEM_COUNT;
    return expect(p, TOK_LPAREN) && expect(p, TOK_STAR) && expect(p, TOK_RPAREN);
  }
  if (t->kind == TOK_IDENT) {
    it->kind = ITEM_COL;
    return colref(p, &it->col);
  }
  return bad(p);
}

static int preds(parser *p, sqlb_pred **out, size_t *n) {
  size_t cap = 0;
  for (;;) {
    sqlb_pred pr;
    int k;
    if (!colref(p, &pr.col)) return 0;
    k = peek(p);
    switch (k) {
      case TOK_EQ: pr.op = OP_EQ; break;
      case TOK_NE: pr.op = OP_NE; break;
      case TOK_LT: pr.op = OP_LT; break;
      case TOK_LE: pr.op = OP_LE; break;
      case TOK_GT: pr.op = OP_GT; break;
      case TOK_GE: pr.op = OP_GE; break;
      default: return bad(p);
    }
    p->pos++;
    if (!lit(p, &pr.val)) return 0;
    *out = grow(*out, *n, &cap, sizeof **out);
    (*out)[(*n)++] = pr;
    if (!eat(p, TOK_AND)) return 1;
  }
}

static int select_body(parser *p, sqlb_select *s) {
  size_t cap = 0;
  for (;;) {
    sqlb_item it;
    if (!agg_or_col(p, &it)) return 0;
    s->items = grow(s->items, s->nitems, &cap, sizeof *s->items);
    s->items[s->nitems++] = it;
    if (!eat(p, TOK_COMMA)) break;
  }
  if (!expect(p, TOK_FROM) || !name(p, &s->from)) return 0;
  if (eat(p, TOK_JOIN)) {
    s->join = 1;
    if (!name(p, &s->jtable) || !expect(p, TOK_ON) || !colref(p, &s->ja) || !expect(p, TOK_EQ) ||
        !colref(p, &s->jb))
      return 0;
  }
  if (eat(p, TOK_WHERE) && !preds(p, &s->where, &s->nwhere)) return 0;
  if (eat(p, TOK_GROUP)) {
    cap = 0;
    if (!expect(p, TOK_BY)) return 0;
    for (;;) {
      s->group = grow(s->group, s->ngroup, &cap, sizeof *s->group);
      if (!colref(p, &s->group[s->ngroup])) return 0;
      s->ngroup++;
      if (!eat(p, TOK_COMMA)) break;
    }
  }
  if (eat(p, TOK_ORDER)) {
    cap = 0;
    if (!expect(p, TOK_BY)) return 0;
    for (;;) {
      sqlb_item k;
      if (!agg_or_col(p, &k)) return 0;
      if (eat(p, TOK_DESC))
        k.desc = 1;
      else
        eat(p, TOK_ASC);
      s->order = grow(s->order, s->norder, &cap, sizeof *s->order);
      s->order[s->norder++] = k;
      if (!eat(p, TOK_COMMA)) break;
    }
  }
  if (peek(p) == TOK_LIMIT) {
    sqlb_token *t;
    s->limit_off = p->t[p->pos].off;
    p->pos++;
    t = &p->t[p->pos];
    if (!expect(p, TOK_INT)) return 0;
    if (t->mag > (uint64_t)INT64_MAX) {
      sqlb_fail(p->e, 1, "range at %zu: LIMIT out of range", t->off);
      return 0;
    }
    s->has_limit = 1;
    s->limit = (int64_t)t->mag;
  }
  return 1;
}

static int insert_body(parser *p, sqlb_stmt *st) {
  size_t cap = 0;
  if (!expect(p, TOK_INTO) || !name(p, &st->table) || !expect(p, TOK_VALUES)) return 0;
  for (;;) {
    sqlb_tuple *tp;
    size_t vcap = 0;
    st->tuples = grow(st->tuples, st->ntuples, &cap, sizeof *st->tuples);
    tp = &st->tuples[st->ntuples++];
    memset(tp, 0, sizeof *tp);
    tp->off = p->t[p->pos].off;
    if (!expect(p, TOK_LPAREN)) return 0;
    for (;;) {
      tp->vals = grow(tp->vals, tp->nvals, &vcap, sizeof *tp->vals);
      if (!lit(p, &tp->vals[tp->nvals])) return 0;
      tp->nvals++;
      if (!eat(p, TOK_COMMA)) break;
    }
    if (!expect(p, TOK_RPAREN)) return 0;
    if (!eat(p, TOK_COMMA)) return 1;
  }
}

static int update_body(parser *p, sqlb_stmt *st) {
  size_t cap = 0;
  if (!name(p, &st->table) || !expect(p, TOK_SET)) return 0;
  for (;;) {
    sqlb_set set;
    if (!name(p, &set.name) || !expect(p, TOK_EQ) || !lit(p, &set.val)) return 0;
    st->sets = grow(st->sets, st->nsets, &cap, sizeof *st->sets);
    st->sets[st->nsets++] = set;
    if (!eat(p, TOK_COMMA)) break;
  }
  if (eat(p, TOK_WHERE)) return preds(p, &st->where, &st->nwhere);
  return 1;
}

static int stmt(parser *p, sqlb_stmt *st) {
  sqlb_token *t = &p->t[p->pos];
  st->off = t->off;
  switch (t->kind) {
    case TOK_SELECT:
      p->pos++;
      st->kind = STMT_SELECT;
      return select_body(p, &st->sel);
    case TOK_EXPLAIN:
      p->pos++;
      st->kind = STMT_SELECT;
      st->sel.explain = 1;
      st->off = p->t[p->pos].off;
      return expect(p, TOK_SELECT) && select_body(p, &st->sel);
    case TOK_INSERT:
      p->pos++;
      st->kind = STMT_INSERT;
      return insert_body(p, st);
    case TOK_UPDATE:
      p->pos++;
      st->kind = STMT_UPDATE;
      return update_body(p, st);
    case TOK_BEGIN: st->kind = STMT_BEGIN; break;
    case TOK_COMMIT: st->kind = STMT_COMMIT; break;
    case TOK_ROLLBACK: st->kind = STMT_ROLLBACK; break;
    default: return bad(p);
  }
  p->pos++;
  return 1;
}

static void stmt_free(sqlb_stmt *st) {
  size_t i;
  free(st->sel.items);
  free(st->sel.where);
  free(st->sel.group);
  free(st->sel.order);
  for (i = 0; i < st->ntuples; i++) free(st->tuples[i].vals);
  free(st->tuples);
  free(st->sets);
  free(st->where);
}

void sqlb_script_free(sqlb_script *sc) {
  size_t i;
  for (i = 0; i < sc->n; i++) stmt_free(&sc->stmts[i]);
  free(sc->stmts);
  sc->stmts = NULL;
  sc->n = 0;
}

int sqlb_parse_script(const char *sql, sqlb_script *sc, sqlb_err *e) {
  parser p;
  size_t ntoks, cap = 0;
  int ok = 0;
  sc->sql = sql;
  sc->stmts = NULL;
  sc->n = 0;
  p.e = e;
  p.pos = 0;
  if (sqlb_lex(sql, &p.t, &ntoks, e) != 0) return -1;
  for (;;) {
    sc->stmts = grow(sc->stmts, sc->n, &cap, sizeof *sc->stmts);
    memset(&sc->stmts[sc->n], 0, sizeof *sc->stmts);
    sc->n++;
    if (!stmt(&p, &sc->stmts[sc->n - 1])) goto done;
    if (!eat(&p, TOK_SEMI)) break;
    if (peek(&p) == TOK_EOF) break;
  }
  ok = expect(&p, TOK_EOF);
done:
  free(p.t);
  if (!ok) {
    sqlb_script_free(sc);
    return -1;
  }
  return 0;
}
