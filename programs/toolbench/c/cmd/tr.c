/* tr [-ds] SET1 [SET2] (spec/small.md): reads standard input. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* An expanded SET: byte values in order (with repeats). */
typedef struct {
  unsigned char *v;
  size_t n, cap;
} byteset;

static void set_push(byteset *s, int c) {
  if (s->n == s->cap) {
    s->cap = s->cap ? s->cap * 2 : 64;
    s->v = tb_xrealloc(s->v, s->cap);
  }
  s->v[s->n++] = (unsigned char)c;
}

static int is_octal(char c) { return c >= '0' && c <= '7'; }

/* Expands SET text; returns -1 for a reversed range. */
static int parse_set(const char *s, byteset *out) {
  size_t len = strlen(s);
  /* Atoms: byte values, each flagged if it was an unescaped '-'. */
  int *atom = tb_xrealloc(NULL, (len ? len : 1) * sizeof *atom);
  char *dash = tb_xrealloc(NULL, len ? len : 1);
  size_t na = 0, i = 0;
  while (i < len) {
    unsigned char c = (unsigned char)s[i];
    dash[na] = 0;
    if (c == '\\' && i + 1 < len) {
      char e = s[i + 1];
      if (e == '\\') {
        atom[na++] = '\\';
        i += 2;
      } else if (e == 'n') {
        atom[na++] = '\n';
        i += 2;
      } else if (e == 't') {
        atom[na++] = '\t';
        i += 2;
      } else if (is_octal(e)) {
        size_t j = i + 1;
        int v = 0;
        while (j < len && j < i + 4 && is_octal(s[j])) {
          int nv = v * 8 + (s[j] - '0');
          if (nv > 255) break; /* only the first two digits form the escape */
          v = nv;
          j++;
        }
        atom[na++] = v;
        i = j;
      } else {
        atom[na++] = '\\';
        i++;
      }
    } else {
      dash[na] = c == '-';
      atom[na++] = c;
      i++;
    }
  }
  int rc = 0;
  for (size_t k = 0; k < na;) {
    if (k + 2 < na && atom[k + 1] == '-' && dash[k + 1]) {
      int lo = atom[k], hi = atom[k + 2];
      if (hi < lo) {
        rc = -1;
        break;
      }
      for (int x = lo; x <= hi; x++) set_push(out, x);
      k += 3;
    } else {
      set_push(out, atom[k]);
      k++;
    }
  }
  free(atom);
  free(dash);
  return rc;
}

int toolb_cmd_tr(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int del = 0, squeeze = 0, c;
  while ((c = tb_opts_next(&o, "ds")) != -1) {
    if (c == '?') return 2;
    if (c == 'd') del = 1;
    if (c == 's') squeeze = 1;
  }
  char **ops = argv + o.index;
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  int needs2 = (!del && !squeeze) || (del && squeeze);
  int allows2 = !(del && !squeeze);
  if (needs2 && n < 2) return tb_usage_msg("missing operand");
  int maxn = allows2 ? 2 : 1;
  if (n > maxn) return tb_usage("extra operand: ", ops[maxn]);
  byteset s1 = {0}, s2 = {0};
  int status = 0;
  if (parse_set(ops[0], &s1) != 0) {
    status = tb_usage("invalid argument: ", ops[0]);
  } else if (n > 1 && parse_set(ops[1], &s2) != 0) {
    status = tb_usage("invalid argument: ", ops[1]);
  } else if (n > 1 && s2.n == 0 && !del) {
    status = tb_usage("invalid argument: ", "");
  }
  if (status) {
    free(s1.v);
    free(s2.v);
    return status;
  }
  unsigned char table[256], drop[256] = {0}, sq[256] = {0};
  for (int x = 0; x < 256; x++) table[x] = (unsigned char)x;
  if (del) {
    for (size_t k = 0; k < s1.n; k++) drop[s1.v[k]] = 1;
    for (size_t k = 0; k < s2.n; k++) sq[s2.v[k]] = 1;
  } else if (n > 1) {
    for (size_t k = 0; k < s1.n; k++) table[s1.v[k]] = s2.v[k < s2.n ? k : s2.n - 1];
    for (size_t k = 0; k < s2.n; k++) sq[s2.v[k]] = 1;
  } else {
    for (size_t k = 0; k < s1.n; k++) sq[s1.v[k]] = 1;
  }
  free(s1.v);
  free(s2.v);
  static unsigned char buf[65536];
  int last = -1;
  for (;;) {
    long r = tb_read(0, buf, sizeof buf);
    if (r < 0) {
      tb_file_error("-", tb_reason(errno));
      return 2;
    }
    if (r == 0) break;
    for (long i = 0; i < r; i++) {
      unsigned char b = buf[i];
      if (drop[b]) continue;
      b = table[b];
      if (squeeze && last == b && sq[b]) continue;
      last = b;
      tb_out_byte(b);
    }
  }
  return status;
}
