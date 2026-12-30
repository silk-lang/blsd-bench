#include "commands.hpp"

#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <string>

#include "diag.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// Goes on with the parents until there are none left in the path.
void removeWithParents(std::string path) {
    if (const std::size_t end = path.find_last_not_of('/'); end != path.npos) path.resize(end + 1);
    for (;;) {
        if (::rmdir(path.c_str()) != 0) throw FileError(path, errno);
        const std::size_t slash = path.rfind('/');
        if (slash == path.npos) return;
        path.resize(path.find_last_not_of('/', slash) + 1);
        if (path.empty()) return;
    }
}

}  // namespace

int runRmdir(Args args) {
    Options options(args, "p");
    bool removesParents = false;
    while (options.next()) removesParents = true;
    expectOperands(options.operands(), 1, SIZE_MAX);
    int status = 0;
    for (const std::string& path : options.operands()) {
        const bool isWell = reported([&] {
            if (removesParents) removeWithParents(path);
            else if (::rmdir(path.c_str()) != 0) throw FileError(path, errno);
        });
        if (!isWell) status = 2;
    }
    return status;
}

}  // namespace toolb
