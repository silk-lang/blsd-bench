/* SQL lexer (spec/m3.md section 2; integer rules of spec/m1.md section 4.1). */
#include "sqlb.h"

#include <stdlib.h>
#include <string.h>

static const struct {
  const char *word;
  int kind;
} KEYWORDS[] = {
    {"select", TOK_SELECT}, {"from", TOK_FROM}, {"where", TOK_WHERE}, {"and", TOK_AND},
    {"group", TOK_GROUP},   {"by", TOK_BY},     {"order", TOK_ORDER}, {"asc", TOK_ASC},
    {"desc", TOK_DESC},     {"sum", TOK_SUM},   {"count", TOK_COUNT}, {"join", TOK_JOIN},
    {"on", TOK_ON},         {"limit", TOK_LIMIT}, {"insert", TOK_INSERT}, {"into", TOK_INTO},
    {"values", TOK_VALUES}, {"update", TOK_UPDATE}, {"set", TOK_SET}, {"begin", TOK_BEGIN},
    {"commit", TOK_COMMIT}, {"rollback", TOK_ROLLBACK}, {"explain", TOK_EXPLAIN},
};

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int is_digit(int c) { return c >= '0' && c <= '9'; }

static int keyword(const char *s, size_t n) {
  size_t k, i;
  for (k = 0; k < sizeof KEYWORDS / sizeof KEYWORDS[0]; k++) {
    const char *w = KEYWORDS[k].word;
    if (strlen(w) != n) continue;
    for (i = 0; i < n; i++)
      if (lower((unsigned char)s[i]) != w[i]) break;
    if (i == n) return KEYWORDS[k].kind;
  }
  return TOK_IDENT;
}

int sqlb_lex(const char *sql, sqlb_token **out, size_t *nout, sqlb_err *e) {
  size_t len = strlen(sql), i = 0, n = 0, cap = 16;
  sqlb_token *toks = malloc(cap * sizeof *toks);
  if (!toks) abort();
  for (;;) {
    sqlb_token t;
    int c;
    while (i < len && (sql[i] == ' ' || sql[i] == '\t' || sql[i] == '\r' || sql[i] == '\n')) i++;
    t.off = i;
    t.mag = 0;
    if (i == len) {
      t.kind = TOK_EOF;
      t.len = 0;
    } else {
      c = (unsigned char)sql[i];
      if (is_alpha(c)) {
        while (i < len && (is_alpha((unsigned char)sql[i]) || is_digit((unsigned char)sql[i]))) i++;
        t.kind = keyword(sql + t.off, i - t.off);
      } else if (is_digit(c)) {
        int over = 0;
        while (i < len && is_digit((unsigned char)sql[i])) {
          uint64_t dig = (uint64_t)(sql[i] - '0');
          if (t.mag > ((uint64_t)INT64_MAX + 1u - dig) / 10u) over = 1;
          if (!over) t.mag = t.mag * 10u + dig;
          i++;
        }
        if (over) {
          free(toks);
          sqlb_fail(e, 1, "range at %zu: integer literal too large", t.off);
          return -1;
        }
        t.kind = TOK_INT;
      } else {
        i++;
        switch (c) {
          case ',': t.kind = TOK_COMMA; break;
          case '(': t.kind = TOK_LPAREN; break;
          case ')': t.kind = TOK_RPAREN; break;
          case '*': t.kind = TOK_STAR; break;
          case ';': t.kind = TOK_SEMI; break;
          case '=': t.kind = TOK_EQ; break;
          case '-': t.kind = TOK_MINUS; break;
          case '.': t.kind = TOK_DOT; break;
          case '!':
            if (i < len && sql[i] == '=') {
              i++;
              t.kind = TOK_NE;
              break;
            }
            free(toks);
            sqlb_fail(e, 1, "lex at %zu: unexpected character", t.off);
            return -1;
          case '<':
            if (i < len && sql[i] == '=') {
              i++;
              t.kind = TOK_LE;
            } else if (i < len && sql[i] == '>') {
              i++;
              t.kind = TOK_NE;
            } else {
              t.kind = TOK_LT;
            }
            break;
          case '>':
            if (i < len && sql[i] == '=') {
              i++;
              t.kind = TOK_GE;
            } else {
              t.kind = TOK_GT;
            }
            break;
          default:
            free(toks);
            sqlb_fail(e, 1, "lex at %zu: unexpected character", t.off);
            return -1;
        }
      }
      t.len = i - t.off;
    }
    if (n == cap) {
      cap *= 2;
      toks = realloc(toks, cap * sizeof *toks);
      if (!toks) abort();
    }
    toks[n++] = t;
    if (t.kind == TOK_EOF) break;
  }
  *out = toks;
  *nout = n;
  return 0;
}
