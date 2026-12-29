/* patch [-p N] [-R] [-i PATCHFILE] [FILE] (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* A line: content bytes and whether a LF follows. */
typedef struct {
  const char *p;
  size_t n;
  int nl;
} line;

typedef struct {
  line *v;
  size_t n, cap;
} lines;

static void lines_push(lines *l, line x) {
  if (l->n == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 32;
    l->v = tb_xrealloc(l->v, l->cap * sizeof *l->v);
  }
  l->v[l->n++] = x;
}

static void split(const char *data, size_t len, lines *out) {
  size_t pos = 0, n;
  const char *p;
  while (tb_split_next(data, len, &pos, &p, &n)) {
    line x = {p, tb_line_content(p, n), 0};
    x.nl = x.n < n;
    lines_push(out, x);
  }
}

static int line_eq(const line *a, const line *b) {
  return a->n == b->n && a->nl == b->nl && memcmp(a->p, b->p, a->n) == 0;
}

typedef struct {
  uint64_t s1, c1, s2, c2;
  lines old, new_;
} hunk;

typedef struct {
  char *oldname, *newname;
  hunk *h;
  size_t nh;
} section;

static int starts(const line *l, const char *s) {
  size_t k = strlen(s);
  return l->n + (size_t)l->nl >= k && memcmp(l->p, s, k) == 0 && (l->n >= k || s[k - 1] == '\n');
}

/* Digits (1-18) at *i; 0 or -1. */
static int number(const line *l, size_t *i, uint64_t *v) {
  size_t j = *i;
  uint64_t x = 0;
  while (j < l->n && l->p[j] >= '0' && l->p[j] <= '9') x = x * 10 + (uint64_t)(l->p[j++] - '0');
  if (j - *i < 1 || j - *i > 18) return -1;
  *v = x;
  *i = j;
  return 0;
}

/* "@@ -S1[,C1] +S2[,C2] @@[ TEXT]" */
static int hunk_header(const line *l, hunk *h) {
  size_t i = 0;
  const char *p = l->p;
  if (l->n < 4 || memcmp(p, "@@ -", 4) != 0) return -1;
  i = 4;
  if (number(l, &i, &h->s1) != 0) return -1;
  h->c1 = 1;
  if (i < l->n && p[i] == ',') {
    i++;
    if (number(l, &i, &h->c1) != 0) return -1;
  }
  if (l->n - i < 2 || p[i] != ' ' || p[i + 1] != '+') return -1;
  i += 2;
  if (number(l, &i, &h->s2) != 0) return -1;
  h->c2 = 1;
  if (i < l->n && p[i] == ',') {
    i++;
    if (number(l, &i, &h->c2) != 0) return -1;
  }
  if (l->n - i < 3 || memcmp(p + i, " @@", 3) != 0) return -1;
  i += 3;
  if (i < l->n && p[i] != ' ') return -1;
  return 0;
}

/* Strips the LF of the last line of each list in last (NULL: error). */
static int no_newline(lines **last, int nlast) {
  if (nlast == 0) return -1;
  for (int k = 0; k < nlast; k++) last[k]->v[last[k]->n - 1].nl = 0;
  return 0;
}

static int parse_hunk(const lines *pl, size_t *ip, hunk *h) {
  size_t i = *ip;
  memset(h, 0, sizeof *h);
  if (hunk_header(&pl->v[i], h) != 0) return -1;
  uint64_t need_o = h->c1, need_n = h->c2;
  lines *last[2];
  int nlast = 0;
  i++;
  while (need_o > 0 || need_n > 0) {
    if (i >= pl->n) return -1;
    const line *l = &pl->v[i];
    char mark = l->n ? l->p[0] : (l->nl ? '\n' : 0);
    line text = {l->p + (l->n ? 1 : 0), l->n ? l->n - 1 : 0, 1};
    if (mark == ' ' && need_o > 0 && need_n > 0) {
      lines_push(&h->old, text);
      lines_push(&h->new_, text);
      need_o--;
      need_n--;
      last[0] = &h->old;
      last[1] = &h->new_;
      nlast = 2;
    } else if (mark == '-' && need_o > 0) {
      lines_push(&h->old, text);
      need_o--;
      last[0] = &h->old;
      nlast = 1;
    } else if (mark == '+' && need_n > 0) {
      lines_push(&h->new_, text);
      need_n--;
      last[0] = &h->new_;
      nlast = 1;
    } else if (mark == '\\') {
      if (no_newline(last, nlast) != 0) return -1;
      nlast = 0;
    } else {
      return -1;
    }
    i++;
  }
  if (i < pl->n && pl->v[i].n && pl->v[i].p[0] == '\\') {
    if (no_newline(last, nlast) != 0) return -1;
    i++;
  }
  *ip = i;
  return 0;
}

