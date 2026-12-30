#include "commands.hpp"

#include <cerrno>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runPwd(Args args) {
    expectOperands(operandsOnly(args), 0, 0);
    const auto directory = currentDirectory();
    if (!directory) throw FileError(".", errno);
    out.print(*directory, '\n');
    return 0;
}

}  // namespace toolb
