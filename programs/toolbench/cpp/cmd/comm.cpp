#include "commands.hpp"

#include <array>
#include <compare>
#include <string>

#include "lines.hpp"
#include "options.hpp"

namespace toolb {
int runComm(Args args) {
    Options options(args, "123");
    std::array shown{true, true, true};
    while (const char option = options.next()) shown[static_cast<std::size_t>(option - '1')] = false;
    const Args operands = options.operands();
    expectOperands(operands, 2, 2);
    const std::string first = readInput(operands[0]), second = readInput(operands[1]);

    const auto print = [&](std::size_t column, std::string_view line) {
        if (!shown[column]) return;
        for (std::size_t i = 0; i < column; i++)
            if (shown[i]) out.put('\t');
        out.print(withoutLf(line), '\n');
    };
    std::string_view rest1 = first, rest2 = second;
    auto a = takeLine(rest1), b = takeLine(rest2);
    while (a || b) {
        const auto order = !b ? std::strong_ordering::less : !a ? std::strong_ordering::greater : withoutLf(*a) <=> withoutLf(*b);
        if (order < 0) print(0, *a);
        else if (order > 0) print(1, *b);
        else print(2, *a);
        if (order <= 0) a = takeLine(rest1);
        if (order >= 0) b = takeLine(rest2);
    }
    return 0;
}

}  // namespace toolb