static char *patch_name(const line *l) {
  size_t k = 4;
  while (k < l->n && l->p[k] != '\t') k++;
  char *s = tb_xrealloc(NULL, k - 4 + 1);
  memcpy(s, l->p + 4, k - 4);
  s[k - 4] = 0;
  return s;
}

static void free_sections(section *s, size_t n) {
  for (size_t k = 0; k < n; k++) {
    free(s[k].oldname);
    free(s[k].newname);
    for (size_t j = 0; j < s[k].nh; j++) {
      free(s[k].h[j].old.v);
      free(s[k].h[j].new_.v);
    }
    free(s[k].h);
  }
  free(s);
}

static int parse_patch(const lines *pl, section **out, size_t *nout) {
  section *secs = NULL;
  size_t ns = 0, i = 0;
  while (i < pl->n) {
    if (starts(&pl->v[i], "--- ") && i + 1 < pl->n && starts(&pl->v[i + 1], "+++ ")) {
      secs = tb_xrealloc(secs, (ns + 1) * sizeof *secs);
      section *s = &secs[ns++];
      s->oldname = patch_name(&pl->v[i]);
      s->newname = patch_name(&pl->v[i + 1]);
      s->h = NULL;
      s->nh = 0;
      i += 2;
      while (i < pl->n && starts(&pl->v[i], "@@")) {
        s->h = tb_xrealloc(s->h, (s->nh + 1) * sizeof *s->h);
        if (parse_hunk(pl, &i, &s->h[s->nh]) != 0) {
          free(s->h[s->nh].old.v);
          free(s->h[s->nh].new_.v);
          free_sections(secs, ns);
          return -1;
        }
        s->nh++;
      }
      if (!s->nh) {
        free_sections(secs, ns);
        return -1;
      }
    } else {
      i++;
    }
  }
  if (!ns) {
    free(secs);
    return -1;
  }
  *out = secs;
  *nout = ns;
  return 0;
}

static char *strip_components(const char *name, uint64_t n) {
  const char *p = name;
  for (uint64_t k = 0; k < n; k++) {
    const char *s = strchr(p, '/');
    if (!s) {
      p = "";
      break;
    }
    while (*s == '/') s++;
    p = s;
  }
  size_t len = strlen(p);
  char *r = tb_xrealloc(NULL, len + 1);
  memcpy(r, p, len + 1);
  return r;
}

static void put_dec(int64_t v) { tb_out_i64(v); }

