// The Gregorian calendar, also before it was in use.
#pragma once

#include <cstdint>
#include <string_view>

namespace toolb {

struct Date {
    std::int64_t year;
    int month, day;  // From 1.
};

/// Days since 1970-01-01.
std::int64_t daysFrom(Date date);
Date dateFrom(std::int64_t days);
bool isLeapYear(std::int64_t year);
int daysInMonth(std::int64_t year, int month);
/// From 0 for Sunday.
int weekdayOf(std::int64_t days);
std::string_view dayName(int weekday);
std::string_view monthName(int month);

/// These round down.
constexpr std::int64_t floorDiv(std::int64_t a, std::int64_t b) { return a / b - (a % b != 0 && a < 0); }
constexpr std::int64_t floorMod(std::int64_t a, std::int64_t b) { return a - floorDiv(a, b) * b; }

}  // namespace toolb
