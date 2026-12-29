/* diff [-u] FILE1 FILE2 (spec/standard.md): LCS with the specified traceback. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

#define MAX_CELLS 25000000u

/* A line including its terminator; id is equal for equal lines. */
typedef struct {
  const char *p;
  size_t n;
  size_t id;
} line;

typedef struct {
  line *v;
  size_t n;
} lines_t;

/* One edit step: '=', '-' or '+', with the indices into A and B. */
typedef struct {
  char kind;
  size_t i, j;
} op;

static void split(const tb_buf *b, lines_t *out) {
  size_t pos = 0, cap = 0;
  const char *p;
  size_t n;
  out->v = NULL;
  out->n = 0;
  while (tb_split_next(b->data, b->len, &pos, &p, &n)) {
    if (out->n == cap) {
      cap = cap ? cap * 2 : 64;
      out->v = tb_xrealloc(out->v, cap * sizeof *out->v);
    }
    out->v[out->n].p = p;
    out->v[out->n].n = n;
    out->n++;
  }
}

static uint64_t hash_bytes(const char *p, size_t n) {
  uint64_t h = 1469598103934665603u;
  for (size_t i = 0; i < n; i++) {
    h ^= (unsigned char)p[i];
    h *= 1099511628211u;
  }
  return h;
}

/* Assigns ids so that lines with equal bytes share one id. */
static void assign_ids(lines_t *a, lines_t *b) {
  size_t total = a->n + b->n, cap = 16;
  while (cap < total * 2) cap *= 2;
  line **slots = tb_xrealloc(NULL, cap * sizeof *slots);
  memset(slots, 0, cap * sizeof *slots);
  size_t next = 0;
  lines_t *sides[2] = {a, b};
  for (int s = 0; s < 2; s++) {
    for (size_t k = 0; k < sides[s]->n; k++) {
      line *l = &sides[s]->v[k];
      size_t h = (size_t)hash_bytes(l->p, l->n) & (cap - 1);
      for (;;) {
        line *e = slots[h];
        if (!e) {
          slots[h] = l;
          l->id = next++;
          break;
        }
        if (e->n == l->n && memcmp(e->p, l->p, l->n) == 0) {
          l->id = e->id;
          break;
        }
        h = (h + 1) & (cap - 1);
      }
    }
  }
  free(slots);
}

static void put_line(const char *mark, const line *l) {
  tb_out_str(mark);
  tb_out_write(l->p, l->n);
  if (l->n == 0 || l->p[l->n - 1] != '\n') tb_out_str("\n\\ No newline at end of file\n");
}

static void put_range(size_t first, size_t last) {
  tb_out_u64(first);
  if (first != last) {
    tb_out_byte(',');
    tb_out_u64(last);
  }
}

