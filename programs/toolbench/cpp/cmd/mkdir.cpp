#include "commands.hpp"

#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// Makes all directories that a path goes through, but not the last one.
void makeParents(const std::string& path) {
    for (std::size_t i = 1; i < path.size(); i++) {
        if (path[i] != '/' || path[i - 1] == '/') continue;
        if (path.find_first_not_of('/', i) == path.npos) return;
        if (::mkdir(path.substr(0, i).c_str(), 0777) != 0 && errno != EEXIST) throw FileError(path, errno);
    }
}

}  // namespace

int runMkdir(Args args) {
    Options options(args, "pm:");
    bool makesParents = false;
    std::optional<std::string> modeText;
    while (const char option = options.next()) {
        if (option == 'p') makesParents = true;
        if (option == 'm') modeText = options.value();
    }
    std::optional<ModeChange> mode;
    if (modeText && !(mode = ModeChange::parse(*modeText))) usage("invalid argument: ", *modeText);
    expectOperands(options.operands(), 1, SIZE_MAX);
    int status = 0;
    for (const std::string& path : options.operands()) {
        const bool isWell = reported([&] {
            if (makesParents) makeParents(path);
            if (::mkdir(path.c_str(), 0777) != 0) {
                const int code = errno;
                if (makesParents && code == EEXIST && isDirectory(path)) return;
                throw FileError(path, code);
            }
            if (mode && ::chmod(path.c_str(), mode->apply(0777, true)) != 0) throw FileError(path, errno);
        });
        if (!isWell) status = 2;
    }
    return status;
}

}  // namespace toolb
