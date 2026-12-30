#include "commands.hpp"

#include <ctime>
#include <optional>
#include <string>

#include "calendar.hpp"
#include "diag.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

constexpr std::int64_t Earliest = -62135596800, Latest = 253402300799;  // The years 1 to 9999.
constexpr std::int64_t SecondsPerDay = 86400;

struct Moment {
    explicit Moment(std::int64_t t) : time(t), days(floorDiv(t, SecondsPerDay)), date(dateFrom(days)), weekday(weekdayOf(days)) {
        const auto seconds = static_cast<int>(floorMod(t, SecondsPerDay));
        hour = seconds / 3600;
        minute = seconds / 60 % 60;
        second = seconds % 60;
    }
    std::int64_t time, days;
    Date date;
    int weekday, hour, minute, second;
};

std::string digits(std::int64_t v, std::size_t width) { return toBase(static_cast<std::uint64_t>(v), 10, width); }

/// What stands for a letter. Nothing if it is none that has a meaning.
std::optional<std::string> fieldText(char field, const Moment& m) {
    const auto [year, month, day] = m.date;
    switch (field) {
    case 'Y': return digits(year, 4);
    case 'y': return digits(year % 100, 2);
    case 'm': return digits(month, 2);
    case 'd': return digits(day, 2);
    case 'e': return (day < 10 ? " " : "") + digits(day, 0);
    case 'j': return digits(m.days - daysFrom({year, 1, 1}) + 1, 3);
    case 'H': return digits(m.hour, 2);
    case 'M': return digits(m.minute, 2);
    case 'S': return digits(m.second, 2);
    case 'a': return std::string(dayName(m.weekday).substr(0, 3));
    case 'A': return std::string(dayName(m.weekday));
    case 'b': return std::string(monthName(month).substr(0, 3));
    case 'B': return std::string(monthName(month));
    case 'u': return digits(m.weekday == 0 ? 7 : m.weekday, 0);
    case 'w': return digits(m.weekday, 0);
    case 's': return std::to_string(m.time);
    case 'Z': return "UTC";
    case 'n': return "\n";
    case 't': return "\t";
    case '%': return "%";
    case 'F': return digits(year, 4) + '-' + digits(month, 2) + '-' + digits(day, 2);
    case 'T': return digits(m.hour, 2) + ':' + digits(m.minute, 2) + ':' + digits(m.second, 2);
    case 'D': return digits(month, 2) + '/' + digits(day, 2) + '/' + digits(year % 100, 2);
    default: return std::nullopt;
    }
}

}  // namespace

/// Always in UTC.
int runDate(Args args) {
    Options options(args, "ud:");
    std::optional<std::string> given;
    while (const char option = options.next())
        if (option == 'd') given = options.value();
    const Args operands = options.operands();
    expectOperands(operands, 0, 1);
    std::string format = "%a %b %e %H:%M:%S UTC %Y";
    if (!operands.empty()) {
        if (!operands[0].starts_with('+')) usage("invalid argument: ", operands[0]);
        format = operands[0].substr(1);
    }
    std::int64_t time = std::time(nullptr);
    if (given) {
        const auto v = given->starts_with('@') ? parseInteger(given->substr(1)) : std::nullopt;
        if (!v || *v < Earliest || *v > Latest) usage("invalid argument: ", *given);
        time = *v;
    }
    const Moment moment(time);
    for (std::size_t i = 0; i < format.size(); i++) {
        if (format[i] != '%' || i + 1 == format.size()) {
            out.put(format[i]);
            continue;
        }
        const char field = format[++i];
        if (const auto text = fieldText(field, moment)) out.write(*text);
        else out.print('%', field);
    }
    out.put('\n');
    return 0;
}

}  // namespace toolb
