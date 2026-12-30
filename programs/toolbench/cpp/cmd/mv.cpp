#include "commands.hpp"

#include <stdio.h>
#include <unistd.h>

#include <cerrno>
#include <string>
#include <vector>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// Moves something to another file system.
bool moveByCopy(const std::string& from, const std::string& to) {
    if (!copyPath(from, to, true, true)) return false;
    const auto status = findStatus(from);
    if (status && S_ISDIR(status->st_mode)) return removeTree(from, false);
    if (::unlink(from.c_str()) != 0) throw FileError(from, errno);
    return true;
}

}  // namespace

int runMv(Args args) {
    const Args operands = operandsOnly(args);
    const std::vector<std::string> destinations = destinationsFor(operands);
    bool isWell = true;
    for (std::size_t i = 0; i < destinations.size(); i++) {
        const std::string& from = operands[i];
        isWell &= reported([&] {
            if (::rename(from.c_str(), destinations[i].c_str()) == 0) return;
            if (errno != EXDEV) throw FileError(from, errno);
            isWell &= moveByCopy(from, destinations[i]);
        });
    }
    return isWell ? 0 : 2;
}

}  // namespace toolb