int toolb_cmd_diff(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int unified = 0, c;
  while ((c = tb_opts_next(&o, "u")) != -1) {
    if (c == '?') return 2;
    unified = 1;
  }
  int nops = argc - o.index;
  if (nops < 2) return tb_usage_msg("missing operand");
  if (nops > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  const char *name1 = argv[o.index], *name2 = argv[o.index + 1];
  tb_buf in[2] = {{0}, {0}};
  if (tb_read_operand(name1, &in[0]) != 0 || tb_read_operand(name2, &in[1]) != 0) {
    tb_buf_free(&in[0]);
    tb_buf_free(&in[1]);
    return 2;
  }
  lines_t A, B;
  split(&in[0], &A);
  split(&in[1], &B);
  assign_ids(&A, &B);
  size_t n = A.n, m = B.n, p = 0, s = 0;
  while (p < n && p < m && A.v[p].id == B.v[p].id) p++;
  while (s < n - p && s < m - p && A.v[n - 1 - s].id == B.v[m - 1 - s].id) s++;
  size_t na = n - p - s, nb = m - p - s;
  int status = 0;
  if ((uint64_t)na * (uint64_t)nb > MAX_CELLS) {
    tb_diag("input too large");
    status = 2;
    goto done;
  }
  {
    const line *a = na ? A.v + p : NULL, *b = nb ? B.v + p : NULL;
    /* dir bit (i, j): L[i+1][j] >= L[i][j+1], computed bottom-up with two rows. */
    size_t w = nb + 1;
    unsigned char *dir = tb_xrealloc(NULL, (na * w + 7) / 8 + 1);
    memset(dir, 0, (na * w + 7) / 8 + 1);
    uint32_t *row = tb_xrealloc(NULL, w * sizeof *row), *nxt = tb_xrealloc(NULL, w * sizeof *nxt);
    memset(nxt, 0, w * sizeof *nxt);
    for (size_t i = na; i-- > 0;) {
      row[nb] = 0;
      for (size_t j = nb; j-- > 0;) {
        if (a[i].id == b[j].id) {
          row[j] = nxt[j + 1] + 1;
        } else {
          int down = nxt[j] >= row[j + 1];
          row[j] = down ? nxt[j] : row[j + 1];
          if (down) {
            size_t bit = i * w + j;
            dir[bit / 8] = (unsigned char)(dir[bit / 8] | (1u << (bit % 8)));
          }
        }
      }
      uint32_t *t = row;
      row = nxt;
      nxt = t;
    }
    free(row);
    free(nxt);
    op *ops = tb_xrealloc(NULL, (n + m + 1) * sizeof *ops);
    size_t nops_ = 0;
    for (size_t k = 0; k < p; k++) ops[nops_++] = (op){'=', k, k};
    size_t i = 0, j = 0;
    while (i < na && j < nb) {
      if (a[i].id == b[j].id) {
        ops[nops_++] = (op){'=', p + i, p + j};
        i++;
        j++;
      } else {
        size_t bit = i * w + j;
        if (dir[bit / 8] >> (bit % 8) & 1) {
          ops[nops_++] = (op){'-', p + i, p + j};
          i++;
        } else {
          ops[nops_++] = (op){'+', p + i, p + j};
          j++;
        }
      }
    }
    for (; i < na; i++) ops[nops_++] = (op){'-', p + i, p + j};
    for (; j < nb; j++) ops[nops_++] = (op){'+', p + i, p + j};
    for (size_t k = 0; k < s; k++) ops[nops_++] = (op){'=', n - s + k, m - s + k};
    free(dir);

    /* Change blocks: [k0, k1) ranges of non-keep ops. */
    size_t *blk = tb_xrealloc(NULL, (nops_ + 1) * 2 * sizeof *blk), nblk = 0;
    for (size_t k = 0; k < nops_;) {
      if (ops[k].kind == '=') {
        k++;
        continue;
      }
      size_t k0 = k;
      while (k < nops_ && ops[k].kind != '=') k++;
      blk[2 * nblk] = k0;
      blk[2 * nblk + 1] = k;
      nblk++;
    }
    if (nblk) status = 1;
    if (nblk && !unified) {
      for (size_t q = 0; q < nblk; q++) {
        size_t k0 = blk[2 * q], k1 = blk[2 * q + 1];
        size_t d0 = 0, d1 = 0, i0 = 0, i1 = 0, nd = 0, ni = 0;
        for (size_t k = k0; k < k1; k++) {
          if (ops[k].kind == '-') {
            if (!nd++) d0 = ops[k].i;
            d1 = ops[k].i;
          } else {
            if (!ni++) i0 = ops[k].j;
            i1 = ops[k].j;
          }
        }
        if (nd && ni) {
          put_range(d0 + 1, d1 + 1);
          tb_out_byte('c');
          put_range(i0 + 1, i1 + 1);
        } else if (nd) {
          put_range(d0 + 1, d1 + 1);
          tb_out_byte('d');
          tb_out_u64(ops[k0].j);
        } else {
          tb_out_u64(ops[k0].i);
          tb_out_byte('a');
          put_range(i0 + 1, i1 + 1);
        }
        tb_out_byte('\n');
        for (size_t k = k0; k < k1; k++)
          if (ops[k].kind == '-') put_line("< ", &A.v[ops[k].i]);
        if (nd && ni) tb_out_str("---\n");
        for (size_t k = k0; k < k1; k++)
          if (ops[k].kind == '+') put_line("> ", &B.v[ops[k].j]);
      }
    } else if (nblk) {
      tb_out_str("--- ");
      tb_out_str(name1);
      tb_out_str("\n+++ ");
      tb_out_str(name2);
      tb_out_byte('\n');
      for (size_t q = 0; q < nblk;) {
        size_t r = q;
        while (r + 1 < nblk && blk[2 * (r + 1)] - blk[2 * r + 1] <= 6) r++;
        size_t h0 = blk[2 * q] >= 3 ? blk[2 * q] - 3 : 0;
        size_t h1 = blk[2 * r + 1] + 3 < nops_ ? blk[2 * r + 1] + 3 : nops_;
        size_t c1 = 0, c2 = 0;
        for (size_t k = h0; k < h1; k++) {
          if (ops[k].kind != '+') c1++;
          if (ops[k].kind != '-') c2++;
        }
        tb_out_str("@@ -");
        tb_out_u64(ops[h0].i + (c1 ? 1 : 0));
        if (c1 != 1) {
          tb_out_byte(',');
          tb_out_u64(c1);
        }
        tb_out_str(" +");
        tb_out_u64(ops[h0].j + (c2 ? 1 : 0));
        if (c2 != 1) {
          tb_out_byte(',');
          tb_out_u64(c2);
        }
        tb_out_str(" @@\n");
        for (size_t k = h0; k < h1;) {
          if (ops[k].kind == '=') {
            put_line(" ", &A.v[ops[k].i]);
            k++;
            continue;
          }
          size_t e = k;
          while (e < h1 && ops[e].kind != '=') e++;
          for (size_t x = k; x < e; x++)
            if (ops[x].kind == '-') put_line("-", &A.v[ops[x].i]);
          for (size_t x = k; x < e; x++)
            if (ops[x].kind == '+') put_line("+", &B.v[ops[x].j]);
          k = e;
        }
        q = r + 1;
      }
    }
    free(blk);
    free(ops);
  }
done:
  free(A.v);
  free(B.v);
  tb_buf_free(&in[0]);
  tb_buf_free(&in[1]);
  return status;
}
