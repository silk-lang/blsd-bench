#include "commands.hpp"

#include <algorithm>
#include <optional>
#include <string>

#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
int runStrings(Args args) {
    Options options(args, "n:");
    std::optional<std::string> leastText;
    while (options.next()) leastText = options.value();
    const auto least = static_cast<std::size_t>(leastText ? positiveArgument(*leastText) : 4);
    const std::string data = readInput(inputOperand(options.operands()));

    const auto isText = [](char c) { return isPrintable(c) || c == '\t'; };
    for (auto at = data.begin(); at != data.end();) {
        const auto end = std::find_if_not(at, data.end(), isText);
        if (static_cast<std::size_t>(end - at) >= least) out.print(std::string_view(at, end), '\n');
        at = std::find_if(end, data.end(), isText);
    }
    return 0;
}

}  // namespace toolb
