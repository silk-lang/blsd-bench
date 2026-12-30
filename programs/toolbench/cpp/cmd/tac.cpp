#include "commands.hpp"

#include <ranges>
#include <string>

#include "lines.hpp"
#include "options.hpp"

namespace toolb {
int runTac(Args args) {
    const std::string data = readInput(inputOperand(operandsOnly(args)));
    for (std::string_view line : splitLines(data) | std::views::reverse) out.write(line);
    return 0;
}

}  // namespace toolb
