#include "commands.hpp"

#include <cerrno>
#include <cstdint>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runRealpath(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 1, SIZE_MAX);
    int status = 0;
    for (const std::string& path : operands) {
        const bool isWell = reported([&] {
            if (path.empty()) throw FileError(path, ENOENT);
            const std::string result = resolvePath(path, true);
            if (path.ends_with('/') && !isDirectory(result)) throw FileError(path, ENOTDIR);
            out.print(result, '\n');
        });
        if (!isWell) status = 2;
    }
    return status;
}

}  // namespace toolb
