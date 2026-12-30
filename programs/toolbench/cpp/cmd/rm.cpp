#include "commands.hpp"

#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <string>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"

namespace toolb {
int runRm(Args args) {
    Options options(args, "rf");
    bool isRecursive = false, isForced = false;
    while (const char option = options.next()) {
        if (option == 'r') isRecursive = true;
        if (option == 'f') isForced = true;
    }
    expectOperands(options.operands(), isForced ? 0 : 1, SIZE_MAX);
    bool isWell = true;
    for (const std::string& path : options.operands()) {
        isWell &= reported([&] {
            const std::string name = lastPart(path);
            if (name == "/" || name == "." || name == "..") throw FileError(path, "refusing to remove");
            const auto status = findStatus(path);
            if (!status) {
                if (isForced && errno == ENOENT) return;
                throw FileError(path, errno);
            }
            if (S_ISDIR(status->st_mode)) {
                if (!isRecursive) throw FileError(path, EISDIR);
                isWell &= removeTree(path, isForced);
            } else if (::unlink(path.c_str()) != 0) {
                throw FileError(path, errno);
            }
        });
    }
    return isWell ? 0 : 2;
}

}  // namespace toolb
