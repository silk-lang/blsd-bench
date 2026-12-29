/* shuf [-n COUNT] [-s SEED] [-i LO-HI | FILE] (spec/full.md section 6) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

typedef struct {
  const char *p;
  size_t n;
  uint64_t v; /* -i items */
} item;

int toolb_cmd_shuf(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *narg = NULL, *sarg = NULL, *iarg = NULL;
  int c;
  while ((c = tb_opts_next(&o, "n:s:i:")) != -1) {
    if (c == '?') return 2;
    if (c == 'n') narg = o.arg;
    if (c == 's') sarg = o.arg;
    if (c == 'i') iarg = o.arg;
  }
  int64_t count = -1, seed;
  if (narg && tb_parse_count(narg, &count) != 0) return tb_usage("invalid number: ", narg);
  uint64_t s;
  if (sarg) {
    if (tb_parse_count(sarg, &seed) != 0) return tb_usage("invalid number: ", sarg);
    s = (uint64_t)seed;
  } else {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    s = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
  }
  int nops = argc - o.index;
  item *items = NULL;
  size_t n = 0;
  tb_buf in = {0};
  if (iarg) {
    const char *dash = strchr(iarg, '-');
    int64_t lo = 0, hi = -1;
    int ok = 0;
    if (dash) {
      size_t ln = (size_t)(dash - iarg);
      char lb[20];
      if (ln <= 18) {
        memcpy(lb, iarg, ln);
        lb[ln] = 0;
        ok = tb_parse_count(lb, &lo) == 0 && tb_parse_count(dash + 1, &hi) == 0 && lo <= hi;
      }
    }
    if (!ok) return tb_usage("invalid argument: ", iarg);
    if (nops > 0) return tb_usage("extra operand: ", argv[o.index]);
    n = (size_t)(hi - lo + 1);
    items = tb_xrealloc(NULL, n * sizeof *items);
    for (size_t k = 0; k < n; k++) {
      items[k].p = NULL;
      items[k].v = (uint64_t)lo + k;
    }
  } else {
    if (nops > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
    if (tb_read_operand(nops ? argv[o.index] : "-", &in) != 0) return 2;
    size_t pos = 0, cap = 0, len;
    const char *p;
    while (tb_split_next(in.data, in.len, &pos, &p, &len)) {
      if (n == cap) {
        cap = cap ? cap * 2 : 64;
        items = tb_xrealloc(items, cap * sizeof *items);
      }
      items[n].p = p;
      items[n].n = tb_line_content(p, len);
      n++;
    }
  }
  for (size_t i = n; i > 1; i--) {
    s += UINT64_C(0x9E3779B97F4A7C15);
    uint64_t z = (s ^ (s >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    z ^= z >> 31;
    size_t j = (size_t)(z % i);
    item t = items[i - 1];
    items[i - 1] = items[j];
    items[j] = t;
  }
  size_t shown = count >= 0 && (uint64_t)count < n ? (size_t)count : n;
  for (size_t k = 0; k < shown; k++) {
    if (items[k].p) tb_out_write(items[k].p, items[k].n);
    else tb_out_u64(items[k].v);
    tb_out_byte('\n');
  }
  free(items);
  tb_buf_free(&in);
  return 0;
}
