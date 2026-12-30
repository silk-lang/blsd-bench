#include "commands.hpp"

#include <string>
#include <vector>

#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
/// Keeps the last lines in a ring, which grows with the input and not with the option.
int runTail(Args args) {
    Options options(args, "n:");
    std::size_t count = 10;
    while (options.next()) count = static_cast<std::size_t>(countArgument(options.value()));
    LineReader in(inputOperand(options.operands()));
    if (count == 0) return 0;

    std::vector<std::string> ring;
    std::size_t oldest = 0;
    while (const auto line = in.next()) {
        if (ring.size() < count) {
            ring.emplace_back(*line);
        } else {
            ring[oldest] = *line;
            oldest = (oldest + 1) % count;
        }
    }
    for (std::size_t i = 0; i < ring.size(); i++) out.write(ring[(oldest + i) % ring.size()]);
    return 0;
}

}  // namespace toolb
