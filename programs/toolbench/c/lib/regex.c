/* Backtracking matcher for the sed BRE subset (spec/full.md section 7). */
#include "toolb/regex.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { N_LIT, N_ANY, N_SET, N_BOL, N_EOL, N_OPEN, N_CLOSE, N_REF };

typedef struct {
  unsigned char kind;
  unsigned char star; /* repeated: lit, any, set or ref */
  unsigned char c;    /* N_LIT byte */
  unsigned group;     /* N_OPEN, N_CLOSE, N_REF */
  unsigned char *set; /* N_SET: 256 entries, 1 = member */
} node;

struct tb_regex {
  node *nodes;
  size_t count;
  size_t groups;
};

#define NO_MATCH SIZE_MAX

static int add(tb_regex *re, size_t *cap, node nd) {
  if (re->count == *cap) {
    size_t nc = *cap ? *cap * 2 : 16;
    node *p = realloc(re->nodes, nc * sizeof *p);
    if (!p) return -1;
    re->nodes = p;
    *cap = nc;
  }
  re->nodes[re->count++] = nd;
  return 0;
}

static const char SPECIAL_ESC[] = ".*[]\\^$/";

tb_regex *tb_regex_compile(const char *pat, size_t n, int delim) {
  const unsigned char *rx = (const unsigned char *)pat;
  if (n == 0) return NULL;
  tb_regex *re = calloc(1, sizeof *re);
  if (!re) return NULL;
  size_t cap = 0;
  unsigned *stack = NULL; /* open groups, any depth */
  size_t depth = 0, stack_cap = 0;
  unsigned char closed[10] = {0};
  size_t i = 0;
  while (i < n) {
    unsigned c = rx[i];
    node nd = {N_LIT, 0, 0, 0, NULL};
    node *prev = re->count ? &re->nodes[re->count - 1] : NULL;
    if (c == '^' && i == 0) {
      nd.kind = N_BOL;
      i++;
    } else if (c == '$' && i == n - 1) {
      nd.kind = N_EOL;
      i++;
    } else if (c == '*') {
      i++;
      if (prev && prev->kind == N_CLOSE) goto bad;
      if (prev && !prev->star &&
          (prev->kind == N_LIT || prev->kind == N_ANY || prev->kind == N_SET || prev->kind == N_REF)) {
        prev->star = 1;
        continue;
      }
      nd.c = '*';
    } else if (c == '\\') {
      if (i + 1 >= n) goto bad;
      unsigned d = rx[i + 1];
      i += 2;
      if ((int)d == delim) {
        nd.c = (unsigned char)d;
      } else if (d == '(') {
        re->groups++;
        if (depth == stack_cap) {
          stack_cap = stack_cap ? stack_cap * 2 : 8;
          unsigned *ns = realloc(stack, stack_cap * sizeof *ns);
          if (!ns) goto bad;
          stack = ns;
        }
        stack[depth++] = (unsigned)re->groups;
        nd.kind = N_OPEN;
        nd.group = (unsigned)re->groups;
      } else if (d == ')') {
        if (depth == 0) goto bad;
        unsigned k = stack[--depth];
        if (k <= 9) closed[k] = 1;
        nd.kind = N_CLOSE;
        nd.group = k;
      } else if (d >= '1' && d <= '9') {
        if (!closed[d - '0']) goto bad;
        nd.kind = N_REF;
        nd.group = d - '0';
      } else if (d != 0 && strchr(SPECIAL_ESC, (int)d)) {
        nd.c = (unsigned char)d;
      } else {
        goto bad;
      }
    } else if (c == '[') {
      i++;
      int neg = 0;
      if (i < n && rx[i] == '^') {
        neg = 1;
        i++;
      }
      unsigned char members[256] = {0};
      int first = 1;
      for (;;) {
        if (i >= n) goto bad;
        unsigned b = rx[i];
        if (b == ']' && !first) {
          i++;
          break;
        }
        first = 0;
        if (b == '\\' && i + 1 < n && (int)rx[i + 1] == delim) {
          b = (unsigned)delim;
          i++;
        }
        if (i + 2 < n && rx[i + 1] == '-' && rx[i + 2] != ']') {
          unsigned e = rx[i + 2];
          size_t step = 3;
          if (e == '\\' && i + 3 < n && (int)rx[i + 3] == delim) {
            e = (unsigned)delim;
            step = 4;
          }
          if (e < b) goto bad;
          for (unsigned x = b; x <= e; x++) members[x] = 1;
          i += step;
        } else {
          members[b] = 1;
          i++;
        }
      }
      nd.kind = N_SET;
      nd.set = malloc(256);
      if (!nd.set) goto bad;
      for (int x = 0; x < 256; x++) nd.set[x] = (unsigned char)(members[x] != neg);
    } else {
      nd.kind = c == '.' ? N_ANY : N_LIT;
      nd.c = (unsigned char)c;
      i++;
    }
    if (add(re, &cap, nd) != 0) {
      free(nd.set);
      goto bad;
    }
  }
  if (depth) goto bad;
  free(stack);
  return re;
bad:
  free(stack);
  tb_regex_free(re);
  return NULL;
}

