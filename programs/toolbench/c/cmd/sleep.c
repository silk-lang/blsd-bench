/* sleep SECONDS (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <string.h>
#include <time.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static size_t digit_run(const char *s) {
  size_t n = 0;
  while (s[n] >= '0' && s[n] <= '9') n++;
  return n;
}

int toolb_cmd_sleep(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *s = argv[o.index];
  size_t w = digit_run(s), f = 0;
  int ok = w >= 1 && w <= 18;
  if (ok && s[w] == '.') {
    f = digit_run(s + w + 1);
    ok = f >= 1 && f <= 9 && s[w + 1 + f] == 0;
  } else if (ok) {
    ok = s[w] == 0;
  }
  if (!ok) return tb_usage("invalid number: ", s);
  struct timespec ts;
  ts.tv_sec = 0;
  for (size_t k = 0; k < w; k++) ts.tv_sec = ts.tv_sec * 10 + (s[k] - '0');
  long ns = 0;
  for (size_t k = 0; k < 9; k++) ns = ns * 10 + (k < f ? s[w + 1 + k] - '0' : 0);
  ts.tv_nsec = ns;
  tb_out_flush();
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
  }
  return 0;
}
