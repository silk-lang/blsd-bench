#include "commands.hpp"

#include <cstdint>

#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runReadlink(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 1, SIZE_MAX);
    int status = 0;
    for (const std::string& path : operands) {
        if (const auto target = readLink(path)) out.print(*target, '\n');
        else status = 1;
    }
    return status;
}

}  // namespace toolb
