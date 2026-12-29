/* sed [-n] SCRIPT [FILE] (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/regex.h"
#include "toolb/stream.h"

enum { A_NONE, A_NUM, A_LAST, A_RE };

typedef struct {
  int kind;
  uint64_t num;
  tb_regex *re;
} addr;

/* A replacement part: literal bytes (group < 0) or a group (0 = match). */
typedef struct {
  int group;
  char *lit;
  size_t n;
} rpart;

typedef struct {
  addr a1, a2;
  int neg, active;
  char cmd; /* p d q = s */
  tb_regex *re;
  rpart *repl;
  size_t nrepl;
  int g, p;
  uint64_t nth;
} sedcmd;

static sedcmd *cmds;
static size_t ncmds;

/* ---------------------------------------------------------------- parsing */

static const char *S;
static size_t SN;

static size_t blanks(size_t i) {
  while (i < SN && (S[i] == ' ' || S[i] == '\t')) i++;
  return i;
}

/* Text up to delimiter d from i; *end is past the delimiter. -1 on error. */
static int delimited(size_t i, int d, size_t *start, size_t *len, size_t *end) {
  size_t j = i;
  for (;;) {
    if (j >= SN || S[j] == '\n') return -1;
    if (S[j] == '\\') {
      if (j + 1 >= SN || S[j + 1] == '\n') return -1;
      j += 2;
      continue;
    }
    if ((unsigned char)S[j] == d) {
      *start = i;
      *len = j - i;
      *end = j + 1;
      return 0;
    }
    j++;
  }
}

/* 0 (with *a, possibly A_NONE) or -1. */
static int parse_addr(size_t *ip, addr *a) {
  size_t i = *ip;
  a->kind = A_NONE;
  a->re = NULL;
  if (i < SN && S[i] >= '0' && S[i] <= '9') {
    size_t j = i;
    uint64_t v = 0;
    while (j < SN && S[j] >= '0' && S[j] <= '9') v = v * 10 + (uint64_t)(S[j++] - '0');
    if (j - i > 18) return -1;
    a->kind = A_NUM;
    a->num = v;
    *ip = j;
  } else if (i < SN && S[i] == '$') {
    a->kind = A_LAST;
    *ip = i + 1;
  } else if (i < SN && S[i] == '/') {
    size_t st, len, end;
    if (delimited(i + 1, '/', &st, &len, &end) != 0) return -1;
    a->re = tb_regex_compile(S + st, len, '/');
    if (!a->re) return -1;
    a->kind = A_RE;
    *ip = end;
  }
  return 0;
}

static void add_part(sedcmd *c, int group, const char *lit, size_t n) {
  c->repl = tb_xrealloc(c->repl, (c->nrepl + 1) * sizeof *c->repl);
  rpart *r = &c->repl[c->nrepl++];
  r->group = group;
  r->n = n;
  r->lit = tb_xrealloc(NULL, n + 1);
  if (n) memcpy(r->lit, lit, n);
}

static int parse_repl(sedcmd *c, const char *r, size_t n, int d, size_t ngroups) {
  char *lit = tb_xrealloc(NULL, n + 1);
  size_t ln = 0, i = 0;
  int rc = 0;
  while (i < n) {
    unsigned char ch = (unsigned char)r[i];
    if (ch == '\\') {
      unsigned char e = (unsigned char)r[i + 1];
      i += 2;
      if (e == d) lit[ln++] = (char)e;
      else if (e == 'n') lit[ln++] = '\n';
      else if (e == '&' || e == '\\') lit[ln++] = (char)e;
      else if (e >= '1' && e <= '9') {
        if ((size_t)(e - '0') > ngroups) {
          rc = -1;
          break;
        }
        add_part(c, -1, lit, ln);
        ln = 0;
        add_part(c, e - '0', NULL, 0);
      } else {
        rc = -1;
        break;
      }
      continue;
    }
    if (ch == '&') {
      add_part(c, -1, lit, ln);
      ln = 0;
      add_part(c, 0, NULL, 0);
    } else {
      lit[ln++] = (char)ch;
    }
    i++;
  }
  if (rc == 0) add_part(c, -1, lit, ln);
  free(lit);
  return rc;
}

