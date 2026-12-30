#include "commands.hpp"

#include <ranges>

#include "lines.hpp"
#include "options.hpp"

namespace toolb {
int runRev(Args args) {
    LineReader in(inputOperand(operandsOnly(args)));
    while (const auto line = in.next()) {
        const std::string_view text = withoutLf(*line);
        for (char c : text | std::views::reverse) out.put(c);
        out.write(line->substr(text.size()));
    }
    return 0;
}

}  // namespace toolb