size_t tb_regex_groups(const tb_regex *re) { return re->groups; }

void tb_regex_free(tb_regex *re) {
  if (!re) return;
  for (size_t i = 0; i < re->count; i++) free(re->nodes[i].set);
  free(re->nodes);
  free(re);
}

typedef struct {
  const tb_regex *re;
  const unsigned char *s;
  size_t n;
  size_t *caps;
} matcher;

static int one_ok(const node *nd, unsigned char b) {
  if (nd->kind == N_LIT) return b == nd->c;
  if (nd->kind == N_ANY) return 1;
  return nd->set[b] == 1;
}

/* Length of group k's text, and whether s at pos starts with it. */
static size_t ref_len(const matcher *m, unsigned k) {
  size_t a = m->caps[2 * k], b = m->caps[2 * k + 1];
  return b > a ? b - a : 0;
}

static int ref_at(const matcher *m, unsigned k, size_t pos) {
  size_t len = ref_len(m, k);
  if (pos > m->n || m->n - pos < len) return 0;
  return memcmp(m->s + m->caps[2 * k], m->s + pos, len) == 0;
}

static size_t match(const matcher *m, size_t i, size_t pos) {
  if (i == m->re->count) return pos;
  const node *nd = &m->re->nodes[i];
  if (!nd->star) {
    switch (nd->kind) {
    case N_LIT:
    case N_ANY:
    case N_SET:
      if (pos < m->n && one_ok(nd, m->s[pos])) return match(m, i + 1, pos + 1);
      return NO_MATCH;
    case N_BOL: return pos == 0 ? match(m, i + 1, pos) : NO_MATCH;
    case N_EOL: return pos == m->n ? match(m, i + 1, pos) : NO_MATCH;
    case N_OPEN:
    case N_CLOSE: {
      size_t slot = 2 * nd->group + (nd->kind == N_OPEN ? 0 : 1);
      size_t old = m->caps[slot];
      m->caps[slot] = pos;
      size_t r = match(m, i + 1, pos);
      if (r == NO_MATCH) m->caps[slot] = old;
      return r;
    }
    default: /* N_REF */
      if (ref_at(m, nd->group, pos)) return match(m, i + 1, pos + ref_len(m, nd->group));
      return NO_MATCH;
    }
  }
  if (nd->kind == N_REF) {
    size_t len = ref_len(m, nd->group);
    if (len == 0) return match(m, i + 1, pos);
    size_t count = 0;
    while (ref_at(m, nd->group, pos + count * len)) count++;
    for (size_t k = count + 1; k > 0; k--) {
      size_t r = match(m, i + 1, pos + (k - 1) * len);
      if (r != NO_MATCH) return r;
    }
    return NO_MATCH;
  }
  size_t e = pos;
  while (e < m->n && one_ok(nd, m->s[e])) e++;
  for (size_t k = e + 1; k > pos; k--) {
    size_t r = match(m, i + 1, k - 1);
    if (r != NO_MATCH) return r;
  }
  return NO_MATCH;
}

int tb_regex_search(const tb_regex *re, const char *s, size_t n, size_t pos, size_t *caps) {
  size_t slots = 2 * (re->groups + 1);
  matcher m = {re, (const unsigned char *)s, n, caps};
  for (size_t st = pos; st <= n; st++) {
    for (size_t k = 0; k < slots; k++) caps[k] = NO_MATCH;
    size_t end = match(&m, 0, st);
    if (end != NO_MATCH) {
      caps[0] = st;
      caps[1] = end;
      return 1;
    }
  }
  return 0;
}
