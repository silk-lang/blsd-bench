#include "commands.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <string>
#include <vector>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"

namespace toolb {
int runLn(Args args) {
    Options options(args, "sf");
    bool isSymbolic = false, isForced = false;
    while (const char option = options.next()) {
        if (option == 's') isSymbolic = true;
        if (option == 'f') isForced = true;
    }
    const Args operands = options.operands();
    expectOperands(operands, 1, SIZE_MAX);
    const std::vector<std::string> names = operands.size() == 1 ? std::vector{lastPart(operands[0])} : destinationsFor(operands);
    int result = 0;
    for (std::size_t i = 0; i < names.size(); i++) {
        const std::string &target = operands[i], &name = names[i];
        const bool isWell = reported([&] {
            if (const auto old = isForced ? findStatus(name) : std::nullopt) {
                if (S_ISDIR(old->st_mode)) throw FileError(name, EISDIR);
                if (::unlink(name.c_str()) != 0) throw FileError(name, errno);
            }
            if ((isSymbolic ? ::symlink(target.c_str(), name.c_str()) : ::linkat(AT_FDCWD, target.c_str(), AT_FDCWD, name.c_str(), 0)) == 0) return;
            const int code = errno;
            throw FileError(isSymbolic || code == EEXIST ? name : target, code);
        });
        if (!isWell) result = 2;
    }
    return result;
}

}  // namespace toolb