static void free_cmd(sedcmd *c) {
  tb_regex_free(c->a1.re);
  tb_regex_free(c->a2.re);
  tb_regex_free(c->re);
  for (size_t k = 0; k < c->nrepl; k++) free(c->repl[k].lit);
  free(c->repl);
}

static int parse_script(void) {
  size_t i = 0;
  for (;;) {
    i = blanks(i);
    if (i >= SN) break;
    if (S[i] == ';' || S[i] == '\n') {
      i++;
      continue;
    }
    cmds = tb_xrealloc(cmds, (ncmds + 1) * sizeof *cmds);
    sedcmd *c = &cmds[ncmds++];
    memset(c, 0, sizeof *c);
    if (parse_addr(&i, &c->a1) != 0) return -1;
    if (c->a1.kind != A_NONE && i < SN && S[i] == ',') {
      i++;
      if (parse_addr(&i, &c->a2) != 0 || c->a2.kind == A_NONE) return -1;
    }
    i = blanks(i);
    if (i < SN && S[i] == '!') {
      c->neg = 1;
      i = blanks(i + 1);
    }
    if (i >= SN) return -1;
    char k = S[i++];
    if (k == 'p' || k == 'd' || k == 'q' || k == '=') {
      c->cmd = k;
    } else if (k == 's') {
      if (i >= SN || S[i] == '\\' || S[i] == '\n') return -1;
      int d = (unsigned char)S[i];
      size_t rs, rl, ps, pl;
      if (delimited(i + 1, d, &rs, &rl, &i) != 0) return -1;
      if (delimited(i, d, &ps, &pl, &i) != 0) return -1;
      c->cmd = 's';
      c->re = tb_regex_compile(S + rs, rl, d);
      if (!c->re) return -1;
      if (parse_repl(c, S + ps, pl, d, tb_regex_groups(c->re)) != 0) return -1;
      int have_nth = 0;
      while (i < SN && S[i] != ' ' && S[i] != '\t' && S[i] != ';' && S[i] != '\n') {
        char f = S[i];
        if (f == 'g' && !c->g) {
          c->g = 1;
          i++;
        } else if (f == 'p' && !c->p) {
          c->p = 1;
          i++;
        } else if (f >= '0' && f <= '9' && !have_nth) {
          size_t j = i;
          uint64_t v = 0;
          while (j < SN && S[j] >= '0' && S[j] <= '9') v = v * 10 + (uint64_t)(S[j++] - '0');
          if (j - i > 18 || v == 0) return -1;
          c->nth = v;
          have_nth = 1;
          i = j;
        } else {
          return -1;
        }
      }
      if (!have_nth) c->nth = 1;
    } else {
      return -1;
    }
    i = blanks(i);
    if (i < SN && S[i] != ';' && S[i] != '\n') return -1;
  }
  return 0;
}

/* ---------------------------------------------------------------- running */

static int owed;

static void emit(const char *p, size_t n) {
  if (owed) {
    tb_out_byte('\n');
    owed = 0;
  }
  if (n) tb_out_write(p, n);
}

static tb_buf ps;   /* pattern space */
static int has_nl;
static size_t *caps;

static void emit_ps(void) {
  emit(ps.data, ps.len);
  if (has_nl) tb_out_byte('\n');
  else owed = 1;
}

static int addr_match(const addr *a, uint64_t lineno, int last, int ending) {
  if (a->kind == A_NUM) return ending ? lineno >= a->num : lineno == a->num;
  if (a->kind == A_LAST) return last;
  return tb_regex_search(a->re, ps.data, ps.len, 0, caps);
}

