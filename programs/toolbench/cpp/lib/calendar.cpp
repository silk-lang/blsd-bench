#include "calendar.hpp"

#include <array>

namespace toolb {
namespace {

using namespace std::string_view_literals;

constexpr std::array DayNames{"Sunday"sv, "Monday"sv, "Tuesday"sv, "Wednesday"sv, "Thursday"sv, "Friday"sv, "Saturday"sv};
constexpr std::array MonthNames{"January"sv, "February"sv, "March"sv,     "April"sv,   "May"sv,      "June"sv,
                                "July"sv,    "August"sv,   "September"sv, "October"sv, "November"sv, "December"sv};

// Eras have 400 years, and years start in March, so that a leap day is the last one.
constexpr int DaysPerEra = 146097;
constexpr int DaysBefore1970 = 719468;

}  // namespace

std::int64_t daysFrom(Date date) {
    const std::int64_t year = date.year - (date.month <= 2);
    const std::int64_t era = floorDiv(year, 400);
    const std::int64_t yearOfEra = year - era * 400;
    const std::int64_t month = date.month > 2 ? date.month - 3 : date.month + 9;
    const std::int64_t dayOfYear = (153 * month + 2) / 5 + date.day - 1;
    return era * DaysPerEra + yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear - DaysBefore1970;
}

Date dateFrom(std::int64_t days) {
    days += DaysBefore1970;
    const std::int64_t era = floorDiv(days, DaysPerEra);
    const std::int64_t day = days - era * DaysPerEra;
    const std::int64_t year = (day - day / 1460 + day / 36524 - day / 146096) / 365;
    const std::int64_t dayOfYear = day - (365 * year + year / 4 - year / 100);
    const std::int64_t month = (5 * dayOfYear + 2) / 153;
    Date date{0, static_cast<int>(month < 10 ? month + 3 : month - 9), static_cast<int>(dayOfYear - (153 * month + 2) / 5 + 1)};
    date.year = year + era * 400 + (date.month <= 2);
    return date;
}

bool isLeapYear(std::int64_t year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }

int daysInMonth(std::int64_t year, int month) {
    constexpr std::array Days{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && isLeapYear(year) ? 29 : Days[static_cast<std::size_t>(month - 1)];
}

int weekdayOf(std::int64_t days) { return static_cast<int>(floorMod(days + 4, 7)); }
std::string_view dayName(int weekday) { return DayNames[static_cast<std::size_t>(weekday)]; }
std::string_view monthName(int month) { return MonthNames[static_cast<std::size_t>(month - 1)]; }

}  // namespace toolb