int toolb_cmd_patch(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int reverse = 0, c;
  const char *parg = NULL, *iarg = NULL;
  while ((c = tb_opts_next(&o, "Rp:i:")) != -1) {
    if (c == '?') return 2;
    if (c == 'R') reverse = 1;
    if (c == 'p') parg = o.arg;
    if (c == 'i') iarg = o.arg;
  }
  int64_t strip = 0;
  if (parg && tb_parse_count(parg, &strip) != 0) return tb_usage("invalid number: ", parg);
  int nops = argc - o.index;
  if (nops > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *pop = iarg ? iarg : "-";
  tb_buf pd = {0};
  if (tb_read_operand(pop, &pd) != 0) return 2;
  lines pl = {0};
  split(pd.data, pd.len, &pl);
  section *secs;
  size_t ns;
  if (parse_patch(&pl, &secs, &ns) != 0) {
    free(pl.v);
    tb_buf_free(&pd);
    tb_file_error(pop, "invalid input");
    return 2;
  }
  int failed = 0, missing = 0;
  for (size_t si = 0; si < ns; si++) {
    section *s = &secs[si];
    int new_null = strcmp(s->newname, "/dev/null") == 0;
    char *target = nops ? strip_components(argv[o.index], 0)
                        : strip_components(new_null ? s->oldname : s->newname, (uint64_t)strip);
    char *data = NULL;
    size_t dlen = 0;
    lines text = {0};
    if (tb_fs_read_file(target, &data, &dlen) != 0) {
      int e = errno;
      if (!(e == ENOENT && strcmp(s->oldname, "/dev/null") == 0)) {
        tb_file_error(target, tb_reason(e));
        missing = 1;
        free(target);
        continue;
      }
    } else {
      split(data, dlen, &text);
    }
    tb_out_str("patching file ");
    tb_out_str(target);
    tb_out_byte('\n');
    int64_t delta = 0, last_off = 0;
    for (size_t k = 0; k < s->nh; k++) {
      hunk *h = &s->h[k];
      uint64_t s1 = h->s1, c1 = h->c1;
      lines *old = &h->old, *nw = &h->new_;
      if (reverse) {
        s1 = h->s2;
        c1 = h->c2;
        old = &h->new_;
        nw = &h->old;
      }
      int64_t stated = (int64_t)(c1 > 0 ? s1 : s1 + 1);
      int64_t base = stated + delta, guess = base + last_off;
      int64_t hi = (int64_t)text.n - (int64_t)old->n + 1;
      int64_t found = 0;
      for (int64_t d = 0; guess + d <= hi || guess - d >= 1; d++) {
        int64_t cand[2] = {guess + d, guess - d};
        for (int q = 0; q < (d == 0 ? 1 : 2); q++) {
          int64_t L = cand[q];
          if (L < 1 || L > hi) continue;
          size_t at = (size_t)(L - 1), m = 0;
          while (m < old->n && line_eq(&text.v[at + m], &old->v[m])) m++;
          if (m == old->n) {
            found = L;
            break;
          }
        }
        if (found) break;
      }
      if (!found) {
        tb_out_str("Hunk #");
        tb_out_u64(k + 1);
        tb_out_str(" FAILED at ");
        tb_out_u64(s1);
        tb_out_str(".\n");
        failed = 1;
        continue;
      }
      int64_t off = found - base;
      if (off) {
        tb_out_str("Hunk #");
        tb_out_u64(k + 1);
        tb_out_str(" succeeded at ");
        put_dec(found);
        tb_out_str(" (offset ");
        put_dec(off);
        tb_out_str(off == 1 || off == -1 ? " line).\n" : " lines).\n");
      }
      /* Replace old->n lines at found - 1 by the new lines. */
      size_t at = (size_t)(found - 1);
      size_t newn = text.n - old->n + nw->n;
      if (newn > text.cap) {
        text.cap = newn;
        text.v = tb_xrealloc(text.v, newn * sizeof *text.v);
      }
      memmove(text.v + at + nw->n, text.v + at + old->n, (text.n - at - old->n) * sizeof *text.v);
      if (nw->n) memcpy(text.v + at, nw->v, nw->n * sizeof *text.v);
      text.n = newn;
      delta += (int64_t)nw->n - (int64_t)old->n;
      last_off = off;
    }
    tb_buf result = {0};
    for (size_t k = 0; k < text.n; k++) {
      tb_buf_push(&result, text.v[k].p, text.v[k].n);
      if (text.v[k].nl) tb_buf_push(&result, "\n", 1);
    }
    if (new_null && result.len == 0) {
      if (unlink(target) != 0) {
        tb_file_error(target, tb_reason(errno));
        missing = 1;
      }
    } else if (tb_fs_put_file(target, result.data, result.len) != 0) {
      missing = 1;
    }
    tb_buf_free(&result);
    free(text.v);
    free(data);
    free(target);
  }
  free_sections(secs, ns);
  free(pl.v);
  tb_buf_free(&pd);
  return missing ? 2 : failed ? 1 : 0;
}
