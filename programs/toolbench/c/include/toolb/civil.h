#ifndef TOOLB_CIVIL_H
#define TOOLB_CIVIL_H
#include <stdint.h>

/* Proleptic Gregorian calendar, days counted from 1970-01-01 (day 0). */
int64_t tb_days_from_civil(int64_t y, int m, int d);
void tb_civil_from_days(int64_t days, int64_t *y, int *m, int *d);
int tb_is_leap(int64_t y);
int tb_days_in_month(int64_t y, int m);
/* 0 = Sunday .. 6 = Saturday. */
int tb_weekday(int64_t days);
/* English names: wd 0..6 from Sunday, m 1..12. */
const char *tb_day_name(int wd);
const char *tb_month_name(int m);
/* floor(a / b) and the matching non-negative remainder, b > 0. */
int64_t tb_floor_div(int64_t a, int64_t b);
int64_t tb_floor_mod(int64_t a, int64_t b);

#endif
