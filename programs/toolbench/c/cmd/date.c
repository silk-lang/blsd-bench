/* date [-u] [-d @EPOCH] [+FORMAT] (spec/standard.md): always UTC. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "toolb/civil.h"
#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

#define MIN_EPOCH (-62135596800LL)
#define MAX_EPOCH 253402300799LL

static void putf(const char *fmt, long long v) {
  char tmp[32];
  int k = snprintf(tmp, sizeof tmp, fmt, v);
  tb_out_write(tmp, (size_t)k);
}

int toolb_cmd_date(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *darg = NULL;
  int c;
  while ((c = tb_opts_next(&o, "ud:")) != -1) {
    if (c == '?') return 2;
    if (c == 'd') darg = o.arg;
  }
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  if (n && argv[o.index][0] != '+') return tb_usage("invalid argument: ", argv[o.index]);
  const char *fmt = n ? argv[o.index] + 1 : "%a %b %e %H:%M:%S UTC %Y";
  int64_t t;
  if (darg) {
    if (darg[0] != '@' || tb_parse_int(darg + 1, &t) != 0 || t < MIN_EPOCH || t > MAX_EPOCH)
      return tb_usage("invalid argument: ", darg);
  } else {
    t = (int64_t)time(NULL);
  }
  int64_t days = tb_floor_div(t, 86400), secs = tb_floor_mod(t, 86400);
  int64_t y;
  int m, d;
  tb_civil_from_days(days, &y, &m, &d);
  int wd = tb_weekday(days);
  int64_t yday = days - tb_days_from_civil(y, 1, 1) + 1;
  long long hh = secs / 3600, mm = secs / 60 % 60, ss = secs % 60;
  for (const char *f = fmt; *f; f++) {
    if (*f != '%' || f[1] == 0) {
      tb_out_byte((unsigned char)*f);
      continue;
    }
    char k = *++f;
    switch (k) {
    case 'Y': putf("%04lld", (long long)y); break;
    case 'y': putf("%02lld", (long long)(y % 100)); break;
    case 'm': putf("%02lld", m); break;
    case 'd': putf("%02lld", d); break;
    case 'H': putf("%02lld", hh); break;
    case 'M': putf("%02lld", mm); break;
    case 'S': putf("%02lld", ss); break;
    case 'e': putf("%2lld", d); break;
    case 'j': putf("%03lld", (long long)yday); break;
    case 'a': tb_out_write(tb_day_name(wd), 3); break;
    case 'A': tb_out_str(tb_day_name(wd)); break;
    case 'b': tb_out_write(tb_month_name(m), 3); break;
    case 'B': tb_out_str(tb_month_name(m)); break;
    case 'u': putf("%lld", wd ? wd : 7); break;
    case 'w': putf("%lld", wd); break;
    case 's': tb_out_i64(t); break;
    case 'Z': tb_out_str("UTC"); break;
    case 'n': tb_out_byte('\n'); break;
    case 't': tb_out_byte('\t'); break;
    case '%': tb_out_byte('%'); break;
    case 'F':
      putf("%04lld", (long long)y);
      putf("-%02lld", m);
      putf("-%02lld", d);
      break;
    case 'T':
      putf("%02lld", hh);
      putf(":%02lld", mm);
      putf(":%02lld", ss);
      break;
    case 'D':
      putf("%02lld", m);
      putf("/%02lld", d);
      putf("/%02lld", (long long)(y % 100));
      break;
    default:
      tb_out_byte('%');
      tb_out_byte((unsigned char)k);
    }
  }
  tb_out_byte('\n');
  return 0;
}