/* Replaces in ps; returns whether anything was replaced. */
static int substitute(const sedcmd *c) {
  tb_buf out = {0};
  size_t copied = 0, pos = 0;
  uint64_t count = 0;
  int did = 0;
  while (pos <= ps.len) {
    if (!tb_regex_search(c->re, ps.data, ps.len, pos, caps)) break;
    size_t s0 = caps[0], e0 = caps[1];
    count++;
    if (count == c->nth || (c->g && count > c->nth)) {
      tb_buf_push(&out, ps.data + copied, s0 - copied);
      for (size_t k = 0; k < c->nrepl; k++) {
        const rpart *r = &c->repl[k];
        if (r->group < 0) tb_buf_push(&out, r->lit, r->n);
        else tb_buf_push(&out, ps.data + caps[2 * r->group], caps[2 * r->group + 1] - caps[2 * r->group]);
      }
      copied = e0;
      did = 1;
      if (!c->g) break;
    }
    pos = e0 == s0 ? e0 + 1 : e0;
  }
  if (!did) {
    tb_buf_free(&out);
    return 0;
  }
  tb_buf_push(&out, ps.data + copied, ps.len - copied);
  tb_buf_free(&ps);
  ps = out;
  return 1;
}

int toolb_cmd_sed(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int quiet = 0, c;
  while ((c = tb_opts_next(&o, "n")) != -1) {
    if (c == '?') return 2;
    quiet = 1;
  }
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  S = argv[o.index];
  SN = strlen(S);
  int status = 0;
  tb_buf in = {0};
  if (parse_script() != 0) {
    status = tb_usage_msg("invalid script");
    goto out;
  }
  if (tb_read_operand(n > 1 ? argv[o.index + 1] : "-", &in) != 0) {
    status = 2;
    goto out;
  }
  size_t maxg = 0;
  for (size_t k = 0; k < ncmds; k++) {
    const tb_regex *rs[3] = {cmds[k].a1.re, cmds[k].a2.re, cmds[k].re};
    for (int j = 0; j < 3; j++)
      if (rs[j] && tb_regex_groups(rs[j]) > maxg) maxg = tb_regex_groups(rs[j]);
  }
  caps = tb_xrealloc(NULL, 2 * (maxg + 1) * sizeof *caps);
  size_t pos = 0, len;
  const char *p;
  uint64_t lineno = 0;
  while (tb_split_next(in.data, in.len, &pos, &p, &len)) {
    lineno++;
    int last = pos >= in.len;
    size_t body = tb_line_content(p, len);
    has_nl = body < len;
    ps.len = 0;
    tb_buf_push(&ps, p, body);
    int stop = 0, deleted = 0;
    for (size_t k = 0; k < ncmds; k++) {
      sedcmd *cm = &cmds[k];
      int sel;
      if (cm->a1.kind == A_NONE) {
        sel = 1;
      } else if (cm->a2.kind == A_NONE) {
        sel = addr_match(&cm->a1, lineno, last, 0);
      } else if (cm->active) {
        sel = 1;
        if (addr_match(&cm->a2, lineno, last, 1)) cm->active = 0;
      } else if (addr_match(&cm->a1, lineno, last, 0)) {
        sel = 1;
        cm->active = !(cm->a2.kind == A_NUM && cm->a2.num <= lineno);
      } else {
        sel = 0;
      }
      if (cm->neg) sel = !sel;
      if (!sel) continue;
      if (cm->cmd == 'p') {
        emit_ps();
      } else if (cm->cmd == '=') {
        char d[21];
        size_t dn = tb_format_u64(lineno, d);
        d[dn++] = '\n';
        emit(d, dn);
      } else if (cm->cmd == 'd') {
        deleted = 1;
        break;
      } else if (cm->cmd == 'q') {
        stop = 1;
        break;
      } else if (substitute(cm) && cm->p) {
        emit_ps();
      }
    }
    if (!deleted && !quiet) emit_ps();
    if (stop) break;
  }
out:
  for (size_t k = 0; k < ncmds; k++) free_cmd(&cmds[k]);
  free(cmds);
  free(caps);
  tb_buf_free(&ps);
  tb_buf_free(&in);
  return status;
}
