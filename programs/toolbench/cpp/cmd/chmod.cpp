#include "commands.hpp"

#include <cerrno>
#include <cstdint>
#include <string>
#include <utility>

#include "diag.hpp"
#include "files.hpp"
#include "options.hpp"

namespace toolb {
namespace {

class ModeChanger {
public:
    ModeChanger(ModeChange change, bool isRecursive) : change_(std::move(change)), isRecursive_(isRecursive) {}

    /// Returns whether there were no problems.
    bool run(const std::string& path) {
        isWell_ = true;
        check([&] { visit(path, statusOf(path, true)); });
        return isWell_;
    }

private:
    void visit(const std::string& path, const Status& status) {
        const bool isDirectory = S_ISDIR(status.st_mode);
        check([&] {
            if (::chmod(path.c_str(), change_.apply(status.st_mode & 07777, isDirectory)) != 0) throw FileError(path, errno);
        });
        if (!isRecursive_ || !isDirectory) return;
        for (const std::string& name : listDirectory(path)) {
            const std::string child = childPath(path, name);
            check([&] {
                const Status childStatus = statusOf(child);
                if (!S_ISLNK(childStatus.st_mode)) visit(child, childStatus);
            });
        }
    }

    template <typename Action>
    void check(Action&& action) {
        isWell_ &= reported(action);
    }

    ModeChange change_;
    bool isRecursive_, isWell_ = true;
};

}  // namespace

int runChmod(Args args) {
    Options options(args, "R");
    bool isRecursive = false;
    while (options.next()) isRecursive = true;
    const Args operands = options.operands();
    expectOperands(operands, 2, SIZE_MAX);
    auto change = ModeChange::parse(operands[0]);
    if (!change) usage("invalid argument: ", operands[0]);
    ModeChanger changer(std::move(*change), isRecursive);
    int status = 0;
    for (const std::string& path : operands.subspan(1))
        if (!changer.run(path)) status = 2;
    return status;
}

}  // namespace toolb
