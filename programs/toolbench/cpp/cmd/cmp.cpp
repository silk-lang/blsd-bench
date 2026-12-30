#include "commands.hpp"

#include <algorithm>
#include <string>

#include "diag.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runCmp(Args args) {
    Options options(args, "s");
    bool isSilent = false;
    while (options.next()) isSilent = true;
    const Args operands = options.operands();
    expectOperands(operands, 1, 2);
    const std::string firstName = operands[0], secondName = inputOperand(operands.subspan(1));
    const std::string first = readInput(firstName), second = readInput(secondName);
    if (first == second) return 0;
    if (isSilent) return 1;

    const std::size_t common = static_cast<std::size_t>(std::ranges::mismatch(first, second).in1 - first.begin());
    const auto line = 1 + std::count(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(common), '\n');
    if (common < std::min(first.size(), second.size())) {
        out.print(firstName, ' ', secondName, " differ: char ", common + 1, ", line ", line, '\n');
    } else {
        const std::string& shorter = first.size() < second.size() ? firstName : secondName;
        diag("EOF on " + shorter + " after byte " + std::to_string(common) + ", line " + std::to_string(line));
    }
    return 1;
}

}  // namespace toolb
