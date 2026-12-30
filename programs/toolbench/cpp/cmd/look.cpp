#include "commands.hpp"

#include <algorithm>
#include <string>

#include "lines.hpp"
#include "options.hpp"

namespace toolb {
namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

}  // namespace

int runLook(Args args) {
    Options options(args, "f");
    bool ignoresCase = false;
    while (options.next()) ignoresCase = true;
    const Args operands = options.operands();
    expectOperands(operands, 2, 2);
    const std::string_view start = operands[0];
    const std::string data = readInput(operands[1]);
    bool isFound = false;
    for (std::string_view line : splitLines(data)) {
        const std::string_view text = withoutLf(line);
        const auto isSame = [&](char a, char b) { return a == b || (ignoresCase && lower(a) == lower(b)); };
        if (!std::ranges::equal(text.substr(0, start.size()), start, isSame)) continue;
        out.print(text, '\n');
        isFound = true;
    }
    return isFound ? 0 : 1;
}

}  // namespace toolb
