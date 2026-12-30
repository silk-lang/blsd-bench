#include "commands.hpp"

#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
int runHead(Args args) {
    Options options(args, "n:");
    std::int64_t count = 10;
    while (options.next()) count = countArgument(options.value());
    LineReader in(inputOperand(options.operands()));
    for (; count > 0; count--) {
        const auto line = in.next();
        if (!line) break;
        out.write(*line);
    }
    return 0;
}

}  // namespace toolb
