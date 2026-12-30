#include "commands.hpp"

#include <cstdint>
#include <string>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
int runColrm(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 0, 2);
    const auto column = [&](std::size_t i, std::int64_t least) {
        const std::int64_t v = countArgument(operands[i]);
        if (v < least) usage("invalid argument: ", operands[i]);
        return v;
    };
    const std::int64_t first = operands.empty() ? INT64_MAX : column(0, 1);
    const std::int64_t last = operands.size() < 2 ? INT64_MAX : column(1, first);
    const std::string data = readInput("-");
    for (std::string_view line : splitLines(data)) {
        const std::string_view text = withoutLf(line);
        out.write(text.substr(0, static_cast<std::size_t>(first - 1)));
        if (static_cast<std::size_t>(last) < text.size()) out.write(text.substr(static_cast<std::size_t>(last)));
        out.write(line.substr(text.size()));
    }
    return 0;
}

}  // namespace toolb
