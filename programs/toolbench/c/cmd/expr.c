/* expr EXPRESSION (spec/standard.md): parse fully, then evaluate. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/stream.h"

enum { N_STR, N_PAREN, N_OP };

typedef struct {
  int kind;
  const char *tok; /* N_STR: the token; N_OP: the operator */
  int left, right; /* node indices */
  char buf[24];    /* result text of an operator */
} node;

static char **toks;
static int ntoks, pos;
static node *nodes;
static int nnodes;
static int failed; /* a diagnostic was printed */

static const char *const LEVELS[5][7] = {
    {"|", NULL}, {"&", NULL}, {"=", "!=", "<", "<=", ">", ">=", NULL}, {"+", "-", NULL}, {"*", "/", "%", NULL}};

static int fail(const char *msg) {
  if (!failed) tb_diag(msg);
  failed = 1;
  return -1;
}

static int new_node(int kind, const char *tok, int l, int r) {
  nodes = tb_xrealloc(nodes, (size_t)(nnodes + 1) * sizeof *nodes);
  nodes[nnodes].kind = kind;
  nodes[nnodes].tok = tok;
  nodes[nnodes].left = l;
  nodes[nnodes].right = r;
  return nnodes++;
}

static const char *peek(void) { return pos < ntoks ? toks[pos] : NULL; }

static int at_level(int level, const char *t) {
  if (!t) return 0;
  for (int k = 0; LEVELS[level][k]; k++)
    if (strcmp(t, LEVELS[level][k]) == 0) return 1;
  return 0;
}

static int parse(int level) {
  if (level == 5) {
    const char *t = peek();
    pos++;
    if (!t || strcmp(t, ")") == 0) return fail("syntax error");
    if (strcmp(t, "(") == 0) {
      int inner = parse(0);
      if (inner < 0) return -1;
      const char *close = peek();
      pos++;
      if (!close || strcmp(close, ")") != 0) return fail("syntax error");
      return new_node(N_PAREN, NULL, inner, -1);
    }
    return new_node(N_STR, t, -1, -1);
  }
  int left = parse(level + 1);
  if (left < 0) return -1;
  while (at_level(level, peek())) {
    const char *op = toks[pos++];
    int right = parse(level + 1);
    if (right < 0) return -1;
    left = new_node(N_OP, op, left, right);
  }
  return left;
}

static int is_int(const char *s, int64_t *v) { return tb_parse_int(s, v) == 0; }

static int null_value(const char *s) {
  int64_t v;
  return s[0] == 0 || (is_int(s, &v) && v == 0);
}

static const char *ev(int k) {
  node *nd = &nodes[k];
  if (nd->kind == N_STR) return nd->tok;
  if (nd->kind == N_PAREN) return ev(nd->left);
  const char *a = ev(nd->left);
  if (!a) return NULL;
  const char *b = ev(nd->right);
  if (!b) return NULL;
  nd = &nodes[k];
  const char *op = nd->tok;
  if (strcmp(op, "|") == 0) return !null_value(a) ? a : !null_value(b) ? b : "0";
  if (strcmp(op, "&") == 0) return !null_value(a) && !null_value(b) ? a : "0";
  int64_t x, y;
  int ints = is_int(a, &x) && is_int(b, &y);
  if (at_level(2, op)) {
    int c;
    if (ints) c = x < y ? -1 : x > y ? 1 : 0;
    else {
      c = strcmp(a, b);
      c = c < 0 ? -1 : c > 0 ? 1 : 0;
    }
    int r;
    if (strcmp(op, "=") == 0) r = c == 0;
    else if (strcmp(op, "!=") == 0) r = c != 0;
    else if (strcmp(op, "<") == 0) r = c < 0;
    else if (strcmp(op, "<=") == 0) r = c <= 0;
    else if (strcmp(op, ">") == 0) r = c > 0;
    else r = c >= 0;
    return r ? "1" : "0";
  }
  if (!is_int(a, &x) || !is_int(b, &y)) {
    fail("non-integer argument");
    return NULL;
  }
  int64_t v;
  char o = op[0];
  if ((o == '/' || o == '%') && y == 0) {
    fail("division by zero");
    return NULL;
  }
  if (o == '+') {
    v = x + y; /* |x|, |y| < 10^18: no overflow */
  } else if (o == '-') {
    v = x - y;
  } else if (o == '*') {
    uint64_t ux = x < 0 ? 0 - (uint64_t)x : (uint64_t)x, uy = y < 0 ? 0 - (uint64_t)y : (uint64_t)y;
    int neg = (x < 0) != (y < 0);
    if (uy != 0 && ux > UINT64_MAX / uy) {
      fail("integer overflow");
      return NULL;
    }
    uint64_t p = ux * uy;
    if (p > (neg ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX)) {
      fail("integer overflow");
      return NULL;
    }
    v = neg ? (p ? -(int64_t)(p - 1) - 1 : 0) : (int64_t)p;
  } else {
    int64_t q = x / y; /* C truncates, as the spec requires */
    v = o == '/' ? q : x - q * y;
  }
  tb_format_i64(v, nd->buf);
  return nd->buf;
}

int toolb_cmd_expr(int argc, char **argv) {
  toks = argv + 1;
  ntoks = argc - 1;
  int root = parse(0);
  if (root >= 0 && pos != ntoks) root = fail("syntax error");
  int status = 2;
  if (root >= 0) {
    const char *res = ev(root);
    if (res) {
      tb_out_str(res);
      tb_out_byte('\n');
      status = null_value(res) ? 1 : 0;
    }
  }
  free(nodes);
  return status;
}
