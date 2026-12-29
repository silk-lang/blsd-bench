/* tsort [FILE] (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

typedef struct {
  const char *p;
  size_t n;
  size_t hash_next; /* chain in the hash table, SIZE_MAX at the end */
} node;

static int is_space(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

static size_t hash(const char *p, size_t n) {
  size_t h = 1469598103u;
  for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)p[i]) * 16777619u;
  return h;
}

/* Min-heap of node indices. */
static size_t *heap, hn;

static void heap_push(size_t v) {
  size_t i = hn++;
  while (i > 0 && heap[(i - 1) / 2] > v) {
    heap[i] = heap[(i - 1) / 2];
    i = (i - 1) / 2;
  }
  heap[i] = v;
}

static size_t heap_pop(void) {
  size_t top = heap[0], v = heap[--hn], i = 0;
  for (;;) {
    size_t l = 2 * i + 1, m = i;
    if (l < hn && heap[l] < v) m = l;
    if (l + 1 < hn && heap[l + 1] < (m == i ? v : heap[m])) m = l + 1;
    if (m == i) break;
    heap[i] = heap[m];
    i = m;
  }
  if (hn) heap[i] = v;
  return top;
}

static int cmp_size(const void *a, const void *b) {
  size_t x = *(const size_t *)a, y = *(const size_t *)b;
  return x < y ? -1 : x > y;
}

int toolb_cmd_tsort(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int nops = argc - o.index;
  if (nops > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = nops ? argv[o.index] : "-";
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  /* Tokens as node indices. */
  size_t *toks = NULL, ntok = 0, tcap = 0;
  node *nodes = NULL;
  size_t nn = 0, ncap = 0, buckets = 1024;
  size_t *table = malloc(buckets * sizeof *table);
  if (!table) return 2;
  for (size_t b = 0; b < buckets; b++) table[b] = SIZE_MAX;
  size_t i = 0;
  while (i < in.len) {
    while (i < in.len && is_space((unsigned char)in.data[i])) i++;
    size_t s = i;
    while (i < in.len && !is_space((unsigned char)in.data[i])) i++;
    if (i == s) break;
    const char *p = in.data + s;
    size_t n = i - s, h = hash(p, n), k = table[h % buckets];
    while (k != SIZE_MAX && !(nodes[k].n == n && memcmp(nodes[k].p, p, n) == 0)) k = nodes[k].hash_next;
    if (k == SIZE_MAX) {
      if (nn == ncap) {
        ncap = ncap ? ncap * 2 : 64;
        nodes = tb_xrealloc(nodes, ncap * sizeof *nodes);
      }
      k = nn++;
      nodes[k].p = p;
      nodes[k].n = n;
      nodes[k].hash_next = table[h % buckets];
      table[h % buckets] = k;
      if (nn > buckets * 2) {
        size_t nb = buckets * 4;
        size_t *nt = tb_xrealloc(NULL, nb * sizeof *nt);
        for (size_t b = 0; b < nb; b++) nt[b] = SIZE_MAX;
        for (size_t q = 0; q < nn; q++) {
          size_t hb = hash(nodes[q].p, nodes[q].n) % nb;
          nodes[q].hash_next = nt[hb];
          nt[hb] = q;
        }
        free(table);
        table = nt;
        buckets = nb;
      }
    }
    if (ntok == tcap) {
      tcap = tcap ? tcap * 2 : 128;
      toks = tb_xrealloc(toks, tcap * sizeof *toks);
    }
    toks[ntok++] = k;
  }
  free(table);
  int status = 0;
  if (ntok % 2) {
    tb_file_error(op, "invalid input");
    status = 2;
  } else {
    /* Successor sets: the edge list sorted and deduplicated. */
    size_t ne = 0;
    size_t *edges = tb_xrealloc(NULL, (ntok / 2 + 1) * 2 * sizeof *edges);
    for (size_t k = 0; k < ntok; k += 2)
      if (toks[k] != toks[k + 1]) {
        edges[2 * ne] = toks[k];
        edges[2 * ne + 1] = toks[k + 1];
        ne++;
      }
    qsort(edges, ne, 2 * sizeof *edges, cmp_size); /* by source only */
    size_t *start = tb_xrealloc(NULL, (nn + 1) * sizeof *start);
    size_t *succ = tb_xrealloc(NULL, (ne + 1) * sizeof *succ), ns = 0;
    size_t *indeg = calloc(nn + 1, sizeof *indeg);
    unsigned char *printed = calloc(nn + 1, 1);
    unsigned char *mark = calloc(nn + 1, 1);
    if (!indeg || !printed || !mark) return 2;
    size_t e = 0;
    for (size_t v = 0; v < nn; v++) {
      start[v] = ns;
      size_t first = ns;
      for (; e < ne && edges[2 * e] == v; e++) {
        size_t b = edges[2 * e + 1];
        if (!mark[b]) {
          mark[b] = 1;
          succ[ns++] = b;
          indeg[b]++;
        }
      }
      for (size_t q = first; q < ns; q++) mark[succ[q]] = 0;
    }
    start[nn] = ns;
    heap = tb_xrealloc(NULL, (nn + ns + 1) * sizeof *heap);
    hn = 0;
    for (size_t v = 0; v < nn; v++)
      if (indeg[v] == 0) heap_push(v);
    size_t scan = 0, done = 0;
    while (done < nn) {
      size_t v;
      if (hn) {
        v = heap_pop();
        if (printed[v]) continue;
      } else {
        while (printed[scan]) scan++;
        v = scan;
        tb_file_error(op, "input contains a loop");
        status = 1;
      }
      printed[v] = 1;
      done++;
      tb_out_write(nodes[v].p, nodes[v].n);
      tb_out_byte('\n');
      for (size_t q = start[v]; q < start[v + 1]; q++) {
        size_t b = succ[q];
        indeg[b]--;
        if (indeg[b] == 0 && !printed[b]) heap_push(b);
      }
    }
    free(heap);
    free(edges);
    free(start);
    free(succ);
    free(indeg);
    free(printed);
    free(mark);
  }
  free(toks);
  free(nodes);
  tb_buf_free(&in);
  return status;
}
