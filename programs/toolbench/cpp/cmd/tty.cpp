#include "commands.hpp"

#include <unistd.h>

#include <string_view>

#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runTty(Args args) {
    Options options(args, "s");
    bool isSilent = false;
    while (options.next()) isSilent = true;
    expectOperands(options.operands(), 0, 0);
    const bool isTerminal = ::isatty(0);
    if (!isSilent) {
        const char* name = isTerminal ? ::ttyname(0) : "not a tty";
        out.print(std::string_view(name ? name : ""), '\n');
    }
    return isTerminal ? 0 : 1;
}

}  // namespace toolb
