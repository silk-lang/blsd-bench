#include "toolb/civil.h"

static const char *const DAYS[7] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                    "Thursday", "Friday", "Saturday"};
static const char *const MONTHS[12] = {"January", "February", "March", "April",
                                       "May", "June", "July", "August",
                                       "September", "October", "November", "December"};

int64_t tb_floor_div(int64_t a, int64_t b) {
  int64_t q = a / b;
  if ((a % b) != 0 && (a < 0)) q--;
  return q;
}

int64_t tb_floor_mod(int64_t a, int64_t b) { return a - tb_floor_div(a, b) * b; }

int64_t tb_days_from_civil(int64_t y, int m, int d) {
  if (m <= 2) y--;
  int64_t era = tb_floor_div(y, 400);
  int64_t yoe = y - era * 400;
  int64_t mp = m > 2 ? m - 3 : m + 9;
  int64_t doy = (153 * mp + 2) / 5 + d - 1;
  int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

void tb_civil_from_days(int64_t days, int64_t *y, int *m, int *d) {
  int64_t z = days + 719468;
  int64_t era = tb_floor_div(z, 146097);
  int64_t doe = z - era * 146097;
  int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  int64_t mp = (5 * doy + 2) / 153;
  *d = (int)(doy - (153 * mp + 2) / 5 + 1);
  *m = (int)(mp < 10 ? mp + 3 : mp - 9);
  *y = yoe + era * 400 + (*m <= 2 ? 1 : 0);
}

int tb_is_leap(int64_t y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }

int tb_days_in_month(int64_t y, int m) {
  static const unsigned char len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return m == 2 && tb_is_leap(y) ? 29 : len[m - 1];
}

int tb_weekday(int64_t days) { return (int)tb_floor_mod(days + 4, 7); }

const char *tb_day_name(int wd) { return DAYS[wd]; }

const char *tb_month_name(int m) { return MONTHS[m - 1]; }
