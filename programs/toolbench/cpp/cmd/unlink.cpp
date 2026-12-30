#include "commands.hpp"

#include <unistd.h>

#include <cerrno>

#include "diag.hpp"
#include "options.hpp"

namespace toolb {
int runUnlink(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 1, 1);
    if (::unlink(operands[0].c_str()) != 0) throw FileError(operands[0], errno);
    return 0;
}

}  // namespace toolb
