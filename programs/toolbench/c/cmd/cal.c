/* cal [MONTH YEAR] (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "toolb/civil.h"
#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int bounded(const char *s, int64_t hi, int64_t *out) {
  return tb_parse_count(s, out) == 0 && *out >= 1 && *out <= hi ? 0 : -1;
}

int toolb_cmd_cal(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n == 1) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  int64_t month, year;
  if (n) {
    if (bounded(argv[o.index], 12, &month) != 0) return tb_usage("invalid argument: ", argv[o.index]);
    if (bounded(argv[o.index + 1], 9999, &year) != 0)
      return tb_usage("invalid argument: ", argv[o.index + 1]);
  } else {
    int m, d;
    tb_civil_from_days(tb_floor_div((int64_t)time(NULL), 86400), &year, &m, &d);
    month = m;
  }
  const char *mname = tb_month_name((int)month);
  char ybuf[24];
  size_t yl = tb_format_u64((uint64_t)year, ybuf);
  size_t tlen = strlen(mname) + 1 + yl;
  tb_out_repeat(' ', tlen < 20 ? (20 - tlen) / 2 : 0);
  tb_out_str(mname);
  tb_out_byte(' ');
  tb_out_write(ybuf, yl);
  tb_out_str("\nSu Mo Tu We Th Fr Sa\n");
  int start = tb_weekday(tb_days_from_civil(year, (int)month, 1));
  int ndays = tb_days_in_month(year, (int)month);
  int col = 0;
  for (int k = 0; k < start; k++, col++) {
    /* Blank cells before the 1st; trailing spaces are never printed since
     * a day always follows on the same line. */
    tb_out_str(col ? "   " : "  ");
  }
  for (int day = 1; day <= ndays; day++) {
    if (col) tb_out_byte(' ');
    if (day < 10) tb_out_byte(' ');
    tb_out_u64((uint64_t)day);
    if (++col == 7 || day == ndays) {
      tb_out_byte('\n');
      col = 0;
    }
  }
  return 0;
}
