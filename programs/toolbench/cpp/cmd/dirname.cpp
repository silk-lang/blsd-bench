#include "commands.hpp"

#include <string_view>

#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runDirname(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 1, 1);
    // Removes slashes at the end, then the last name, then the slashes before it.
    const std::string_view path = operands[0];
    std::string_view rest = path.substr(0, path.find_last_not_of('/') + 1);
    std::string_view result = path.empty() ? "." : "/";
    if (!rest.empty()) {
        rest = rest.substr(0, rest.rfind('/') + 1);
        if (rest.empty()) result = ".";
        else if (const std::size_t end = rest.find_last_not_of('/'); end != rest.npos) result = rest.substr(0, end + 1);
    }
    out.print(result, '\n');
    return 0;
}

}  // namespace toolb
