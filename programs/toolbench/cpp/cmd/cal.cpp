#include "commands.hpp"

#include <algorithm>
#include <ctime>
#include <string>

#include "calendar.hpp"
#include "diag.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

int numberUpTo(const std::string& text, std::int64_t most) {
    const auto v = parseCount(text);
    if (!v || *v < 1 || *v > most) usage("invalid argument: ", text);
    return static_cast<int>(*v);
}

}  // namespace

int runCal(Args args) {
    const Args operands = operandsOnly(args);
    if (operands.size() == 1) usage("missing operand");
    expectOperands(operands, 0, 2);
    Date first;
    if (operands.empty()) {
        first = dateFrom(floorDiv(std::time(nullptr), 86400));
        first.day = 1;
    } else {
        first.month = numberUpTo(operands[0], 12);
        first.year = numberUpTo(operands[1], 9999);
        first.day = 1;
    }

    constexpr std::size_t Width = 20;
    const std::string title = std::string(monthName(first.month)) + ' ' + std::to_string(first.year);
    out.repeat(' ', (Width - std::min(title.size(), Width)) / 2);
    out.print(title, "\nSu Mo Tu We Th Fr Sa\n");
    int column = weekdayOf(daysFrom(first));
    if (column > 0) out.repeat(' ', static_cast<std::uint64_t>(3 * column - 1));
    const int days = daysInMonth(first.year, first.month);
    for (int day = 1; day <= days; day++) {
        if (column > 0) out.put(' ');
        out.padded(static_cast<std::uint64_t>(day), 2);
        column = (column + 1) % 7;
        if (column == 0 || day == days) out.put('\n');
    }
    return 0;
}

}  // namespace toolb
