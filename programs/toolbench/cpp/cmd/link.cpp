#include "commands.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>

#include "diag.hpp"
#include "options.hpp"

namespace toolb {
int runLink(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 2, 2);
    if (::linkat(AT_FDCWD, operands[0].c_str(), AT_FDCWD, operands[1].c_str(), 0) == 0) return 0;
    const int code = errno;
    throw FileError(operands[code == EEXIST ? 1 : 0], code);
}

}  // namespace toolb
