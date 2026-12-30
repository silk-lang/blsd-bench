#include "commands.hpp"

#include <cstdint>
#include <string>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

class Measurer {
public:
    Measurer(bool showsFiles, bool onlyTotals) : showsFiles_(showsFiles), onlyTotals_(onlyTotals) {}

    /// Prints the sizes of what is in a path. Returns whether there were no problems.
    bool run(const std::string& path) {
        isWell_ = true;
        isWell_ &= reported([&] { measure(path, statusOf(path), true); });
        return isWell_;
    }

private:
    std::uint64_t measure(const std::string& path, const Status& status, bool isOperand) {
        std::uint64_t total = 0;
        const bool isDirectory = S_ISDIR(status.st_mode);
        if (isDirectory) {
            isWell_ &= reported([&] {
                ChildPaths children(path);
                for (const std::string& name : listDirectory(path)) {
                    const std::string& child = children.of(name);
                    isWell_ &= reported([&] { total += measure(child, statusOf(child), false); });
                }
            });
        } else if (S_ISREG(status.st_mode) || S_ISLNK(status.st_mode)) {
            total = static_cast<std::uint64_t>(status.st_size);
        }
        if (isOperand || (isDirectory ? !onlyTotals_ : showsFiles_)) out.print(total, '\t', path, '\n');
        return total;
    }

    bool showsFiles_, onlyTotals_, isWell_ = true;
};

}  // namespace

int runDu(Args args) {
    Options options(args, "as");
    bool showsFiles = false, onlyTotals = false;
    while (const char option = options.next()) {
        if (option == 'a') showsFiles = true;
        if (option == 's') onlyTotals = true;
    }
    if (showsFiles && onlyTotals) usage("conflicting options");
    Measurer measurer(showsFiles, onlyTotals);
    const std::string here = ".";
    int status = 0;
    for (const std::string& path : operandsOr(options.operands(), here))
        if (!measurer.run(path)) status = 2;
    return status;
}

}  // namespace toolb
