#include "commands.hpp"

#include <algorithm>
#include <optional>
#include <string>

#include "diag.hpp"
#include "files.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
int runSplit(Args args) {
    Options options(args, "l:b:a:");
    std::optional<std::string> linesText, bytesText, widthText;
    while (const char option = options.next()) {
        if (option == 'l') linesText = options.value();
        if (option == 'b') bytesText = options.value();
        if (option == 'a') widthText = options.value();
    }
    if (linesText && bytesText) usage("conflicting options");
    const auto width = static_cast<std::size_t>(widthText ? positiveArgument(*widthText) : 2);
    const auto& sizeText = bytesText ? bytesText : linesText;
    const auto size = static_cast<std::size_t>(sizeText ? positiveArgument(*sizeText) : 1000);
    const Args operands = options.operands();
    expectOperands(operands, 0, 2);
    const std::string prefix = operands.size() > 1 ? operands[1] : "x";
    const std::string data = readInput(operands.empty() ? "-" : operands[0]);

    std::string suffix(width, 'a');
    bool isExhausted = false;
    for (std::string_view rest = data; !rest.empty();) {
        std::string_view after = rest;
        if (bytesText) after.remove_prefix(std::min(size, after.size()));
        else
            for (std::size_t i = 0; i < size && takeLine(after); i++) {}
        if (isExhausted) {
            diag("output file suffixes exhausted");
            return 2;
        }
        writeFile(prefix + suffix, rest.substr(0, rest.size() - after.size()));
        rest = after;
        // Counts up, with `z` as the last digit.
        const std::size_t digit = suffix.find_last_not_of('z');
        isExhausted = digit == suffix.npos;
        if (isExhausted) continue;
        suffix[digit]++;
        std::fill(suffix.begin() + static_cast<std::ptrdiff_t>(digit) + 1, suffix.end(), 'a');
    }
    return 0;
}

}  // namespace toolb
